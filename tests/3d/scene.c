/*
 * scene.c - are all triangles drawn, when a program draws the way games do?
 * scene [-n frames] [-s seed] [-p processes] [-b] [mode ...]
 *
 * stream.c draws equal cells and waits for the GPU after every frame. This one
 * divides a 1920x1080 picture at random in rectangles from 2 pixels up to half
 * the screen, draws each as two or more triangles, and has RING frames under way
 * before it looks at the first. Every pixel must have the colour of its
 * rectangle. Each mode adds one thing, so that the modes that fail tell what
 * is wrong; "all" chooses anew for every draw.
 *   plain    many small indexed draws from the program's own memory (OpenArena)
 *   orphan   a mapped buffer that is thrown away in every frame
 *   ring     a mapped buffer, filled further without waiting
 *   uniform  another uniform, so another place, in every draw
 *   instance one rectangle, many instances (Firefox)
 *   vary     twelve more vectors from vertex to pixel, all checked there
 *   mesh     rectangles of up to 512 triangles with shared vertices
 *   depth    larger rectangles behind them, in random order, with a depth buffer
 *   clip     triangles far outside the picture, and perspective
 *   state    another program, texture, blending and scissor in every draw
 *   msaa     four samples per pixel
 *   all      everything together (SuperTuxKart)
 * -p: so many processes at the same time. -b: leave out one triangle in every
 * eighth frame, to see that the test notices it (must end with FAILED).
 */
#include <sys/types.h>
#include <sys/wait.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>

#define	W	1920
#define	H	1080
#define	RING	6		/* frames under way */
#define	MAXR	6000		/* rectangles in a frame, those behind included */
#define	MAXV	(MAXR * 40)
#define	MAXI	(MAXR * 120)
#define	KEEP	(24 << 20)	/* bytes in the ring buffer */
#define	TW	128		/* the texture with the colours: TW x TW */
#define	NVARY	12

enum { ORPHAN = 1, RINGB = 2, UNIFORM = 4, INSTANCE = 8, VARY = 16, MESH = 32,
    DEPTH = 64, CLIP = 128, STATE = 256, MSAA = 512, ALL = 1024 };
static const struct { const char *name; int what; } mode[] = {
	{ "plain", 0 }, { "orphan", ORPHAN }, { "ring", RINGB },
	{ "uniform", UNIFORM }, { "instance", INSTANCE | RINGB },
	{ "vary", VARY }, { "mesh", MESH | ORPHAN }, { "depth", DEPTH },
	{ "clip", CLIP }, { "state", STATE | UNIFORM }, { "msaa", MSAA },
	{ "all", ALL | DEPTH },
};
#define	MODES	((int)(sizeof(mode) / sizeof(mode[0])))

struct vtx { float x, y, z, w; uint8_t c[4]; uint32_t id; };
struct rect { int x0, y0, x1, y1; float z; uint32_t c, id; };
struct inst { float x, y, w, h; float z; uint8_t c[4]; uint32_t id; };

/* A frame under way: what it must look like, and where it is. */
static struct frame {
	GLuint fb, tex, zb, msfb, mscol, msz, colours;
	uint32_t *want;			/* the rectangle of each pixel */
	struct rect r[MAXR];
	int draw[MAXR];			/* the draw it was in, and how */
	int how[MAXR];
	int nr, no, ms;
	int cut;			/* rectangle damaged by -b, or -1 */
} fr[RING];

static struct prog { GLuint p; GLint off, size, tex; } prog[2][2][2];
static struct rect order[MAXR];
static struct vtx v[MAXV];
static struct inst in[MAXR];
static uint32_t ix[MAXI], px[W * H];
static uint32_t rnd = 1;
static GLuint keepb, orphb, orphe, quadb, quade;
static size_t keepat;
static int breakit;
static unsigned long ndraws, nrects, ntris;

static uint32_t
rand32(void)
{
	rnd ^= rnd << 13;
	rnd ^= rnd >> 17;
	rnd ^= rnd << 5;
	return rnd;
}

static int
upto(int n)			/* 0 ... n - 1 */
{
	return rand32() % n;
}

/*
 * INST: rectangles as instances. VARY: more varyings. TEX: colour from a texture.
 * centroid: with four samples the middle of a pixel can be outside the triangle,
 * and with perspective a varying may have any value there.
 */
static const char vs[] =
    "#ifdef INST\n"
    "layout(location = 0) in vec2 q; layout(location = 3) in vec4 r;\n"
    "layout(location = 4) in float rz;\n"
    "#else\n"
    "layout(location = 0) in vec4 p;\n"
    "#endif\n"
    "layout(location = 1) in vec4 c; layout(location = 2) in uint id;\n"
    "uniform vec3 off; uniform vec2 size; flat out vec4 k; flat out uint i;\n"
    "#ifdef VARY\n"
    "centroid out vec4 a[NVARY];\n"
    "#endif\n"
    "void main() {\n"
    "#ifdef INST\n"
    "	vec4 p = vec4(r.xy + q * r.zw, rz, 1.0);\n"
    "#endif\n"
    "	vec3 s = p.xyz + off;\n"
    "	gl_Position = vec4(s.xy / size * 2.0 - 1.0, s.z * 2.0 - 1.0, 1.0) * p.w;\n"
    "	k = c; i = id;\n"
    "#ifdef VARY\n"
    "	for (int j = 0; j < NVARY; j++) a[j] = c + float(j);\n"
    "#endif\n"
    "}";
static const char fs[] =
    "uniform highp sampler2D tex; flat in vec4 k; flat in uint i; out vec4 o;\n"
    "#ifdef VARY\n"
    "centroid in vec4 a[NVARY];\n"
    "#endif\n"
    "void main() {\n"
    "#ifdef TEX\n"
    "	o = texelFetch(tex, ivec2(int(i) % TW, int(i) / TW), 0);\n"
    "#else\n"
    "	o = k;\n"
    "#endif\n"
    "#ifdef VARY\n"
    "	for (int j = 0; j < NVARY; j++)\n"
    "		if (any(greaterThan(abs(a[j] - k - float(j)), vec4(0.002))))\n"
    "			o = vec4(1.0, 0.0, 1.0, 1.0);\n"
    "#endif\n"
    "}";

static GLuint
shader(GLenum t, const char *s, int inst, int vary, int tex)
{
	GLuint h = glCreateShader(t);
	GLint ok;
	char head[300], log[500];
	const char *src[2] = { head, s };

	snprintf(head, sizeof(head), "#version 300 es\nprecision highp float;\n"
	    "precision highp int;\n#define NVARY %d\n#define TW %d\n%s%s%s", NVARY,
	    TW, inst ? "#define INST\n" : "", vary ? "#define VARY\n" : "",
	    tex ? "#define TEX\n" : "");
	glShaderSource(h, 2, src, NULL);
	glCompileShader(h);
	glGetShaderiv(h, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		glGetShaderInfoLog(h, sizeof(log), NULL, log);
		printf("FAIL shader: %s\n", log);
		exit(1);
	}
	return h;
}

static void
programs(void)
{
	int i, y, t;

	for (i = 0; i < 2; i++) for (y = 0; y < 2; y++) for (t = 0; t < 2; t++) {
		struct prog *p = &prog[i][y][t];
		GLint ok;

		p->p = glCreateProgram();
		glAttachShader(p->p, shader(GL_VERTEX_SHADER, vs, i, y, t));
		glAttachShader(p->p, shader(GL_FRAGMENT_SHADER, fs, i, y, t));
		glLinkProgram(p->p);
		glGetProgramiv(p->p, GL_LINK_STATUS, &ok);
		if (!ok) {
			printf("FAIL link %d%d%d\n", i, y, t);
			exit(1);
		}
		p->off = glGetUniformLocation(p->p, "off");
		p->size = glGetUniformLocation(p->p, "size");
		p->tex = glGetUniformLocation(p->p, "tex");
	}
}

static void
targets(void)
{
	int i;

	for (i = 0; i < RING; i++) {
		struct frame *f = &fr[i];

		if ((f->want = malloc(W * H * 4)) == NULL)
			exit(1);
		glGenTextures(1, &f->tex);
		glBindTexture(GL_TEXTURE_2D, f->tex);
		glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, W, H);
		glGenRenderbuffers(1, &f->zb);
		glBindRenderbuffer(GL_RENDERBUFFER, f->zb);
		glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, W, H);
		glGenFramebuffers(1, &f->fb);
		glBindFramebuffer(GL_FRAMEBUFFER, f->fb);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
		    GL_TEXTURE_2D, f->tex, 0);
		glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
		    GL_RENDERBUFFER, f->zb);
		glGenRenderbuffers(1, &f->mscol);
		glBindRenderbuffer(GL_RENDERBUFFER, f->mscol);
		glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_RGBA8, W, H);
		glGenRenderbuffers(1, &f->msz);
		glBindRenderbuffer(GL_RENDERBUFFER, f->msz);
		glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4,
		    GL_DEPTH_COMPONENT24, W, H);
		glGenFramebuffers(1, &f->msfb);
		glBindFramebuffer(GL_FRAMEBUFFER, f->msfb);
		glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
		    GL_RENDERBUFFER, f->mscol);
		glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
		    GL_RENDERBUFFER, f->msz);
		if (glCheckFramebufferStatus(GL_FRAMEBUFFER) !=
		    GL_FRAMEBUFFER_COMPLETE) {
			printf("FAIL framebuffer\n");
			exit(1);
		}
	}
}

/* Divide the picture. Some parts stay large, others become very small. */
static void
split(struct frame *f, int x0, int y0, int x1, int y1, int deep)
{
	const int w = x1 - x0, h = y1 - y0;
	int at, k;

	if (f->nr < 3000 && (w > 3 || h > 3) &&
	    (deep < 2 || upto(100) < (deep < 9 ? 88 : 60))) {
		k = w > 3 && (h <= 3 || upto(w + h) < w);
		at = 2 + upto((k ? w : h) - 3);
		split(f, x0, y0, k ? x0 + at : x1, k ? y1 : y0 + at, deep + 1);
		split(f, k ? x0 + at : x0, k ? y0 : y0 + at, x1, y1, deep + 1);
		return;
	}
	k = f->nr++;
	f->r[k] = (struct rect){ x0, y0, x1, y1, 0.1f + upto(400) / 1000.0f,
	    rand32() | 0xff000000, k };
	for (; y0 < y1; y0++)
		for (at = x0; at < x1; at++)
			f->want[y0 * W + at] = k;
}

/*
 * Room in the ring buffer for a whole draw. New memory only between two draws:
 * halfway, the vertices of this draw would be thrown away with the old memory.
 */
static void
reserve(size_t len)
{
	if (keepat + len + 128 <= KEEP)
		return;
	glBindBuffer(GL_ARRAY_BUFFER, keepb);
	glBufferData(GL_ARRAY_BUFFER, KEEP, NULL, GL_STREAM_DRAW);
	keepat = 0;
}

/* Give memory for the vertices or indices of a draw; returns the "pointer". */
static const void *
upload(GLenum target, const void *p, size_t len, int what)
{
	const int e = target == GL_ELEMENT_ARRAY_BUFFER;
	void *m;
	size_t at = 0;

	if (what & RINGB) {
		keepat = (keepat + 63) & ~(size_t)63;
		glBindBuffer(target, keepb);
		at = keepat;
		keepat += len;
		m = glMapBufferRange(target, at, len, GL_MAP_WRITE_BIT |
		    GL_MAP_UNSYNCHRONIZED_BIT | GL_MAP_INVALIDATE_RANGE_BIT);
	} else if (what & ORPHAN) {
		glBindBuffer(target, e ? orphe : orphb);
		glBufferData(target, len, NULL, GL_STREAM_DRAW);
		m = glMapBufferRange(target, 0, len, GL_MAP_WRITE_BIT |
		    GL_MAP_INVALIDATE_BUFFER_BIT);
	} else {
		glBindBuffer(target, 0);
		return p;
	}
	if (m == NULL) {
		printf("FAIL map: %#x\n", glGetError());
		exit(1);
	}
	memcpy(m, p, len);
	glUnmapBuffer(target);
	return (const void *)at;
}

/* Vertices and indices of one rectangle; cut: without its last triangle. */
static void
build(const struct rect *r, int what, int ox, int oy, int *nv, int *ni, int cut)
{
	int nx = 1, ny = 1, x, y, k, base = *nv;
	int x0 = r->x0, y0 = r->y0, x1 = r->x1, y1 = r->y1;
	uint32_t *i = &ix[*ni];

	if (what & MESH) {
		nx = 1 + upto(upto(12) ? 4 : 16);
		ny = 1 + upto(upto(12) ? 4 : 16);
	}
	if ((what & CLIP) && upto(3) != 0) {
		/* What is at the edge continues far outside. */
		const int far = 1 << (3 + upto(14));

		x0 -= x0 == 0 ? far : 0;
		y0 -= y0 == 0 ? far : 0;
		x1 += x1 == W ? far : 0;
		y1 += y1 == H ? far : 0;
	}
	if (*nv + (nx + 1) * (ny + 1) > MAXV || *ni + nx * ny * 6 > MAXI)
		nx = ny = 1;
	for (y = 0; y <= ny; y++)
		for (x = 0; x <= nx; x++) {
			struct vtx *t = &v[(*nv)++];

			t->x = x0 + (int)((int64_t)(x1 - x0) * x / nx) - ox;
			t->y = y0 + (int)((int64_t)(y1 - y0) * y / ny) - oy;
			t->z = r->z;
			t->w = what & CLIP ? 1 + upto(8) : 1;
			memcpy(t->c, &r->c, 4);
			t->id = r->id;
		}
	for (y = 0; y < ny; y++)
		for (x = 0; x < nx; x++) {
			const int a = base + y * (nx + 1) + x, b = a + nx + 1;
			const uint32_t s[2][6] = { { a, a + 1, b, b, a + 1, b + 1 },
			    { a, a + 1, b + 1, a, b + 1, b } };

			/* A single one always in the same way: check() counts on it. */
			memcpy(i, s[nx * ny > 1 && upto(2)], sizeof(s[0]));
			i += 6;
		}
	k = nx * ny * 6;
	*ni += cut ? k - 3 : k;
}

/* Draw rectangles order[a] ... order[b - 1]. */
static void
draw(struct frame *f, int a, int b, int what, int no)
{
	const int inst = (what & INSTANCE) != 0;
	const struct prog *p = &prog[inst][(what & VARY) != 0]
	    [(what & STATE) && upto(2)];
	const struct vtx *t;
	const struct inst *n;
	int i, ox = 0, oy = 0, nv = 0, ni = 0, x0 = W, y0 = H, x1 = 0, y1 = 0;

	if (what & UNIFORM) {
		ox = upto(4000) - 2000;
		oy = upto(4000) - 2000;
	}
	for (i = a; i < b; i++) {
		const struct rect *r = &order[i];
		const int cut = (int)r->id == f->cut;

		f->draw[r->id] = no;
		f->how[r->id] = what;
		x0 = r->x0 < x0 ? r->x0 : x0;
		y0 = r->y0 < y0 ? r->y0 : y0;
		x1 = r->x1 > x1 ? r->x1 : x1;
		y1 = r->y1 > y1 ? r->y1 : y1;
		if (!inst) {
			build(r, what, ox, oy, &nv, &ni, cut);
			continue;
		}
		in[i - a] = (struct inst){ r->x0 - ox, r->y0 - oy,
		    cut ? 0 : r->x1 - r->x0, r->y1 - r->y0, r->z, { 0 }, r->id };
		memcpy(in[i - a].c, &r->c, 4);
	}
	ndraws++;
	nrects += b - a;
	ntris += inst ? (b - a) * 2 : ni / 3;
	glUseProgram(p->p);
	glUniform3f(p->off, ox, oy, 0);
	glUniform2f(p->size, W, H);
	glUniform1i(p->tex, 0);
	if (what & STATE) {
		/* Things that change the state, not the picture. */
		if (upto(2)) {
			glEnable(GL_BLEND);
			glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		} else
			glDisable(GL_BLEND);
		if (upto(2)) {
			glEnable(GL_SCISSOR_TEST);
			glScissor(x0, y0, x1 - x0, y1 - y0);
		} else
			glDisable(GL_SCISSOR_TEST);
	}
	for (i = 0; i < 5; i++) {
		if (inst ? i <= 4 : i <= 2)
			glEnableVertexAttribArray(i);
		else
			glDisableVertexAttribArray(i);
		glVertexAttribDivisor(i, inst && i > 0);
	}
	if (inst || (what & RINGB))
		reserve(inst ? (b - a) * sizeof(*in) :
		    nv * sizeof(*v) + ni * sizeof(*ix));
	if (inst) {
		n = upload(GL_ARRAY_BUFFER, in, (b - a) * sizeof(*in), what | RINGB);
		glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(*n), n->c);
		glVertexAttribIPointer(2, 1, GL_UNSIGNED_INT, sizeof(*n), &n->id);
		glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, sizeof(*n), &n->x);
		glVertexAttribPointer(4, 1, GL_FLOAT, GL_FALSE, sizeof(*n), &n->z);
		glBindBuffer(GL_ARRAY_BUFFER, quadb);
		glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, NULL);
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, quade);
		glDrawElementsInstanced(GL_TRIANGLES, 6, GL_UNSIGNED_INT, NULL, b - a);
	} else {
		t = upload(GL_ARRAY_BUFFER, v, nv * sizeof(*v), what);
		glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(*t), &t->x);
		glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(*t), t->c);
		glVertexAttribIPointer(2, 1, GL_UNSIGNED_INT, sizeof(*t), &t->id);
		glDrawElements(GL_TRIANGLES, ni, GL_UNSIGNED_INT,
		    upload(GL_ELEMENT_ARRAY_BUFFER, ix, ni * sizeof(*ix), what));
	}
	glDisable(GL_BLEND);
	glDisable(GL_SCISSOR_TEST);
}

static void
render(struct frame *f, int no, int what)
{
	static uint32_t t[TW * TW];
	const int ms = (what & MSAA) || ((what & ALL) && upto(4) == 0);
	int i, n, all, d = 0, w = what;

	f->nr = 0;
	f->no = no;
	f->ms = ms;
	split(f, 0, 0, W, H, 0);
	all = f->nr;
	if (what & DEPTH)
		for (i = 0; i < 400; i++, all++) {
			/* Behind everything: must not be seen anywhere. */
			const int x = upto(W - 2), y = upto(H - 2);

			f->r[all] = (struct rect){ x, y, x + 1 + upto(W - x),
			    y + 1 + upto(H - y), 0.6f + upto(300) / 1000.0f,
			    rand32() | 0xff000000, all };
		}
	f->cut = breakit && no % 8 == 7 ? upto(f->nr) : -1;
	memcpy(order, f->r, all * sizeof(*order));
	for (i = all - 1; i > 0; i--) {
		const struct rect r = order[i];

		n = upto(i + 1);
		order[i] = order[n];
		order[n] = r;
	}
	for (i = 0; i < all; i++)
		t[i] = f->r[i].c;
	glGenTextures(1, &f->colours);
	glBindTexture(GL_TEXTURE_2D, f->colours);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, TW, TW, 0, GL_RGBA,
	    GL_UNSIGNED_BYTE, t);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

	glBindFramebuffer(GL_FRAMEBUFFER, ms ? f->msfb : f->fb);
	glViewport(0, 0, W, H);
	if (what & DEPTH)
		glEnable(GL_DEPTH_TEST);
	else
		glDisable(GL_DEPTH_TEST);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	for (i = 0; i < all; i += n) {
		if (what & ALL)
			w = rand32() & (ORPHAN | RINGB | UNIFORM | INSTANCE | VARY |
			    MESH | CLIP | STATE);
		n = 1 + upto(upto(10) ? 30 : 600);
		n = n > all - i ? all - i : n;
		draw(f, i, i + n, w, d++);
	}
	if (ms) {
		glBindFramebuffer(GL_READ_FRAMEBUFFER, f->msfb);
		glBindFramebuffer(GL_DRAW_FRAMEBUFFER, f->fb);
		glBlitFramebuffer(0, 0, W, H, 0, 0, W, H, GL_COLOR_BUFFER_BIT,
		    GL_NEAREST);
	}
	glFlush();
}

/* Returns the number of wrong pixels, tells about the first rectangles. */
static int
check(struct frame *f, const char *name)
{
	static int wrong[MAXR], low[MAXR];
	static uint32_t got[MAXR];
	int x, y, i, k, bad = 0, rects = 0, empty = 0, magenta = 0, whole = 0;
	int half = 0, told = 0;

	glBindFramebuffer(GL_FRAMEBUFFER, f->fb);
	memset(px, 0x5a, sizeof(px));
	glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px);
	glDeleteTextures(1, &f->colours);
	memset(wrong, 0, sizeof(wrong));
	memset(low, 0, sizeof(low));
	for (i = y = 0; y < H; y++)
		for (x = 0; x < W; x++, i++) {
			const struct rect *r = &f->r[k = f->want[i]];

			if (px[i] == r->c)
				continue;
			bad++;
			empty += px[i] == 0;
			magenta += px[i] == 0xffff00ff;
			if (wrong[k]++ == 0)
				got[k] = px[i];
			/* On which side of the diagonal? */
			low[k] += (2 * (x - r->x0) + 1) * (r->y1 - r->y0) +
			    (2 * (y - r->y0) + 1) * (r->x1 - r->x0) <
			    2 * (r->x1 - r->x0) * (r->y1 - r->y0);
		}
	if (bad == 0)
		return 0;
	for (k = 0; k < f->nr; k++) {
		const struct rect *r = &f->r[k];
		const int area = (r->x1 - r->x0) * (r->y1 - r->y0);

		if (wrong[k] == 0)
			continue;
		rects++;
		whole += wrong[k] == area;
		half += wrong[k] != area && wrong[k] > area * 2 / 5 &&
		    wrong[k] < area * 3 / 5;
	}
	printf("FAIL %s, frame %d%s: %d pixels in %d of %d rectangles wrong (%d whole, "
	    "%d half); %d pixels empty, %d with wrong varyings\n", name, f->no,
	    f->ms ? " (4 samples)" : "", bad,
	    rects, f->nr, whole, half, empty, magenta);
	for (k = 0; k < f->nr && told < 6; k++) {
		const struct rect *r = &f->r[k];

		if (wrong[k] == 0)
			continue;
		told++;
		printf("     draw %d (how %#x): rectangle %d,%d-%d,%d: %d of %d pixels, "
		    "%d in the first half; %#x, want %#x\n", f->draw[k], f->how[k],
		    r->x0, r->y0, r->x1, r->y1, wrong[k],
		    (r->x1 - r->x0) * (r->y1 - r->y0), low[k], got[k], r->c);
	}
	return bad;
}

static int
run(int m, int frames)
{
	int n, k, badframes = 0, e;

	ndraws = nrects = ntris = 0;
	for (n = 0; n < frames && badframes < 5; n += RING) {
		for (k = 0; k < RING; k++)
			render(&fr[k], n + k, mode[m].what);
		for (k = 0; k < RING; k++)
			badframes += check(&fr[k], mode[m].name) != 0;
	}
	if ((e = glGetError()) != 0) {
		printf("FAIL %s: GL error %#x\n", mode[m].name, e);
		badframes++;
	}
	printf("%s %s: %d frames, %d wrong (a frame: %lu draws, %lu rectangles, "
	    "%lu triangles)\n", badframes ? "FAIL" : "ok  ", mode[m].name, n,
	    badframes, ndraws / (n ? n : 1), nrects / (n ? n : 1), ntris / (n ? n : 1));
	return badframes;
}

int
main(int argc, char **argv)
{
	static const EGLint ca[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
	static const float quad[8] = { 0, 0, 1, 0, 0, 1, 1, 1 };
	static const uint32_t quadi[6] = { 0, 1, 2, 2, 1, 3 };
	int frames = 60, procs = 1, i, m, st, total = 0;
	EGLDisplay d;
	EGLContext c;
	EGLConfig cf;
	EGLint ncf;

	setvbuf(stdout, NULL, _IOLBF, 0);
	while ((i = getopt(argc, argv, "bn:p:s:")) != -1)
		switch (i) {
		case 'b': breakit = 1; break;
		case 'n': frames = atoi(optarg); break;
		case 'p': procs = atoi(optarg); break;
		case 's': rnd = strtoul(optarg, NULL, 0); break;
		default: return 2;
		}
	for (i = optind; i < argc; i++) {
		for (m = 0; m < MODES && strcmp(argv[i], mode[m].name) != 0; m++)
			continue;
		if (m == MODES) {
			printf("no such mode: %s\n", argv[i]);
			return 2;
		}
	}
	if (rnd == 0)
		rnd = 1;
	if (procs > 1) {
		for (i = 0; i < procs; i++)
			if (fork() == 0) {
				rnd += i * 7919;
				goto child;
			}
		for (i = 0; i < procs; i++)
			if (wait(&st) == -1 || st != 0)
				total++;
		printf("scene, %d processes: %s\n", procs, total ? "FAILED" : "PASSED");
		return total != 0;
	}
child:
	d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,
	    EGL_DEFAULT_DISPLAY, NULL);
	if (!eglInitialize(d, NULL, NULL)) {
		printf("FAIL eglInitialize: %#x\n", eglGetError());
		return 1;
	}
	eglBindAPI(EGL_OPENGL_ES_API);
	eglChooseConfig(d, (EGLint[]){ EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
	    EGL_NONE }, &cf, 1, &ncf);
	c = eglCreateContext(d, ncf > 0 ? cf : EGL_NO_CONFIG_KHR,
	    EGL_NO_CONTEXT, ca);
	if (c == EGL_NO_CONTEXT ||
	    !eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) {
		printf("FAIL context: %#x\n", eglGetError());
		return 1;
	}
	printf("renderer: %s, seed %u\n", glGetString(GL_RENDERER), rnd);
	programs();
	targets();
	glGenBuffers(1, &keepb);
	glBindBuffer(GL_ARRAY_BUFFER, keepb);
	glBufferData(GL_ARRAY_BUFFER, KEEP, NULL, GL_STREAM_DRAW);
	glGenBuffers(1, &orphb);
	glGenBuffers(1, &orphe);
	glGenBuffers(1, &quadb);
	glBindBuffer(GL_ARRAY_BUFFER, quadb);
	glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
	glGenBuffers(1, &quade);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, quade);
	glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(quadi), quadi, GL_STATIC_DRAW);
	glClearColor(0, 0, 0, 0);
	if (optind == argc)
		for (m = 0; m < MODES; m++)
			total += run(m, frames);
	for (i = optind; i < argc; i++)
		for (m = 0; m < MODES; m++)
			if (strcmp(argv[i], mode[m].name) == 0)
				total += run(m, frames);
	printf("scene: %s\n", total ? "FAILED" : "PASSED");
	return total != 0;
}
