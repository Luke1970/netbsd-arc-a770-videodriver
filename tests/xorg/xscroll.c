/*
 * xscroll.c - move pieces of the screen in X, for checking and timing the arc
 * driver.
 *	xscroll check	fixed pseudo-random scrolls, window moves and drawing;
 *			leaves a picture that must not depend on the driver
 *	xscroll warp	move the pointer to 100,100
 *	xscroll time	time large scrolls and window moves
 */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <err.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static Display *d;
static unsigned int seed = 12345;

static unsigned int
rnd(unsigned int n)
{
	seed = seed * 1103515245 + 12345;
	return (seed >> 16) % n;
}

static double
now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

static Window
mkwin(int x, int y, int w, int h)
{
	XSetWindowAttributes a;
	XEvent e;
	Window win;

	a.override_redirect = True;
	a.background_pixel = 0x203040;
	a.event_mask = ExposureMask;
	win = XCreateWindow(d, DefaultRootWindow(d), x, y, w, h, 0,
	    CopyFromParent, InputOutput, CopyFromParent,
	    CWOverrideRedirect | CWBackPixel | CWEventMask, &a);
	XMapRaised(d, win);
	XWindowEvent(d, win, ExposureMask, &e);
	return win;
}

static void
fill(Window w, GC gc, int ww, int hh, int n)
{
	while (n--) {
		XSetForeground(d, gc, rnd(0x1000000));
		XFillRectangle(d, w, gc, rnd(ww), rnd(hh), 1 + rnd(300),
		    1 + rnd(200));
		XDrawLine(d, w, gc, rnd(ww), rnd(hh), rnd(ww), rnd(hh));
	}
}

int
main(int argc, char **argv)
{
	int sw, sh, i, n;
	Window a, b;
	double t;
	GC gc;

	if (argc != 2 || (d = XOpenDisplay(NULL)) == NULL)
		errx(1, "usage: xscroll check|time, with DISPLAY set");
	if (strcmp(argv[1], "warp") == 0) {	/* only move the pointer */
		XWarpPointer(d, None, DefaultRootWindow(d), 0, 0, 0, 0, 100,
		    100);
		XSync(d, False);
		return 0;
	}
	sw = DisplayWidth(d, DefaultScreen(d));
	sh = DisplayHeight(d, DefaultScreen(d));
	a = mkwin(0, 0, sw, sh);
	gc = XCreateGC(d, a, 0, NULL);
	XSetGraphicsExposures(d, gc, False);
	fill(a, gc, sw, sh, 400);
	b = mkwin(200, 150, 1500, 1100);
	fill(b, gc, 1500, 1100, 200);
	XSync(d, False);

	if (strcmp(argv[1], "check") == 0) {
		/* A big pointer; it must survive all this drawing below it. */
		XDefineCursor(d, DefaultRootWindow(d),
		    XCreateFontCursor(d, XC_gumby));
		for (i = 0; i < 400; i++) {
			int w = 1 + rnd(sw), h = 1 + rnd(sh);

			switch (rnd(4)) {
			case 0:		/* a small step: overlaps itself */
				XCopyArea(d, a, a, gc, rnd(sw), rnd(sh), w, h,
				    rnd(sw), rnd(sh));
				/* FALLTHROUGH */
			case 1: {
				int x = rnd(400), y = rnd(400);

				XCopyArea(d, a, a, gc, x, y, w, h,
				    x + (int)rnd(65) - 32,
				    y + (int)rnd(65) - 32);
				break;
			}
			case 2:
				XMoveWindow(d, b, (int)rnd(sw) - 700,
				    (int)rnd(sh) - 500);
				break;
			case 3:
				XCopyArea(d, b, b, gc, 0, 16, 1500, 1084, 0, 0);
				break;
			}
			/* Exposed parts are cleared, so the result is fixed. */
			fill(rnd(2) ? a : b, gc, 1500, 1100, 1 + rnd(3));
			if (rnd(2) == 0)
				XWarpPointer(d, None, DefaultRootWindow(d), 0,
				    0, 0, 0, rnd(sw), rnd(sh));
			if (rnd(3) == 0)
				XSync(d, False);
		}
		XWarpPointer(d, None, DefaultRootWindow(d), 0, 0, 0, 0, sw / 2,
		    sh / 2);
		XSync(d, False);
		printf("xscroll: ready\n");
		fflush(stdout);
		for (;;)
			XNextEvent(d, &(XEvent){ 0 });
	}

	n = 200;
	XDestroyWindow(d, b);
	XSync(d, False);
	XSync(d, False);
	t = now();
	for (i = 0; i < n; i++) {
		XCopyArea(d, a, a, gc, 0, 16, sw, sh - 16, 0, 0);
		XSync(d, False);
	}
	XSync(d, False);
	t = now() - t;
	printf("bench: scroll the whole screen: %.2f ms\n", t * 1e3 / n);
	t = now();
	for (i = 0; i < n; i++) {
		XCopyArea(d, a, a, gc, 0, 16, 1200, 1184, 0, 0);
		XSync(d, False);
	}
	XSync(d, False);
	t = now() - t;
	printf("bench: scroll 1200x1200: %.2f ms\n", t * 1e3 / n);
	b = mkwin(0, 0, 1900, 1400);
	fill(b, gc, 1900, 1400, 200);
	XSync(d, False);
	t = now();
	for (i = 0; i < n; i++) {
		XMoveWindow(d, b, 4 * i, 3 * i);
		XSync(d, False);
	}
	XSync(d, False);
	t = now() - t;
	printf("bench: move a 1900x1400 window: %.2f ms\n", t * 1e3 / n);
	return 0;
}
