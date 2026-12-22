/*
 * arc_drv.c - Xorg driver for the Intel Arc console of arc_lx on NetBSD.
 *
 * X draws in a shadow in RAM (reading video memory runs at 2 MB/s). Before the
 * server looks for new work, changed areas go to the screen: large ones are
 * fetched by the Arc's copy engine while X continues (ARCFBIO_SEND, arcfbio.h),
 * small ones are written by the CPU. While the engine is busy, changes are
 * collected; X never waits for it.
 *
 * Options: "device" (the wsdisplay tty), "Accel" (default on), "Verify" (after
 * every update compare screen and shadow; for emulated cards, very slow on a
 * real one).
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

#include "arcfbio.h"

/*
 * An order for the GPU takes about 45 us, in which the CPU writes some 270 KB
 * itself (measured, notes/fase4-gpu-engine.md); but the CPU is busy meanwhile.
 */
#define	GPU_MIN_PIXELS	(16 * 1024)

typedef struct {
	int		fd, w, h, pitch;	/* pitch in bytes */
	uint8_t		*fb, *shadow;
	size_t		len;
	Bool		accel, verify, active;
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
} ArcRec, *ArcPtr;

#define	ARC(s)	((ArcPtr)xf86ScreenToScrn(s)->driverPrivate)

enum { OPT_DEVICE, OPT_ACCEL, OPT_VERIFY };
static const OptionInfoRec arc_options[] = {
	{ OPT_DEVICE, "device", OPTV_STRING, { 0 }, FALSE },
	{ OPT_ACCEL, "Accel", OPTV_BOOLEAN, { 0 }, FALSE },
	{ OPT_VERIFY, "Verify", OPTV_BOOLEAN, { 0 }, FALSE },
	{ -1, NULL, OPTV_NONE, { 0 }, FALSE }
};

static uint64_t
now_us(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000000ULL + t.tv_nsec / 1000;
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

/* Ask, or order n boxes: 0, EAGAIN, or another error and Accel goes off. */
static int
arc_order(ArcPtr a, const struct arcfb_box *b, int n)
{
	struct arcfb_send c = { n, 0, b };

	if (ioctl(a->fd, ARCFBIO_SEND, &c) == 0)
		return 0;
	if (errno != EAGAIN) {
		xf86Msg(X_ERROR, "arc: GPU: %s; going on without\n",
		    strerror(errno));
		a->accel = FALSE;
		arc_all_pending(a);	/* the last order may be lost */
		return EIO;
	}
	return EAGAIN;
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
	if (a->accel && (err = arc_order(a, NULL, 0)) == EAGAIN) {
		a->n_busy++;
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
	if (a->accel && px >= GPU_MIN_PIXELS && arc_order(a, b, n) == 0) {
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
	if (!arc_flush(a))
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
	while (m->p != NULL && ioctl(m->fd, ARCBUFIO_WAIT) == -1 &&
	    errno == EINTR)
		continue;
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
	int fd = open(ARC3D, O_RDWR | O_CLOEXEC);
	Bool ok;

	if (fd == -1) {
		xf86DrvMsg(p->scrnIndex, X_INFO, "no 3D: %s: %s\n", ARC3D,
		    strerror(errno));
		return;
	}
	close(fd);
	ok = dixRegisterPrivateKey(&arc_pixmap_key, PRIVATE_PIXMAP,
	    sizeof(struct arc_map)) && miSyncShmScreenInit(s) &&
	    dri3_screen_init(s, &arc_dri3) && present_screen_init(s, NULL);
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
	a->active = FALSE;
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
	const char *dev;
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
