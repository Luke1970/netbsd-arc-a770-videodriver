/*
 * arc_vbl.h - vertical blanking. Included by arc_lx.c after arc_gpu.h.
 *
 * Counts the pictures of the monitor, starts a prepared copy to the screen at
 * the moment nothing is being shown, and wakes programs that poll /dev/arc3d
 * for a certain picture (arcfbio.h). Without a monitor (emulated card, tests in
 * a VM) a timer takes the place of the interrupt.
 *
 * Interrupts: Linux 6.6 drivers/gpu/drm/i915/i915_irq.c, gen8_de_irq_handler()
 * and gen11_display_irq_handler(); the handler is asched_intr(), arc_sched.h.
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

static struct {
	kmutex_t	lock;		/* spin, IPL_VM */
	bool		init, up, timer;
	unsigned int	pipe;
	uint64_t	count, us;	/* pictures so far; when the last ended */
	uint64_t	count0, us0;	/* for the average */
	uint64_t	next;		/* wake somebody at this one */
	bool		armed;		/* gpu order prepared, to start */
	struct timespec	since;		/* armed */
	struct selinfo	sel;
	void		*si;
	callout_t	co;
	uint64_t	n_odd, n_forced;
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

/* Blanking starts. From the interrupt or the timer. */
static void
vbl_tick(void)
{
	mutex_enter(&vbl.lock);
	if (vbl.armed) {
		vbl.armed = false;
		gpu_doorbell();
	}
	vbl.count++;
	vbl.us = vbl_now();
	if (vbl.us0 == 0) {
		vbl.us0 = vbl.us;
		vbl.count0 = vbl.count;
	}
	if (vbl.crc != NULL)
		vbl_crc(rd(PIPE_CRC_RES_1(vbl.pipe)));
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
	if (iir & DE_VBLANK)
		vbl_tick();
	else if (++vbl.n_odd > 10000) {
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
	wr(DE_IMR(g), on ? ~DE_VBLANK : ~0U);
	wr(DE_IER(g), on ? DE_VBLANK : 0);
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

/* Start the prepared copy at the next blanking. */
static void
vbl_arm(void)
{
	mutex_enter(&vbl.lock);
	if (vbl.up) {
		vbl.armed = true;
		nanouptime(&vbl.since);
	} else
		gpu_doorbell();
	mutex_exit(&vbl.lock);
}

/* Is a copy still waiting for its moment? With now, or if it is late: start. */
static bool
vbl_waiting(bool now)
{
	struct timespec t;
	bool w;

	if (!vbl.init)
		return false;
	mutex_enter(&vbl.lock);
	if (vbl.armed) {
		nanouptime(&t);
		timespecsub(&t, &vbl.since, &t);
		if (now || t.tv_sec > 0 || t.tv_nsec > 100000000) {
			vbl.armed = false;
			vbl.n_forced++;
			gpu_doorbell();
		}
	}
	w = vbl.armed;
	mutex_exit(&vbl.lock);
	return w;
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
		err = cv_timedwait(&vbl.crc_cv, &vbl.lock, hz * 90);
	vbl.crc = NULL;
	mutex_exit(&vbl.lock);
	wr(PIPE_CRC_CTL(vbl.pipe), 0);
	mutex_exit(vbl.crc_lock);
	return err;
}
