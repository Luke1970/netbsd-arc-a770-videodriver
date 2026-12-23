/*
 * vsync.c - are frames in step with the monitor? vsync [interval [width height]]
 * Shows two pictures in turn, a new one with every refresh, and watches what the
 * monitor gets: two checksums, or more if a picture is ever a mix of two frames.
 * With TEAR=1 in the environment there must be more: the counter-test, for a
 * server with Option "VSync" "off". Interval 0 only reports.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include "../../work/arc_lx/arcfbio_netbsd.h"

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

#define	SECS	(getenv("TRACE") != NULL ? 3 : 5)
#define	WATCH	150

/* 0: fine */
static int
watch(int interval)
{
	struct arcvbl_crc c = { .frames = WATCH };
	int fd = open("/dev/arc3d", O_RDWR), bad;

	sleep(2);
	if (ioctl(fd, ARCVBL_CRC, &c) == -1) {
		printf("no monitor to watch: %s\n", strerror(errno));
		return errno != ENODEV;
	}
	bad = getenv("TEAR") != NULL ? c.distinct <= 2 : interval == 0 ? 0 :
	    c.distinct != 2 || c.changes < WATCH * 95 / 100;
	printf("%s interval %d: %d pictures on the monitor, %u different, %u "
	    "changes\n", bad ? "FAIL" : "ok  ", interval, WATCH, c.distinct,
	    c.changes);
	return bad;
}

int
main(int argc, char **argv)
{
	int interval = argc > 1 ? atoi(argv[1]) : 1;
	int w = argc > 3 ? atoi(argv[2]) : 1920, h = argc > 3 ? atoi(argv[3]) : 1080;
	int px = 0, py = 0, st, late = 0, warm = 0, skip = 0;
	static const GLfloat v[] = { -0.7f, -0.7f, 1, 0, 0,
	    0.7f, -0.7f, 0, 1, 0, 0, 0.7f, 0, 0, 1 };
	double last, first, rate, g;
	struct arcvbl_get v0, v1;
	EGLuint64KHR ust, msc, sbc;
	/* EGL_CHROMIUM_sync_control */
	EGLBoolean (*sv)(EGLDisplay, EGLSurface, EGLuint64KHR *,
	    EGLuint64KHR *, EGLuint64KHR *);
	static char tr[40][100];
	int ntr = 0;
	pid_t pid = fork();
	int vfd = open("/dev/arc3d", O_RDWR);

	setvbuf(stdout, NULL, _IOLBF, 0);
	if (pid == 0)
		_exit(watch(interval));
	Display *x = XOpenDisplay(NULL);
	EGLDisplay d;
	EGLConfig cf;
	EGLint n, vid;
	EGLSurface sf;
	XVisualInfo vi, *vp;
	XSetWindowAttributes at = { .override_redirect = True };
	Window win;
	GLuint pr, vb;
	double t;
	int i, bad = 0;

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
	sf = eglCreateWindowSurface(d, cf, win, NULL);
	EGLContext c = eglCreateContext(d, cf, EGL_NO_CONTEXT,
	    (EGLint[]){ EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE });
	if (sf == EGL_NO_SURFACE || !eglMakeCurrent(d, sf, sf, c)) {
		printf("FAIL surface or context %#x\n", eglGetError());
		return 1;
	}
	eglSwapInterval(d, interval);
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
	if (ioctl(vfd, ARCVBL_GET, &v0) == -1) {
		printf("FAIL ARCVBL_GET: %s\n", strerror(errno));
		return 1;
	}
	sv = (void *)eglGetProcAddress("eglGetSyncValuesCHROMIUM");
	first = last = now();
	for (i = 0; last - first < SECS; i++) {
		/* Mesa does not wait before it knows the monitor's count. */
		if (!warm && last - first > 0.3) {
			warm = 1;
			printf("%d frames in the first %.2f s\n", i,
			    last - first);
			i &= 1;
			skip = i;
			late = 0;
			first = last;
			ioctl(vfd, ARCVBL_GET, &v0);
		}
		glClearColor(i & 1, 0.5f, !(i & 1), 1);
		glClear(GL_COLOR_BUFFER_BIT);
		glUniform1f(glGetUniformLocation(pr, "a"), i & 1);
		glDrawArrays(GL_TRIANGLES, 0, 3);
		if (!eglSwapBuffers(d, sf)) {
			printf("FAIL swap %#x\n", eglGetError());
			return 1;
		}
		t = now();
		sv(d, sf, &ust, &msc, &sbc);
		if (getenv("TRACE") != NULL && warm && i == 60)
			usleep(50000);	/* a hiccup */
		if (getenv("TRACE") != NULL && warm && ntr < 40 &&
		    (ntr > 0 || t - last > 0.028)) {
			struct arcvbl_get gg;

			ioctl(vfd, ARCVBL_GET, &gg);
			snprintf(tr[ntr++], sizeof(tr[0]), "%6.2f ms, now %llu,"
			    " shown: frame %lld of %d in %lld",
			    (t - last) * 1e3, (unsigned long long)gg.count,
			    (long long)sbc, i, (long long)msc);
		}
		if (t - last > 0.028)
			late++;
		last = t;
	}
	ioctl(vfd, ARCVBL_GET, &v1);
	rate = (v1.count - v0.count) / (last - first);
	printf("%llu flips; ticks: %llu before the flip was seen, %llu while copying, %llu "
	    "flips forced\n", (unsigned long long)(v1.n_flips - v0.n_flips),
	    (unsigned long long)(v1.n_early - v0.n_early),
	    (unsigned long long)(v1.n_copying - v0.n_copying),
	    (unsigned long long)(v1.n_forced - v0.n_forced));
	g = (i - skip) / (last - first);
	printf("monitor %.2f per second, frames %.2f per second, %d late\n",
	    rate, g, late);
	if (interval == 1 && getenv("TEAR") == NULL && getenv("TRACE") == NULL &&
	    v1.n_flips - v0.n_flips < (v1.count - v0.count) * 0.98) {
		printf("FAIL refreshes without a flip\n");
		bad++;
	}
	if (interval == 1 && getenv("TEAR") == NULL && (g < rate * 0.99 || g > rate * 1.01 || late > 2)) {
		printf("FAIL not one frame per refresh\n");
		bad++;
	}
	for (i = 0; i < ntr; i++)
		printf("%s\n", tr[i]);
	waitpid(pid, &st, 0);
	bad += st != 0;
	eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
	eglDestroySurface(d, sf);
	eglTerminate(d);
	XCloseDisplay(x);
	printf("vsync: %s\n", bad ? "FAILED" : "PASSED");
	return bad != 0;
}
