/*
 * arc_drv.c - Xorg driver for the Intel Arc console of arc_lx on NetBSD.
 *
 * X draws in a shadow in RAM (reading video memory runs at 2 MB/s). Changed
 * areas are written to the screen before the server goes to sleep. When a large
 * piece of the screen moves (scrolling, dragging a window) the pixels are on
 * the card already: the Arc's copy engine moves them there, ARCFBIO_COPY in
 * arcfbio.h, and nothing is sent.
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
 * A copy costs about 45 us whatever its size, in which the CPU writes some
 * 270 KB (measured, notes/fase4-gpu-engine.md). Move less than this by hand.
 */
#define	GPU_MIN_PIXELS	(96 * 1024)

typedef struct {
	int		fd, w, h, pitch;	/* pitch in bytes */
	uint8_t		*fb, *shadow;
	size_t		len;
	Bool		accel, verify, active;
	DamagePtr	damage;
	RegionRec	pending;	/* shadow newer than the screen */
	RegionRec	done;		/* moved by the GPU in this operation */
	GCOps		gcops;
	Bool		have_gcops;
	OptionInfoPtr	options;
	CloseScreenProcPtr CloseScreen;
	CreateScreenResourcesProcPtr CreateScreenResources;
	CreateGCProcPtr	CreateGC;
	ScreenBlockHandlerProcPtr BlockHandler;
	unsigned long	n_up, n_gpu, bad;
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
arc_flush(ArcPtr a)
{
	if (!a->active || !RegionNotEmpty(&a->pending))
		return;
	arc_upload(a, &a->pending);
	RegionEmpty(&a->pending);
	if (a->verify) {
		int y;

		for (y = 0; y < a->h; y++)
			if (memcmp(a->fb + y * a->pitch, a->shadow +
			    y * a->pitch, a->w * 4) != 0)
				break;
		if (y < a->h && a->bad++ < 10)
			xf86Msg(X_ERROR, "arc: screen differs from shadow in "
			    "line %d\n", y);
	}
}

static void
arc_report(DamagePtr d, RegionPtr r, void *closure)
{
	ArcPtr a = closure;
	RegionRec rest;

	if (RegionNotEmpty(&a->done)) {
		RegionNull(&rest);
		RegionSubtract(&rest, r, &a->done);
		RegionUnion(&a->pending, &a->pending, &rest);
		RegionUninit(&rest);
		RegionEmpty(&a->done);
	} else
		RegionUnion(&a->pending, &a->pending, r);
}

static Bool
arc_on_screen(DrawablePtr d)
{
	PixmapPtr scr = d->pScreen->GetScreenPixmap(d->pScreen);

	if (d->type == DRAWABLE_PIXMAP)
		return (PixmapPtr)d == scr;
	return d->pScreen->GetWindowPixmap((WindowPtr)d) == scr;
}

/* miCopyProc; the boxes are in screen coordinates and in a safe order. */
static void
arc_copy(DrawablePtr src, DrawablePtr dst, GCPtr gc, BoxPtr box, int nbox,
    int dx, int dy, Bool reverse, Bool upsidedown, Pixel bitplane,
    void *closure)
{
	ArcPtr a = ARC(dst->pScreen);
	RegionRec from, to, one;
	struct arcfb_box *b = NULL;
	struct arcfb_copy c;
	uint64_t t, px = 0;
	Bool gpu;
	int i;

	gpu = a->accel && a->active && nbox > 0 && nbox <= ARCFB_MAXBOX &&
	    (gc == NULL || (gc->alu == GXcopy &&
	    (gc->planemask & 0xffffff) == 0xffffff)) &&
	    arc_on_screen(src) && arc_on_screen(dst);
	for (i = 0; i < nbox && gpu; i++) {
		px += (uint64_t)(box[i].x2 - box[i].x1) *
		    (box[i].y2 - box[i].y1);
		if (box[i].x1 < 0 || box[i].y1 < 0 || box[i].x2 > a->w ||
		    box[i].y2 > a->h || box[i].x1 + dx < 0 ||
		    box[i].y1 + dy < 0 || box[i].x2 + dx > a->w ||
		    box[i].y2 + dy > a->h || box[i].x2 <= box[i].x1 ||
		    box[i].y2 <= box[i].y1)
			gpu = FALSE;
	}
	if (gpu && (px < GPU_MIN_PIXELS ||
	    (b = malloc(nbox * sizeof(*b))) == NULL))
		gpu = FALSE;
	if (!gpu) {
		fbCopyNtoN(src, dst, gc, box, nbox, dx, dy, reverse,
		    upsidedown, bitplane, closure);
		return;
	}

	RegionNull(&from);
	RegionNull(&to);
	for (i = 0; i < nbox; i++) {
		RegionInit(&one, &box[i], 1);
		RegionUnion(&to, &to, &one);
		RegionUninit(&one);
		b[i].dx = box[i].x1;
		b[i].dy = box[i].y1;
		b[i].sx = box[i].x1 + dx;
		b[i].sy = box[i].y1 + dy;
		b[i].w = box[i].x2 - box[i].x1;
		b[i].h = box[i].y2 - box[i].y1;
	}
	/* The source must be up to date on the screen, before it changes. */
	RegionCopy(&from, &to);
	RegionTranslate(&from, dx, dy);
	RegionIntersect(&from, &from, &a->pending);
	arc_upload(a, &from);
	RegionSubtract(&a->pending, &a->pending, &from);

	fbCopyNtoN(src, dst, gc, box, nbox, dx, dy, reverse, upsidedown,
	    bitplane, closure);

	c.n = nbox;
	c.reserved = 0;
	c.box = b;
	t = now_us();
	if (ioctl(a->fd, ARCFBIO_COPY, &c) == 0) {
		a->n_gpu++;
		a->px_gpu += px;
		a->us_gpu += now_us() - t;
		RegionSubtract(&a->pending, &a->pending, &to);
		RegionUnion(&a->done, &a->done, &to);
	} else {
		xf86Msg(X_ERROR, "arc: GPU copy: %s; going on without\n",
		    strerror(errno));
		a->accel = FALSE;	/* the damage report covers "to" */
	}
	free(b);
	RegionUninit(&from);
	RegionUninit(&to);
}

static RegionPtr
arc_CopyArea(DrawablePtr src, DrawablePtr dst, GCPtr gc, int sx, int sy, int w,
    int h, int dx, int dy)
{
	return miDoCopy(src, dst, gc, sx, sy, w, h, dx, dy, arc_copy, 0, NULL);
}

/* fbCopyWindow() with our copy function. */
static void
arc_CopyWindow(WindowPtr win, DDXPointRec old, RegionPtr rsrc)
{
	PixmapPtr pix = fbGetWindowPixmap(win);
	int dx = old.x - win->drawable.x, dy = old.y - win->drawable.y;
	RegionRec rdst;

	RegionTranslate(rsrc, -dx, -dy);
	RegionNull(&rdst);
	RegionIntersect(&rdst, &win->borderClip, rsrc);
#ifdef COMPOSITE
	if (pix->screen_x || pix->screen_y)
		RegionTranslate(&rdst, -pix->screen_x, -pix->screen_y);
#endif
	miCopyRegion(&pix->drawable, &pix->drawable, NULL, &rdst, dx, dy,
	    arc_copy, 0, NULL);
	RegionUninit(&rdst);
}

/* Lowest layer: fb's operations with our CopyArea. */
static Bool
arc_CreateGC(GCPtr gc)
{
	ScreenPtr s = gc->pScreen;
	ArcPtr a = ARC(s);
	Bool ok;

	s->CreateGC = a->CreateGC;
	ok = s->CreateGC(gc);
	s->CreateGC = arc_CreateGC;
	if (ok) {
		if (!a->have_gcops) {
			a->gcops = *gc->ops;
			a->gcops.CopyArea = arc_CopyArea;
			a->have_gcops = TRUE;
		}
		gc->ops = &a->gcops;
	}
	return ok;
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
	arc_flush(a);
}

static Bool
arc_CreateScreenResources(ScreenPtr s)
{
	ArcPtr a = ARC(s);
	BoxRec all = { 0, 0, a->w, a->h };
	RegionRec r;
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
	RegionInit(&r, &all, 1);
	RegionUnion(&a->pending, &a->pending, &r);
	RegionUninit(&r);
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

	xf86DrvMsg(p->scrnIndex, X_INFO, "sent %lu times, %llu Mpixel, %llu "
	    "ms; moved by the GPU %lu times, %llu Mpixel, %llu ms; %lu "
	    "differences\n", a->n_up, (unsigned long long)a->px_up / 1000000,
	    (unsigned long long)a->us_up / 1000, a->n_gpu,
	    (unsigned long long)a->px_gpu / 1000000,
	    (unsigned long long)a->us_gpu / 1000, a->bad);
	a->active = FALSE;
	arc_mode(a, WSDISPLAYIO_MODE_EMUL);
	munmap(a->fb, a->len);
	p->vtSema = FALSE;
	/* The damage goes with the screen pixmap; the shadow after that. */
	s->CreateGC = a->CreateGC;
	s->BlockHandler = a->BlockHandler;
	s->CloseScreen = a->CloseScreen;
	if (!s->CloseScreen(s))
		return FALSE;
	free(a->shadow);
	a->shadow = NULL;
	RegionUninit(&a->pending);
	RegionUninit(&a->done);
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
	struct arcfb_copy c = { 0, 0, NULL };
	VisualPtr v;

	/* wsdisplay(4) allows mapping in graphics mode only. */
	a->shadow = calloc(1, a->len);
	if (a->shadow == NULL || !arc_mode(a, WSDISPLAYIO_MODE_DUMBFB) ||
	    (a->fb = mmap(NULL, a->len, PROT_READ | PROT_WRITE, MAP_SHARED,
	    a->fd, 0)) == MAP_FAILED) {
		xf86DrvMsg(p->scrnIndex, X_ERROR, "no access to the screen: "
		    "%s\n", strerror(errno));
		return FALSE;
	}
	if (a->accel && ioctl(a->fd, ARCFBIO_COPY, &c) != 0) {
		xf86DrvMsg(p->scrnIndex, X_WARNING, "no copy engine: %s\n",
		    strerror(errno));
		a->accel = FALSE;
	}
	xf86DrvMsg(p->scrnIndex, X_INFO, "%dx%d, GPU copies %s, verify %s\n",
	    a->w, a->h, a->accel ? "on" : "off", a->verify ? "on" : "off");
	RegionNull(&a->pending);
	RegionNull(&a->done);
	a->have_gcops = FALSE;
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
	xf86SetBlackWhitePixels(s);

	/* Below the damage layer, which miDCInitialize() puts on top. */
	a->CreateGC = s->CreateGC;
	s->CreateGC = arc_CreateGC;
	s->CopyWindow = arc_CopyWindow;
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
	BoxRec all = { 0, 0, a->w, a->h };
	RegionRec r;

	arc_mode(a, WSDISPLAYIO_MODE_DUMBFB);
	RegionInit(&r, &all, 1);
	RegionUnion(&a->pending, &a->pending, &r);
	RegionUninit(&r);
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
