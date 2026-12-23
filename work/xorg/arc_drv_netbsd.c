/*
 * arc_drv_netbsd.c - Xorg driver for the Intel Arc console of arc_lx on NetBSD.
 *
 * X draws in a shadow in RAM (reading video memory runs at 2 MB/s). Before the
 * server looks for new work, changed areas go to the screen: large ones are
 * fetched by the Arc's copy engine while X continues (ARCFBIO_SEND, arcfbio_netbsd.h),
 * small ones are written by the CPU. While the engine is busy, changes are
 * collected; X never waits for it.
 *
 * With /dev/arc3d the copies go to a hidden buffer that the monitor shows from its
 * next picture on, and programs can wait for that (Present): no tearing. Then all
 * goes through the GPU.
 *
 * Options: "VSync" (default on), "device" (the wsdisplay tty), "Accel" (default on), "Verify" (after
 * every update compare screen and shadow; for emulated cards, very slow on a
 * real one), "Trace" (a file: what happened when between frames and pictures, for
 * tests/vsync-trace.py; written when the server ends).
 */
#include "xorg-server.h"
#include "xf86.h"
#include "xf86_OSproc.h"
#include "xf86Module.h"
#include "mipointer.h"
#include "micmap.h"
#include "mi.h"
#include "fb.h"
#include "fbpict.h"
#include "damage.h"
#include "dri3.h"
#include "misyncshm.h"
#include "present.h"
#include "randrstr.h"
#include "list.h"

#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <dev/wscons/wsconsio.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "arcfbio_netbsd.h"

/*
 * An order for the GPU takes about 45 us, in which the CPU writes some 270 KB
 * itself (measured, notes/fase4-gpu-engine.md); but the CPU is busy meanwhile.
 */
#define	GPU_MIN_PIXELS	(16 * 1024)

typedef struct {
	int		fd, w, h, pitch;	/* pitch in bytes */
	uint8_t		*fb, *shadow;
	size_t		len;
	Bool		accel, verify, active, vsync;
	DamagePtr	damage;
	RegionRec	pending;	/* shadow newer than the screen */
	Bool		unchecked;	/* Verify: the GPU sent something */
	Bool		gpu_shadow;	/* the shadow belongs to the kernel */
	OptionInfoPtr	options;
	CloseScreenProcPtr CloseScreen;
	CreateScreenResourcesProcPtr CreateScreenResources;
	ScreenBlockHandlerProcPtr BlockHandler;
	SourceValidateProcPtr SourceValidate;	/* called down to, never put back */
	unsigned long	n_up, n_gpu, n_busy, bad;
	uint64_t	px_up, px_gpu, us_up, us_gpu;
	int		vfd;		/* /dev/arc3d, for the monitor's pictures */
	struct xorg_list vq;		/* struct arc_vblank */
	uint64_t	wake;		/* BlockHandler waits for this one */
	uint64_t	period_us;
	RRCrtcPtr	crtc;
	struct arc_trace *trace;	/* NULL: off */
	unsigned long	n_trace;
	int		trace_fd;
} ArcRec, *ArcPtr;

/*
 * Kept in memory, the newest TRACE_MAX. E: the kernel woke us, x frames are due at
 * picture y. P: Present gets number x, meant for picture y. Q: the same is asked for.
 * D: x pixels changed, y were already waiting. F: sending x pixels gave error y.
 */
#define	TRACE_MAX	(512 * 1024)
struct arc_trace {
	uint64_t	us, x, y;
	char		what;
};

#define	ARC(s)	((ArcPtr)xf86ScreenToScrn(s)->driverPrivate)

enum { OPT_DEVICE, OPT_ACCEL, OPT_VERIFY, OPT_VSYNC, OPT_TRACE };
static const OptionInfoRec arc_options[] = {
	{ OPT_DEVICE, "device", OPTV_STRING, { 0 }, FALSE },
	{ OPT_ACCEL, "Accel", OPTV_BOOLEAN, { 0 }, FALSE },
	{ OPT_VERIFY, "Verify", OPTV_BOOLEAN, { 0 }, FALSE },
	{ OPT_VSYNC, "VSync", OPTV_BOOLEAN, { 0 }, FALSE },
	{ OPT_TRACE, "Trace", OPTV_STRING, { 0 }, FALSE },
	{ -1, NULL, OPTV_NONE, { 0 }, FALSE }
};

static uint64_t
now_us(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000000ULL + t.tv_nsec / 1000;
}

static void
arc_trace(ArcPtr a, char what, uint64_t x, uint64_t y)
{
	if (a->trace != NULL)
		a->trace[a->n_trace++ % TRACE_MAX] =
		    (struct arc_trace){ now_us(), x, y, what };
}

static uint64_t
arc_pixels(RegionPtr r)
{
	BoxPtr b = RegionRects(r);
	int n = RegionNumRects(r);
	uint64_t px = 0;

	for (; n--; b++)
		px += (uint64_t)(b->x2 - b->x1) * (b->y2 - b->y1);
	return px;
}

static void
arc_trace_write(ArcPtr a)
{
	unsigned long i = a->n_trace > TRACE_MAX ? a->n_trace - TRACE_MAX : 0;
	FILE *f;

	if (a->trace == NULL || (f = fdopen(a->trace_fd, "w")) == NULL)
		return;
	for (; i < a->n_trace; i++) {
		struct arc_trace *t = &a->trace[i % TRACE_MAX];

		fprintf(f, "%llu %c %llu %llu\n", (unsigned long long)t->us,
		    t->what, (unsigned long long)t->x, (unsigned long long)t->y);
	}
	fclose(f);
	free(a->trace);
	a->trace = NULL;
}

/* Write part of the shadow to the screen. */
static void
arc_upload(ArcPtr a, RegionPtr r)
{
	BoxPtr b = RegionRects(r);
	int n = RegionNumRects(r), y;
	uint64_t t = now_us();

	if (n == 0)
		return;
	for (; n--; b++) {
		size_t off = (size_t)b->y1 * a->pitch + b->x1 * 4;
		size_t len = (b->x2 - b->x1) * 4;

		for (y = b->y1; y < b->y2; y++, off += a->pitch)
			memcpy(a->fb + off, a->shadow + off, len);
		a->px_up += (uint64_t)(b->x2 - b->x1) * (b->y2 - b->y1);
	}
	__asm volatile("sfence" ::: "memory");
	a->n_up++;
	a->us_up += now_us() - t;
}

static void
arc_verify(ArcPtr a)
{
	int y;

	for (y = 0; y < a->h; y++)
		if (memcmp(a->fb + y * a->pitch, a->shadow + y * a->pitch,
		    a->w * 4) != 0)
			break;
	if (y < a->h && a->bad++ < 10)
		xf86Msg(X_ERROR, "arc: screen differs from shadow in line "
		    "%d\n", y);
}

static void
arc_all_pending(ArcPtr a)
{
	BoxRec all = { 0, 0, a->w, a->h };
	RegionRec r;

	RegionInit(&r, &all, 1);
	RegionUnion(&a->pending, &a->pending, &r);
	RegionUninit(&r);
}

/*
 * Ask, or order n boxes: 0, EAGAIN (engine works), EBUSY (waits for the monitor),
 * or another error and Accel goes off.
 */
static int
arc_order(ArcPtr a, const struct arcfb_box *b, int n)
{
	struct arcfb_send c = { n, a->vsync ? ARCFB_VSYNC : 0, b };

	if (ioctl(a->fd, ARCFBIO_SEND, &c) == 0)
		return 0;
	if (errno == EBUSY)
		return EBUSY;
	if (errno != EAGAIN) {
		xf86Msg(X_ERROR, "arc: GPU: %s; going on without\n",
		    strerror(errno));
		a->accel = FALSE;
		arc_all_pending(a);	/* the last order may be lost */
		return EIO;
	}
	return EAGAIN;
}

/*
 * The monitor's pictures: numbered by the kernel, see arcfbio_netbsd.h.
 */
struct arc_vblank {
	struct xorg_list link;
	uint64_t	id, count;
};

static Bool
arc_vbl_now(ArcPtr a, struct arcvbl_get *g)
{
	if (a->vfd == -1 || ioctl(a->vfd, ARCVBL_GET, g) == -1)
		return FALSE;
	if (g->period_ns != 0)
		a->period_us = g->period_ns / 1000;
	return TRUE;
}

/* Have arc_vbl_event() called for the first picture anybody waits for. */
static void
arc_vbl_arm(ArcPtr a)
{
	uint64_t n = a->wake;
	struct arc_vblank *v;

	xorg_list_for_each_entry(v, &a->vq, link)
		if (n == 0 || v->count < n)
			n = v->count;
	ioctl(a->vfd, ARCVBL_ARM, &n);
}

static void
arc_wake(ArcPtr a)
{
	struct arcvbl_get g;

	if (arc_vbl_now(a, &g)) {
		a->wake = g.count + 1;
		arc_vbl_arm(a);
	}
}

/*
 * Do not change the shadow while the engine reads it: then the monitor would get
 * a mix of two frames. That takes 2 ms at most.
 */
static void
arc_settle(ArcPtr a)
{
	uint64_t t0 = now_us();

	if (!a->active || !a->accel || !a->vsync)
		return;
	while (arc_order(a, NULL, 0) == EAGAIN && now_us() - t0 < 5000)
		continue;
}

static void
arc_vbl_event(int fd, int ready, void *closure)
{
	ArcPtr a = closure;
	struct arc_vblank *v, *next;
	struct xorg_list due;
	struct arcvbl_get g;
	unsigned int n = 0;

	xorg_list_init(&due);
	if (!arc_vbl_now(a, &g))
		g.count = UINT64_MAX;		/* no more pictures: let all go */
	if (a->wake <= g.count)
		a->wake = 0;
	xorg_list_for_each_entry_safe(v, next, &a->vq, link)
		if (v->count <= g.count) {
			xorg_list_del(&v->link);
			xorg_list_append(&v->link, &due);
			n++;
		}
	arc_trace(a, 'E', n, g.count);
	/* These may add or drop others. */
	while (!xorg_list_is_empty(&due)) {
		v = xorg_list_first_entry(&due, struct arc_vblank, link);
		xorg_list_del(&v->link);
		arc_trace(a, 'P', v->id, v->count);
		present_event_notify(v->id, g.us, g.count);
		free(v);
	}
	arc_vbl_arm(a);
}

/* Returns FALSE if something is left to send later. */
static Bool
arc_flush(ArcPtr a)
{
	struct arcfb_box b[ARCFB_MAXBOX];
	uint64_t px = 0, t;
	BoxPtr r;
	int i, n, err;

	if (!a->active || (!RegionNotEmpty(&a->pending) && !a->unchecked))
		return TRUE;
	t = now_us();
	/*
	 * Not even small areas may be written while the engine works: it could
	 * have read the old pixels already and write them later.
	 */
	if (a->accel && ((err = arc_order(a, NULL, 0)) == EAGAIN ||
	    err == EBUSY)) {
		a->n_busy++;
		arc_trace(a, 'F', 0, err);
		if (a->vsync && a->vfd != -1 && a->wake == 0)
			arc_wake(a);
		return FALSE;
	}
	if (a->verify && a->unchecked && !RegionNotEmpty(&a->pending))
		arc_verify(a);
	a->unchecked = FALSE;
	r = RegionRects(&a->pending);
	n = RegionNumRects(&a->pending);
	if (n == 0)
		return TRUE;
	if (n > ARCFB_MAXBOX) {
		r = RegionExtents(&a->pending);
		n = 1;
	}
	for (i = 0; i < n; i++) {
		b[i].x = r[i].x1;
		b[i].y = r[i].y1;
		b[i].w = r[i].x2 - r[i].x1;
		b[i].h = r[i].y2 - r[i].y1;
		px += (uint64_t)b[i].w * b[i].h;
	}
	if (a->accel && (a->vsync || px >= GPU_MIN_PIXELS) && arc_order(a, b, n) == 0) {
		arc_trace(a, 'F', px, 0);
		a->n_gpu++;
		a->px_gpu += px;
		a->us_gpu += now_us() - t;
		RegionEmpty(&a->pending);
		a->unchecked = a->verify;
		return !a->unchecked;
	}
	arc_upload(a, &a->pending);
	RegionEmpty(&a->pending);
	if (a->verify)
		arc_verify(a);
	return TRUE;
}

static void
arc_report(DamagePtr d, RegionPtr r, void *closure)
{
	ArcPtr a = closure;

	if (a->trace != NULL)
		arc_trace(a, 'D', arc_pixels(r), arc_pixels(&a->pending));
	RegionUnion(&a->pending, &a->pending, r);
}

static void
arc_BlockHandler(ScreenPtr s, void *timeout)
{
	ArcPtr a = ARC(s);

	/* The software cursor is drawn in here, so call down first. */
	s->BlockHandler = a->BlockHandler;
	s->BlockHandler(s, timeout);
	a->BlockHandler = s->BlockHandler;
	s->BlockHandler = arc_BlockHandler;
	if (!arc_flush(a) && a->wake == 0)
		AdjustWaitForDelay(timeout, 1);
}

/*
 * 3D (DRI3 and Present). Programs draw with the GPU, through the device that
 * arc_dri3_open() hands them, and put finished frames in buffers in RAM. X maps
 * those as pixmaps and copies them into the window like any other picture.
 */
#define	ARC3D	"/dev/arc3d"

static DevPrivateKeyRec arc_pixmap_key;
struct arc_map {
	void	*p;
	size_t	len;
	int	fd;
};

static int
arc_dri3_open(ScreenPtr s, RRProviderPtr provider, int *fdp)
{
	int fd = open(ARC3D, O_RDWR | O_CLOEXEC);

	if (fd == -1)
		return BadAlloc;
	*fdp = fd;
	return Success;
}

static PixmapPtr
arc_pixmap_from_fd(ScreenPtr s, int fd, CARD16 w, CARD16 h, CARD16 stride,
    CARD8 depth, CARD8 bpp)
{
	struct arc_map *m;
	off_t size = lseek(fd, 0, SEEK_END);
	PixmapPtr p;
	void *va;

	if (w == 0 || h == 0 || bpp != BitsPerPixel(depth) || bpp < 8 ||
	    stride < (CARD32)w * (bpp / 8) || (stride & 3) ||
	    size < (off_t)stride * h)
		return NULL;
	va = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (va == MAP_FAILED)
		return NULL;
	p = fbCreatePixmap(s, 0, 0, depth, 0);
	if (p == NULL || !s->ModifyPixmapHeader(p, w, h, depth, bpp, stride,
	    va)) {
		if (p != NULL)
			s->DestroyPixmap(p);
		munmap(va, size);
		return NULL;
	}
	m = dixLookupPrivate(&p->devPrivates, &arc_pixmap_key);
	m->p = va;
	m->len = size;
	m->fd = fcntl(fd, F_DUPFD_CLOEXEC, 0);	/* the caller closes fd */
	return p;
}

/* The other way, for compositors: only for what came in through an fd. */
static int
arc_fd_from_pixmap(ScreenPtr s, PixmapPtr p, CARD16 *stride, CARD32 *size)
{
	return -1;
}

static Bool
arc_DestroyPixmap(PixmapPtr p)
{
	struct arc_map *m, old = { NULL, 0, -1 };
	Bool ok;

	if (p->refcnt == 1) {
		m = dixLookupPrivate(&p->devPrivates, &arc_pixmap_key);
		old = *m;
	}
	ok = fbDestroyPixmap(p);
	if (old.p != NULL) {
		munmap(old.p, old.len);
		close(old.fd);
	}
	return ok;
}

/* Before the CPU reads a program's frame: has the GPU finished it? */
static void
arc_SourceValidate(DrawablePtr d, int x, int y, int w, int h,
    unsigned int mode)
{
	struct arc_map *m;

	ARC(d->pScreen)->SourceValidate(d, x, y, w, h, mode);
	if (d->type != DRAWABLE_PIXMAP)
		return;
	m = dixLookupPrivate(&((PixmapPtr)d)->devPrivates, &arc_pixmap_key);
	if (m->p == NULL)
		return;
	while (ioctl(m->fd, ARCBUFIO_WAIT) == -1 && errno == EINTR)
		continue;
	arc_settle(ARC(d->pScreen));
}

static RRCrtcPtr
arc_get_crtc(WindowPtr w)
{
	return ARC(w->drawable.pScreen)->crtc;
}

static int
arc_get_ust_msc(RRCrtcPtr c, uint64_t *ust, uint64_t *msc)
{
	struct arcvbl_get g;

	if (!arc_vbl_now(ARC(c->pScreen), &g))
		return BadMatch;
	*ust = g.us;
	*msc = g.count;
	return Success;
}

/* An X error code, whatever the type in present.h says. */
static Bool
arc_queue_vblank(RRCrtcPtr c, uint64_t id, uint64_t msc)
{
	ArcPtr a = ARC(c->pScreen);
	struct arcvbl_get g;
	struct arc_vblank *v;

	if (!arc_vbl_now(a, &g) || (v = malloc(sizeof(*v))) == NULL)
		return BadAlloc;
	v->id = id;
	v->count = msc;
	arc_trace(a, 'Q', id, msc);
	xorg_list_append(&v->link, &a->vq);
	arc_vbl_arm(a);
	return Success;
}

static void
arc_abort_vblank(RRCrtcPtr c, uint64_t id, uint64_t msc)
{
	ArcPtr a = ARC(c->pScreen);
	struct arc_vblank *v, *next;

	xorg_list_for_each_entry_safe(v, next, &a->vq, link)
		if (v->id == id) {
			xorg_list_del(&v->link);
			free(v);
		}
}

static void
arc_present_flush(WindowPtr w)
{
}

static present_screen_info_rec arc_present = {
	.version = PRESENT_SCREEN_INFO_VERSION,
	.get_crtc = arc_get_crtc,
	.get_ust_msc = arc_get_ust_msc,
	.queue_vblank = arc_queue_vblank,
	.abort_vblank = arc_abort_vblank,
	.flush = arc_present_flush,
};

/* RandR, with the one mode there is: programs learn the refresh rate. */
static Bool
arc_rr_info(ScreenPtr s, Rotation *r)
{
	*r = RR_Rotate_0;
	return TRUE;
}

static Bool
arc_rr_crtc(ScreenPtr s, RRCrtcPtr c, RRModePtr m, int x, int y, Rotation r,
    int n, RROutputPtr *o)
{
	return m != NULL && m == c->mode && x == 0 && y == 0 &&
	    r == RR_Rotate_0 && n == 1;
}

static Bool
arc_rr_size(ScreenPtr s, CARD16 w, CARD16 h, CARD32 mmw, CARD32 mmh)
{
	return w == s->width && h == s->height;
}

static Bool
arc_rr_init(ScreenPtr s)
{
	ArcPtr a = ARC(s);
	xRRModeInfo mi = { .width = a->w, .height = a->h, .hTotal = a->w,
	    .vTotal = a->h, .hSyncStart = a->w, .hSyncEnd = a->w,
	    .vSyncStart = a->h, .vSyncEnd = a->h };
	struct arcvbl_get g;
	char name[32];
	RROutputPtr o;
	RRModePtr m;

	if (!arc_vbl_now(a, &g) || g.period_ns == 0)
		return FALSE;
	mi.dotClock = (double)a->w * a->h * 1e9 / g.period_ns;
	mi.nameLength = snprintf(name, sizeof(name), "%dx%d", a->w, a->h);
	if (!RRScreenInit(s))
		return FALSE;
	rrGetScrPriv(s)->rrGetInfo = arc_rr_info;
	rrGetScrPriv(s)->rrCrtcSet = arc_rr_crtc;
	rrGetScrPriv(s)->rrScreenSetSize = arc_rr_size;
	RRScreenSetSizeRange(s, a->w, a->h, a->w, a->h);
	if ((m = RRModeGet(&mi, name)) == NULL ||
	    (a->crtc = RRCrtcCreate(s, NULL)) == NULL ||
	    (o = RROutputCreate(s, "Arc-1", 5, NULL)) == NULL ||
	    !RROutputSetCrtcs(o, &a->crtc, 1) ||
	    !RROutputSetModes(o, &m, 1, 1) ||
	    !RROutputSetConnection(o, RR_Connected) ||
	    !RROutputSetPhysicalSize(o, s->mmWidth, s->mmHeight) ||
	    !RRCrtcNotify(a->crtc, m, 0, 0, RR_Rotate_0, NULL, 1, &o))
		return FALSE;
	xf86DrvMsg(xf86ScreenToScrn(s)->scrnIndex, X_INFO, "in step with the "
	    "monitor, %.2f Hz\n", 1e9 / g.period_ns);
	return TRUE;
}

static const dri3_screen_info_rec arc_dri3 = {
	.version = 0,
	.open = arc_dri3_open,
	.pixmap_from_fd = arc_pixmap_from_fd,
	.fd_from_pixmap = arc_fd_from_pixmap,
};

static void
arc_3d_init(ScrnInfoPtr p, ScreenPtr s)
{
	ArcPtr a = ARC(s);
	int fd = open(ARC3D, O_RDWR | O_CLOEXEC);
	Bool ok, vbl;

	xorg_list_init(&a->vq);
	a->wake = 0;
	a->crtc = NULL;
	if (fd == -1) {
		a->vsync = FALSE;
		xf86DrvMsg(p->scrnIndex, X_INFO, "no 3D: %s: %s\n", ARC3D,
		    strerror(errno));
		return;
	}
	a->vfd = fd;
	vbl = a->vsync && arc_rr_init(s);
	if (vbl)
		SetNotifyFd(fd, arc_vbl_event, X_NOTIFY_READ, a);
	else {
		a->vsync = FALSE;
		a->vfd = -1;
		close(fd);
	}
	ok = dixRegisterPrivateKey(&arc_pixmap_key, PRIVATE_PIXMAP,
	    sizeof(struct arc_map)) && miSyncShmScreenInit(s) &&
	    dri3_screen_init(s, &arc_dri3) && present_screen_init(s,
	    vbl ? &arc_present : NULL);
	if (ok) {
		s->DestroyPixmap = arc_DestroyPixmap;
		ARC(s)->SourceValidate = s->SourceValidate;
		s->SourceValidate = arc_SourceValidate;
	}
	xf86DrvMsg(p->scrnIndex, ok ? X_INFO : X_ERROR, "3D for programs %s\n",
	    ok ? "available" : "failed");
}

static Bool
arc_CreateScreenResources(ScreenPtr s)
{
	ArcPtr a = ARC(s);
	Bool ok;

	s->CreateScreenResources = a->CreateScreenResources;
	ok = s->CreateScreenResources(s);
	if (!ok)
		return FALSE;
	a->damage = DamageCreate(arc_report, NULL, DamageReportRawRegion, TRUE,
	    s, a);
	if (a->damage == NULL)
		return FALSE;
	DamageSetReportAfterOp(a->damage, TRUE);
	DamageRegister(&s->GetScreenPixmap(s)->drawable, a->damage);
	arc_all_pending(a);
	return TRUE;
}

static Bool
arc_mode(ArcPtr a, int mode)
{
	return ioctl(a->fd, WSDISPLAYIO_SMODE, &mode) == 0;
}

static Bool
arc_CloseScreen(ScreenPtr s)
{
	ScrnInfoPtr p = xf86ScreenToScrn(s);
	ArcPtr a = ARC(s);

	xf86DrvMsg(p->scrnIndex, X_INFO, "sent by the CPU %lu times, %llu "
	    "Mpixel, %llu ms; by the GPU %lu times, %llu Mpixel, %llu ms; busy "
	    "%lu times; %lu differences\n", a->n_up, (unsigned long long)a->px_up / 1000000,
	    (unsigned long long)a->us_up / 1000, a->n_gpu,
	    (unsigned long long)a->px_gpu / 1000000,
	    (unsigned long long)a->us_gpu / 1000, a->n_busy, a->bad);
	arc_trace_write(a);
	a->active = FALSE;
	if (a->vfd != -1) {
		struct arc_vblank *v, *next;

		RemoveNotifyFd(a->vfd);
		close(a->vfd);
		a->vfd = -1;
		xorg_list_for_each_entry_safe(v, next, &a->vq, link) {
			xorg_list_del(&v->link);
			free(v);
		}
	}
	arc_mode(a, WSDISPLAYIO_MODE_EMUL);
	munmap(a->fb, a->len);
	p->vtSema = FALSE;
	/* The damage goes with the screen pixmap; the shadow after that. */
	s->BlockHandler = a->BlockHandler;
	s->CloseScreen = a->CloseScreen;
	if (!s->CloseScreen(s))
		return FALSE;
	if (a->gpu_shadow)
		munmap(a->shadow, a->len);
	else
		free(a->shadow);
	a->shadow = NULL;
	RegionUninit(&a->pending);
	return TRUE;
}

static Bool
arc_SaveScreen(ScreenPtr s, int mode)
{
	return TRUE;
}

static Bool
arc_ScreenInit(ScreenPtr s, int argc, char **argv)
{
	ScrnInfoPtr p = xf86ScreenToScrn(s);
	ArcPtr a = p->driverPrivate;
	VisualPtr v;

	RegionNull(&a->pending);
	/* wsdisplay(4) allows mapping in graphics mode only. */
	if (!arc_mode(a, WSDISPLAYIO_MODE_DUMBFB) ||
	    (a->fb = mmap(NULL, a->len, PROT_READ | PROT_WRITE, MAP_SHARED,
	    a->fd, 0)) == MAP_FAILED)
		goto fail;
	a->shadow = MAP_FAILED;
	if (a->accel) {
		a->shadow = mmap(NULL, a->len, PROT_READ | PROT_WRITE,
		    MAP_SHARED, a->fd, ARCFB_SHADOW_OFF);
		if (a->shadow == MAP_FAILED || (arc_order(a, NULL, 0) != 0 &&
		    !a->accel))
			xf86DrvMsg(p->scrnIndex, X_WARNING, "no GPU: %s\n",
			    strerror(errno));
	}
	a->gpu_shadow = a->shadow != MAP_FAILED;
	if (!a->gpu_shadow) {
		a->accel = FALSE;
		if ((a->shadow = calloc(1, a->len)) == NULL)
			goto fail;
	}
	xf86DrvMsg(p->scrnIndex, X_INFO, "%dx%d, GPU copies %s, verify %s\n",
	    a->w, a->h, a->accel ? "on" : "off", a->verify ? "on" : "off");
	a->unchecked = FALSE;
	a->active = p->vtSema = TRUE;

	miClearVisualTypes();
	if (!miSetVisualTypes(p->depth, TrueColorMask, p->rgbBits, TrueColor) ||
	    !miSetPixmapDepths() ||
	    !fbScreenInit(s, a->shadow, a->w, a->h, p->xDpi, p->yDpi,
	    a->pitch / 4, 32))
		return FALSE;
	for (v = s->visuals + s->numVisuals; --v >= s->visuals; )
		if ((v->class | DynamicClass) == DirectColor) {
			v->offsetRed = p->offset.red;
			v->offsetGreen = p->offset.green;
			v->offsetBlue = p->offset.blue;
			v->redMask = p->mask.red;
			v->greenMask = p->mask.green;
			v->blueMask = p->mask.blue;
		}
	fbPictureInit(s, NULL, 0);
	arc_3d_init(p, s);
	xf86SetBlackWhitePixels(s);

	if (!DamageSetup(s))
		return FALSE;
	miDCInitialize(s, xf86GetPointerScreenFuncs());
	if (!miCreateDefColormap(s))
		return FALSE;
	s->SaveScreen = arc_SaveScreen;
	a->CreateScreenResources = s->CreateScreenResources;
	s->CreateScreenResources = arc_CreateScreenResources;
	a->BlockHandler = s->BlockHandler;
	s->BlockHandler = arc_BlockHandler;
	a->CloseScreen = s->CloseScreen;
	s->CloseScreen = arc_CloseScreen;
	return TRUE;
fail:
	xf86DrvMsg(p->scrnIndex, X_ERROR, "no access to the screen: %s\n",
	    strerror(errno));
	return FALSE;
}

static Bool
arc_PreInit(ScrnInfoPtr p, int flags)
{
	struct wsdisplay_fbinfo fi;
	rgb zeros = { 0, 0, 0 };
	Gamma g = { 0.0, 0.0, 0.0 };
	DisplayModePtr m;
	const char *dev, *file;
	EntityInfoPtr e;
	u_int lb;
	ArcPtr a;

	if (flags & PROBE_DETECT)
		return FALSE;
	a = p->driverPrivate = calloc(1, sizeof(*a));
	if (a == NULL)
		return FALSE;
	e = xf86GetEntityInfo(p->entityList[0]);
	p->monitor = p->confScreen->monitor;
	dev = xf86FindOptionValue(e->device->options, "device");
	if (dev == NULL || (a->fd = open(dev, O_RDWR)) == -1 ||
	    ioctl(a->fd, WSDISPLAYIO_GINFO, &fi) != 0 ||
	    ioctl(a->fd, WSDISPLAYIO_LINEBYTES, &lb) != 0) {
		xf86DrvMsg(p->scrnIndex, X_ERROR, "Option \"device\" %s: %s\n",
		    dev ? dev : "missing", strerror(errno));
		return FALSE;
	}
	if (fi.depth != 32)
		return FALSE;
	a->w = fi.width;
	a->h = fi.height;
	a->pitch = lb;
	a->len = (size_t)lb * fi.height;
	if (!xf86SetDepthBpp(p, 24, 24, 32, Support32bppFb) || p->depth != 24)
		return FALSE;
	xf86PrintDepthBpp(p);
	if (!xf86SetWeight(p, zeros, zeros) || !xf86SetDefaultVisual(p, -1) ||
	    !xf86SetGamma(p, g))
		return FALSE;
	p->progClock = TRUE;
	p->rgbBits = 8;
	p->chipset = (char *)"arc";
	p->videoRam = a->len / 1024;

	xf86CollectOptions(p, NULL);
	a->options = malloc(sizeof(arc_options));
	if (a->options == NULL)
		return FALSE;
	memcpy(a->options, arc_options, sizeof(arc_options));
	xf86ProcessOptions(p->scrnIndex, e->device->options, a->options);
	a->accel = xf86ReturnOptValBool(a->options, OPT_ACCEL, TRUE);
	a->verify = xf86ReturnOptValBool(a->options, OPT_VERIFY, FALSE);
	a->vsync = xf86ReturnOptValBool(a->options, OPT_VSYNC, TRUE) &&
	    a->accel && !a->verify;
	a->vfd = -1;
	file = xf86GetOptValString(a->options, OPT_TRACE);
	if (file != NULL) {
		a->trace_fd = open(file, O_WRONLY | O_CREAT | O_TRUNC |
		    O_NOFOLLOW | O_CLOEXEC, 0644);
		if (a->trace_fd != -1)
			a->trace = calloc(TRACE_MAX, sizeof(*a->trace));
		xf86DrvMsg(p->scrnIndex, X_INFO, "trace to %s %s\n", file,
		    a->trace != NULL ? "on" : "failed");
	}

	/* One mode: what the console shows. */
	m = calloc(1, sizeof(*m));
	if (m == NULL)
		return FALSE;
	m->prev = m->next = m;
	m->name = strdup("native");
	m->status = MODE_OK;
	m->type = M_T_BUILTIN;
	m->HDisplay = m->HSyncStart = m->HSyncEnd = m->HTotal = a->w;
	m->VDisplay = m->VSyncStart = m->VSyncEnd = m->VTotal = a->h;
	p->currentMode = p->modes = m;
	p->virtualX = a->w;
	p->virtualY = a->h;
	p->displayWidth = a->pitch / 4;
	xf86SetDpi(p, 0, 0);
	return xf86LoadSubModule(p, "fb") != NULL;
}

/* One fixed mode and no switching away: nothing to do in these. */
static Bool
arc_SwitchMode(ScrnInfoPtr p, DisplayModePtr m)
{
	return TRUE;
}

static void
arc_AdjustFrame(ScrnInfoPtr p, int x, int y)
{
}

static Bool
arc_EnterVT(ScrnInfoPtr p)
{
	ArcPtr a = p->driverPrivate;

	arc_mode(a, WSDISPLAYIO_MODE_DUMBFB);
	arc_all_pending(a);
	a->active = p->vtSema = TRUE;
	return TRUE;
}

static void
arc_LeaveVT(ScrnInfoPtr p)
{
	ArcPtr a = p->driverPrivate;

	a->active = p->vtSema = FALSE;
	arc_mode(a, WSDISPLAYIO_MODE_EMUL);
}

static ModeStatus
arc_ValidMode(ScrnInfoPtr p, DisplayModePtr m, Bool verbose, int flags)
{
	return MODE_OK;
}

static Bool
arc_Probe(DriverPtr drv, int flags)
{
	GDevPtr *dev;
	ScrnInfoPtr p;
	Bool found = FALSE;
	int i, n, ent;

	if (flags & PROBE_DETECT)
		return FALSE;
	n = xf86MatchDevice("arc", &dev);
	for (i = 0; i < n; i++) {
		ent = xf86ClaimFbSlot(drv, 0, dev[i], TRUE);
		p = xf86ConfigFbEntity(NULL, 0, ent, NULL, NULL, NULL, NULL);
		if (p == NULL)
			continue;
		p->driverVersion = 1;
		p->driverName = "arc";
		p->name = "ARC";
		p->Probe = arc_Probe;
		p->PreInit = arc_PreInit;
		p->ScreenInit = arc_ScreenInit;
		p->SwitchMode = arc_SwitchMode;
		p->AdjustFrame = arc_AdjustFrame;
		p->EnterVT = arc_EnterVT;
		p->LeaveVT = arc_LeaveVT;
		p->ValidMode = arc_ValidMode;
		found = TRUE;
	}
	free(dev);
	return found;
}

static const OptionInfoRec *
arc_AvailableOptions(int chip, int bus)
{
	return arc_options;
}

static void
arc_Identify(int flags)
{
	xf86Msg(X_INFO, "arc: driver for the arc_lx console\n");
}

static Bool
arc_DriverFunc(ScrnInfoPtr p, xorgDriverFuncOp op, void *ptr)
{
	if (op != GET_REQUIRED_HW_INTERFACES)
		return FALSE;
	*(CARD32 *)ptr = 0;		/* no port I/O, no VGA */
	return TRUE;
}

static DriverRec arc_driver = {
	1, "arc", arc_Identify, arc_Probe, arc_AvailableOptions, NULL, 0,
	arc_DriverFunc, NULL, NULL, NULL
};

static XF86ModuleVersionInfo arc_version = {
	"arc", "arc_lx", MODINFOSTRING1, MODINFOSTRING2, XORG_VERSION_CURRENT,
	0, 1, 0, ABI_CLASS_VIDEODRV, ABI_VIDEODRV_VERSION, MOD_CLASS_VIDEODRV,
	{ 0, 0, 0, 0 }
};

static void *
arc_setup(void *module, void *opts, int *errmaj, int *errmin)
{
	static Bool done = FALSE;

	if (done) {
		if (errmaj)
			*errmaj = LDR_ONCEONLY;
		return NULL;
	}
	done = TRUE;
	xf86AddDriver(&arc_driver, module, HaveDriverFuncs);
	return (void *)1;
}

_X_EXPORT XF86ModuleData arcModuleData = { &arc_version, arc_setup, NULL };
