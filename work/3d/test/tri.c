/*
 * tri.c - first 3D test: draw without a screen, read back, check the pixels.
 * tri [size [frames]]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES3/gl3.h>

static int bad;
#define	CHECK(c, ...) do { if (!(c)) { bad++; printf("FAIL %s: ", #c); \
	printf(__VA_ARGS__); printf("\n"); } } while (0)

static const char vs[] = "#version 300 es\n"
    "in vec2 p; in vec3 c; out vec3 v; uniform float a;\n"
    "void main() { mat2 m = mat2(cos(a), sin(a), -sin(a), cos(a));\n"
    "gl_Position = vec4(m * p, 0.0, 1.0); v = c; }";
static const char fs[] = "#version 300 es\n"
    "precision highp float; in vec3 v; out vec4 o;\n"
    "void main() { o = vec4(v, 1.0); }";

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

int
main(int argc, char **argv)
{
	const int n = argc > 1 ? atoi(argv[1]) : 512;
	const int frames = argc > 2 ? atoi(argv[2]) : 0;
	static const EGLint ca[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
	static const GLfloat v[] = { -0.8f, -0.8f, 1, 0, 0,
	    0.8f, -0.8f, 0, 1, 0, 0, 0.8f, 0, 0, 1 };
	struct timespec t0, t1;
	EGLDisplay d;
	EGLContext c;
	EGLConfig cf;
	EGLint maj, min, ncf;
	GLuint fb, tex, vb, pr;
	unsigned char *px, *q;
	int x, y;
	double s;

	setvbuf(stdout, NULL, _IOLBF, 0);
	d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,
	    EGL_DEFAULT_DISPLAY, NULL);
	if (!eglInitialize(d, &maj, &min)) {
		printf("FAIL eglInitialize: %#x\n", eglGetError());
		return 1;
	}
	printf("EGL %d.%d, %s\n", maj, min, eglQueryString(d, EGL_VENDOR));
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
	printf("renderer: %s\nversion: %s\n", glGetString(GL_RENDERER),
	    glGetString(GL_VERSION));
	glGenTextures(1, &tex);
	glBindTexture(GL_TEXTURE_2D, tex);
	glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, n, n);
	glGenFramebuffers(1, &fb);
	glBindFramebuffer(GL_FRAMEBUFFER, fb);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
	    GL_TEXTURE_2D, tex, 0);
	CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER) ==
	    GL_FRAMEBUFFER_COMPLETE, "framebuffer");
	glViewport(0, 0, n, n);
	px = calloc(n * n, 4);

	glClearColor(0.2f, 0.4f, 0.6f, 1);
	glClear(GL_COLOR_BUFFER_BIT);
	glReadPixels(0, 0, n, n, GL_RGBA, GL_UNSIGNED_BYTE, px);
	for (x = y = 0; x < n * n; x++)
		y += px[x * 4] == 51 && px[x * 4 + 1] == 102 &&
		    px[x * 4 + 2] == 153 && px[x * 4 + 3] == 255;
	CHECK(y == n * n, "clear: %d of %d pixels right; first %d %d %d %d", y,
	    n * n, px[0], px[1], px[2], px[3]);
	printf("clear done\n");

	pr = glCreateProgram();
	glAttachShader(pr, shader(GL_VERTEX_SHADER, vs));
	glAttachShader(pr, shader(GL_FRAGMENT_SHADER, fs));
	glBindAttribLocation(pr, 0, "p");
	glBindAttribLocation(pr, 1, "c");
	glLinkProgram(pr);
	glUseProgram(pr);
	glGenBuffers(1, &vb);
	glBindBuffer(GL_ARRAY_BUFFER, vb);
	glBufferData(GL_ARRAY_BUFFER, sizeof(v), v, GL_STATIC_DRAW);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 20, (void *)0);
	glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 20, (void *)8);
	glEnableVertexAttribArray(0);
	glEnableVertexAttribArray(1);
	glDrawArrays(GL_TRIANGLES, 0, 3);
	memset(px, 0, n * n * 4);
	glReadPixels(0, 0, n, n, GL_RGBA, GL_UNSIGNED_BYTE, px);
	CHECK(glGetError() == 0, "GL error");
	/* Every pixel has a known colour; skip those on the edges. */
	for (y = 0, x = 0; x < n * n; x++) {
		double fx = ((x % n) + 0.5) / n * 2 - 1;
		double fy = ((x / n) + 0.5) / n * 2 - 1;
		double b = (fy + 0.8) / 1.6, g = (fx + 0.8 - 0.8 * b) / 1.6;
		double r = 1 - b - g, e = 3.0 / n;
		int w[3] = { 51, 102, 153 };

		if ((r > -e && r < e) || (g > -e && g < e) || (b > -e && b < e))
			continue;
		if (r > 0 && g > 0 && b > 0) {
			w[0] = r * 255 + 0.5;
			w[1] = g * 255 + 0.5;
			w[2] = b * 255 + 0.5;
		}
		q = px + x * 4;
		if (abs(q[0] - w[0]) > 2 || abs(q[1] - w[1]) > 2 ||
		    abs(q[2] - w[2]) > 2)
			if (y++ < 3)
				printf("at %d,%d: %d %d %d, want %d %d %d\n",
				    x % n, x / n, q[0], q[1], q[2], w[0], w[1],
				    w[2]);
	}
	CHECK(y == 0, "triangle: %d wrong pixels", y);
	for (y = 15; y >= 0; y--) {
		for (x = 0; x < 32; x++) {
			q = px + ((y * n / 16 + n / 32) * n + x * n / 32) * 4;
			putchar(q[0] == 51 && q[1] == 102 ? '.' :
			    q[0] > q[1] && q[0] > q[2] ? 'R' :
			    q[1] > q[2] ? 'G' : 'B');
		}
		putchar('\n');
	}
	if (frames > 0) {
		clock_gettime(CLOCK_MONOTONIC, &t0);
		for (x = 0; x < frames; x++) {
			glClear(GL_COLOR_BUFFER_BIT);
			glUniform1f(glGetUniformLocation(pr, "a"), x * 0.01f);
			glDrawArrays(GL_TRIANGLES, 0, 3);
			glFlush();
		}
		glFinish();
		clock_gettime(CLOCK_MONOTONIC, &t1);
		s = t1.tv_sec - t0.tv_sec + (t1.tv_nsec - t0.tv_nsec) / 1e9;
		printf("%d frames of %dx%d: %.0f per second\n", frames, n, n,
		    frames / s);
	}
	eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
	eglDestroyContext(d, c);
	eglTerminate(d);
	printf("tri: %s\n", bad ? "FAILED" : "PASSED");
	return bad != 0;
}
