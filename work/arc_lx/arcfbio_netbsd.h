/*
 * arcfbio_netbsd.h - private ioctl of the arcfb console (arc_lx), used by the X driver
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
	uint32_t	flags;
	const struct arcfb_box *box;
};
#define	ARCFB_MAXBOX	256
/*
 * No tearing: copy to a hidden buffer and show that from the next picture on.
 * ARCFBIO_SEND gives EAGAIN while the GPU reads the shadow, then EBUSY until the
 * monitor shows it. The mapping of the screen is of no use then.
 */
#define	ARCFB_VSYNC	1
#define	ARCFBIO_SEND	_IOW('W', 231, struct arcfb_send)

/*
 * On the file descriptor of a buffer of /dev/arc3d: wait until the GPU has
 * finished everything that uses the buffer so far.
 */
#define	ARCBUFIO_WAIT	_IO('W', 232)

/*
 * On /dev/arc3d. Pictures of the monitor are numbered. GET: the number and the
 * end (CLOCK_MONOTONIC, microseconds) of the last one. ARM: the descriptor
 * becomes readable when this number is reached; 0: never. ENODEV: not known.
 */
struct arcvbl_get {
	uint64_t	count, us;
	uint64_t	period_ns;	/* average; 0: not known yet */
	uint64_t	n_flips, n_early, n_copying, n_forced;	/* for tests: arc_vbl_netbsd.h */
};
#define	ARCVBL_GET	_IOR('W', 233, struct arcvbl_get)
#define	ARCVBL_ARM	_IOW('W', 234, uint64_t)

/*
 * For tests: watch the checksums of the next pictures as the monitor gets them.
 */
#define	ARCVBL_NCRC	32
struct arcvbl_crc {
	uint32_t	frames;		/* in: how many */
	uint32_t	distinct;	/* different ones */
	uint32_t	changes;	/* times it was not the same as before */
	uint32_t	crc[ARCVBL_NCRC];
};
#define	ARCVBL_CRC	_IOWR('W', 235, struct arcvbl_crc)

#endif
