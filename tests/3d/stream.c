/*
 * stream.c - does everything that a program hands to the GPU arrive complete?
 * stream [frames [seed]]
 *
 * Games send new vertices, buffers and textures in every frame. This draws
 * 64x64 coloured cells without a screen, in several ways of handing over the
 * data, and compares every pixel with what the CPU says it must be:
 *   array    vertices from the program's own memory, in many small draws
 *   buffer   a new buffer object of another size in every frame, then deleted
 *   indexed  the same with an index buffer
 *   update   a buffer that stays, partly overwritten between the draws
 *   texture  a new texture in every frame, then deleted
 *   subimage a texture that stays, partly overwritten between the draws
 * Colours come from a counter, so old data is seen as such.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>

#define	G	64		/* cells in a row */
#define	S	16		/* pixels in a cell */
#define	N	(G * G)
#define	W	(G * S)

struct vtx { float x, y, u, v; uint8_t c[4]; };
enum { ARRAY, BUFFER, INDEXED, UPDATE, TEXTURE, SUBIMAGE, MODES };
static const char *const name[] = { "array", "buffer", "indexed", "update",
    "texture", "subimage" };

static struct vtx v[N * 6], q[N * 4];
static uint32_t ix[N * 6], want[N], px[W * W], old[N], tx[N];
static uint32_t rnd = 1;

static const char vs[] = "#version 300 es\n"
    "in vec2 p; in vec2 t; in vec4 c; out vec2 u; flat out vec4 k;\n"
    "void main() { gl_Position = vec4(p, 0.0, 1.0); u = t; k = c; }";
static const char fs[] = "#version 300 es\n"
    "precision highp float; uniform sampler2D s; uniform float m;\n"
    "in vec2 u; flat in vec4 k; out vec4 o;\n"
    "void main() { o = m > 0.5 ? texture(s, u) : k; }";

static uint32_t
rand32(void)
{
	rnd ^= rnd << 13;
	rnd ^= rnd >> 17;
	rnd ^= rnd << 5;
	return rnd;
}

static GLuint
shader(GLenum t, const char *s)
{
	GLuint h = glCreateShader(t);
	GLint ok;
	char log[500];

	glShaderSource(h, 1, &s, NULL);
	glCompileShader(h);
	glGetShaderiv(h, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		glGetShaderInfoLog(h, sizeof(log), NULL, log);
		printf("FAIL shader: %s\n", log);
		exit(1);
	}
	return h;
}

/* The corners of cell i; the same colour in all of them. */
static void
cell(int i, uint32_t c)
{
	static const int o[6] = { 0, 1, 2, 2, 1, 3 };
	int k;

	for (k = 0; k < 4; k++) {
		struct vtx *t = &q[i * 4 + k];

		t->x = (i % G + (k & 1)) * 2.0f / G - 1;
		t->y = (i / G + (k >> 1)) * 2.0f / G - 1;
		t->u = (float)(i % G + (k & 1)) / G;
		t->v = (float)(i / G + (k >> 1)) / G;
		memcpy(t->c, &c, 4);
	}
	for (k = 0; k < 6; k++) {
		v[i * 6 + k] = q[i * 4 + o[k]];
		ix[i * 6 + k] = i * 4 + o[k];
	}
	want[i] = c;
}

static void
pointers(const struct vtx *b)
{
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(*b), &b->x);
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(*b), &b->u);
	glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(*b), b->c);
}

static GLuint
newtex(const void *p)
{
	GLuint t;

	glGenTextures(1, &t);
	glBindTexture(GL_TEXTURE_2D, t);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, G, G, 0, GL_RGBA,
	    GL_UNSIGNED_BYTE, p);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	return t;
}

/* Returns the number of wrong pixels; tells about the first cells. */
static int
compare(int mode, int frame)
{
	int i, x, y, bad = 0, cells = 0, stale = 0, black = 0, first = -1, n;
	uint32_t got = 0;

	memset(px, 0x5a, sizeof(px));
	glReadPixels(0, 0, W, W, GL_RGBA, GL_UNSIGNED_BYTE, px);
	for (i = 0; i < N; i++) {
		for (n = y = 0; y < S; y++)
			for (x = 0; x < S; x++) {
				const uint32_t c = px[(i / G * S + y) * W +
				    i % G * S + x];

				if (c == want[i])
					continue;
				n++;
				stale += c == old[i];
				black += (c & 0xffffff) == 0;
				if (first < 0) {
					first = i;
					got = c;
				}
			}
		bad += n;
		cells += n > 0;
	}
	if (bad)
		printf("FAIL %s, frame %d: %d pixels in %d of %d cells wrong; "
		    "%d have the previous colour, %d are black; first cell %d: "
		    "%#x, want %#x\n", name[mode], frame, bad, cells, N, stale,
		    black, first, got, want[first]);
	memcpy(old, want, sizeof(old));
	return bad;
}

int
main(int argc, char **argv)
{
	const int frames = argc > 1 ? atoi(argv[1]) : 300;
	static const EGLint ca[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
	int mode, f, i, n, badframes, total = 0;
	GLuint fb, rt, pr, b, e, keepb, keept, t;
	size_t pad;
	EGLDisplay d;
	EGLContext c;
	EGLConfig cf;
	EGLint ncf;

	setvbuf(stdout, NULL, _IOLBF, 0);
	if (argc > 2 && atoi(argv[2]) != 0)
		rnd = atoi(argv[2]);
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
	printf("renderer: %s\n", glGetString(GL_RENDERER));
	pr = glCreateProgram();
	glAttachShader(pr, shader(GL_VERTEX_SHADER, vs));
	glAttachShader(pr, shader(GL_FRAGMENT_SHADER, fs));
	glBindAttribLocation(pr, 0, "p");
	glBindAttribLocation(pr, 1, "t");
	glBindAttribLocation(pr, 2, "c");
	glLinkProgram(pr);
	glUseProgram(pr);
	glGenTextures(1, &rt);
	glBindTexture(GL_TEXTURE_2D, rt);
	glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, W, W);
	glGenFramebuffers(1, &fb);
	glBindFramebuffer(GL_FRAMEBUFFER, fb);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
	    GL_TEXTURE_2D, rt, 0);
	glViewport(0, 0, W, W);
	glEnableVertexAttribArray(0);
	glEnableVertexAttribArray(1);
	glEnableVertexAttribArray(2);
	glClearColor(0, 0, 0, 0);

	for (mode = 0; mode < MODES; mode++) {
		badframes = 0;
		glUniform1f(glGetUniformLocation(pr, "m"), mode >= TEXTURE);
		for (i = 0; i < N; i++)
			cell(i, tx[i] = rand32() | 0xff000000);
		glGenBuffers(1, &keepb);
		glBindBuffer(GL_ARRAY_BUFFER, keepb);
		glBufferData(GL_ARRAY_BUFFER, sizeof(v), v, GL_DYNAMIC_DRAW);
		glBindBuffer(GL_ARRAY_BUFFER, 0);
		keept = newtex(tx);
		memset(old, 0, sizeof(old));
		for (f = 0; f < frames; f++) {
			t = b = e = 0;
			glClear(GL_COLOR_BUFFER_BIT);
			if (mode != UPDATE && mode != SUBIMAGE)
				for (i = 0; i < N; i++)
					cell(i, tx[i] = rand32() | 0xff000000);
			switch (mode) {
			case ARRAY:
				pointers(v);
				for (i = 0; i < N; i += n) {
					n = 1 + rand32() % 40;
					n = n > N - i ? N - i : n;
					glDrawArrays(GL_TRIANGLES, i * 6, n * 6);
				}
				break;
			case BUFFER:
			case INDEXED:
				/* Up to 8 MB: other addresses, other pages. */
				pad = (rand32() % 0x800000) & ~3U;
				glGenBuffers(1, &b);
				glBindBuffer(GL_ARRAY_BUFFER, b);
				glBufferData(GL_ARRAY_BUFFER, pad + sizeof(v), NULL,
				    GL_STATIC_DRAW);
				glBufferSubData(GL_ARRAY_BUFFER, pad, mode == BUFFER ?
				    sizeof(v) : sizeof(q), mode == BUFFER ? v : q);
				pointers((struct vtx *)pad);
				if (mode == BUFFER) {
					glDrawArrays(GL_TRIANGLES, 0, N * 6);
					break;
				}
				glGenBuffers(1, &e);
				glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, e);
				glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(ix), ix,
				    GL_STATIC_DRAW);
				glDrawElements(GL_TRIANGLES, N * 6, GL_UNSIGNED_INT, 0);
				break;
			case UPDATE:
				glBindBuffer(GL_ARRAY_BUFFER, keepb);
				pointers(NULL);
				glDrawArrays(GL_TRIANGLES, 0, N * 6);
				for (i = rand32() % 200; i < N; i += n + rand32() % 200) {
					int k;

					n = 1 + rand32() % 30;
					n = n > N - i ? N - i : n;
					for (k = i; k < i + n; k++)
						cell(k, rand32() | 0xff000000);
					glBufferSubData(GL_ARRAY_BUFFER, i * 6 * sizeof(*v),
					    n * 6 * sizeof(*v), &v[i * 6]);
					glDrawArrays(GL_TRIANGLES, i * 6, n * 6);
				}
				break;
			case TEXTURE:
				t = newtex(tx);
				glBindBuffer(GL_ARRAY_BUFFER, keepb);
				pointers(NULL);
				glDrawArrays(GL_TRIANGLES, 0, N * 6);
				break;
			case SUBIMAGE:
				glBindTexture(GL_TEXTURE_2D, keept);
				glBindBuffer(GL_ARRAY_BUFFER, keepb);
				pointers(NULL);
				for (n = 0; n < 40; n++) {
					const int w = 1 + rand32() % 20, x = rand32() % (G - w);
					const int h = 1 + rand32() % 20, y = rand32() % (G - h);
					uint32_t s[20 * 20];

					for (i = 0; i < w * h; i++)
						want[(y + i / w) * G + x + i % w] = s[i] =
						    rand32() | 0xff000000;
					glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, w, h,
					    GL_RGBA, GL_UNSIGNED_BYTE, s);
					if (n % 8 == 7)
						glDrawArrays(GL_TRIANGLES, 0, N * 6);
				}
				break;
			}
			if (compare(mode, f) != 0 && ++badframes == 5) {
				printf("%s: enough\n", name[mode]);
				f = frames;
			}
			glBindBuffer(GL_ARRAY_BUFFER, 0);
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
			glDeleteBuffers(1, &b);
			glDeleteBuffers(1, &e);
			glDeleteTextures(1, &t);
		}
		glDeleteBuffers(1, &keepb);
		glDeleteTextures(1, &keept);
		if ((i = glGetError()) != 0) {
			printf("FAIL %s: GL error %#x\n", name[mode], i);
			badframes++;
		}
		printf("%s %s: %d frames, %d wrong\n", badframes ? "FAIL" : "ok  ",
		    name[mode], frames, badframes);
		total += badframes;
	}
	printf("stream: %s\n", total ? "FAILED" : "PASSED");
	return total != 0;
}
