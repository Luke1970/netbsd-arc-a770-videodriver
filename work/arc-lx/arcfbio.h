/*
 * arcfbio.h - private ioctl of the arcfb console (arc_lx), used by the X driver
 * in work/arc-x.
 */
#ifndef ARCFBIO_H
#define ARCFBIO_H

#include <sys/types.h>
#include <sys/ioccom.h>

/*
 * The kernel owns a shadow of the screen in RAM, same size and stride, that the
 * GPU may read. mmap(2) it at this offset of the wsdisplay device.
 */
#define	ARCFB_SHADOW_OFF	0x100000000LL

struct arcfb_box {
	uint16_t	x, y, w, h;	/* pixels on the screen */
};

/*
 * Copy boxes from the shadow to the screen. Returns as soon as the GPU has the
 * order; it reads the shadow a little later. EAGAIN: still busy with the
 * previous one. n = 0 only asks that. Other errors: no GPU, copy by hand.
 */
struct arcfb_send {
	uint32_t	n;			/* at most ARCFB_MAXBOX */
	uint32_t	reserved;
	const struct arcfb_box *box;
};
#define	ARCFB_MAXBOX	256
#define	ARCFBIO_SEND	_IOW('W', 231, struct arcfb_send)

/*
 * On the file descriptor of a buffer of /dev/arc3d: wait until the GPU has
 * finished everything that uses the buffer so far.
 */
#define	ARCBUFIO_WAIT	_IO('W', 232)

#endif
