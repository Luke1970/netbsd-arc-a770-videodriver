/* cm-owner.c - is a compositor running? It owns the selection _NET_WM_CM_S0
 * (freedesktop.org, Extended Window Manager Hints, "Compositing Managers"). */
#include <stdio.h>
#include <X11/Xlib.h>

int
main(void)
{
	Display *x = XOpenDisplay(NULL);

	if (x == NULL)
		return 2;
	puts(XGetSelectionOwner(x, XInternAtom(x, "_NET_WM_CM_S0", False)) !=
	    None ? "on" : "off");
	return 0;
}
