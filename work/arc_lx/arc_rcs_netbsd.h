/*
 * arc_rcs_netbsd.h - run commands on the Arc's render engine (RCS0), without GuC.
 * Included by arc_lx_netbsd.c after arc_gpu_netbsd.h, whose arena and page tables it uses.
 *
 * Follows Linux 6.6 drivers/gpu/drm/i915/gt: intel_workarounds.c (the DG2-G10
 * lists; steppings before C0 are left out), intel_lrc.c (dg2_rcs_offsets,
 * gen12_emit_indirect_ctx_rcs), gen8_engine_cs.c (gen12_emit_flush_rcs,
 * gen12_emit_fini_breadcrumb_rcs), intel_sseu.c (xehp_sseu_info_init).
 */

#define	RCS			0x2000			/* RENDER_RING_BASE */
#define	GRDOM_RENDER		__BIT(1)
#define	R_KCTX			0x70000			/* in the arena */
#define	R_HWSP			0x91000
#define	R_BATCH			0x1000000		/* only in the PPGTT */
#define	R_OUT			0x1010000

#define	MI_SRM_GGTT		(MI(0x24, 2) | __BIT(22))
#define	MI_LRM_GGTT_CS		(MI(0x29, 2) | __BIT(22) | __BIT(19))
#define	MI_LRR_CS		(MI(0x2a, 1) | __BIT(19) | __BIT(18))
#define	MI_STORE_DW_PPGTT	MI(0x20, 2)
#define	MI_BB_START_PPGTT	(MI(0x31, 1) | __BIT(8))
#define	PIPELINE_SELECT_3D	(0x69040000 | 3 << 8)
#define	PIPE_CONTROL		(3U << 29 | 3 << 27 | 2 << 24 | 4)
#define	 PC0_HDC_FLUSH		__BIT(9)
#define	 PC_GGTT		__BIT(24)
#define	 PC_CS_STALL		__BIT(20)
#define	 PC_QW_WRITE		__BIT(14)
/* command, TLB, instruction, texture, vertex, constant, state caches */
#define	 PC_INVALIDATE		(__BIT(29) | __BIT(18) | __BIT(11) | \
				 __BIT(10) | __BIT(4) | __BIT(3) | __BIT(2))
/* tile, L3, render target, depth, data caches; flush enable */
#define	 PC_FLUSH		(__BIT(28) | __BIT(27) | __BIT(12) | \
				 __BIT(0) | __BIT(5) | __BIT(7))

struct arc_wa {
	uint32_t reg, clr, set;
	int	 flags;
#define	WA_M	1		/* masked register: upper half enables bits */
#define	WA_WO	2		/* cannot be read back */
};

/* dg2_gt_workarounds_init(), gt_tuning_settings() */
static const struct arc_wa wa_gt[] = {
	{ 0x9434, 0, __BIT(17) },		/* Wa_22010523718 */
	{ 0x9524, 0, __BIT(28) },		/* Wa_14011006942 */
	{ 0xe90c, __BITS(30, 29), 0 },		/* Wa_14014830051 */
	{ 0x9424, __BIT(1), 0 },		/* Wa_14015795083 */
	{ 0xcf2c, 0, __BIT(3) },		/* Wa_18018781329 */
	{ 0xcf30, 0, __BIT(3) },
	{ 0xcf34, 0, __BIT(3) },
	{ 0xcf38, 0, __BIT(3) },
	{ 0xcf54, 0, __BIT(12) | __BIT(2) },	/* Wa_1509235366 */
	{ 0xb0b4, 0, __BIT(19) },		/* Wa_14010648519 */
	{ 0xb188, 0, __BIT(3) },		/* tuning */
	{ 0x8724, 0, __BIT(30) },		/* tuning */
};

/* engine_fake_wa_init(), general_render_compute_wa_init(), rcs_engine_wa_init() */
static const struct arc_wa wa_rcs[] = {
	{ RCS + 0xc4, 0x3fff, 0x0102, WA_M },	/* CMD_CCTL: uncached */
	{ RCS + 0x9c, __BIT(12), 0, WA_M },	/* legacy nested batches */
	{ 0xe530, __BITS(6, 5), 2 << 5 },	/* RT_CTRL, tuning */
	{ 0xe18c, 0, __BIT(0) | __BIT(9), WA_M }, /* border; Wa_1509727124 */
	{ 0xe7cc, 0, __BIT(4) | __BIT(23) },	/* Wa_22013037850, 22015475538 */
	{ 0xe7c8, 0, __BIT(30) },		/* Wa_22014226127 */
	{ 0x83b4, 0, __BIT(4), WA_M },		/* Wa_18017747507 */
	{ 0xe48c, 0, __BIT(11), WA_M },		/* Wa_14015227452 */
	{ 0x20e4, 0, __BIT(15), WA_M },		/* Wa_16015675438 */
	{ 0xe4f4, 0, __BIT(15), WA_M },		/* Wa_22012856258 */
	{ 0xe5f0, __BITS(13, 11), 0, WA_M },	/* Wa_22010960976 */
	{ 0xe420, 0, __BIT(10), WA_M | WA_WO },	/* Wa_22014600077 */
	{ 0x20ec, 0, __BIT(1), WA_M },		/* Wa_18019627453 */
	{ 0x20e0, 0, __BIT(14), WA_M },		/* preemption per context */
};

/* dg2_ctx_workarounds_init(): registers saved with the context */
static const struct arc_wa wa_ctx[] = {
	{ 0x6208, 0, __BIT(5), WA_M },		/* tuning */
	{ 0xb158, __BITS(9, 0), 0x7f },		/* tuning */
	{ 0x6604, __BITS(23, 16), 4 << 16 },	/* tuning */
	{ 0x731c, 0, __BIT(14), WA_M },		/* Wa_16013271637 */
	{ 0x83a4, 0xffff, 0x4000, WA_M },	/* Wa_14014947963 */
	{ 0x703c, 0, __BIT(5), WA_M },		/* Wa_18018764978 */
	{ 0x6204, 0, __BIT(8), WA_M },		/* Wa_15010599737 */
	{ 0x7004, 0, __BIT(11), WA_M },		/* Wa_18019271663 */
};

/* One context: contiguous VRAM, also mapped in the GGTT. Offsets: */
#define	X_RING			0x0000
#define	X_LRC			0x4000		/* status page, 14 pages */
#define	X_WABB			0x13000		/* indirect context batch */
#define	X_FENCE			0x14000
#define	X_BYTES			0x20000

struct rcs_ctx {
	volatile uint32_t *va;
	uint32_t	gg;		/* GGTT address */
	uint64_t	pml4;		/* VRAM address of the page tables */
	uint32_t	tail, seqno, id;
};
#define	XREF(x, off)	((x)->va[(off) / 4])

static struct {
	struct rcs_ctx	k;		/* the driver's own context */
	uint32_t	dss;		/* enabled dual subslices */
	uint32_t	eu;		/* fuse: one bit per pair of EUs */
	uint32_t	steer;		/* MCR selector of a DSS that exists */
} rcs;

static uint32_t
wa_value(const struct arc_wa *w)
{
	if (w->flags & WA_M)
		return (w->clr | w->set) << 16 | w->set;
	return (rd(w->reg) & ~w->clr) | w->set;
}

static unsigned int
wa_check(const struct arc_wa *w, unsigned int n, const char *what)
{
	unsigned int bad = 0;
	uint32_t v;

	for (; n > 0; n--, w++) {
		if (w->flags & WA_WO)
			continue;
		v = rd(w->reg);
		if ((v & (w->clr | w->set)) != w->set) {
			printf("arc: rcs: %s workaround %#x lost: %#x\n", what,
			    w->reg, v);
			bad++;
		}
	}
	return bad;
}

/*
 * Has every unit got the value, not only the one that normally answers? The
 * number of units: Intel ACM Open-Source PRM, Vol.13, "Force Wake and Steering
 * Table" (GAM is "MSLICE" there).
 */
static unsigned int
mcr_check(void)
{
	static const struct {
		uint32_t sel, reg, mask, want;
		unsigned int n, shift;
	} t[] = {
		{ GAM_MCR_SELECTOR, 0xcf2c, __BIT(3), __BIT(3), 4, 27 },
		{ GAM_MCR_SELECTOR, 0xcf54, __BIT(12) | __BIT(2),
		    __BIT(12) | __BIT(2), 4, 27 },
		{ GAM_MCR_SELECTOR, XEHP_PAT(0), 3, 3, 4, 27 },
		{ GAM_MCR_SELECTOR, XEHP_PAT(3), 3, 0, 4, 27 },
		{ MCFG_MCR_SELECTOR, 0x8724, __BIT(30), __BIT(30), 8, 24 },
		{ SF_MCR_SELECTOR, 0x8724, __BIT(30), __BIT(30), 8, 24 },
	};
	unsigned int i, k, bad = 0;
	uint32_t v;

	for (i = 0; i < __arraycount(t); i++)
		for (k = 0; k < t[i].n; k++) {
			wr(t[i].sel, MCR_MULTICAST | k << t[i].shift);
			v = rd(t[i].reg);
			if ((v & t[i].mask) == t[i].want)
				continue;
			printf("arc: rcs: register %#x of unit %u (by %#x): "
			    "%#x\n", t[i].reg, k, t[i].sel, v);
			bad++;
		}
	mcr_multicast(rcs.steer);
	return bad;
}

static void
wa_apply(const struct arc_wa *w, unsigned int n)
{
	uint32_t v;

	for (; n > 0; n--, w++) {
		v = wa_value(w);	/* read from one unit, written to all */
		wr(w->reg, v);
	}
}

static void
rcs_dump(struct rcs_ctx *x, const char *why)
{
	volatile uint32_t *st = &XREF(x, X_LRC + PAGE_SIZE);

	printf("arc: rcs: %s\n", why);
	printf("arc: rcs: head %#x tail %#x start %#x acthd %#x %#x mode %#x "
	    "mi_mode %#x\n", rd(RCS + 0x34), rd(RCS + 0x30), rd(RCS + 0x38),
	    rd(RCS + 0x5c), rd(RCS + 0x74), rd(RCS + 0x29c), rd(RCS + 0x9c));
	printf("arc: rcs: ipeir %#x ipehr %#x instdone %#x eir %#x esr %#x "
	    "reset_ctl %#x execlist %#x %#x\n", rd(RCS + 0x64), rd(RCS + 0x68),
	    rd(RCS + 0x6c), rd(RCS + 0xb0), rd(RCS + 0xb8), rd(RCS + 0xd0),
	    rd(RCS + 0x234), rd(RCS + 0x238));
	printf("arc: rcs: fault %#x address %#x %#x, fence %#x want %#x, "
	    "context head %#x tail %#x\n", rd(RING_FAULT_REG),
	    rd(FAULT_TLB_DATA0), rd(FAULT_TLB_DATA0 + 4), XREF(x, X_FENCE),
	    x->seqno, st[5], st[7]);
}

static bool
rcs_reset(void)
{
	bool ok = true;
	int i;

	wr(RCS + 0x9c, MASKED_ON(STOP_RING));
	wr(RCS + 0x29c, MASKED_ON(GFX_PREFETCH_DISABLE));
	(void)gt_wait(RCS + 0x9c, MODE_IDLE, MODE_IDLE, 100000);
	if (rd(RCS + 0xd0) & RESET_CTL_CAT_ERROR) {
		wr(RCS + 0xd0, MASKED_ON(RESET_CTL_CAT_ERROR));
		ok = gt_wait(RCS + 0xd0, RESET_CTL_CAT_ERROR, 0, 700);
	} else if (!(rd(RCS + 0xd0) & RESET_CTL_READY)) {
		wr(RCS + 0xd0, MASKED_ON(RESET_CTL_REQUEST));
		ok = gt_wait(RCS + 0xd0, RESET_CTL_READY, RESET_CTL_READY, 700);
	}
	if (!ok)
		printf("arc: rcs: not ready for reset: %#x\n", rd(RCS + 0xd0));
	for (i = 0, ok = true; i < 2 && ok; i++) {
		wr(GEN6_GDRST, GRDOM_RENDER);
		ok = gt_wait(GEN6_GDRST, GRDOM_RENDER, 0, 2000);
	}
	DELAY(50);
	wr(RCS + 0xd0, MASKED_OFF(RESET_CTL_REQUEST));
	return ok;
}

/* The batch the engine runs in the middle of every context restore. */
static uint32_t
rcs_wabb(struct rcs_ctx *x)
{
	const uint32_t state = x->gg + X_LRC + PAGE_SIZE;
	const uint32_t gpr0 = 0x600;
	const uint32_t c[] = {
	    /* gen12_emit_timestamp_wa(); twice, as in Linux */
	    MI_LRM_GGTT_CS, gpr0, state + 0x23 * 4, 0,
	    MI_LRR_CS, gpr0, 0x3a8,
	    MI_LRR_CS, gpr0, 0x3a8,
	    /* gen12_emit_cmd_buf_wa() */
	    MI_LRM_GGTT_CS, gpr0, state + 0xc7 * 4, 0,
	    MI_LRR_CS, gpr0, 0x84,
	    /* gen12_emit_restore_scratch() */
	    MI_LRM_GGTT_CS, gpr0, state + 0x85 * 4, 0,
	    /* dg2_emit_draw_watermark_setting(), Wa_16014892111 */
	    MI_LRI(1), 0x26c0, 0x3ff };
	unsigned int i;

	for (i = 0; i < __arraycount(c) || (i & 15); i++)
		XREF(x, X_WABB + i * 4) = i < __arraycount(c) ? c[i] : MI_NOOP;
	return (x->gg + X_WABB) | i / 16;	/* length in cache lines */
}

static void
rcs_context(struct rcs_ctx *x)
{
	/* dg2_rcs_offsets[] */
	static const uint16_t r1[] = { 0x244, 0x034, 0x030, 0x038, 0x03c, 0x168,
	    0x140, 0x110, 0x1c0, 0x1c4, 0x1c8, 0x180, 0x2b4, 0x120, 0x124 };
	static const uint16_t r2[] = { 0x3a8, 0x28c, 0x288, 0x284, 0x280, 0x27c,
	    0x278, 0x274, 0x270 };
	static const uint16_t r3[] = { 0x1b0, 0x5a8, 0x5ac };
	volatile uint32_t *st = &XREF(x, X_LRC + PAGE_SIZE);
	unsigned int i;

	st[1] = MI_LRI(15) | MI_LRI_POSTED | MI_LRI_CS_MMIO;
	for (i = 0; i < __arraycount(r1); i++)
		st[2 + 2 * i] = RCS + r1[i];
	st[33] = MI_LRI(9) | MI_LRI_POSTED | MI_LRI_CS_MMIO;
	for (i = 0; i < __arraycount(r2); i++)
		st[34 + 2 * i] = RCS + r2[i];
	st[52] = MI_LRI(3) | MI_LRI_POSTED | MI_LRI_CS_MMIO;
	for (i = 0; i < __arraycount(r3); i++)
		st[53 + 2 * i] = RCS + r3[i];
	st[65] = MI_LRI(1) | MI_LRI_CS_MMIO;
	st[66] = RCS + 0xc8;		/* power gating: 0 = everything on */
	st[68] = MI_BB_END | 1;
	st[3] = MASKED_ON(__BIT(3)) | MASKED_ON(__BIT(0));
	st[9] = x->gg + X_RING;
	st[11] = (RING_BYTES - PAGE_SIZE) | 1;
	st[21] = rcs_wabb(x);
	st[23] = 0xd << 6;		/* GEN12_CTX_RCS_INDIRECT_CTX_OFFSET */
	st[49] = x->pml4 >> 32;
	st[51] = x->pml4 & 0xffffffff;
}

static void
rcs_emit(struct rcs_ctx *x, const uint32_t *c, unsigned int n)
{
	while (n--) {
		XREF(x, X_RING + x->tail) = *c++;
		x->tail = (x->tail + 4) & (RING_BYTES - 1);
	}
}

/* gen12_emit_flush_rcs(EMIT_INVALIDATE) */
static void
rcs_begin(struct rcs_ctx *x)
{
	const uint32_t c[] = { MI_ARB_ON, MI_ARB_CHECK | __BIT(8) | 1,
	    PIPE_CONTROL, PC_INVALIDATE | PC_CS_STALL | PC_QW_WRITE | PC_GGTT,
	    x->gg + X_FENCE + 64, 0, 0, 0,
	    MI_ARB_CHECK | __BIT(8) };

	rcs_emit(x, c, __arraycount(c));
}

/* End the request with a new fence and an interrupt, and hand it over. */
static void
rcs_submit(struct rcs_ctx *x)
{
	volatile uint32_t *st = &XREF(x, X_LRC + PAGE_SIZE);
	const uint32_t c[] = {
	    PIPE_CONTROL | PC0_HDC_FLUSH, PC_FLUSH | PC_CS_STALL | __BIT(18),
	    0, 0, 0, 0,
	    PIPE_CONTROL, PC_GGTT | PC_QW_WRITE | PC_CS_STALL | __BIT(7),
	    x->gg + X_FENCE, 0, ++x->seqno, 0,
	    MI(0x02, 0),	/* MI_USER_INTERRUPT */
	    MI_ARB_CHECK };

	rcs_emit(x, c, __arraycount(c));
	while (x->tail & 7)
		rcs_emit(x, &(const uint32_t){ MI_NOOP }, 1);
	st[7] = x->tail;
	wmb();
	(void)st[7];
	wr(RCS + 0x518, 0);
	wr(RCS + 0x51c, 0);
	wr(RCS + 0x510, (x->gg + X_LRC) | __BIT(8) | 3 << 3 | __BIT(0) |
	    (x->seqno == 1 ? __BIT(2) : 0));
	wr(RCS + 0x514, x->id << 7);
	wr(RCS + 0x550, 1);
}

/* The same, and wait without sleeping. */
static int
rcs_run(struct rcs_ctx *x, unsigned int timeout_ms)
{
	struct timespec t0, t;
	unsigned int i;

	rcs_submit(x);
	nanouptime(&t0);
	for (i = 0;; i++) {
		if (XREF(x, X_FENCE) == x->seqno)
			return 0;
		DELAY(2);
		if ((i & 63) != 63)
			continue;
		preempt_point();
		nanouptime(&t);
		timespecsub(&t, &t0, &t);
		if (t.tv_sec * 1000 + t.tv_nsec / 1000000 >= timeout_ms)
			break;
	}
	rcs_dump(x, "timeout");
	return ETIMEDOUT;
}

/* Reset and set up the engine; also after a hang. Contexts survive this. */
static int
rcs_engine_init(void)
{
	unsigned int i;

	if (!rcs_reset()) {
		rcs_dump(&rcs.k, "reset failed");
		return EIO;
	}
	/* xehp_init_mcr() */
	mcr_multicast(rcs.steer);
	mocs_init();
	wa_apply(wa_gt, __arraycount(wa_gt));
	wa_apply(wa_rcs, __arraycount(wa_rcs));
	/* dg2_whitelist_build(): COMMON_SLICE_CHICKEN3; the rest: NOPID */
	wr(RCS + 0x4d0, 0x7304);
	for (i = 1; i < 12; i++)
		wr(RCS + 0x4d0 + i * 4, RCS + 0x94);

	wr(RCS + 0x98, ~0U);
	wr(RCS + 0x29c, MASKED_ON(GFX_DISABLE_LEGACY));
	wr(RCS + 0x9c, MASKED_OFF(STOP_RING));
	wr(RCS + 0x80, GPU_GGTT + R_HWSP);
	(void)rd(RCS + 0x80);
	wr(RCS + 0x3a0, 0xffffU << 16 | CSB_LAST << 8 | CSB_LAST);
	(void)rd(RCS + 0x3a0);
	wmb();
	return 0;
}

/* gpu_init() has been called: arena, forcewake, memory types. */
static int
rcs_init(void)
{
	unsigned int first;

	memset(&rcs, 0, sizeof(rcs));
	rcs.dss = rd(0x913c);
	rcs.eu = rd(0x9134) & 0xff;
	printf("arc: rcs: %u of 32 dual subslices (%#x), compute %#x, %u EUs "
	    "each\n", popcount32(rcs.dss), rcs.dss, rd(0x9144),
	    2 * popcount32(rcs.eu));
	if (rcs.dss == 0 || rcs.eu == 0)
		return ENXIO;
	first = ffs32(rcs.dss) - 1;
	rcs.steer = (first / 4) << 27 | (first % 4) << 24;
	rcs.k.va = &AREF(R_KCTX);
	rcs.k.gg = GPU_GGTT + R_KCTX;
	rcs.k.pml4 = gpu.base + A_PML4;
	rcs.k.id = 2;
	rcs_dump(&rcs.k, "before the reset");
	rcs_context(&rcs.k);
	return rcs_engine_init();
}

/* The first request: the registers that belong to the context. */
static int
rcs_context_wa(struct rcs_ctx *x)
{
	uint32_t c[2];
	unsigned int i;

	rcs_begin(x);
	c[0] = MI_LRI(__arraycount(wa_ctx));
	rcs_emit(x, c, 1);
	for (i = 0; i < __arraycount(wa_ctx); i++) {
		c[0] = wa_ctx[i].reg;
		c[1] = wa_value(&wa_ctx[i]);
		rcs_emit(x, c, 2);
	}
	return rcs_run(x, 1000);
}

static void
t_rcs(void)
{
	const uint64_t out = GPU_VA + R_OUT, batch = GPU_VA + R_BATCH;
	const uint32_t b[] = { PIPELINE_SELECT_3D,
	    MI_STORE_DW_PPGTT, out & 0xffffffff, out >> 32, 0x3d3d3d3d,
	    PIPE_CONTROL, PC_CS_STALL | PC_QW_WRITE | PC_FLUSH,
	    (out + 8) & 0xffffffff, (out + 8) >> 32, 0xcafe0001, 0xcafe0002,
	    MI_BB_END, MI_NOOP };
	const uint32_t start[] = { MI_BB_START_PPGTT, batch & 0xffffffff,
	    batch >> 32 };
	struct rcs_ctx *x = &rcs.k;
	unsigned int i, bad;
	uint32_t c[4], v;
	int err;

	if (arc.fake) {
		printf("arc: rcs: no emulation of the render engine\n");
		return;
	}
	err = gpu_init();
	CHECK(err == 0, "arena for the render engine: %d", err);
	if (err)
		goto out;
	err = rcs_init();
	CHECK(err == 0, "start of the render engine: %d", err);
	if (err)
		goto out;
	err = rcs_context_wa(x);
	CHECK(err == 0, "first render command: %d", err);
	if (err)
		goto out;
	printf("arc: rcs: the render engine runs commands\n");
	i = wa_check(wa_gt, __arraycount(wa_gt), "GT");
	CHECK(i == 0, "%u GT workarounds lost", i);
	i = wa_check(wa_rcs, __arraycount(wa_rcs), "engine");
	CHECK(i == 0, "%u engine workarounds lost", i);
	i = mcr_check();
	CHECK(i == 0, "%u units with another value", i);

	/* The context's registers, read by the engine itself. */
	rcs_begin(x);
	for (i = 0; i < __arraycount(wa_ctx); i++) {
		c[0] = MI_SRM_GGTT;
		c[1] = wa_ctx[i].reg;
		c[2] = x->gg + X_FENCE + 256 + i * 4;
		c[3] = 0;
		rcs_emit(x, c, 4);
	}
	err = rcs_run(x, 1000);
	CHECK(err == 0, "reading registers: %d", err);
	if (err)
		goto out;
	for (i = bad = 0; i < __arraycount(wa_ctx); i++) {
		v = XREF(x, X_FENCE + 256 + i * 4);
		if ((v & (wa_ctx[i].clr | wa_ctx[i].set)) != wa_ctx[i].set) {
			printf("arc: rcs: context workaround %#x lost: %#x\n",
			    wa_ctx[i].reg, v);
			bad++;
		}
	}
	CHECK(bad == 0, "%u context workarounds lost", bad);

	/* A batch without privileges, in the private address space. */
	for (i = 0; i < __arraycount(b); i++)
		AREF(R_BATCH + i * 4) = b[i];
	for (i = 0; i < 4; i++)
		AREF(R_OUT + i * 4) = 0;
	rcs_begin(x);
	rcs_emit(x, start, 3);
	err = rcs_run(x, 1000);
	CHECK(err == 0, "batch: %d", err);
	CHECK(AREF(R_OUT) == 0x3d3d3d3d && AREF(R_OUT + 8) == 0xcafe0001 &&
	    AREF(R_OUT + 12) == 0xcafe0002, "batch wrote %#x %#x %#x",
	    AREF(R_OUT), AREF(R_OUT + 8), AREF(R_OUT + 12));
	for (i = 0; i < 1000 && err == 0; i++) {
		AREF(R_BATCH + 4 * 4) = i;
		rcs_begin(x);
		rcs_emit(x, start, 3);
		err = rcs_run(x, 1000);
		if (AREF(R_OUT) != i)
			break;
	}
	CHECK(err == 0 && i == 1000, "batch %u: %d, %#x", i, err, AREF(R_OUT));
	/* The copy engine must still work next to it. */
	gpu_begin();
	err = gpu_run(1000);
	CHECK(err == 0, "copy engine after the render engine: %d", err);
	rcs_dump(x, "at the end");
out:
	if (gpu.saved != NULL && !rcs_reset())
		CHECK(false, "final reset of the render engine");
	wr(RCS + 0x80, 0);
	(void)rd(RCS + 0x80);
	gpu_fini();
}
