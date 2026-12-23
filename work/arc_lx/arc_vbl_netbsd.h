/*
 * arc_vbl_netbsd.h - vertical blanking. Included by arc_lx_netbsd.c after arc_gpu_netbsd.h.
 *
 * Counts the pictures of the monitor and wakes programs that poll /dev/arc3d for
 * a certain one (arcfbio_netbsd.h). Shows new pictures without tearing: the copy engine
 * writes the screen buffer that is not being shown, and when it has finished, the
 * plane gets that address, which counts from the next blanking on. (Copying to
 * the visible buffer during blanking does not work: that lasts 0.5 ms, and a
 * whole screen takes 1.7 ms.) Without a monitor (emulated card, tests in
 * a VM) a timer takes the place of the interrupt.
 *
 * Interrupts: Linux 6.6 drivers/gpu/drm/i915/i915_irq.c, gen8_de_irq_handler()
 * and gen11_display_irq_handler(); the handler is asched_intr(), arc_sched_netbsd.h.
 */
#include <sys/callout.h>
#include <sys/intr.h>
#include <sys/select.h>
#include <sys/poll.h>

#define	DISPLAY_INT_CTL	0x44200		/* GEN11_DISPLAY_INT_CTL */
#define	DE_IMR(g)	((g) + 0x4)	/* a group: ISR, IMR, IIR, IER */
#define	DE_IIR(g)	((g) + 0x8)
#define	DE_IER(g)	((g) + 0xc)
#define	DE_PIPE(p)	(0x44400 + (p) * 0x10)	/* GEN8_DE_PIPE_ISR */
#define	 DE_VBLANK	__BIT(0)
#define	 DE_CRC_DONE	__BIT(28)	/* GEN8_PIPE_CDCLK_CRC_DONE */
#define	 DE_OURS	(DE_VBLANK | DE_CRC_DONE)
#define	FLIP_OLD	64

static struct {
	kmutex_t	lock;		/* spin, IPL_VM */
	bool		init, up, timer;
	unsigned int	pipe;
	uint64_t	count, us;	/* pictures so far; when the last ended */
	uint64_t	count0, us0;	/* for the average */
	uint64_t	next;		/* wake somebody at this one */
	enum { F_IDLE, F_COPY, F_FLIP } st;
	bool		flip, regs;	/* two buffers; a pipe that shows them */
	bool		stale;		/* buffer 1 may differ anywhere */
	uint32_t	w, h;
	unsigned int	front;		/* the one shown, or about to be */
	uint32_t	surf[2];	/* GGTT addresses */
	uint64_t	since;		/* the plane has the address */
	struct selinfo	sel;
	void		*si;
	callout_t	co;
	uint64_t	n_flips;
	uint64_t	n_early, n_copying;	/* ticks: flip, copy not done */
	uint64_t	n_odd, n_forced;	/* flips nobody confirmed */
	struct arcvbl_crc *crc;
	unsigned int	crc_skip, crc_left;
	uint32_t	crc_last;
	kcondvar_t	crc_cv;
	kmutex_t	*crc_lock;	/* one user of the CRC at a time */
} vbl;

static uint64_t
vbl_now(void)
{
	struct timespec t;

	nanouptime(&t);			/* CLOCK_MONOTONIC, as X has it */
	return t.tv_sec * 1000000ULL + t.tv_nsec / 1000;
}

static void
vbl_crc(uint32_t v)
{
	struct arcvbl_crc *c = vbl.crc;
	unsigned int i;

	if (vbl.crc_skip > 0) {
		vbl.crc_skip--;
		vbl.crc_last = v;
		return;
	}
	if (v != vbl.crc_last)
		c->changes++;
	vbl.crc_last = v;
	for (i = 0; i < c->distinct && i < ARCVBL_NCRC; i++)
		if (c->crc[i] == v)
			break;
	if (i == c->distinct || i == ARCVBL_NCRC) {
		if (i < ARCVBL_NCRC)
			c->crc[i] = v;
		c->distinct++;
	}
	if (--vbl.crc_left == 0) {
		vbl.crc = NULL;
		cv_broadcast(&vbl.crc_cv);
	}
}

/*
 * With the lock: is the new picture on the monitor? The interrupt of the blanking
 * can come before the plane has taken the address, so do not only ask there. If
 * the copy is complete, show it from the next blanking on.
 */
static void
flip_check(void)
{
	if (vbl.st == F_FLIP && vbl.regs &&
	    rd(PLANE_SURFLIVE(vbl.pipe)) == vbl.surf[vbl.front])
		vbl.st = F_IDLE;
	if (vbl.st != F_COPY || AREF(A_FENCE) != gpu.seqno)
		return;
	vbl.front ^= 1;
	if (vbl.regs)
		wr(PLANE_SURF(vbl.pipe), vbl.surf[vbl.front]);
	vbl.st = F_FLIP;
	vbl.since = vbl_now();
	vbl.n_flips++;
}

/* The copy engine's interrupt. */
static void
flip_intr(void)
{
	if (!vbl.init)
		return;
	mutex_enter(&vbl.lock);
	flip_check();
	mutex_exit(&vbl.lock);
}

/* Blanking starts. From the interrupt or the timer. */
static void
vbl_tick(void)
{
	mutex_enter(&vbl.lock);
	if (arc.fake)
		wr(PLANE_SURFLIVE(vbl.pipe), rd(PLANE_SURF(vbl.pipe)));
	if (vbl.st == F_FLIP && !vbl.regs)
		vbl.st = F_IDLE;
	flip_check();
	if (vbl.st == F_FLIP)
		vbl.n_early++;
	else if (vbl.st == F_COPY)
		vbl.n_copying++;
	vbl.count++;
	vbl.us = vbl_now();
	if (vbl.us0 == 0) {
		vbl.us0 = vbl.us;
		vbl.count0 = vbl.count;
	}
	if (vbl.count >= vbl.next) {
		vbl.next = UINT64_MAX;
		softint_schedule(vbl.si);
	}
	mutex_exit(&vbl.lock);
}

static void
vbl_softintr(void *arg)
{
	mutex_enter(&vbl.lock);
	selnotify(&vbl.sel, POLLIN | POLLRDNORM, 0);
	mutex_exit(&vbl.lock);
}

static void
vbl_timer(void *arg)
{
	vbl_tick();
	callout_schedule(&vbl.co, MAX(1, hz / 50));
}

/* The display's part of the interrupt handler. */
static void
vbl_intr(void)
{
	const uint32_t ctl = rd(DISPLAY_INT_CTL);
	uint32_t iir = 0;

	wr(DISPLAY_INT_CTL, 0);
	if (ctl & __BIT(16 + vbl.pipe)) {
		iir = rd(DE_IIR(DE_PIPE(vbl.pipe)));
		wr(DE_IIR(DE_PIPE(vbl.pipe)), iir);
	}
	/* At the blanking the result can still be that of the picture before. */
	if (iir & DE_CRC_DONE) {
		mutex_enter(&vbl.lock);
		if (vbl.crc != NULL)
			vbl_crc(rd(PIPE_CRC_RES_1(vbl.pipe)));
		mutex_exit(&vbl.lock);
	}
	if (iir & DE_VBLANK)
		vbl_tick();
	else if (!(iir & DE_CRC_DONE) && ++vbl.n_odd > 10000) {
		vbl.up = false;		/* something we do not know: give up */
		return;
	}
	wr(DISPLAY_INT_CTL, __BIT(31));
}

static void
vbl_intr_enable(bool on)
{
	static const uint32_t other[] = {
		0x44440,	/* GEN8_DE_PORT_ISR */
		0x44460,	/* GEN8_DE_MISC_ISR */
		0x44470,	/* GEN11_DE_HPD_ISR */
		0x444e0,	/* GEN8_PCU_ISR */
		0x444f0,	/* GEN11_GU_MISC_ISR */
		0xc4000,	/* SDEISR */
	};
	const uint32_t g = DE_PIPE(vbl.pipe);
	unsigned int i;

	wr(DISPLAY_INT_CTL, 0);
	if (!vbl.init || vbl.timer)
		return;
	for (i = 0; i < __arraycount(other); i++) {
		wr(DE_IMR(other[i]), ~0U);
		wr(DE_IER(other[i]), 0);
	}
	wr(DE_IMR(g), on ? ~DE_OURS : ~0U);
	wr(DE_IER(g), on ? DE_OURS : 0);
	wr(DE_IIR(g), ~0U);
	(void)rd(DE_IIR(g));
	wr(DE_IIR(g), ~0U);	/* it can hold two events */
	(void)rd(DE_IIR(g));
	vbl.up = on;
	if (on)
		wr(DISPLAY_INT_CTL, __BIT(31));
}

/* With the console, which stays for good, so there is no way back. */
static void
vbl_init(unsigned int pipe, bool timer, kmutex_t *crc_lock)
{
	mutex_init(&vbl.lock, MUTEX_DEFAULT, IPL_VM);
	cv_init(&vbl.crc_cv, "arccrc");
	selinit(&vbl.sel);
	vbl.next = UINT64_MAX;
	vbl.pipe = pipe;
	vbl.crc_lock = crc_lock;
	vbl.timer = timer;
	vbl.si = softint_establish(SOFTINT_CLOCK | SOFTINT_MPSAFE,
	    vbl_softintr, NULL);
	if (vbl.si == NULL)
		return;
	vbl.init = true;
	if (timer) {
		callout_init(&vbl.co, CALLOUT_MPSAFE);
		callout_setfunc(&vbl.co, vbl_timer, NULL);
		vbl.up = true;
		callout_schedule(&vbl.co, 1);
	}
}

/* From now on there are two buffers; surf0 is shown. */
static void
flip_init(uint32_t surf0, uint32_t surf1, uint32_t w, uint32_t h, bool regs)
{
	vbl.w = w;
	vbl.h = h;
	vbl.stale = true;
	vbl.surf[0] = surf0;
	vbl.surf[1] = surf1;
	vbl.regs = regs;
	vbl.flip = vbl.init;
}

static bool
flip_ready(void)
{
	return vbl.flip && vbl.up;
}

/* Start the prepared copy to the hidden buffer. */
static void
flip_start(void)
{
	mutex_enter(&vbl.lock);
	KASSERT(vbl.st == F_IDLE);
	vbl.st = F_COPY;
	gpu_doorbell();
	mutex_exit(&vbl.lock);
}

/* Is a complete picture still waiting for its blanking? */
static bool
flip_waiting(void)
{
	bool w;

	if (!vbl.flip)
		return false;
	mutex_enter(&vbl.lock);
	flip_check();
	if (vbl.st == F_FLIP && vbl_now() - vbl.since > 100000) {
		vbl.st = F_IDLE;
		vbl.n_forced++;
	}
	w = vbl.st == F_FLIP;
	mutex_exit(&vbl.lock);
	return w;
}

/* Show buffer 0 again, which the console and the CPU write to. */
static void
flip_home(void)
{
	if (!vbl.flip)
		return;
	mutex_enter(&vbl.lock);
	vbl.stale = true;
	vbl.st = F_IDLE;		/* the caller waited, or it hangs */
	if (vbl.front != 0) {
		vbl.front = 0;
		if (vbl.regs)
			wr(PLANE_SURF(vbl.pipe), vbl.surf[0]);
		vbl.st = F_FLIP;
		vbl.since = vbl_now();
	}
	mutex_exit(&vbl.lock);
}

/*
 * Bring the hidden buffer up to date and show it. It lacks these boxes and those
 * of the last time, which went to the other one.
 */
static void
flip_send(const struct arcfb_box *b, unsigned int n, uint32_t pitch)
{
	static struct arcfb_box old[FLIP_OLD];
	static unsigned int nold;
	const uint32_t to = vbl.front != 0 ? FB_OFF : FB2_OFF;
	unsigned int i, k, x2, y2;

	if (vbl.stale) {
		vbl.stale = false;
		nold = 1;
		old[0] = (struct arcfb_box){ 0, 0, vbl.w, vbl.h };
	}
	gpu_begin();
	for (i = 0; i < nold; i++) {
		for (k = 0; k < n; k++)
			if (old[i].x >= b[k].x && old[i].y >= b[k].y &&
			    old[i].x + old[i].w <= b[k].x + b[k].w &&
			    old[i].y + old[i].h <= b[k].y + b[k].h)
				break;
		if (k < n)
			continue;	/* comes along with a new one */
		gpu_copy(to, old[i].x, old[i].y, SHADOW_OFF, old[i].x, old[i].y,
		    pitch, old[i].w, old[i].h);
	}
	for (i = 0; i < n; i++)
		gpu_copy(to, b[i].x, b[i].y, SHADOW_OFF, b[i].x, b[i].y,
		    pitch, b[i].w, b[i].h);
	gpu_prepare();
	flip_start();
	if (n <= FLIP_OLD) {
		memcpy(old, b, n * sizeof(*b));
		nold = n;
		return;
	}
	/* Many: remember one box around them. */
	old[0] = b[0];
	x2 = b[0].x + b[0].w;
	y2 = b[0].y + b[0].h;
	for (i = 1; i < n; i++) {
		old[0].x = MIN(old[0].x, b[i].x);
		old[0].y = MIN(old[0].y, b[i].y);
		x2 = MAX(x2, b[i].x + b[i].w);
		y2 = MAX(y2, b[i].y + b[i].h);
	}
	old[0].w = x2 - old[0].x;
	old[0].h = y2 - old[0].y;
	nold = 1;
}

static int
vbl_get(struct arcvbl_get *g)
{
	memset(g, 0, sizeof(*g));
	if (!vbl.init || !vbl.up)
		return ENODEV;
	mutex_enter(&vbl.lock);
	g->count = vbl.count;
	g->us = vbl.us;
	g->n_flips = vbl.n_flips;
	g->n_early = vbl.n_early;
	g->n_copying = vbl.n_copying;
	g->n_forced = vbl.n_forced;
	if (vbl.count > vbl.count0)
		g->period_ns = (vbl.us - vbl.us0) * 1000 /
		    (vbl.count - vbl.count0);
	mutex_exit(&vbl.lock);
	return 0;
}

/* poll(2): has picture number want been shown? */
static int
vbl_poll(uint64_t want, int events)
{
	int r = 0;

	if (!vbl.init || want == 0)
		return 0;
	mutex_enter(&vbl.lock);
	if (vbl.count >= want)
		r = events & (POLLIN | POLLRDNORM);
	else if (events & (POLLIN | POLLRDNORM)) {
		vbl.next = MIN(vbl.next, want);
		selrecord(curlwp, &vbl.sel);
	}
	mutex_exit(&vbl.lock);
	return r;
}

/* Watch what the monitor gets during c->frames pictures. */
static int
vbl_watch(struct arcvbl_crc *c)
{
	int err = 0;

	if (!vbl.init || !vbl.up || vbl.timer)
		return ENODEV;
	if (c->frames < 1 || c->frames > 3600)
		return EINVAL;
	c->distinct = c->changes = 0;
	mutex_enter(vbl.crc_lock);
	wr(PIPE_CRC_CTL(vbl.pipe), CRC_ENABLE_DMUX);
	mutex_enter(&vbl.lock);
	vbl.crc_skip = 4;
	vbl.crc_left = c->frames;
	vbl.crc = c;
	while (vbl.crc != NULL && err == 0)
		err = cv_timedwait(&vbl.crc_cv, &vbl.lock,
		    hz * (5 + c->frames / 20));
	vbl.crc = NULL;
	mutex_exit(&vbl.lock);
	wr(PIPE_CRC_CTL(vbl.pipe), 0);
	mutex_exit(vbl.crc_lock);
	return err;
}
