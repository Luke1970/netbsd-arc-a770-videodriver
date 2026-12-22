/*
 * win.c - 3D in an X window: win [width height [frames [hold [x y]]]]
 * Draws a turning triangle through EGL, then reads the window back from X and
 * checks it: background, middle, and that every frame reached the window.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>

static const char vs[] = "attribute vec2 p; attribute vec3 c; varying vec3 v;\n"
    "uniform float a; void main() { v = c;\n"
    "gl_Position = vec4(mat2(cos(a), sin(a), -sin(a), cos(a)) * p, 0.0, 1.0); }";
static const char fs[] = "precision mediump float; varying vec3 v;\n"
    "void main() { gl_FragColor = vec4(v, 1.0); }";

static GLuint
shader(GLenum t, const char *s)
{
	GLuint h = glCreateShader(t);

	glShaderSource(h, 1, &s, NULL);
	glCompileShader(h);
	return h;
}

static double
now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

int
main(int argc, char **argv)
{
	int w = argc > 2 ? atoi(argv[1]) : 800, h = argc > 2 ? atoi(argv[2]) : 600;
	int frames = argc > 3 ? atoi(argv[3]) : 300, hold = argc > 4 ? atoi(argv[4]) : 0;
	int px = argc > 6 ? atoi(argv[5]) : 40, py = argc > 6 ? atoi(argv[6]) : 40;
	static const GLfloat v[] = { -0.7f, -0.7f, 1, 0, 0,
	    0.7f, -0.7f, 0, 1, 0, 0, 0.7f, 0, 0, 1 };
	/* Background colours: each frame has its own, taken in turn. */
	static const float bg[4][3] = { { 0.2f, 0.4f, 0.6f }, { 0.6f, 0.2f, 0.4f },
	    { 0.4f, 0.6f, 0.2f }, { 0.2f, 0.2f, 0.2f } };
	static const unsigned long want[4] = { 0x336699, 0x993366, 0x669933, 0x333333 };
	Display *x = XOpenDisplay(NULL);
	EGLDisplay d;
	EGLConfig cf;
	EGLint n, vid;
	EGLSurface s;
	XVisualInfo vi, *vp;
	XSetWindowAttributes at = { .override_redirect = True };
	XImage *im;
	Window win;
	GLuint pr, vb;
	double t;
	int i, bad = 0;
	unsigned long p, m;

	setvbuf(stdout, NULL, _IOLBF, 0);
	if (x == NULL) {
		printf("FAIL no X display\n");
		return 1;
	}
	d = eglGetDisplay((EGLNativeDisplayType)x);
	if (!eglInitialize(d, NULL, NULL)) {
		printf("FAIL eglInitialize %#x\n", eglGetError());
		return 1;
	}
	eglChooseConfig(d, (EGLint[]){ EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
	    EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE,
	    0, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_NONE }, &cf, 1, &n);
	if (n < 1) {
		printf("FAIL no config for windows\n");
		return 1;
	}
	eglGetConfigAttrib(d, cf, EGL_NATIVE_VISUAL_ID, &vid);
	vi.visualid = vid;
	vp = XGetVisualInfo(x, VisualIDMask, &vi, &n);
	at.colormap = XCreateColormap(x, DefaultRootWindow(x), vp->visual,
	    AllocNone);
	win = XCreateWindow(x, DefaultRootWindow(x), px, py, w, h, 0, vp->depth,
	    InputOutput, vp->visual, CWOverrideRedirect | CWColormap |
	    CWBorderPixel, &at);
	XMapRaised(x, win);
	XSync(x, False);
	s = eglCreateWindowSurface(d, cf, win, NULL);
	EGLContext c = eglCreateContext(d, cf, EGL_NO_CONTEXT,
	    (EGLint[]){ EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE });
	if (s == EGL_NO_SURFACE || !eglMakeCurrent(d, s, s, c)) {
		printf("FAIL surface or context %#x\n", eglGetError());
		return 1;
	}
	printf("renderer: %s\n", glGetString(GL_RENDERER));
	eglSwapInterval(d, 0);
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
	t = now();
	for (i = 0; i < frames + 20; i++) {
		const float *b = bg[i & 3];

		if (i == frames) {
			t = now() - t;
			printf("%d frames of %dx%d in a window: %.0f per second\n",
			    frames, w, h, frames / t);
		}
		glClearColor(b[0], b[1], b[2], 1);
		glClear(GL_COLOR_BUFFER_BIT);
		glUniform1f(glGetUniformLocation(pr, "a"), i * 0.01f);
		glDrawArrays(GL_TRIANGLES, 0, 3);
		if (!eglSwapBuffers(d, s)) {
			printf("FAIL swap %#x\n", eglGetError());
			return 1;
		}
		if (i < frames)
			continue;
		/* The last ones are compared with what X has. */
		eglWaitGL();
		for (n = 0; n < 200; n++) {
			im = XGetImage(x, win, 0, 0, w, h, AllPlanes, ZPixmap);
			p = XGetPixel(im, 2, h - 3) & 0xffffff;
			m = XGetPixel(im, w / 2, h / 2) & 0xffffff;
			XDestroyImage(im);
			if (p == want[i & 3])
				break;
			usleep(5000);
		}
		if (p != want[i & 3] || m == p) {
			printf("FAIL frame %d: corner %#lx, want %#lx; middle "
			    "%#lx\n", i, p, want[i & 3], m);
			bad++;
		}
	}
	sleep(hold);
	eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
	eglDestroySurface(d, s);
	eglTerminate(d);
	XCloseDisplay(x);
	printf("win: %s\n", bad ? "FAILED" : "PASSED");
	return bad != 0;
}
