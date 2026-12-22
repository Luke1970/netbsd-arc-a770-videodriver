/*
 * glx.c - desktop OpenGL in an X window through GLX, old style (glBegin):
 * glx [width height [frames]]. Checks the depth buffer and the window's pixels.
 */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <GL/gl.h>
#include <GL/glx.h>

static void
quad(float r, float g, float b, float size, float z)
{
	glColor3f(r, g, b);
	glBegin(GL_QUADS);
	glVertex3f(-size, -size, z);
	glVertex3f(size, -size, z);
	glVertex3f(size, size, z);
	glVertex3f(-size, size, z);
	glEnd();
}

int
main(int argc, char **argv)
{
	int w = argc > 2 ? atoi(argv[1]) : 800, h = argc > 2 ? atoi(argv[2]) : 600;
	int frames = argc > 3 ? atoi(argv[3]) : 300, i, n;
	int at[] = { GLX_RGBA, GLX_DOUBLEBUFFER, GLX_DEPTH_SIZE, 24,
	    GLX_RED_SIZE, 8, GLX_GREEN_SIZE, 8, GLX_BLUE_SIZE, 8, None };
	Display *x = XOpenDisplay(NULL);
	XSetWindowAttributes a = { .override_redirect = True };
	struct timespec t0, t1;
	unsigned long mid = 0, ring = 0, out = 0;
	XVisualInfo *v;
	GLXContext c;
	XImage *im;
	Window win;
	double s;

	setvbuf(stdout, NULL, _IOLBF, 0);
	if (x == NULL || (v = glXChooseVisual(x, DefaultScreen(x), at)) == NULL) {
		printf("FAIL no display or no GLX visual\n");
		return 1;
	}
	a.colormap = XCreateColormap(x, DefaultRootWindow(x), v->visual, AllocNone);
	win = XCreateWindow(x, DefaultRootWindow(x), 60, 60, w, h, 0, v->depth,
	    InputOutput, v->visual, CWOverrideRedirect | CWColormap |
	    CWBorderPixel, &a);
	XMapRaised(x, win);
	c = glXCreateContext(x, v, NULL, True);
	if (c == NULL || !glXMakeCurrent(x, win, c)) {
		printf("FAIL no context\n");
		return 1;
	}
	printf("direct %d, %s, OpenGL %s\n", glXIsDirect(x, c),
	    glGetString(GL_RENDERER), glGetString(GL_VERSION));
	glEnable(GL_DEPTH_TEST);
	clock_gettime(CLOCK_MONOTONIC, &t0);
	for (i = 0; i < frames; i++) {
		glClearColor(0.2f, 0.2f, 0.2f, 1);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
		quad(1, 0, 0, 0.3f, -0.5f);	/* near, drawn first */
		quad(0, 0, 1, 0.7f, 0.5f);	/* far, must not cover it */
		glXSwapBuffers(x, win);
	}
	glXWaitGL();
	clock_gettime(CLOCK_MONOTONIC, &t1);
	s = t1.tv_sec - t0.tv_sec + (t1.tv_nsec - t0.tv_nsec) / 1e9;
	printf("%d frames of %dx%d: %.0f per second\n", frames, w, h, frames / s);
	for (n = 0; n < 200 && mid != 0xff0000; n++) {
		usleep(5000);
		im = XGetImage(x, win, 0, 0, w, h, AllPlanes, ZPixmap);
		mid = XGetPixel(im, w / 2, h / 2) & 0xffffff;
		ring = XGetPixel(im, w / 4, h / 2) & 0xffffff;
		out = XGetPixel(im, 3, 3) & 0xffffff;
		XDestroyImage(im);
	}
	i = mid == 0xff0000 && ring == 0x0000ff && out == 0x333333 &&
	    glXIsDirect(x, c) && glGetError() == 0;
	printf("middle %#lx, around %#lx, corner %#lx\nglx: %s\n", mid, ring, out,
	    i ? "PASSED" : "FAILED");
	glXMakeCurrent(x, None, NULL);
	glXDestroyContext(x, c);
	XCloseDisplay(x);
	return !i;
}
