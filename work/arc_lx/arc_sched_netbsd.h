/*
 * arc_sched_netbsd.h - the queue of batches for the render engine. Included by
 * arc_lx_netbsd.c after arc_rcs_netbsd.h.
 *
 * All batches of all programs run one after the other, in the order in which
 * they came. Each gets the next number; "number n has finished" also means that
 * for everything below n. The interrupt of a finished batch starts the next one.
 * A thread resets the engine if a batch takes too long, and lets the GPU clock
 * drop when there is nothing to do.
 *
 * Interrupts: Linux 6.6 drivers/gpu/drm/i915/i915_irq.c (dg1_irq_handler) and
 * gt/intel_gt_irq.c (gen11_gt_irq_postinstall and _handler). Clock:
 * gt/intel_rps.c (gen9_rps_enable, rps_set_power, gen6_rps_set).
 */
#include <sys/kthread.h>

#define	SCHED_Q		256		/* power of 2 */
#define	SCHED_HANG_MS	5000
#define	SCHED_IDLE_MS	200		/* then the clock goes down */

#define	MSTR_TILE_INTR	0x190008	/* DG1_MSTR_TILE_INTR */
#define	GFX_MSTR_IRQ	0x190010	/* GEN11_GFX_MSTR_IRQ */
#define	GT_INTR_DW(b)	(0x190018 + (b) * 4)
#define	RC_INTR_ENABLE	0x190030	/* render: upper half, copy: lower */
#define	INTR_IDENT(b)	(0x190060 + (b) * 4)
#define	IIR_SELECTOR(b)	(0x190070 + (b) * 4)
#define	RCS0_INTR_MASK	0x190090	/* render: upper half */
#define	BCS_INTR_MASK	0x1900a0	/* copy: upper half */
#define	MI_USER_INTERRUPT	MI(0x02, 0)

#define	RP_STATE_CAP	0x145998	/* GEN6_RP_STATE_CAP, 50 MHz steps */
#define	RPNSWREQ	0xa008		/* steps of 50/3 MHz */
#define	RPSTAT1		0x1381b4	/* GEN12_RPSTAT1 */

struct asched_job {
	struct rcs_ctx	*x;
	volatile bool	*banned;	/* of the context */
	uint64_t	start;
};

static struct {
	kmutex_t	lock;		/* spin, IPL_VM */
	kcondvar_t	cv;		/* a batch finished */
	kcondvar_t	tcv;		/* for the thread */
	struct asched_job q[SCHED_Q];	/* number n is in q[n % SCHED_Q] */
	volatile uint64_t done;		/* number of the last finished batch */
	uint64_t	last;		/* number of the last one queued */
	bool		running;	/* number done + 1 is on the engine */
	unsigned int	hold;		/* do not start more */
	bool		dead;		/* the engine cannot be reset */
	unsigned int	t0;		/* ticks: started, or became idle */
	bool		up, stop, fast;
	uint32_t	rp_low, rp_high;
	lwp_t		*thread;
	pci_intr_handle_t *ih;
	void		*ihc;
	uint64_t	n_intr, n_other, n_hang, n_late;
} sched;

/* ---- clock -------------------------------------------------------------- */

static unsigned int
freq_now(void)
{
	return ((rd(RPSTAT1) >> 11) & 0x1ff) * 50 / 3;
}

static void
freq_init(void)
{
	const uint32_t c = rd(RP_STATE_CAP);

	sched.rp_high = (c & 0xff) * 3;
	sched.rp_low = MIN(MAX(((c >> 16) & 0xff) * 3, 600 * 3 / 50),
	    sched.rp_high);
	printf("arc: gpu clock: %u to %u MHz, now %u\n",
	    ((c >> 16) & 0xff) * 50, (c & 0xff) * 50, freq_now());
	if (sched.rp_high == 0)
		return;
	/* Averages over 1.28 us units; without the up and down interrupts. */
	wr(0xa070, 0xa);			/* GEN6_RP_IDLE_HYSTERSIS */
	wr(0xa068, 10000 * 10 / 13);		/* GEN6_RP_UP_EI */
	wr(0xa02c, 9500 * 10 / 13);		/* GEN6_RP_UP_THRESHOLD */
	wr(0xa06c, 32000 * 10 / 13);		/* GEN6_RP_DOWN_EI */
	wr(0xa030, 27200 * 10 / 13);		/* GEN6_RP_DOWN_THRESHOLD */
	wr(0xa024, 2 << 9 | __BIT(8) | __BIT(7) | 2 << 3 | 2);
						/* GEN6_RP_CONTROL */
	wr(0xa014, sched.rp_high << 23);	/* GEN6_RP_INTERRUPT_LIMITS */
	wr(RPNSWREQ, sched.rp_low << 23);
}

static void
freq_set(bool fast)
{
	if (sched.rp_high != 0)
		wr(RPNSWREQ, (fast ? sched.rp_high : sched.rp_low) << 23);
	sched.fast = fast;
}

/* ---- queue -------------------------------------------------------------- */

/* With the lock: give the engine its next batch. */
static void
asched_start(void)
{
	struct asched_job *j;
	uint32_t c[3];

	KASSERT(mutex_owned(&sched.lock));
	while (!sched.running && sched.hold == 0 && sched.done < sched.last) {
		j = &sched.q[(sched.done + 1) % SCHED_Q];
		if (sched.dead || *j->banned) {
			*j->banned = true;
			sched.done++;
			cv_broadcast(&sched.cv);
			continue;
		}
		rcs_begin(j->x);
		c[0] = MI_BB_START_PPGTT;
		c[1] = j->start & 0xffffffff;
		c[2] = j->start >> 32;
		rcs_emit(j->x, c, 3);
		rcs_submit(j->x);
		sched.running = true;
		sched.t0 = getticks();
		if (!sched.fast) {
			freq_set(true);
			cv_signal(&sched.tcv);
		}
	}
}

/* With the lock: has the running batch finished? */
static bool
asched_advance(void)
{
	struct asched_job *j = &sched.q[(sched.done + 1) % SCHED_Q];

	if (!sched.running || XREF(j->x, X_FENCE) != j->x->seqno)
		return false;
	membar_acquire();
	sched.running = false;
	sched.done++;
	sched.t0 = getticks();
	cv_broadcast(&sched.cv);
	asched_start();
	return true;
}

static int
asched_intr(void *arg)
{
	uint32_t tile, ctl, dw, v;
	unsigned int b, i, n;

	wr(MSTR_TILE_INTR, 0);
	tile = rd(MSTR_TILE_INTR);
	if (tile == 0) {
		wr(MSTR_TILE_INTR, __BIT(31));
		return 0;
	}
	wr(MSTR_TILE_INTR, tile);
	if (tile & __BIT(0)) {
		ctl = rd(GFX_MSTR_IRQ);
		wr(GFX_MSTR_IRQ, ctl);
		for (b = 0; b < 2; b++) {
			if (!(ctl & __BIT(b)))
				continue;
			dw = rd(GT_INTR_DW(b));
			for (v = dw; v != 0; v &= v - 1) {
				i = ffs32(v) - 1;
				wr(IIR_SELECTOR(b), __BIT(i));
				for (n = 0; n < 100; n++)
					if (rd(INTR_IDENT(b)) & __BIT(31))
						break;
				wr(INTR_IDENT(b), __BIT(31));
				if (b == 0 && i == 15)	/* GEN11_BCS */
					flip_intr();
				else if (b != 0 || i != 0)
					sched.n_other++;
			}
			wr(GT_INTR_DW(b), dw);
		}
		if (ctl & __BIT(16))		/* GEN11_DISPLAY_IRQ */
			vbl_intr();
	}
	wr(MSTR_TILE_INTR, __BIT(31));
	mutex_enter(&sched.lock);
	sched.n_intr++;
	(void)asched_advance();
	mutex_exit(&sched.lock);
	return 1;
}

/*
 * Wait until number n has finished: 0, EWOULDBLOCK after ms milliseconds, or
 * with intr also EINTR or ERESTART. ms < 0: no limit; the thread ends hangs.
 */
static int
asched_wait(uint64_t n, int64_t ms, bool intr)
{
	const unsigned int t0 = getticks();
	int err = 0, left;

	if (n <= sched.done) {
		membar_acquire();
		return 0;
	}
	mutex_enter(&sched.lock);
	while (n > sched.done) {
		if (asched_advance())
			continue;
		left = ms < 0 ? hz : (int)MIN(mstohz(MIN(ms, 1000000)), INT_MAX) -
		    (int)(getticks() - t0);
		if (left <= 0) {
			err = EWOULDBLOCK;
			break;
		}
		if (sched.ihc == NULL) {
			mutex_exit(&sched.lock);
			DELAY(5);
			preempt_point();
			mutex_enter(&sched.lock);
			continue;
		}
		/* Look now and then, in case an interrupt gets lost. */
		left = MIN(left, MAX(1, hz / 10));
		err = intr ? cv_timedwait_sig(&sched.cv, &sched.lock, left) :
		    cv_timedwait(&sched.cv, &sched.lock, left);
		if (err == EWOULDBLOCK) {
			if (asched_advance())
				sched.n_late++;
			err = 0;
		} else if (err)
			break;
	}
	mutex_exit(&sched.lock);
	return err;
}

/* Queue a batch; returns its number. */
static uint64_t
asched_add(struct rcs_ctx *x, volatile bool *banned, uint64_t start)
{
	uint64_t n;

	mutex_enter(&sched.lock);
	while (sched.last - sched.done >= SCHED_Q - 1) {
		n = sched.done + 1;
		mutex_exit(&sched.lock);
		(void)asched_wait(n, -1, false);
		mutex_enter(&sched.lock);
	}
	n = ++sched.last;
	sched.q[n % SCHED_Q] = (struct asched_job){ x, banned, start };
	(void)asched_advance();
	asched_start();
	mutex_exit(&sched.lock);
	return n;
}

/* Have the engine for oneself, between two batches. */
static void
asched_hold(void)
{
	mutex_enter(&sched.lock);
	sched.hold++;
	while (sched.running) {
		const uint64_t n = sched.done + 1;

		mutex_exit(&sched.lock);
		(void)asched_wait(n, -1, false);
		mutex_enter(&sched.lock);
	}
	mutex_exit(&sched.lock);
}

static void
asched_release(void)
{
	mutex_enter(&sched.lock);
	KASSERT(sched.hold > 0);
	sched.hold--;
	asched_start();
	mutex_exit(&sched.lock);
}

static void
asched_intr_enable(bool on)
{
	wr(MSTR_TILE_INTR, 0);
	vbl_intr_enable(on);
	wr(RC_INTR_ENABLE, on ? __BIT(16) | __BIT(0) : 0);
						/* GT_RENDER_USER_INTERRUPT */
	wr(RCS0_INTR_MASK, on ? ~__BIT(16) : ~0U);
	wr(BCS_INTR_MASK, on ? ~__BIT(16) : ~0U);
	if (on)
		wr(MSTR_TILE_INTR, __BIT(31));
	(void)rd(MSTR_TILE_INTR);
}

static void
asched_thread(void *arg)
{
	struct asched_job *j;
	unsigned int idle;

	mutex_enter(&sched.lock);
	while (!sched.stop) {
		idle = getticks() - sched.t0;
		if (sched.running && !asched_advance() &&
		    idle > mstohz(SCHED_HANG_MS)) {
			/* "running" stays true and keeps others away. */
			j = &sched.q[(sched.done + 1) % SCHED_Q];
			mutex_exit(&sched.lock);
			rcs_dump(j->x, "a batch hangs");
			printf("arc: gem: batch at %#jx hangs; context %u is "
			    "lost\n", (uintmax_t)j->start, j->x->id);
			if (rcs_engine_init() != 0) {
				printf("arc: gem: no more 3D\n");
				sched.dead = true;
			}
			mutex_enter(&sched.lock);
			*j->banned = true;
			sched.n_hang++;
			sched.running = false;
			sched.done++;
			cv_broadcast(&sched.cv);
			asched_start();
		} else if (!sched.running && sched.fast &&
		    idle > mstohz(SCHED_IDLE_MS))
			freq_set(false);
		if (sched.running || sched.fast)
			(void)cv_timedwait(&sched.tcv, &sched.lock,
			    MAX(1, hz / 10));
		else
			cv_wait(&sched.tcv, &sched.lock);
	}
	mutex_exit(&sched.lock);
	kthread_exit(0);
}

static int
asched_init(void)
{
	int counts[PCI_INTR_TYPE_SIZE] = { [PCI_INTR_TYPE_MSI] = 1 };
	char buf[PCI_INTRSTR_LEN];
	int err;

	memset(&sched, 0, sizeof(sched));
	mutex_init(&sched.lock, MUTEX_DEFAULT, IPL_VM);
	cv_init(&sched.cv, "arcgpu");
	cv_init(&sched.tcv, "arcidle");
	freq_init();
	asched_intr_enable(false);
	if (pci_intr_alloc(&arc.pa, &sched.ih, counts, PCI_INTR_TYPE_MSI) == 0) {
		(void)pci_intr_setattr(arc.pc, sched.ih, PCI_INTR_MPSAFE, true);
		sched.ihc = pci_intr_establish_xname(arc.pc, sched.ih[0],
		    IPL_VM, asched_intr, NULL, "arc3d");
	}
	err = kthread_create(PRI_NONE, KTHREAD_MPSAFE | KTHREAD_MUSTJOIN, NULL,
	    asched_thread, NULL, &sched.thread, "arc3d");
	if (err) {
		sched.thread = NULL;
		return err;
	}
	sched.up = true;
	if (sched.ihc != NULL) {
		printf("arc: gem: interrupting at %s\n", pci_intr_string(arc.pc,
		    sched.ih[0], buf, sizeof(buf)));
		asched_intr_enable(true);
	} else
		printf("arc: gem: no interrupt, polling\n");
	return 0;
}

/* Nothing may be queued any more. Also after a failed asched_init(). */
static void
asched_fini(void)
{
	asched_intr_enable(false);
	if (sched.thread != NULL) {
		mutex_enter(&sched.lock);
		sched.stop = true;
		cv_signal(&sched.tcv);
		mutex_exit(&sched.lock);
		(void)kthread_join(sched.thread);
	}
	if (sched.ihc != NULL)
		pci_intr_disestablish(arc.pc, sched.ihc);
	if (sched.ih != NULL)
		pci_intr_release(arc.pc, sched.ih, 1);
	freq_set(false);
	printf("arc: gem: %ju batches, %ju interrupts (%ju for others), %ju "
	    "late, %ju hangs\n", (uintmax_t)sched.done, (uintmax_t)sched.n_intr,
	    (uintmax_t)sched.n_other, (uintmax_t)sched.n_late,
	    (uintmax_t)sched.n_hang);
	cv_destroy(&sched.cv);
	cv_destroy(&sched.tcv);
	mutex_destroy(&sched.lock);
	sched.up = false;
}
