/*
 * arc_gpu_netbsd.h - run commands on the Arc's copy engine (BCS0), without GuC.
 * Included by arc_lx_netbsd.c only; uses its register and buffer helpers.
 *
 * Everything the engine can reach (page tables, context, ring, status page,
 * source and destination) lives in one contiguous VRAM buffer, the arena. Its
 * GGTT window and its private address space map nothing else, so a wrong
 * command cannot touch system memory or the screen.
 *
 * Follows Linux 6.6 drivers/gpu/drm/i915/gt: intel_execlists_submission.c
 * (enable_execlists, reset_csb_pointers, execlists_submit_ports), intel_lrc.c
 * (dg2_xcs_offsets, __lrc_init_regs), gen8_ppgtt.c (xehpsdv_ppgtt_insert_huge),
 * intel_reset.c (gen8_engine_reset_prepare, gen6_hw_domain_reset),
 * intel_mocs.c (dg2_mocs_table), intel_gtt.c (xehp_setup_private_ppat) and
 * intel_migrate.c (emit_copy, emit_clear).
 */

#define	BCS			0x22000			/* BLT_RING_BASE */
#define	RING_TAIL		(BCS + 0x30)
#define	RING_HEAD		(BCS + 0x34)
#define	RING_START		(BCS + 0x38)
#define	RING_CTL		(BCS + 0x3c)
#define	RING_IPEIR		(BCS + 0x64)
#define	RING_IPEHR		(BCS + 0x68)
#define	RING_INSTDONE		(BCS + 0x6c)
#define	RING_ACTHD		(BCS + 0x74)
#define	RING_HWS_PGA		(BCS + 0x80)
#define	RING_HWSTAM		(BCS + 0x98)
#define	RING_MI_MODE		(BCS + 0x9c)
#define	 MODE_IDLE		__BIT(9)
#define	 STOP_RING		__BIT(8)
#define	RING_EIR		(BCS + 0xb0)
#define	RING_ESR		(BCS + 0xb8)
#define	RING_CMD_CCTL		(BCS + 0xc4)
#define	RING_RESET_CTL		(BCS + 0xd0)
#define	 RESET_CTL_CAT_ERROR	__BIT(2)
#define	 RESET_CTL_READY	__BIT(1)
#define	 RESET_CTL_REQUEST	__BIT(0)
#define	BLIT_CCTL		(BCS + 0x204)
#define	RING_EXECLIST_STATUS	(BCS + 0x234)
#define	RING_MODE		(BCS + 0x29c)
#define	 GFX_PREFETCH_DISABLE	__BIT(10)
#define	 GFX_DISABLE_LEGACY	__BIT(3)
#define	RING_CSB_PTR		(BCS + 0x3a0)
#define	RING_ELSQ		(BCS + 0x510)
#define	RING_EL_CTRL		(BCS + 0x550)
#define	GEN6_GDRST		0x941c
#define	 GRDOM_BLT		__BIT(2)
#define	FORCEWAKE_RENDER	0xa278
#define	FORCEWAKE_ACK_RENDER	0xd84
#define	RC_CONTROL		0xa090
#define	MCR_SELECTOR		0xfdc
#define	 MCR_MULTICAST		__BIT(31)
#define	MCFG_MCR_SELECTOR	0xfd0
#define	SF_MCR_SELECTOR		0xfd8
#define	GAM_MCR_SELECTOR	0xfe0
#define	XEHP_PAT(i)		(0x4800 + (i) * 4)	/* i < 4 */
#define	XEHP_LNCFCMOCS(i)	(0xb020 + (i) * 4)
#define	RING_FAULT_REG		0xcec4
#define	FAULT_TLB_DATA0		0xceb8
#define	MASKED_ON(b)		((b) << 16 | (b))
#define	MASKED_OFF(b)		((b) << 16)

/* gt/intel_gpu_commands.h */
#define	MI(op, len)		((op) << 23 | (len))
#define	MI_NOOP			0
#define	MI_ARB_CHECK		MI(0x05, 0)
#define	MI_ARB_ON		MI(0x08, 1)
#define	MI_BB_END		MI(0x0a, 0)
#define	MI_STORE_DW_GGTT	(MI(0x20, 2) | __BIT(22))
#define	MI_LRI(n)		MI(0x22, 2 * (n) - 1)
#define	 MI_LRI_POSTED		__BIT(12)
#define	 MI_LRI_CS_MMIO		__BIT(19)
#define	MI_FLUSH_DW4		(MI(0x26, 2) | __BIT(14))	/* store dword */
#define	 MI_INVALIDATE_TLB	__BIT(18)
#define	 MI_FLUSH_GGTT		__BIT(2)	/* in the address */
#define	XY_FAST_COPY		(2U << 29 | 0x42 << 22)
#define	XY_FAST_COLOR		(2U << 29 | 0x44 << 22 | 2 << 19)

/* Offsets in the arena; tables on 64 KiB boundaries. */
#define	A_PML4			0x00000
#define	A_PDP			0x10000
#define	A_PD			0x20000
#define	A_HWSP			0x30000
#define	A_LRC			0x40000		/* status page, then state */
#define	A_RING			0x50000
#define	A_FENCE			0x60000
#define	A_GGTT_BYTES		0x100000	/* the part the GGTT maps */
#define	A_SRC			0x2000000
#define	A_DST			0x4000000
#define	A_GUARD			0x6000000
#define	ARENA_BYTES		0x8000000
#define	RING_BYTES		0x4000
#define	GPU_GGTT		(ARC_GGTT_SLOT + 0x10000000)
#define	GPU_VA			0x100000000ULL	/* the arena, in the PPGTT */
#define	CSB_LAST		11		/* GEN11_CSB_ENTRIES - 1 */

static struct {
	struct ttm_buffer_object *bo;
	uint64_t	base;		/* VRAM address of the arena */
	volatile uint32_t *va;
	uint64_t	*saved;
	uint32_t	tail, seqno, tag;
	bool		fake_reset;	/* emulated engine: reset seen */
	uint32_t	*sys_va;	/* t_gpu_sysmem(): one RAM block */
	uint64_t	sys_pa;
	uint64_t	fb_pa;		/* gpu_map_fb(): the console */
	uint32_t	*fb_va;
	uint64_t	fb2_pa;		/* gpu_map_fb2(): the other one */
	uint32_t	*fb2_va;
	size_t		fb_bytes;
	const bus_dma_segment_t *sh;	/* the shadow, 2 MiB each */
	uint32_t	*sh_va;
	struct timespec	started;
	unsigned int	fake_late;
	uint32_t	*fake_snap;
} gpu;

static bool flip_waiting(void);		/* arc_vbl_netbsd.h */

#define	AREF(off)	gpu.va[(off) / 4]

/* ---- emulated engine for KVM ------------------------------------------ */

static volatile uint32_t *
fake_ggtt(uint32_t a)
{
	uint64_t e = ggtt_read(a & ~(uint32_t)(PAGE_SIZE - 1));
	uint64_t pa = (e & GGTT_ADDR) + (a & (PAGE_SIZE - 1));

	if ((e & 3) != 3 || pa < gpu.base || pa >= gpu.base + ARENA_BYTES)
		return NULL;
	return &AREF(pa - gpu.base);
}

static volatile uint32_t *
fake_ppgtt(uint64_t pml4, uint64_t va, bool write)
{
	uint64_t t = pml4, e;
	unsigned int l;

	for (l = 3; l > 0; l--) {
		if (t < gpu.base || t + PAGE_SIZE > gpu.base + ARENA_BYTES ||
		    (t & (PAGE_SIZE - 1)))
			return NULL;
		e = ((volatile uint64_t *)&AREF(t - gpu.base))
		    [(va >> (12 + 9 * l)) & 511];
		if (!(e & 1) || (!(e & 2) && (l > 1 || write)))
			return NULL;
		t = e & __BITS(45, 12);
	}
	if (gpu.fb_va != NULL && t >= gpu.fb_pa &&
	    t < gpu.fb_pa + gpu.fb_bytes && (e & __BIT(7)) && (e & __BIT(11)))
		return gpu.fb_va + (t - gpu.fb_pa + (va & (SZ_2M - 1))) / 4;
	if (gpu.fb2_va != NULL && t >= gpu.fb2_pa &&
	    t < gpu.fb2_pa + gpu.fb_bytes && (e & __BIT(7)) && (e & __BIT(11)))
		return gpu.fb2_va + (t - gpu.fb2_pa + (va & (SZ_2M - 1))) / 4;
	if (gpu.fake_snap != NULL && (e & __BIT(7)) && !(e & __BIT(11)) && !write)
		for (l = 0; l < howmany(gpu.fb_bytes, SZ_2M); l++)
			if (t == gpu.sh[l].ds_addr)
				return gpu.fake_snap + (l * SZ_2M +
				    (va & (SZ_2M - 1))) / 4;
	if (gpu.sys_va != NULL && t == gpu.sys_pa && (e & __BIT(7)) &&
	    !(e & __BIT(11)))		/* system memory */
		return gpu.sys_va + (va & (SZ_2M - 1)) / 4;
	/* Local memory in 2 MiB pages only: bits PS and LM, aligned. */
	if (!(e & __BIT(7)) || !(e & __BIT(11)) || (t & (SZ_2M - 1)))
		return NULL;
	t += va & (SZ_2M - 1);
	return t >= gpu.base && t < gpu.base + ARENA_BYTES ?
	    &AREF(t - gpu.base) : NULL;
}

static int
fake_blit(uint64_t pml4, const uint32_t *c, bool copy)
{
	uint32_t x, y, w, dp, sp = 0;
	uint64_t d, s = 0;
	volatile uint32_t *dm = NULL, *sm = NULL;

	dp = copy ? c[1] & 0xffff : (c[1] & 0x3ffff) + 1;
	if (copy && (c[1] >> 24) != 3)
		return 20;
	d = ((uint64_t)c[5] << 32 | c[4]) + (c[2] >> 16) * dp +
	    (c[2] & 0xffff) * 4;
	w = (c[3] & 0xffff) - (c[2] & 0xffff);
	if (copy) {
		sp = c[7] & 0xffff;
		s = ((uint64_t)c[9] << 32 | c[8]) + (c[6] >> 16) * sp +
		    (c[6] & 0xffff) * 4;
	}
	if (w == 0 || w > 16384 || w * 4 > dp || (dp & 15) || (sp & 15) ||
	    (c[3] >> 16) <= (c[2] >> 16))
		return 21;
	for (y = 0; y < (c[3] >> 16) - (c[2] >> 16); y++)
		for (x = 0; x < w; x++) {
			const uint64_t da = d + y * dp + x * 4;
			const uint64_t sa = s + y * sp + x * 4;

			/* The arena is contiguous: look up once per page. */
			if (x == 0 || (da & (PAGE_SIZE - 1)) == 0) {
				dm = fake_ppgtt(pml4, da, true);
				if (dm == NULL)
					return 22;
			}
			if (copy && (x == 0 || (sa & (PAGE_SIZE - 1)) == 0)) {
				sm = fake_ppgtt(pml4, sa, false);
				if (sm == NULL)
					return 23;
			}
			*dm++ = copy ? *sm++ : c[7];
		}
	return 0;
}

/* Returns 0, or a number telling which rule was broken. */
static int
fake_engine(void)
{
	volatile uint32_t *st, *hw;
	uint32_t lo = rd(RING_ELSQ), hi = rd(RING_ELSQ + 4), head, tail, start;
	uint32_t c[16], n, i;
	uint64_t pml4;
	int e;

	if (!gpu.fake_reset || !(rd(RING_MODE) & GFX_DISABLE_LEGACY) ||
	    rd(RING_EL_CTRL) != 1 || rd(RING_ELSQ + 8) || rd(RING_ELSQ + 12))
		return 1;
	if ((lo & 0xffb) != 0x119 || (hi >> 7) == 0)
		return 2;
	st = fake_ggtt((lo & ~0xfffU) + PAGE_SIZE);
	hw = fake_ggtt(rd(RING_HWS_PGA));
	if (st == NULL || hw == NULL || hw[0x2f] != CSB_LAST)
	{ printf("arc: gpu: emulated: state %p status page %p write %#x\n", __UNVOLATILE(st), __UNVOLATILE(hw), hw ? hw[0x2f] : 0); return 3; }
	/* The context image: register offsets must be where Linux has them. */
	if (st[1] != (MI_LRI(15) | MI_LRI_POSTED | MI_LRI_CS_MMIO) ||
	    st[2] != BCS + 0x244 || st[4] != RING_HEAD || st[6] != RING_TAIL ||
	    st[8] != RING_START || st[10] != RING_CTL ||
	    st[33] != (MI_LRI(9) | MI_LRI_POSTED | MI_LRI_CS_MMIO) ||
	    st[48] != BCS + 0x274 || st[50] != BCS + 0x270 ||
	    st[52] != (MI_BB_END | 1))
		return 4;
	pml4 = (uint64_t)st[49] << 32 | st[51];
	head = st[5]; tail = st[7]; start = st[9];
	if (st[11] != ((RING_BYTES - PAGE_SIZE) | 1) || (tail & 7) ||
	    tail >= RING_BYTES || head >= RING_BYTES || (start & (PAGE_SIZE - 1)))
		return 5;
	while (head != tail) {
		for (i = 0; i < 16; i++) {
			volatile uint32_t *p = fake_ggtt(start +
			    ((head + i * 4) & (RING_BYTES - 1)));
			if (p == NULL)
				return 6;
			c[i] = *p;
		}
		if (c[0] >> 29 == 2)
			n = (c[0] & 0xff) + 2;
		else if (c[0] >> 29 == 0)
			n = (c[0] >> 23) < 0x10 ? 1 : (c[0] & 0xff) + 2;
		else
			return 7;
		if (((tail - head) & (RING_BYTES - 1)) < n * 4)
			return 8;		/* command crosses the tail */
		e = 0;
		if (c[0] == MI_NOOP || c[0] == MI_ARB_CHECK || c[0] == 0x02 << 23 ||
		    c[0] == MI_ARB_ON)
			;
		else if (c[0] == MI_STORE_DW_GGTT) {
			volatile uint32_t *p = fake_ggtt(c[1]);
			if (p == NULL || c[2] != 0)
				return 9;
			*p = c[3];
		} else if ((c[0] & ~MI_INVALIDATE_TLB) == MI_FLUSH_DW4) {
			volatile uint32_t *p = fake_ggtt(c[1] & ~7U);
			if (p == NULL || !(c[1] & MI_FLUSH_GGTT) || c[2] != 0)
				return 10;
			*p = c[3];
		} else if (c[0] == MI_LRI(1)) {
			if (c[1] != BLIT_CCTL)
				return 11;
		} else if (c[0] == (XY_FAST_COPY | 8))
			e = fake_blit(pml4, c, true);
		else if (c[0] == (XY_FAST_COLOR | 14))
			e = fake_blit(pml4, c, false);
		else
			return 12;
		if (e)
			return e;
		head = (head + n * 4) & (RING_BYTES - 1);
	}
	st[5] = head;
	return 0;
}

/* ---- engine ------------------------------------------------------------ */

static bool
gt_wait(uint32_t reg, uint32_t mask, uint32_t want, unsigned int us)
{
	unsigned int i;

	for (i = 0; i <= us / 10; i++) {
		if (arc.fake) {
			if (reg == GEN6_GDRST && rd(reg) == GRDOM_BLT) {
				wr(reg, 0);
				wr(RING_MODE, 0);
				gpu.fake_reset = true;
			}
			if (reg == RING_MI_MODE)
				wr(reg, MODE_IDLE);
			if (reg == RING_RESET_CTL)
				wr(reg, RESET_CTL_READY);
			if (reg == FORCEWAKE_ACK_RENDER)
				wr(reg, rd(FORCEWAKE_RENDER) & 1);
			if (reg == FORCEWAKE_ACK_GT)
				wr(reg, rd(FORCEWAKE_GT) & 1);
		}
		if ((rd(reg) & mask) == want)
			return true;
		DELAY(10);
	}
	return false;
}

static void
gpu_dump(const char *why)
{
	volatile uint32_t *st = &AREF(A_LRC + PAGE_SIZE);
	unsigned int i;

	printf("arc: gpu: %s\n", why);
	printf("arc: gpu: head %#x tail %#x start %#x ctl %#x acthd %#x mode "
	    "%#x mi_mode %#x\n", rd(RING_HEAD), rd(RING_TAIL), rd(RING_START),
	    rd(RING_CTL), rd(RING_ACTHD), rd(RING_MODE), rd(RING_MI_MODE));
	printf("arc: gpu: ipeir %#x ipehr %#x instdone %#x eir %#x esr %#x "
	    "reset_ctl %#x execlist %#x %#x csb ptr %#x hws %#x\n",
	    rd(RING_IPEIR), rd(RING_IPEHR), rd(RING_INSTDONE), rd(RING_EIR),
	    rd(RING_ESR), rd(RING_RESET_CTL), rd(RING_EXECLIST_STATUS),
	    rd(RING_EXECLIST_STATUS + 4), rd(RING_CSB_PTR), rd(RING_HWS_PGA));
	printf("arc: gpu: fault %#x, address %#x %#x, rc_control %#x, "
	    "forcewake %#x %#x\n", rd(RING_FAULT_REG), rd(FAULT_TLB_DATA0),
	    rd(FAULT_TLB_DATA0 + 4), rd(RC_CONTROL), rd(FORCEWAKE_ACK_GT),
	    rd(FORCEWAKE_ACK_RENDER));
	printf("arc: gpu: fence %#x want %#x, csb write %#x, context head %#x "
	    "tail %#x\n", AREF(A_FENCE), gpu.seqno, AREF(A_HWSP + 0x2f * 4),
	    st[5], st[7]);
	printf("arc: gpu: csb");
	for (i = 0; i < 8; i++)
		printf(" %#x", AREF(A_HWSP + 0x40 + i * 4));
	printf("\n");
}

static bool
gpu_reset(void)
{
	bool ok = true;
	int i;

	wr(RING_MI_MODE, MASKED_ON(STOP_RING));
	wr(RING_MODE, MASKED_ON(GFX_PREFETCH_DISABLE));
	(void)gt_wait(RING_MI_MODE, MODE_IDLE, MODE_IDLE, 100000);
	if (rd(RING_RESET_CTL) & RESET_CTL_CAT_ERROR) {
		wr(RING_RESET_CTL, MASKED_ON(RESET_CTL_CAT_ERROR));
		ok = gt_wait(RING_RESET_CTL, RESET_CTL_CAT_ERROR, 0, 700);
	} else if (!(rd(RING_RESET_CTL) & RESET_CTL_READY)) {
		wr(RING_RESET_CTL, MASKED_ON(RESET_CTL_REQUEST));
		ok = gt_wait(RING_RESET_CTL, RESET_CTL_READY, RESET_CTL_READY,
		    700);
	}
	if (!ok)
		printf("arc: gpu: engine not ready for reset: %#x\n",
		    rd(RING_RESET_CTL));
	for (i = 0, ok = true; i < 2 && ok; i++) {	/* twice, as in Linux */
		wr(GEN6_GDRST, GRDOM_BLT);
		ok = gt_wait(GEN6_GDRST, GRDOM_BLT, 0, 2000);
	}
	DELAY(50);
	wr(RING_RESET_CTL, MASKED_OFF(RESET_CTL_REQUEST));
	return ok;
}

static void
gpu_tables(void)
{
	volatile uint64_t *pml4 = (volatile uint64_t *)&AREF(A_PML4);
	volatile uint64_t *pdp = (volatile uint64_t *)&AREF(A_PDP);
	volatile uint64_t *pd = (volatile uint64_t *)&AREF(A_PD);
	unsigned int i;

	/* Present | writable. Linux sets no local-memory bit in these. */
	pml4[(GPU_VA >> 39) & 511] = (gpu.base + A_PDP) | 3;
	pdp[(GPU_VA >> 30) & 511] = (gpu.base + A_PD) | 3;
	/* 2 MiB pages, local memory (bit 11), PAT index 3 = uncached. */
	for (i = 0; i < ARENA_BYTES / SZ_2M; i++)
		pd[((GPU_VA >> 21) & 511) + i] = (gpu.base + i * SZ_2M) |
		    3 | __BIT(7) | __BIT(11) | __BIT(3) | __BIT(4);
}

static void
gpu_context(void)
{
	/* dg2_xcs_offsets[]: registers restored from the context image. */
	static const uint16_t r1[] = { 0x244, 0x034, 0x030, 0x038, 0x03c, 0x168,
	    0x140, 0x110, 0x1c0, 0x1c4, 0x1c8, 0x180, 0x2b4, 0x120, 0x124 };
	static const uint16_t r2[] = { 0x3a8, 0x28c, 0x288, 0x284, 0x280, 0x27c,
	    0x278, 0x274, 0x270 };
	volatile uint32_t *st = &AREF(A_LRC + PAGE_SIZE);
	const uint64_t pml4 = gpu.base + A_PML4;
	unsigned int i;

	st[1] = MI_LRI(15) | MI_LRI_POSTED | MI_LRI_CS_MMIO;
	for (i = 0; i < __arraycount(r1); i++)
		st[2 + 2 * i] = BCS + r1[i];
	st[33] = MI_LRI(9) | MI_LRI_POSTED | MI_LRI_CS_MMIO;
	for (i = 0; i < __arraycount(r2); i++)
		st[34 + 2 * i] = BCS + r2[i];
	st[52] = MI_BB_END | 1;
	/* Inhibit synchronous switch; first load: nothing to restore. */
	st[3] = MASKED_ON(__BIT(3)) | MASKED_ON(__BIT(0));
	st[9] = GPU_GGTT + A_RING;
	st[11] = (RING_BYTES - PAGE_SIZE) | 1;
	st[49] = pml4 >> 32;
	st[51] = pml4 & 0xffffffff;
}

/*
 * Several units exist more than once behind one register address. A write
 * reaches all of them only while bit 31 of their steering register is set, which
 * is the hardware's default; without it, one unit gets the value and the others
 * keep the old one. So bit 31 always stays set; the rest selects which unit
 * answers a read. Intel ACM Open-Source PRM, Vol.13, "Multicast Steering and Die
 * Recovery"; the selected units: Linux intel_workarounds.c, xehp_init_mcr().
 */
static void
mcr_multicast(uint32_t steer)
{
	wr(MCR_SELECTOR, MCR_MULTICAST | steer);
	wr(MCFG_MCR_SELECTOR, MCR_MULTICAST | 2 << 24);
	wr(SF_MCR_SELECTOR, MCR_MULTICAST | 2 << 24);
	wr(GAM_MCR_SELECTOR, MCR_MULTICAST | 1 << 27);
}

/* The L3 half of dg2_mocs_table[]; Linux repeats it after an engine reset. */
static void
mocs_init(void)
{
	unsigned int i;

	wr(XEHP_LNCFCMOCS(0), 0x00d00090);
	wr(XEHP_LNCFCMOCS(1), 0x00b00050);
	for (i = 2; i < 32; i++)
		wr(XEHP_LNCFCMOCS(i), 0x00b000b0);
}

static int
gpu_init(void)
{
	size_t i;
	int err;

	memset(&gpu, 0, sizeof(gpu));
	gpu.bo = arc_bo_new(ARENA_BYTES, &pl_contig, &err);
	if (gpu.bo == NULL)
		return err < 0 ? -err : err;
	ttm_bo_reserve(gpu.bo, false, false, NULL);
	ttm_bo_pin(gpu.bo);
	ttm_bo_unreserve(gpu.bo);
	gpu.base = arc_res_offset(gpu.bo->resource, 0);
	if (gpu.base & (SZ_2M - 1))
		return EINVAL;
	gpu.va = ioremap_wc(arc.vram_pa + gpu.base, ARENA_BYTES);
	if (gpu.va == NULL)
		return ENOMEM;
	memset(__UNVOLATILE(gpu.va), 0, A_GGTT_BYTES);
	gpu.saved = kmem_alloc((A_GGTT_BYTES >> PAGE_SHIFT) * 8, KM_SLEEP);
	for (i = 0; i < A_GGTT_BYTES; i += PAGE_SIZE) {
		gpu.saved[i >> PAGE_SHIFT] = ggtt_read(GPU_GGTT + i);
		ggtt_write(GPU_GGTT + i, (gpu.base + i) | GGTT_PRESENT |
		    GGTT_LM);
	}
	ggtt_flush(GPU_GGTT);

	wr(FORCEWAKE_GT, MASKED_ON(1));
	wr(FORCEWAKE_RENDER, MASKED_ON(1));
	if (!gt_wait(FORCEWAKE_ACK_GT, 1, 1, 50000) ||
	    !gt_wait(FORCEWAKE_ACK_RENDER, 1, 1, 50000)) {
		gpu_dump("no forcewake");
		return EIO;
	}
	gpu_dump("before the reset");
	if (!gpu_reset()) {
		gpu_dump("reset failed");
		return EIO;
	}

	/* Memory types; the copy engine is only told to use uncached ones. */
	mcr_multicast(0);
	wr(XEHP_PAT(0), 3);		/* WB */
	wr(XEHP_PAT(1), 1);		/* WC */
	wr(XEHP_PAT(2), 2);		/* WT */
	wr(XEHP_PAT(3), 0);		/* UC */
	mocs_init();
	wr(RING_CMD_CCTL, 0x3fff0102);	/* MOCS 1 (uncached), read and write */

	gpu_tables();
	gpu_context();

	wr(RING_HWSTAM, ~0U);
	wr(RING_MODE, MASKED_ON(GFX_DISABLE_LEGACY));
	wr(RING_MI_MODE, MASKED_OFF(STOP_RING));
	wr(RING_HWS_PGA, GPU_GGTT + A_HWSP);
	(void)rd(RING_HWS_PGA);
	wr(RING_CSB_PTR, 0xffffU << 16 | CSB_LAST << 8 | CSB_LAST);
	(void)rd(RING_CSB_PTR);
	AREF(A_HWSP + 0x2f * 4) = CSB_LAST;
	for (i = 0; i <= CSB_LAST * 2 + 1; i++)
		AREF(A_HWSP + 0x40 + i * 4) = ~0U;
	wmb();
	(void)AREF(A_HWSP);
	return 0;
}

static void
gpu_emit(const uint32_t *c, unsigned int n)
{
	while (n--) {
		AREF(A_RING + gpu.tail) = *c++;
		gpu.tail = (gpu.tail + 4) & (RING_BYTES - 1);
	}
}

static void
gpu_begin(void)
{
	const uint32_t c[] = { MI_ARB_ON,
	    MI_FLUSH_DW4 | MI_INVALIDATE_TLB,
	    (GPU_GGTT + A_FENCE + 64) | MI_FLUSH_GGTT, 0, 0,
	    MI_LRI(1), BLIT_CCTL, 0x202 };	/* MOCS 1, both ways */

	gpu_emit(c, __arraycount(c));
}

/* Finish the request and hand the ring to the engine. */
/* End the order, all but the start. */
static void
gpu_prepare(void)
{
	volatile uint32_t *st = &AREF(A_LRC + PAGE_SIZE);
	const uint32_t c[] = { MI_FLUSH_DW4,
	    (GPU_GGTT + A_FENCE) | MI_FLUSH_GGTT, 0, ++gpu.seqno,
	    MI(0x02, 0),		/* MI_USER_INTERRUPT */
	    MI_ARB_CHECK };

	gpu_emit(c, __arraycount(c));
	while (gpu.tail & 7)
		gpu_emit(&(const uint32_t){ MI_NOOP }, 1);
	st[7] = gpu.tail;
	wmb();
	(void)st[7];			/* reach VRAM before the doorbell */
}

/* Start it. Also from an interrupt. */
static void
gpu_doorbell(void)
{
	uint32_t lo, hi;

	/* lrc_descriptor(): 64-bit addressing, privileged, valid. */
	lo = (GPU_GGTT + A_LRC) | __BIT(8) | 3 << 3 | __BIT(0);
	if (gpu.seqno == 1)
		lo |= __BIT(2);		/* force restore */
	hi = 1 << 7;			/* context id 1 (XEHP_SW_CTX_ID) */
	wr(RING_ELSQ + 8, 0);
	wr(RING_ELSQ + 12, 0);
	wr(RING_ELSQ, lo);
	wr(RING_ELSQ + 4, hi);
	wr(RING_EL_CTRL, 1);
	nanouptime(&gpu.started);
	/*
	 * Worst case for the emulated engine: it has read the shadow already
	 * and writes the pixels late, when they may be out of date.
	 */
	gpu.fake_late = 2;
	if (arc.fake && gpu.fake_snap != NULL)
		memcpy(gpu.fake_snap, gpu.sh_va, gpu.fb_bytes);
}

static void
gpu_submit(void)
{
	gpu_prepare();
	gpu_doorbell();
}

static int
gpu_run(unsigned int timeout_ms)
{
	unsigned int i;
	int e;

	gpu_submit();
	if (arc.fake) {
		gpu.fake_late = 0;
		e = fake_engine();
		if (e) {
			printf("arc: gpu: emulated engine: error %d\n", e);
			return EIO;
		}
	}
	for (i = 0; i < timeout_ms * 100; i++) {
		if (AREF(A_FENCE) == gpu.seqno)
			return 0;
		DELAY(10);
	}
	gpu_dump("timeout");
	return ETIMEDOUT;
}

static void
gpu_fill(uint32_t dst, uint32_t pitch, uint32_t x, uint32_t y, uint32_t w,
    uint32_t h, uint32_t colour)
{
	const uint64_t d = GPU_VA + dst;
	const uint32_t c[16] = { XY_FAST_COLOR | 14, 2U << 21 | (pitch - 1),
	    y << 16 | x, (y + h) << 16 | (x + w), d & 0xffffffff, d >> 32, 0,
	    colour };

	gpu_emit(c, 16);
}

static void
gpu_copy(uint32_t dst, uint32_t dx, uint32_t dy, uint32_t src, uint32_t sx,
    uint32_t sy, uint32_t pitch, uint32_t w, uint32_t h)
{
	const uint64_t d = GPU_VA + dst, s = GPU_VA + src;
	const uint32_t c[10] = { XY_FAST_COPY | 8, 3U << 24 | pitch,
	    dy << 16 | dx, (dy + h) << 16 | (dx + w), d & 0xffffffff, d >> 32,
	    sy << 16 | sx, pitch, s & 0xffffffff, s >> 32 };

	gpu_emit(c, 10);
}

static void
gpu_fini(void)
{
	bool ok = true;
	size_t i;

	if (gpu.bo == NULL)
		return;
	if (gpu.saved != NULL) {
		ok = gpu_reset();	/* the engine lets go of the arena */
		wr(RING_HWS_PGA, 0);
		(void)rd(RING_HWS_PGA);
		CHECK(ok, "final reset; arena leaked on purpose");
		wr(FORCEWAKE_RENDER, MASKED_OFF(1));
		wr(FORCEWAKE_GT, MASKED_OFF(1));
	}
	if (!ok)
		return;
	if (gpu.saved != NULL) {
		for (i = 0; i < A_GGTT_BYTES; i += PAGE_SIZE)
			ggtt_write(GPU_GGTT + i, gpu.saved[i >> PAGE_SHIFT]);
		ggtt_flush(GPU_GGTT);
		kmem_free(gpu.saved, (A_GGTT_BYTES >> PAGE_SHIFT) * 8);
	}
	if (gpu.va != NULL)
		iounmap(__UNVOLATILE(gpu.va));
	ttm_bo_reserve(gpu.bo, false, false, NULL);
	ttm_bo_unpin(gpu.bo);
	ttm_bo_unreserve(gpu.bo);
	ttm_bo_put(gpu.bo);
	gpu.bo = NULL;
	arc_wait_idle();
}

/* ---- sending the picture of X to the console --------------------------- */

#define	FB_OFF		(ARENA_BYTES + SZ_32M)	/* the screen, for the engine */
#define	FB2_OFF		(FB_OFF + SZ_64M)	/* its second buffer */
#define	SHADOW_OFF	(FB_OFF + SZ_32M)	/* RAM, read-only for the engine */
#define	SHADOW_SEGS	(SZ_32M / SZ_2M)

static bool
gpu_map_fb(uint64_t pa, void *va, size_t bytes, const bus_dma_segment_t *sh,
    void *shva)
{
	volatile uint64_t *pd = (volatile uint64_t *)&AREF(A_PD) +
	    ((GPU_VA >> 21) & 511);
	size_t i;

	if ((pa & (SZ_2M - 1)) || bytes > SZ_32M)
		return false;
	for (i = 0; i < howmany(bytes, SZ_2M); i++) {
		if (sh[i].ds_addr & (SZ_2M - 1))
			return false;
		pd[FB_OFF / SZ_2M + i] = (pa + i * SZ_2M) | 3 | __BIT(7) |
		    __BIT(11) | __BIT(3) | __BIT(4);
		/* Present, not writable, not local memory. */
		pd[SHADOW_OFF / SZ_2M + i] = sh[i].ds_addr | 1 | __BIT(7) |
		    __BIT(3) | __BIT(4);
	}
	wmb();
	(void)pd[0];
	gpu.fb_pa = pa;
	gpu.fb_va = va;
	gpu.fb_bytes = bytes;
	gpu.sh = sh;
	gpu.sh_va = shva;
	if (arc.fake)
		gpu.fake_snap = kmem_zalloc(bytes, KM_SLEEP);
	return true;
}

/* A second screen buffer. */
static bool
gpu_map_fb2(uint64_t pa, void *va)
{
	volatile uint64_t *pd = (volatile uint64_t *)&AREF(A_PD) +
	    ((GPU_VA >> 21) & 511);
	size_t i;

	if (pa & (SZ_2M - 1))
		return false;
	for (i = 0; i < howmany(gpu.fb_bytes, SZ_2M); i++)
		pd[FB2_OFF / SZ_2M + i] = (pa + i * SZ_2M) | 3 | __BIT(7) |
		    __BIT(11) | __BIT(3) | __BIT(4);
	wmb();
	(void)pd[0];
	gpu.fb2_pa = pa;
	gpu.fb2_va = va;
	return true;
}

/* 0: idle, EAGAIN: working, ETIMEDOUT: hangs. */
static int
gpu_state(void)
{
	struct timespec t;

	if (flip_waiting())
		return EBUSY;
	nanouptime(&t);
	timespecsub(&t, &gpu.started, &t);
	/* A real engine would have finished by itself after a second. */
	if (arc.fake && gpu.fake_late > 0 &&
	    (--gpu.fake_late == 0 || t.tv_sec >= 1)) {
		gpu.fake_late = 0;
		if (fake_engine() != 0)
			return ETIMEDOUT;
	}
	if (AREF(A_FENCE) == gpu.seqno)
		return flip_waiting() ? EBUSY : 0;
	return t.tv_sec >= 2 ? ETIMEDOUT : EAGAIN;
}

/* The engine is idle and the boxes were checked to lie on the screen. */
static void
gpu_send(const struct arcfb_box *b, unsigned int n, uint32_t pitch)
{
	gpu_begin();
	for (; n > 0; n--, b++)
		gpu_copy(FB_OFF, b->x, b->y, SHADOW_OFF, b->x, b->y, pitch,
		    b->w, b->h);
	gpu_submit();
}

/* ---- tests ------------------------------------------------------------- */

#define	T_W	3840U
#define	T_H	2160U
#define	T_PITCH	(T_W * 4)

static uint32_t
t_val(uint32_t i)
{
	return i * 2654435761U ^ 0x5a5a1234;
}

/* CPU reads of VRAM are slow (a few MB/s): sample, with an odd step. */
static unsigned int
t_compare(uint32_t dst, uint32_t dx, uint32_t dy, uint32_t w, uint32_t h,
    int32_t shift, uint32_t outside)
{
	unsigned int bad = 0;
	uint32_t i, x, y, want, got;

	for (i = 0; i < T_W * T_H; i += 61) {
		x = i % T_W;
		y = i / T_W;
		want = x >= dx && x < dx + w && y >= dy && y < dy + h ?
		    t_val(i - shift) : outside;
		got = AREF(dst + i * 4);
		if (got != want && bad++ < 4)
			printf("arc: gpu: at %u,%u: %#x, want %#x\n", x, y,
			    got, want);
	}
	return bad;
}

/*
 * Let the engine fetch pixels from RAM: one 2 MiB block, mapped read-only, so
 * the GPU still cannot write to system memory.
 */
static void
t_gpu_sysmem(void)
{
	volatile uint64_t *pde = (volatile uint64_t *)&AREF(A_PD) +
	    ((GPU_VA >> 21) & 511) + ARENA_BYTES / SZ_2M;
	const unsigned int n = arc.fake ? 1 : 200;
	struct timespec t0, t1;
	bus_dma_segment_t seg;
	bus_dmamap_t map;
	pcireg_t csr;
	unsigned int i, bad = 0;
	uint64_t us;
	void *va;
	int err, nseg;

	err = bus_dmamem_alloc(arc.dmat, SZ_2M, SZ_2M, 0, &seg, 1, &nseg,
	    BUS_DMA_WAITOK);
	CHECK(err == 0, "2 MiB of contiguous RAM: %d", err);
	if (err)
		return;
	err = bus_dmamem_map(arc.dmat, &seg, 1, SZ_2M, &va, BUS_DMA_WAITOK);
	if (err)
		goto free;
	err = bus_dmamap_create(arc.dmat, SZ_2M, 1, SZ_2M, 0, BUS_DMA_WAITOK,
	    &map);
	if (err)
		goto unmap;
	err = bus_dmamap_load(arc.dmat, map, va, SZ_2M, NULL,
	    BUS_DMA_WAITOK | BUS_DMA_WRITE);
	if (err)
		goto destroy;
	for (i = 0; i < SZ_2M / 4; i++)
		((uint32_t *)va)[i] = ~t_val(i);
	bus_dmamap_sync(arc.dmat, map, 0, SZ_2M, BUS_DMASYNC_PREWRITE);
	gpu.sys_va = va;
	gpu.sys_pa = map->dm_segs[0].ds_addr;

	csr = pci_conf_read(arc.pc, arc.tag, PCI_COMMAND_STATUS_REG);
	pci_conf_write(arc.pc, arc.tag, PCI_COMMAND_STATUS_REG,
	    csr | PCI_COMMAND_MASTER_ENABLE);
	/* Present, 2 MiB page, uncached; not writable, not local memory. */
	*pde = gpu.sys_pa | 1 | __BIT(7) | __BIT(3) | __BIT(4);
	wmb();
	(void)*pde;

	gpu_begin();
	for (i = 0; i < n; i++)
		gpu_copy(A_DST, 0, 0, ARENA_BYTES, 0, 0, 4096, 1024, 512);
	nanouptime(&t0);
	err = gpu_run(2000);
	nanouptime(&t1);
	timespecsub(&t1, &t0, &t1);
	us = t1.tv_sec * 1000000ULL + t1.tv_nsec / 1000;
	CHECK(err == 0, "copy from RAM: %d", err);
	for (i = 0; i < SZ_2M / 4 && err == 0; i += 7)
		bad += AREF(A_DST + i * 4) != ~t_val(i);
	CHECK(bad == 0, "copy from RAM: %u wrong pixels", bad);
	printf("arc: gpu: from RAM at %#jx: %u MiB in %ju us, %ju MB/s\n",
	    (uintmax_t)gpu.sys_pa, n * 2, (uintmax_t)us,
	    (uintmax_t)((uint64_t)n * SZ_2M / MAX(us, 1)));

	/* Stop the engine before the memory goes away. */
	if (err != 0 && !gpu_reset()) {
		CHECK(false, "no reset; 2 MiB of RAM leaked on purpose");
		return;
	}
	*pde = 0;
	wmb();
	(void)*pde;
	if (err == 0) {			/* let it forget the translation */
		gpu_begin();
		err = gpu_run(1000);
		CHECK(err == 0, "TLB flush: %d", err);
	}
	pci_conf_write(arc.pc, arc.tag, PCI_COMMAND_STATUS_REG, csr);
	gpu.sys_va = NULL;
	bus_dmamap_unload(arc.dmat, map);
destroy:
	bus_dmamap_destroy(arc.dmat, map);
unmap:
	bus_dmamem_unmap(arc.dmat, va, SZ_2M);
free:
	bus_dmamem_free(arc.dmat, &seg, 1);
	CHECK(err == 0, "copy from RAM: %d", err);
}

static void
t_gpu(void)
{
	const uint32_t s[] = { MI_STORE_DW_GGTT, GPU_GGTT + A_FENCE + 128, 0,
	    0x600df00d };
	struct timespec t0, t1;
	uint64_t us;
	uint32_t i;
	int err;

	err = gpu_init();
	CHECK(err == 0, "start of the copy engine: %d", err);
	if (err)
		goto out;

	gpu_begin();
	gpu_emit(s, 4);
	err = gpu_run(1000);
	CHECK(err == 0, "first command: %d", err);
	CHECK(AREF(A_FENCE + 128) == 0x600df00d, "%#x", AREF(A_FENCE + 128));
	if (err)
		goto out;
	printf("arc: gpu: the copy engine runs commands\n");
	gpu_dump("after the first command");

	for (i = 0; i < T_W * T_H; i++)
		AREF(A_SRC + i * 4) = t_val(i);
	for (i = 0; i < SZ_64K; i += 4)
		AREF(A_GUARD + i) = 0x77777777;

	gpu_begin();
	gpu_fill(A_DST, T_PITCH, 0, 0, T_W, T_H, 0x11223344);
	err = gpu_run(1000);
	CHECK(err == 0, "fill: %d", err);
	if (err)
		goto out;
	i = t_compare(A_DST, 0, 0, 0, 0, 0, 0x11223344);
	CHECK(i == 0, "fill: %u wrong pixels", i);

	/* Part of the picture, to another place; the rest must stay. */
	gpu_begin();
	gpu_copy(A_DST, 1001, 503, A_SRC, 17, 9, T_PITCH, 1501, 1203);
	err = gpu_run(1000);
	CHECK(err == 0, "copy: %d", err);
	if (err)
		goto out;
	i = t_compare(A_DST, 1001, 503, 1501, 1203, (503 - 9) * T_W + 1001 - 17,
	    0x11223344);
	CHECK(i == 0, "partial copy: %u wrong pixels", i);

	/* Everything, several times, for the speed. */
	gpu_begin();
	for (i = 0; i < (arc.fake ? 1 : 64); i++)
		gpu_copy(A_DST, 0, 0, A_SRC, 0, 0, T_PITCH, T_W, T_H);
	nanouptime(&t0);
	err = gpu_run(5000);
	nanouptime(&t1);
	CHECK(err == 0, "full copy: %d", err);
	if (err)
		goto out;
	timespecsub(&t1, &t0, &t1);
	us = t1.tv_sec * 1000000ULL + t1.tv_nsec / 1000;
	printf("arc: gpu: copied %u MiB in %ju us: %ju MB/s\n",
	    i * T_PITCH * T_H >> 20, (uintmax_t)us,
	    (uintmax_t)((uint64_t)i * T_PITCH * T_H / MAX(us, 1)));
	i = t_compare(A_DST, 0, 0, T_W, T_H, 0, 0);
	CHECK(i == 0, "full copy: %u wrong pixels", i);

	/* Many small requests: the ring wraps, the context is reloaded. */
	nanouptime(&t0);
	for (i = 0; i < 1000 && err == 0; i++) {
		gpu_begin();
		gpu_fill(A_DST, T_PITCH, i, i, 16, 1, i);
		err = gpu_run(1000);
	}
	nanouptime(&t1);
	timespecsub(&t1, &t0, &t1);
	printf("arc: gpu: small request %ju us on average\n", (uintmax_t)
	    ((t1.tv_sec * 1000000ULL + t1.tv_nsec / 1000) / 1000));
	CHECK(err == 0, "small request %u: %d", i, err);
	for (i = 0; i < 1000 && err == 0; i += 7)
		CHECK(AREF(A_DST + i * T_PITCH + (i + 15) * 4) == i,
		    "small request %u", i);
	for (i = 0; i < SZ_64K; i += 4)
		if (AREF(A_GUARD + i) != 0x77777777)
			break;
	CHECK(i == SZ_64K, "memory after the target changed at %#x", i);
	if (err == 0)
		printf("arc: gpu: %u requests completed\n", gpu.seqno);
	if (err == 0)
		t_gpu_sysmem();
out:
	gpu_fini();
}

/*
 * The copy engine draws on the visible screen, at the native resolution. A
 * picture drawn by the CPU and its copy made by the GPU must give the same pipe
 * CRC. Then a double-buffered animation, one frame per refresh.
 */
static void
t_gpu_show(unsigned int p, unsigned int hold)
{
	const uint32_t w = (rd(TRANS_HTOTAL(p)) & 0xffff) + 1;
	const uint32_t h = (rd(TRANS_VTOTAL(p)) & 0xffff) + 1;
	const uint32_t surf = rd(PLANE_SURF(p));
	const uint32_t bufs[3] = { A_GUARD, A_SRC, A_DST }; /* CPU's, 2 GPU's */
	const uint32_t bytes = 3 * SZ_32M;
	struct picture pic = { .w = w, .h = h, .stride = roundup(w * 4, 64) };
	uint32_t slot[3], c[3], crc_fw, crc_fw2, crc_end, st, f0, f1, i, n, x, y;
	unsigned int late = 0;
	uint64_t *saved = NULL;
	struct arc_mode fw, nat;
	bool ok = true;
	int err;

	if (!native_mode(p, w, h, pic.stride, bytes, &fw, &nat))
		return;
	if ((uint64_t)pic.stride * h > SZ_32M || w < 1600 || h < 1200) {
		CHECK(false, "picture size %ux%u not handled", w, h);
		return;
	}
	err = gpu_init();
	CHECK(err == 0, "start of the copy engine: %d", err);
	if (err)
		goto out;
	saved = kmem_alloc((bytes >> PAGE_SHIFT) * 8, KM_SLEEP);
	for (i = 0; i < bytes >> PAGE_SHIFT; i++) {
		x = ARC_GGTT_SLOT + i * PAGE_SIZE;
		saved[i] = ggtt_read(x);
		ggtt_write(x, (gpu.base + bufs[i / (SZ_32M >> PAGE_SHIFT)] +
		    (i % (SZ_32M >> PAGE_SHIFT)) * PAGE_SIZE) | GGTT_PRESENT |
		    GGTT_LM);
	}
	ggtt_flush(ARC_GGTT_SLOT);
	for (i = 0; i < 3; i++)
		slot[i] = ARC_GGTT_SLOT + i * SZ_32M;

	pattern_cb(__UNVOLATILE(&AREF(A_GUARD)), &pic);
	wmb();
	(void)AREF(A_GUARD);
	gpu_begin();
	for (i = 1; i < 3; i++)
		gpu_copy(bufs[i], 0, 0, A_GUARD, 0, 0, pic.stride, w, h);
	err = gpu_run(1000);
	CHECK(err == 0, "copies: %d", err);
	if (err)
		goto unmap;

	/* No console output until the firmware's mode is back. */
	ok &= pipe_crc(p, &crc_fw);
	ok &= mode_set(p, &nat, slot[0]);
	if (!arc.fake)
		wr(PIPESTATUS(p), PIPE_UNDERRUN);
	ok &= pipe_crc(p, &c[0]);
	for (i = 1; i < 3; i++) {
		ok &= flip(p, slot[i]);
		ok &= pipe_crc(p, &c[i]);
	}

	/* A moving piece of the picture; slot 2 is on the screen now. */
	n = arc.fake ? 20 : hold * 60;
	f0 = rd(PIPE_FRMCOUNT(p));
	for (i = 0; i < n && err == 0; i++) {
		const uint32_t b = 1 + (i & 1);

		x = (i * 12) % (2 * (w - 800));
		y = (i * 7) % (2 * (h - 600));
		x = x < w - 800 ? x : 2 * (w - 800) - x;
		y = y < h - 600 ? y : 2 * (h - 600) - y;
		gpu_begin();
		gpu_fill(bufs[b], pic.stride, 0, 0, w, h, 0xff102040);
		gpu_copy(bufs[b], x, y, A_GUARD, 0, 0, pic.stride, 800, 600);
		err = gpu_run(1000);
		f1 = rd(PIPE_FRMCOUNT(p));
		wr(PLANE_SURF(p), slot[b]);
		ok &= wait_frames(p, 1);
		if (rd(PLANE_SURFLIVE(p)) != slot[b])
			ok &= wait_frames(p, 1);
		if (rd(PIPE_FRMCOUNT(p)) - f1 != 1)
			late++;
	}
	f1 = rd(PIPE_FRMCOUNT(p));

	/* The GPU repairs the buffer that is on the screen. */
	if (err == 0) {
		gpu_begin();
		gpu_copy(bufs[1 + ((n - 1) & 1)], 0, 0, A_GUARD, 0, 0,
		    pic.stride, w, h);
		err = gpu_run(1000);
	}
	ok &= pipe_crc(p, &crc_end);
	st = rd(PIPESTATUS(p));
	ok &= mode_set(p, &fw, surf);
	ok &= pipe_crc(p, &crc_fw2);

	printf("arc: gpu: on screen %ux%u: CPU picture %#x, GPU copies %#x %#x, "
	    "after the animation %#x\n", w, h, c[0], c[1], c[2], crc_end);
	printf("arc: gpu: %u frames drawn in %u refreshes, %u late, pipe status "
	    "%#x, firmware %#x then %#x\n", n, f1 - f0, late, st, crc_fw,
	    crc_fw2);
	CHECK(err == 0, "animation: %d", err);
	CHECK(ok, "a flip or a CRC went wrong");
	CHECK(c[0] != crc_fw && c[1] == c[0] && c[2] == c[0],
	    "the GPU's copy looks different");
	CHECK(crc_end == c[0], "picture after the animation");
	CHECK(f1 - f0 <= n + n / 20 + 1, "%u refreshes for %u frames", f1 - f0,
	    n);
	CHECK((st & PIPE_UNDERRUN) == 0, "display FIFO underrun: %#x", st);
	CHECK(crc_fw == crc_fw2, "firmware mode not restored");
unmap:
	for (i = 0; i < bytes >> PAGE_SHIFT; i++)
		ggtt_write(ARC_GGTT_SLOT + i * PAGE_SIZE, saved[i]);
	ggtt_flush(ARC_GGTT_SLOT);
	kmem_free(saved, (bytes >> PAGE_SHIFT) * 8);
out:
	gpu_fini();
}
