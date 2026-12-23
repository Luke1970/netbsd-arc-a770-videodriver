/*
 * arc_lx_netbsd.c - Intel Arc A770 (DG2) under NetBSD, first driver steps.
 *
 * On load: find the card, manage all of its VRAM with i915's TTM buddy manager,
 * test that, report the display state left by the firmware and, with
 * "modload -b display=true", show buffers of our own on the running display;
 * adding "-b native=true" also drops the firmware's upscaling and shows one at
 * the monitor's full resolution. Everything is put back on unload
 * or failure; modload(8) fails with EIO if any check fails.
 *
 * On a QEMU ivshmem-plain device the registers are emulated by arc_fake_*(): a
 * "vblank" latches PLANE_SURF and computes the pipe CRC by walking the GGTT.
 *
 * Register sources: Linux 6.6 drivers/gpu/drm/i915 (file named at each group).
 */
#include <sys/cdefs.h>
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/atomic.h>
#include <sys/bus.h>
#include <sys/device.h>
#include <sys/kmem.h>
#include <sys/module.h>
#include <sys/proc.h>
#include <sys/sysctl.h>

#include <uvm/uvm_extern.h>

#include <dev/pci/pcireg.h>
#include <dev/pci/pcivar.h>
#include <dev/wscons/wsconsio.h>
#include <dev/wscons/wsdisplayvar.h>
#include <dev/wscons/wsksymdef.h>
#include <dev/wscons/wseventvar.h>
#include <dev/wscons/wsmuxvar.h>
#include <dev/rasops/rasops.h>
#include <dev/wscons/wsdisplay_vconsvar.h>
#include <dev/wsfb/genfbvar.h>
#include <prop/proplib.h>

#include <linux/io.h>
#include <linux/io-mapping.h>
#include <linux/iosys-map.h>
#include <linux/sizes.h>
#include <linux/slab.h>

#include <drm/drm_buddy.h>
#include <drm/drm_cache.h>
#include <drm/drm_vma_manager.h>
#include <drm/ttm/ttm_bo.h>
#include <drm/ttm/ttm_device.h>
#include <drm/ttm/ttm_kmap_iter.h>
#include <drm/ttm/ttm_placement.h>
#include <drm/ttm/ttm_range_manager.h>
#include <drm/ttm/ttm_tt.h>

#include "i915_ttm_buddy_manager.h"

int	drm_buddy_module_init(void);
void	drm_buddy_module_exit(void);

/* ---- registers --------------------------------------------------------- */

/* i915_reg.h, gt/intel_gt_regs.h */
#define	GU_CNTL			0x101010
#define	 LMEM_INIT		__BIT(7)
#define	XEHP_TILE0_ADDR_RANGE	0x4900
#define	XEHP_FLAT_CCS_BASE	0x4910
#define	FORCEWAKE_GT		0xa188
#define	FORCEWAKE_ACK_GT	0x130044
#define	GEN12_DSMBASE		0x1080c0
#define	GFX_FLSH_CNTL		0x101008
/* gt/intel_gtt.h, gt/intel_ggtt.c: the upper half of BAR 0 holds the PTEs. */
#define	GGTT_PTES		0x800000
#define	GGTT_NPTE		(0x800000 / 8)
#define	GGTT_PRESENT		__BIT(0)
#define	GGTT_LM			__BIT(1)
#define	GGTT_ADDR		__BITS(45, 12)
#define	SNB_GMCH_CTRL		0x50
/* i915_reg.h; pipes are 0x1000 apart. */
#define	PIPE(p, r)		((p) * 0x1000 + (r))
#define	PIPESRC(p)		PIPE(p, 0x6001c)
#define	PIPE_CRC_CTL(p)		PIPE(p, 0x60050)
#define	 CRC_ENABLE_DMUX	(__BIT(31) | __SHIFTIN(4, __BITS(30, 28)))
#define	PIPE_CRC_RES_1(p)	PIPE(p, 0x60064)
#define	TRANS_DDI_FUNC_CTL(p)	PIPE(p, 0x60400)
#define	TRANSCONF(p)		PIPE(p, 0x70008)
#define	 TRANSCONF_STATE	__BIT(30)
#define	PIPE_FRMCOUNT(p)	PIPE(p, 0x70040)
#define	PLANE_CTL(p)		PIPE(p, 0x70180)
#define	 PLANE_CTL_ENABLE	__BIT(31)
#define	 PLANE_CTL_FORMAT	__BITS(27, 23)
#define	 PLANE_CTL_FORMAT_8888	8
#define	 PLANE_CTL_TILED	__BITS(12, 10)
#define	PLANE_STRIDE(p)		PIPE(p, 0x70188)	/* linear: 64 bytes */
#define	PLANE_SIZE(p)		PIPE(p, 0x70190)
#define	PLANE_SURF(p)		PIPE(p, 0x7019c)
#define	PLANE_OFFSET(p)		PIPE(p, 0x701a4)
#define	PLANE_SURFLIVE(p)	PIPE(p, 0x701ac)
#define	HSW_PWR_WELL_CTL2	0x45404
#define	TRANS_HTOTAL(p)		PIPE(p, 0x60000)	/* active - 1 in 15:0 */
#define	TRANS_VTOTAL(p)		PIPE(p, 0x6000c)
#define	PS_WIN_POS(p)		PIPE(p, 0x68170)	/* pipe scaler 1 */
#define	PS_WIN_SZ(p)		PIPE(p, 0x68174)	/* arms the scaler */
#define	PS_CTRL(p)		PIPE(p, 0x68180)
#define	 PS_SCALER_EN		__BIT(31)
#define	PIPESTATUS(p)		PIPE(p, 0x70058)	/* write 1 to clear */
#define	 PIPE_UNDERRUN		(__BIT(31) | __BITS(28, 26))
#define	PLANE_POS(p)		PIPE(p, 0x7018c)
#define	PLANE_WM0(p)		PIPE(p, 0x70240)
#define	 PLANE_WM_BLOCKS	__BITS(11, 0)
#define	 PLANE_WM_LINES_1	(1 << 14)

#define	ARC_MMIO_SIZE		0x1000000
#define	ARC_LOW_RESERVED	SZ_64M	/* the firmware's framebuffer */
#define	ARC_GGTT_SLOT		0x40000000UL	/* where our buffers go */

struct arc_softc {
	bus_space_tag_t	memt;
	bus_dma_tag_t	dmat;
	pci_chipset_tag_t pc;
	pcitag_t	tag;
	volatile uint8_t *mmio;
	bool		fake;
	struct pci_attach_args pa;
	bus_addr_t	vram_pa;	/* BAR 2 */
	bus_size_t	bar_size;
	uint64_t	vram_size;	/* usable */
	struct io_mapping iomap;
	struct ttm_device bdev;
	struct drm_vma_offset_manager vma;
	bool		have_ttm, have_tt, have_vram, no_evict;
	volatile unsigned int live;
	unsigned int	checks, fails;
};
static struct arc_softc arc;

#define	CHECK(c, fmt, ...) do {						\
	arc.checks++;							\
	if (!(c)) {							\
		if (arc.fails++ < 30)					\
			printf("arc: FAIL %s:%d: %s: " fmt "\n",	\
			    __func__, __LINE__, #c, ##__VA_ARGS__);	\
	}								\
} while (0)

static uint32_t
rd(uint32_t r)
{
	return *(volatile uint32_t *)(arc.mmio + r);
}

static void
wr(uint32_t r, uint32_t v)
{
	*(volatile uint32_t *)(arc.mmio + r) = v;
}

/* ---- emulated registers for KVM ---------------------------------------- */

/* What the emulated firmware shows; option fakehd: a 1920x1080 monitor. */
static bool fakehd;
#define	FAKE_W	(fakehd ? 1920U : 1024)
#define	FAKE_H	(fakehd ? 1080U : 768)
#define	FAKE_SURF 0xfc000000U	/* where the Arc's firmware puts it */

static void
arc_fake_init(void)
{
	volatile uint64_t *pte;
	uint32_t *fb;
	unsigned int i;

	wr(GU_CNTL, LMEM_INIT);
	wr(FORCEWAKE_ACK_GT, 1);
	wr(XEHP_TILE0_ADDR_RANGE, 0x80001001);		/* as on the real card */
	wr(XEHP_FLAT_CCS_BASE, 0x3fa0011);
	wr(GEN12_DSMBASE, 0xfb800000);
	wr(GEN12_DSMBASE + 4, 3);
	wr(TRANSCONF(0), __BIT(31) | TRANSCONF_STATE);
	wr(PIPESRC(0), ((FAKE_W - 1) << 16) | (FAKE_H - 1));
	wr(TRANS_HTOTAL(0), 0x0f9f0eff);	/* 3840x2160, as on the Arc */
	wr(TRANS_VTOTAL(0), 0x08ad086f);
	wr(PS_CTRL(0), PS_SCALER_EN);
	wr(PS_WIN_SZ(0), 0x0f000870);
	if (fakehd) {				/* no scaling needed */
		wr(TRANS_HTOTAL(0), 0x0897077f);
		wr(TRANS_VTOTAL(0), 0x04640437);
		wr(PS_CTRL(0), 0);
		wr(PS_WIN_SZ(0), 0);
	}
	wr(PLANE_WM0(0), 0x80004020);
	wr(PLANE_CTL(0), PLANE_CTL_ENABLE |
	    __SHIFTIN(PLANE_CTL_FORMAT_8888, PLANE_CTL_FORMAT));
	wr(PLANE_STRIDE(0), FAKE_W * 4 / 64);
	wr(PLANE_SIZE(0), ((FAKE_H - 1) << 16) | (FAKE_W - 1));
	wr(PLANE_SURF(0), FAKE_SURF);
	wr(PLANE_SURFLIVE(0), FAKE_SURF);
	pte = (volatile uint64_t *)(arc.mmio + GGTT_PTES) +
	    FAKE_SURF / PAGE_SIZE;
	for (i = 0; i < FAKE_W * FAKE_H * 4 / 4096; i++)
		pte[i] = ((uint64_t)i << 12) | GGTT_PRESENT | GGTT_LM;
	fb = ioremap_wc(arc.vram_pa, FAKE_W * FAKE_H * 4);
	for (i = 0; i < FAKE_W * FAKE_H; i++)
		fb[i] = i * 7;
	iounmap(fb);
}

static void
arc_fake_vblank(unsigned int p)
{
	volatile uint64_t *pte = (volatile uint64_t *)(arc.mmio + GGTT_PTES);
	uint32_t surf = rd(PLANE_SURF(p)), crc = 0x1234, row, i;
	const uint32_t stride = rd(PLANE_STRIDE(p)) * 64;
	const uint32_t size = rd(PLANE_SIZE(p)), src = rd(PIPESRC(p));
	const uint32_t h = (size >> 16) + 1;

	wr(PLANE_SURFLIVE(p), surf);
	wr(PIPE_FRMCOUNT(p), rd(PIPE_FRMCOUNT(p)) + 1);
	if (rd(PIPE_CRC_CTL(p)) != CRC_ENABLE_DMUX)
		return;
	/* Without the scaler the source must fill the active area exactly. */
	if (src != ((size & 0xffff) << 16 | size >> 16) ||
	    (!(rd(PS_CTRL(p)) & PS_SCALER_EN) &&
	    ((src >> 16) != (rd(TRANS_HTOTAL(p)) & 0xffff) ||
	    (src & 0xffff) != (rd(TRANS_VTOTAL(p)) & 0xffff))))
		wr(PIPESTATUS(p), PIPE_UNDERRUN);
	for (row = 0; row < h * stride; row += PAGE_SIZE) {
		uint64_t e = pte[(surf + row) / PAGE_SIZE];
		uint32_t *m;

		if ((e & (GGTT_PRESENT | GGTT_LM)) !=
		    (GGTT_PRESENT | GGTT_LM)) {
			crc = 0xdead;
			break;
		}
		m = io_mapping_map_local_wc(&arc.iomap, e & GGTT_ADDR);
		for (i = 0; i < PAGE_SIZE / 4 && row + i * 4 < h * stride; i++)
			crc = (crc ^ m[i]) * 0x01000193 + 1;	/* FNV-like */
		io_mapping_unmap_local(m);
	}
	wr(PIPE_CRC_RES_1(p), crc);
}

/* ---- TTM driver -------------------------------------------------------- */

static const struct ttm_place pl_sys = { .mem_type = TTM_PL_SYSTEM };
static const struct ttm_place pl_tt = { .mem_type = TTM_PL_TT };
static const struct ttm_place pl_vram = { .mem_type = TTM_PL_VRAM };
static const struct ttm_place pl_contig = { .mem_type = TTM_PL_VRAM,
    .flags = TTM_PL_FLAG_CONTIGUOUS };

static struct ttm_placement
mkpl(const struct ttm_place *p)
{
	return (struct ttm_placement){ .num_placement = 1, .placement = p,
	    .num_busy_placement = 1, .busy_placement = p };
}

/* VRAM offset of a page of a resource, which may consist of many blocks. */
static uint64_t
arc_res_offset(struct ttm_resource *res, pgoff_t i)
{
	struct i915_ttm_buddy_resource *br = to_ttm_buddy_resource(res);
	uint64_t off = (uint64_t)i << PAGE_SHIFT;
	struct drm_buddy_block *b;

	list_for_each_entry(b, &br->blocks, link) {
		uint64_t sz = drm_buddy_block_size(br->mm, b);

		if (off < sz)
			return drm_buddy_block_offset(b) + off;
		off -= sz;
	}
	panic("%s: page %lu outside resource", __func__, (u_long)i);
}

struct arc_kmap_iter {
	struct ttm_kmap_iter base;
	struct ttm_resource *res;
};

static void
arc_iter_map(struct ttm_kmap_iter *it, struct iosys_map *map, pgoff_t i)
{
	struct arc_kmap_iter *ai = container_of(it, struct arc_kmap_iter, base);

	iosys_map_set_vaddr_iomem(map, io_mapping_map_local_wc(&arc.iomap,
	    arc_res_offset(ai->res, i)));
}

static void
arc_iter_unmap(struct ttm_kmap_iter *it, struct iosys_map *map)
{
	io_mapping_unmap_local(map->vaddr_iomem);
}

static const struct ttm_kmap_iter_ops arc_iter_ops = {
	.map_local = arc_iter_map,
	.unmap_local = arc_iter_unmap,
};

static struct ttm_tt *
arc_tt_create(struct ttm_buffer_object *bo, uint32_t flags)
{
	struct ttm_tt *tt = kzalloc(sizeof(*tt), GFP_KERNEL);

	if (tt != NULL && ttm_tt_init(tt, bo, flags, ttm_cached, 0) != 0) {
		kfree(tt);
		tt = NULL;
	}
	return tt;
}

static void
arc_tt_destroy(struct ttm_device *bdev, struct ttm_tt *tt)
{
	ttm_tt_fini(tt);
	kfree(tt);
}

static void
arc_evict_flags(struct ttm_buffer_object *bo, struct ttm_placement *pl)
{
	*pl = mkpl(&pl_sys);
}

static bool
arc_eviction_valuable(struct ttm_buffer_object *bo,
    const struct ttm_place *place)
{
	return !arc.no_evict && ttm_bo_eviction_valuable(bo, place);
}

static struct ttm_kmap_iter *
arc_iter_init(struct arc_kmap_iter *ai, struct ttm_kmap_iter_tt *ti,
    struct ttm_buffer_object *bo, struct ttm_resource *res)
{
	if (res->mem_type != TTM_PL_VRAM)
		return ttm_kmap_iter_tt_init(ti, bo->ttm);
	ai->base.ops = &arc_iter_ops;
	ai->res = res;
	return &ai->base;
}

/* CPU copies for now; the blitter needs a working GT. */
static int
arc_move(struct ttm_buffer_object *bo, bool evict,
    struct ttm_operation_ctx *ctx, struct ttm_resource *new_mem,
    struct ttm_place *hop)
{
	struct ttm_resource *old = bo->resource;
	struct ttm_kmap_iter_tt st, dt;
	struct arc_kmap_iter sa, da;
	struct ttm_kmap_iter *src, *dst;
	bool clear;
	int ret;

	if (old == NULL || (old->mem_type == TTM_PL_SYSTEM && bo->ttm == NULL)) {
		ttm_bo_move_null(bo, new_mem);
		return 0;
	}
	ret = ttm_bo_wait_ctx(bo, ctx);
	if (ret)
		return ret;
	if (old->mem_type != TTM_PL_VRAM && new_mem->mem_type != TTM_PL_VRAM) {
		ttm_bo_move_null(bo, new_mem);
		return 0;
	}
	clear = old->mem_type != TTM_PL_VRAM && !ttm_tt_is_populated(bo->ttm);
	if (!clear || (bo->ttm->page_flags & TTM_TT_FLAG_ZERO_ALLOC)) {
		if (new_mem->mem_type != TTM_PL_VRAM ||
		    old->mem_type != TTM_PL_VRAM) {
			ret = ttm_tt_populate(bo->bdev, bo->ttm, ctx);
			if (ret)
				return ret;
		}
		dst = arc_iter_init(&da, &dt, bo, new_mem);
		src = arc_iter_init(&sa, &st, bo, old);
		ttm_move_memcpy(clear, PFN_UP(new_mem->size), dst, src);
		wmb();
	}
	ttm_bo_move_sync_cleanup(bo, new_mem);
	return 0;
}

/* Only contiguous resources can be mapped in one piece. */
static int
arc_io_reserve(struct ttm_device *bdev, struct ttm_resource *mem)
{
	struct i915_ttm_buddy_resource *br;

	if (mem->mem_type != TTM_PL_VRAM)
		return 0;
	br = to_ttm_buddy_resource(mem);
	if (!list_is_singular(&br->blocks) &&
	    !(mem->placement & TTM_PL_FLAG_CONTIGUOUS))
		return -EINVAL;
	mem->bus.addr = NULL;
	mem->bus.offset = arc.vram_pa + arc_res_offset(mem, 0);
	mem->bus.is_iomem = true;
	mem->bus.caching = ttm_write_combined;
	return 0;
}

static const struct ttm_device_funcs arc_ttm_funcs = {
	.ttm_tt_create = arc_tt_create,
	.ttm_tt_destroy = arc_tt_destroy,
	.eviction_valuable = arc_eviction_valuable,
	.evict_flags = arc_evict_flags,
	.move = arc_move,
	.io_mem_reserve = arc_io_reserve,
};

static void
arc_bo_destroy(struct ttm_buffer_object *bo)
{
	dma_resv_fini(&bo->base._resv);
	kfree(bo);
	atomic_dec_uint(&arc.live);
}

static struct ttm_buffer_object *
arc_bo_new(size_t size, const struct ttm_place *p, int *errp)
{
	struct ttm_buffer_object *bo = kzalloc(sizeof(*bo), GFP_KERNEL);
	struct ttm_placement pl = mkpl(p);

	bo->base.size = size;
	dma_resv_init(&bo->base._resv);
	drm_vma_node_reset(&bo->base.vma_node);
	atomic_inc_uint(&arc.live);
	*errp = ttm_bo_init_validate(&arc.bdev, bo, ttm_bo_type_kernel, &pl, 0,
	    false, NULL, NULL, arc_bo_destroy);
	return *errp ? NULL : bo;
}

static int
arc_bo_move(struct ttm_buffer_object *bo, const struct ttm_place *p)
{
	struct ttm_operation_ctx ctx = { false, false };
	struct ttm_placement pl = mkpl(p);
	int ret;

	ret = ttm_bo_reserve(bo, false, false, NULL);
	if (ret == 0) {
		ret = ttm_bo_validate(bo, &pl, &ctx);
		ttm_bo_unreserve(bo);
	}
	return ret;
}

/* Maps a BO for the CPU, runs fn on it, unmaps. */
static int
arc_bo_access(struct ttm_buffer_object *bo, void (*fn)(void *, void *),
    void *arg)
{
	struct iosys_map map;
	int ret;

	ret = ttm_bo_reserve(bo, false, false, NULL);
	if (ret)
		return ret;
	iosys_map_clear(&map);
	ret = ttm_bo_vmap(bo, &map);
	if (ret == 0) {
		(*fn)(map.is_iomem ? map.vaddr_iomem : map.vaddr, arg);
		wmb();
		ttm_bo_vunmap(bo, &map);
	}
	ttm_bo_unreserve(bo);
	return ret;
}

static void
arc_wait_idle(void)
{
	int i;

	for (i = 0; i < 300 && arc.live != 0; i++)
		kpause("arcidle", false, mstohz(10), NULL);
	CHECK(arc.live == 0, "%u BOs left", arc.live);
}

/* ---- VRAM tests -------------------------------------------------------- */

/*
 * Hand out all VRAM in 64 MiB buffers and tag both ends of each. If address
 * bits were lost anywhere, two buffers would share a tag.
 */
static void
t_vram_all(void)
{
	const size_t sz = SZ_64M;
	struct ttm_buffer_object **bos;
	unsigned int i, n, bad = 0;
	uint64_t avail, vis;
	int err;

	bos = kmem_zalloc(512 * sizeof(*bos), KM_SLEEP);
	arc.no_evict = true;
	for (n = 0; n < 512; n++) {
		bos[n] = arc_bo_new(sz, &pl_contig, &err);
		if (bos[n] == NULL)
			break;
	}
	i915_ttm_buddy_man_avail(ttm_manager_type(&arc.bdev, TTM_PL_VRAM),
	    &avail, &vis);
	printf("arc: %u buffers of 64 MiB, %ju MiB left over\n", n,
	    (uintmax_t)(avail >> (20 - PAGE_SHIFT)));
	CHECK(err == -ENOMEM || err == -ENOSPC, "err %d", err);
	CHECK(n >= (arc.vram_size - ARC_LOW_RESERVED) / sz - 2, "only %u", n);
	for (i = 0; i < 2 * n; i++) {
		uint64_t o = arc_res_offset(bos[i / 2]->resource,
		    i & 1 ? sz / PAGE_SIZE - 1 : 0);
		volatile uint32_t *m = io_mapping_map_local_wc(&arc.iomap, o);

		CHECK(o >= ARC_LOW_RESERVED && o < arc.vram_size, "%#jx",
		    (uintmax_t)o);
		m[5] = 0xa7c00000 + i;
		wmb();
		io_mapping_unmap_local(__UNVOLATILE(m));
	}
	for (i = 0; i < 2 * n; i++) {
		volatile uint32_t *m = io_mapping_map_local_wc(&arc.iomap,
		    arc_res_offset(bos[i / 2]->resource,
		    i & 1 ? sz / PAGE_SIZE - 1 : 0));

		bad += m[5] != 0xa7c00000 + i;
		io_mapping_unmap_local(__UNVOLATILE(m));
	}
	CHECK(bad == 0, "%u of %u tags wrong", bad, 2 * n);
	for (i = 0; i < n; i++)
		ttm_bo_put(bos[i]);
	arc.no_evict = false;
	kmem_free(bos, 512 * sizeof(*bos));
	arc_wait_idle();
}

static void
fill_cb(void *va, void *arg)
{
	uint32_t *p = va, i;

	for (i = 0; i < SZ_1M / 4; i++)
		p[i] = i * 2654435761u;
}

static void
verify_cb(void *va, void *arg)
{
	uint32_t *p = va, i;

	for (i = 0; i < SZ_1M / 4; i++)
		*(unsigned int *)arg += p[i] != i * 2654435761u;
}

/* A buffer scattered over many blocks must survive a round trip. */
static void
t_vram_fragmented(void)
{
	static const struct ttm_place win = { .mem_type = TTM_PL_VRAM,
	    .fpfn = SZ_128M >> PAGE_SHIFT,
	    .lpfn = (SZ_128M + SZ_4M) >> PAGE_SHIFT };
	struct ttm_buffer_object *small[64], *bo;
	struct i915_ttm_buddy_resource *br;
	struct drm_buddy_block *b;
	unsigned int i, blocks = 0, bad = 0;
	int err;

	arc.no_evict = true;
	for (i = 0; i < 64; i++) {
		small[i] = arc_bo_new(SZ_64K, &win, &err);
		CHECK(small[i] != NULL, "small %u: %d", i, err);
	}
	for (i = 0; i < 64; i += 2) {
		if (small[i])
			ttm_bo_put(small[i]);
		small[i] = NULL;
	}
	bo = arc_bo_new(SZ_1M, &pl_tt, &err);
	CHECK(bo != NULL, "%d", err);
	if (bo != NULL) {
		err = arc_bo_access(bo, fill_cb, NULL);
		CHECK(err == 0, "%d", err);
		err = arc_bo_move(bo, &win);
		CHECK(err == 0, "to VRAM: %d", err);
		if (err == 0) {
			br = to_ttm_buddy_resource(bo->resource);
			list_for_each_entry(b, &br->blocks, link)
				blocks++;
			CHECK(blocks == 16, "%u blocks", blocks);
		}
		err = arc_bo_move(bo, &pl_tt);
		CHECK(err == 0, "to memory: %d", err);
		err = arc_bo_access(bo, verify_cb, &bad);
		CHECK(err == 0 && bad == 0, "err %d, %u bad words", err, bad);
		ttm_bo_put(bo);
	}
	for (i = 1; i < 64; i += 2)
		if (small[i])
			ttm_bo_put(small[i]);
	arc.no_evict = false;
	arc_wait_idle();
}

/* ---- display ----------------------------------------------------------- */

static uint64_t
ggtt_read(uint32_t off)
{
	return *(volatile uint64_t *)(arc.mmio + GGTT_PTES +
	    (off >> PAGE_SHIFT) * 8);
}

/* 64-bit uncached writes only, see ggtt_probe_common() in intel_ggtt.c. */
static void
ggtt_write(uint32_t off, uint64_t pte)
{
	*(volatile uint64_t *)(arc.mmio + GGTT_PTES +
	    (off >> PAGE_SHIFT) * 8) = pte;
}

static void
ggtt_flush(uint32_t off)
{
	(void)ggtt_read(off);
	wr(GFX_FLSH_CNTL, 1);
	(void)rd(GFX_FLSH_CNTL);
}

static bool
wait_frames(unsigned int p, unsigned int n)
{
	uint32_t start = rd(PIPE_FRMCOUNT(p));
	unsigned int i;

	for (i = 0; i < 3000; i++) {
		if (arc.fake)
			arc_fake_vblank(p);
		if (rd(PIPE_FRMCOUNT(p)) - start >= n)
			return true;
		DELAY(100);
	}
	return false;
}

/* Checksum of the picture leaving the pipe; display/intel_pipe_crc.c. */
static bool
pipe_crc(unsigned int p, uint32_t *crc)
{
	uint32_t again;
	bool ok;

	wr(PIPE_CRC_CTL(p), CRC_ENABLE_DMUX);
	ok = wait_frames(p, 4);
	*crc = rd(PIPE_CRC_RES_1(p));
	ok = ok && wait_frames(p, 2);
	again = rd(PIPE_CRC_RES_1(p));
	wr(PIPE_CRC_CTL(p), 0);
	return ok && again == *crc;
}

static int
report_display(void)
{
	unsigned int p;
	int active = -1;

	printf("arc: power wells %#x\n", rd(HSW_PWR_WELL_CTL2));
	for (p = 0; p < 4; p++) {
		uint32_t conf = rd(TRANSCONF(p)), src = rd(PIPESRC(p));
		uint32_t surf = rd(PLANE_SURF(p));

		printf("arc: pipe %c: conf %#x ddi %#x src %ux%u plane %#x "
		    "stride %#x size %#x surf %#x live %#x off %#x frame %u\n",
		    'A' + p, conf, rd(TRANS_DDI_FUNC_CTL(p)),
		    (src >> 16) + 1, (src & 0xffff) + 1, rd(PLANE_CTL(p)),
		    rd(PLANE_STRIDE(p)), rd(PLANE_SIZE(p)), surf,
		    rd(PLANE_SURFLIVE(p)), rd(PLANE_OFFSET(p)),
		    rd(PIPE_FRMCOUNT(p)));
		if (!(conf & TRANSCONF_STATE) || conf == 0xffffffff ||
		    !(rd(PLANE_CTL(p)) & PLANE_CTL_ENABLE))
			continue;
		printf("arc: pipe %c: first PTE %#jx\n", 'A' + p,
		    (uintmax_t)ggtt_read(surf));
		if (active < 0)
			active = p;
	}
	return active;
}

/*
 * The firmware's buffer must lie in the part of VRAM that is never handed out,
 * otherwise the VRAM tests would scribble over the running console.
 */
static bool
firmware_fb_reserved(unsigned int p)
{
	const uint32_t surf = rd(PLANE_SURF(p));
	const uint32_t len = ((rd(PLANE_SIZE(p)) >> 16) + 1) *
	    rd(PLANE_STRIDE(p)) * 64;
	uint32_t off;

	if (len == 0 || len > ARC_LOW_RESERVED)
		return false;
	for (off = 0; off < len; off += PAGE_SIZE) {
		uint64_t e = ggtt_read((surf & ~0xfffU) + off);

		if ((e & GGTT_PRESENT) && (e & GGTT_LM) &&
		    (e & GGTT_ADDR) >= ARC_LOW_RESERVED)
			return false;
	}
	return true;
}

/*
 * Raw state of everything that decides the resolution, for working out how to
 * go from the firmware's scaled mode to the native one. i915_reg.h names:
 * TRANS_H/VTOTAL.., DATA_M/N, PS_* (pipe scaler), PLANE_WM_*, PLANE_BUF_CFG,
 * CDCLK_*, DBUF_CTL_*, WM_LINETIME.
 */
static void
dump_mode(unsigned int p)
{
	static const struct { const char *name; uint32_t first, last; bool pipe; }
	r[] = {
		{ "timing", 0x60000, 0x6002c, true },
		{ "link", 0x60030, 0x6004c, true },
		{ "dp_tp/ddi", 0x60540, 0x60544, true },
		{ "scaler1", 0x68160, 0x68194, true },
		{ "scaler2", 0x68260, 0x68294, true },
		{ "pipe", 0x70000, 0x70044, true },
		{ "cursor", 0x70080, 0x7008c, true },
		{ "cur wm", 0x70140, 0x7017c, true },
		{ "plane1", 0x70180, 0x701cc, true },
		{ "plane1 wm", 0x70240, 0x7027c, true },
		{ "linetime", 0x45270, 0x45270, false },
		{ "cdclk", 0x46000, 0x46008, false },
		{ "cdclk pll", 0x46070, 0x46070, false },
		{ "dssm", 0x51004, 0x51004, false },
		{ "dbuf1", 0x45008, 0x45008, false },
		{ "dbuf2", 0x44fe8, 0x44fe8, false },
		{ "dbuf3", 0x44300, 0x44304, false },
		{ "mbus", 0x4438c, 0x4438c, false },
	};
	unsigned int i;
	uint32_t a;

	for (i = 0; i < __arraycount(r); i++) {
		printf("arc: %s:", r[i].name);
		for (a = r[i].first; a <= r[i].last; a += 4) {
			uint32_t reg = r[i].pipe ? PIPE(p, a) : a;

			if ((a - r[i].first) % 32 == 0)
				printf("%s %05x:", a == r[i].first ? "" :
				    "\narc:  ", reg);
			printf(" %x", rd(reg));
		}
		printf("\n");
	}
}

struct picture {
	uint32_t w, h, stride;
	uint32_t surf;		/* source for copy_cb */
};

/* The firmware's picture, page by page through its GGTT mapping. */
static void
copy_cb(void *va, void *arg)
{
	const struct picture *pic = arg;
	struct iosys_map src, dst;
	uint32_t off;

	for (off = 0; off < pic->h * pic->stride; off += PAGE_SIZE) {
		void *m = io_mapping_map_local_wc(&arc.iomap,
		    ggtt_read(pic->surf + off) & GGTT_ADDR);

		iosys_map_set_vaddr_iomem(&src, m);
		iosys_map_set_vaddr_iomem(&dst, (char *)va + off);
		drm_memcpy_from_wc(&dst, &src, PAGE_SIZE);
		io_mapping_unmap_local(m);
	}
}

/* Colour bars, a grey ramp and a white frame. */
static void
pattern_cb(void *va, void *arg)
{
	static const uint32_t bars[8] = { 0xffffff, 0xffff00, 0x00ffff,
	    0x00ff00, 0xff00ff, 0xff0000, 0x0000ff, 0x000000 };
	const struct picture *pic = arg;
	uint32_t x, y, c, *row;

	for (y = 0; y < pic->h; y++) {
		row = (uint32_t *)((char *)va + y * pic->stride);
		for (x = 0; x < pic->w; x++) {
			if (x < 8 || y < 8 || x >= pic->w - 8 || y >= pic->h - 8)
				c = 0xffffff;
			else if (y < pic->h * 3 / 4)
				c = bars[x * 8 / pic->w];
			else
				c = (x * 256 / pic->w) * 0x010101;
			/* Single-pixel checkerboards: grey if anything scales. */
			if (x >= 64 && x < 192 && y >= 64 && y < 192)
				c = (x ^ y) & 1 ? 0xffffff : 0;
			row[x] = 0xff000000 | c;
		}
	}
}

static bool
flip(unsigned int p, uint32_t surf)
{
	wr(PLANE_SURF(p), surf);	/* latched at the next vblank */
	return wait_frames(p, 2) && rd(PLANE_SURFLIVE(p)) == surf;
}

static void
t_display(unsigned int p, unsigned int hold)
{
	const uint32_t ctl = rd(PLANE_CTL(p)), surf = rd(PLANE_SURF(p));
	const uint32_t size = rd(PLANE_SIZE(p));
	struct ttm_buffer_object *bo[2] = { NULL, NULL };
	uint32_t slot[2], c[4] = { 0, 0, 0, 0 };
	bool s[4], f[3];
	struct picture pic;
	uint64_t *saved = NULL;
	size_t bytes = 0, i, k;
	int err;

	pic.w = (size & 0xffff) + 1;
	pic.h = (size >> 16) + 1;
	pic.stride = rd(PLANE_STRIDE(p)) * 64;
	pic.surf = surf;
	if ((ctl & PLANE_CTL_TILED) != 0 || rd(PLANE_OFFSET(p)) != 0 ||
	    __SHIFTOUT(ctl, PLANE_CTL_FORMAT) != PLANE_CTL_FORMAT_8888 ||
	    (surf & (PAGE_SIZE - 1)) != 0 || pic.stride < pic.w * 4 ||
	    pic.w > 8192 || pic.h > 8192) {
		CHECK(false, "unsupported firmware plane setup, left alone");
		return;
	}
	bytes = roundup(pic.stride * pic.h, SZ_1M);
	if (surf < ARC_GGTT_SLOT + 2 * bytes && surf + bytes > ARC_GGTT_SLOT) {
		CHECK(false, "GGTT slot in use");
		return;
	}
	for (i = 0; i < bytes >> PAGE_SHIFT; i++) {
		if ((i << PAGE_SHIFT) >= pic.stride * pic.h)
			break;
		if ((ggtt_read(surf + (i << PAGE_SHIFT)) &
		    (GGTT_PRESENT | GGTT_LM)) != (GGTT_PRESENT | GGTT_LM)) {
			CHECK(false, "framebuffer page %zu is not in VRAM", i);
			return;
		}
	}
	for (k = 0; k < 2; k++) {
		slot[k] = ARC_GGTT_SLOT + k * bytes;
		bo[k] = arc_bo_new(bytes, &pl_contig, &err);
		CHECK(bo[k] != NULL, "%zu bytes: %d", bytes, err);
		if (bo[k] == NULL)
			goto out;
		ttm_bo_reserve(bo[k], false, false, NULL);
		ttm_bo_pin(bo[k]);
		ttm_bo_unreserve(bo[k]);
	}
	err = arc_bo_access(bo[1], pattern_cb, &pic);
	CHECK(err == 0, "pattern: %d", err);
	if (err)
		goto out;

	saved = kmem_alloc(2 * bytes / PAGE_SIZE * 8, KM_SLEEP);
	for (i = 0; i < 2 * bytes / PAGE_SIZE; i++) {
		k = i / (bytes / PAGE_SIZE);
		saved[i] = ggtt_read(slot[0] + i * PAGE_SIZE);
		ggtt_write(slot[0] + i * PAGE_SIZE,
		    arc_res_offset(bo[k]->resource, i % (bytes / PAGE_SIZE)) |
		    GGTT_PRESENT | GGTT_LM);
	}
	ggtt_flush(slot[0]);
	for (i = 0; i < 2 * bytes / PAGE_SIZE; i++) {
		k = i / (bytes / PAGE_SIZE);
		if ((ggtt_read(slot[0] + i * PAGE_SIZE) & GGTT_ADDR) !=
		    arc_res_offset(bo[k]->resource, i % (bytes / PAGE_SIZE)))
			break;
	}
	CHECK(i == 2 * bytes / PAGE_SIZE, "GGTT entry %zu reads back wrong", i);

	/*
	 * No console output from here until the firmware's picture is back:
	 * it would change that picture.
	 */
	err = arc_bo_access(bo[0], copy_cb, &pic);
	s[0] = pipe_crc(p, &c[0]);
	f[0] = flip(p, slot[0]);
	s[1] = pipe_crc(p, &c[1]);
	f[1] = flip(p, slot[1]);
	s[2] = pipe_crc(p, &c[2]);
	for (i = 0; i < hold * 10; i++)
		kpause("arcshow", false, mstohz(100), NULL);
	f[2] = flip(p, surf);
	s[3] = pipe_crc(p, &c[3]);

	for (i = 0; i < 2 * bytes / PAGE_SIZE; i++)
		ggtt_write(slot[0] + i * PAGE_SIZE, saved[i]);
	ggtt_flush(slot[0]);

	printf("arc: pipe %c %ux%u stride %u: CRC firmware %#x, our copy %#x, "
	    "our pattern %#x, firmware again %#x\n", 'A' + p, pic.w, pic.h,
	    pic.stride, c[0], c[1], c[2], c[3]);
	CHECK(err == 0, "copy: %d", err);
	CHECK(f[0] && f[1] && f[2], "flips %d %d %d", f[0], f[1], f[2]);
	CHECK(s[0] && s[1] && s[2] && s[3], "CRC unstable: %d %d %d %d", s[0],
	    s[1], s[2], s[3]);
	CHECK(c[0] == c[1], "a copy of the picture must look the same");
	CHECK(c[2] != c[0], "the pattern must look different");
	CHECK(c[3] == c[0], "firmware picture not restored");
out:
	if (saved != NULL)
		kmem_free(saved, 2 * bytes / PAGE_SIZE * 8);
	for (k = 0; k < 2; k++) {
		if (bo[k] == NULL)
			continue;
		ttm_bo_reserve(bo[k], false, false, NULL);
		ttm_bo_unpin(bo[k]);
		ttm_bo_unreserve(bo[k]);
		ttm_bo_put(bo[k]);
	}
	arc_wait_idle();
}

/* ---- native resolution ------------------------------------------------- */

struct arc_mode {
	uint32_t pipesrc, stride, size, ps_ctrl, ps_pos, ps_sz, wm0;
};

static void
mode_read(unsigned int p, struct arc_mode *m)
{
	m->pipesrc = rd(PIPESRC(p));
	m->stride = rd(PLANE_STRIDE(p));
	m->size = rd(PLANE_SIZE(p));
	m->ps_ctrl = rd(PS_CTRL(p));
	m->ps_pos = rd(PS_WIN_POS(p));
	m->ps_sz = rd(PS_WIN_SZ(p));
	m->wm0 = rd(PLANE_WM0(p));
}

/*
 * Change source size and scaling without touching the link or the timing. All
 * these registers are double-buffered and latched together at the next vblank;
 * starting right after one leaves a whole frame to write them. Order as in
 * skl_detach_scaler() and icl_plane_update_noarm/arm().
 */
static bool
mode_set(unsigned int p, const struct arc_mode *m, uint32_t surf)
{
	bool ok;

	kpreempt_disable();
	ok = wait_frames(p, 1);
	wr(PS_CTRL(p), m->ps_ctrl);
	wr(PS_WIN_POS(p), m->ps_pos);
	wr(PS_WIN_SZ(p), m->ps_sz);
	wr(PIPESRC(p), m->pipesrc);
	wr(PLANE_STRIDE(p), m->stride);
	wr(PLANE_POS(p), 0);
	wr(PLANE_SIZE(p), m->size);
	wr(PLANE_WM0(p), m->wm0);
	wr(PLANE_SURF(p), surf);
	kpreempt_enable();
	return wait_frames(p, 2) && ok && rd(PLANE_SURFLIVE(p)) == surf;
}

/* A pinned, contiguous VRAM buffer with a GGTT mapping. */
struct arc_fb {
	struct ttm_buffer_object *bo;
	uint32_t	slot;
	size_t		npages;
	uint64_t	*saved;
};

static int
fb_create(struct arc_fb *fb, size_t bytes, uint32_t slot)
{
	size_t i;
	int err;

	memset(fb, 0, sizeof(*fb));
	fb->bo = arc_bo_new(bytes, &pl_contig, &err);
	if (fb->bo == NULL)
		return err;
	ttm_bo_reserve(fb->bo, false, false, NULL);
	ttm_bo_pin(fb->bo);
	ttm_bo_unreserve(fb->bo);
	fb->slot = slot;
	fb->npages = bytes >> PAGE_SHIFT;
	fb->saved = kmem_alloc(fb->npages * 8, KM_SLEEP);
	for (i = 0; i < fb->npages; i++) {
		fb->saved[i] = ggtt_read(slot + i * PAGE_SIZE);
		ggtt_write(slot + i * PAGE_SIZE,
		    arc_res_offset(fb->bo->resource, i) | GGTT_PRESENT |
		    GGTT_LM);
	}
	ggtt_flush(slot);
	return 0;
}

static void
fb_destroy(struct arc_fb *fb)
{
	size_t i;

	if (fb->bo == NULL)
		return;
	for (i = 0; i < fb->npages; i++)
		ggtt_write(fb->slot + i * PAGE_SIZE, fb->saved[i]);
	ggtt_flush(fb->slot);
	kmem_free(fb->saved, fb->npages * 8);
	ttm_bo_reserve(fb->bo, false, false, NULL);
	ttm_bo_unpin(fb->bo);
	ttm_bo_unreserve(fb->bo);
	ttm_bo_put(fb->bo);
}

static void
fb_invert_pixel(struct arc_fb *fb, const struct picture *pic, uint32_t x,
    uint32_t y)
{
	const uint32_t off = y * pic->stride + x * 4;
	volatile uint32_t *m = io_mapping_map_local_wc(&arc.iomap,
	    arc_res_offset(fb->bo->resource, off >> PAGE_SHIFT));

	m[(off & (PAGE_SIZE - 1)) / 4] ^= 0xffffff;
	wmb();
	(void)m[(off & (PAGE_SIZE - 1)) / 4];
	io_mapping_unmap_local(__UNVOLATILE(m));
}

/*
 * Read the firmware's mode and derive the same mode without the scaler for a
 * linear buffer. "slot_bytes" of GGTT from ARC_GGTT_SLOT must be free.
 */
static bool
native_mode(unsigned int p, uint32_t w, uint32_t h, uint32_t stride,
    size_t slot_bytes, struct arc_mode *fw, struct arc_mode *nat)
{
	const uint32_t surf = rd(PLANE_SURF(p));
	uint32_t blk;

	mode_read(p, fw);
	printf("arc: pipe %c: output is %ux%u, picture %ux%u, scaler %s\n",
	    'A' + p, w, h, (fw->pipesrc >> 16) + 1, (fw->pipesrc & 0xffff) + 1,
	    fw->ps_ctrl & PS_SCALER_EN ? "on" : "off");
	/* Scaled up to the whole screen, or fitting as it is. */
	if ((fw->ps_ctrl & PS_SCALER_EN ?
	    fw->ps_pos != 0 || fw->ps_sz != (w << 16 | h) :
	    fw->pipesrc != ((w - 1) << 16 | (h - 1))) ||
	    w > 5120 || h > 2880 ||
	    slot_bytes > SZ_128M ||
	    (surf < ARC_GGTT_SLOT + slot_bytes && surf + SZ_64M > ARC_GGTT_SLOT)) {
		CHECK(false, "not a full-screen mode, left alone");
		return false;
	}
	*nat = (struct arc_mode){ .pipesrc = (w - 1) << 16 | (h - 1),
	    .stride = stride / 64, .size = (h - 1) << 16 | (w - 1),
	    .wm0 = fw->wm0 };
	/*
	 * skl_compute_plane_wm() for a linear buffer at level 0: at least the
	 * 512-byte blocks of one line plus one. At 4K60 that is 31; the DG2
	 * latency of 3 us needs less.
	 */
	blk = howmany(stride, 512) + 1;
	if (__SHIFTOUT(fw->wm0, PLANE_WM_BLOCKS) < blk)
		nat->wm0 = __BIT(31) | PLANE_WM_LINES_1 | blk;
	return true;
}

/*
 * The firmware drives the monitor at its native timing and scales a small
 * picture up. Show a buffer of the native size without the scaler, and prove
 * with the pipe CRC that every corner of it is really scanned out.
 */
static void
t_native(unsigned int p, unsigned int hold)
{
	const uint32_t w = (rd(TRANS_HTOTAL(p)) & 0xffff) + 1;
	const uint32_t h = (rd(TRANS_VTOTAL(p)) & 0xffff) + 1;
	const uint32_t surf = rd(PLANE_SURF(p));
	struct picture pic = { .w = w, .h = h,
	    .stride = roundup(w * 4, 64) };
	const uint32_t px[4][2] = { { 0, 0 }, { w - 1, 0 }, { 0, h - 1 },
	    { w - 1, h - 1 } };
	const size_t bytes = roundup((size_t)pic.stride * h, SZ_1M);
	uint32_t c0 = 0, c1 = 0, c2 = 0, c3 = 0, cx[4][2] = { { 0 } }, st0, st;
	bool ok_set, ok_flip, ok_back, stable = true;
	struct arc_mode fw, nat;
	struct arc_fb fb[2];
	unsigned int i;
	int err;

	if (!native_mode(p, w, h, pic.stride, 2 * bytes, &fw, &nat))
		return;

	memset(fb, 0, sizeof(fb));
	for (i = 0; i < 2; i++) {
		err = fb_create(&fb[i], bytes, ARC_GGTT_SLOT + i * bytes);
		if (err == 0)
			err = arc_bo_access(fb[i].bo, pattern_cb, &pic);
		CHECK(err == 0, "buffer %u: %d", i, err);
		if (err)
			goto out;
	}

	/* No console output until the firmware's mode is back. */
	stable &= pipe_crc(p, &c0);
	wr(PIPESTATUS(p), arc.fake ? 0 : PIPE_UNDERRUN);
	ok_set = mode_set(p, &nat, fb[0].slot);
	st0 = rd(PIPESTATUS(p));	/* the switch itself may cost a frame */
	if (!arc.fake)
		wr(PIPESTATUS(p), PIPE_UNDERRUN);
	stable &= pipe_crc(p, &c1);
	ok_flip = flip(p, fb[1].slot);
	stable &= pipe_crc(p, &c2);
	for (i = 0; i < 4; i++) {
		fb_invert_pixel(&fb[1], &pic, px[i][0], px[i][1]);
		stable &= pipe_crc(p, &cx[i][0]);
		fb_invert_pixel(&fb[1], &pic, px[i][0], px[i][1]);
		stable &= pipe_crc(p, &cx[i][1]);
	}
	for (i = 0; i < hold * 10; i++)
		kpause("arcshow", false, mstohz(100), NULL);
	st = rd(PIPESTATUS(p));
	ok_back = mode_set(p, &fw, surf);
	stable &= pipe_crc(p, &c3);

	printf("arc: native %ux%u: CRC %#x, second buffer %#x, corners changed "
	    "%#x %#x %#x %#x, pipe status %#x then %#x, firmware %#x before, %#x "
	    "after\n", w, h, c1, c2, cx[0][0], cx[1][0], cx[2][0], cx[3][0],
	    st0, st, c0, c3);
	CHECK(ok_set && ok_flip && ok_back, "%d %d %d", ok_set, ok_flip,
	    ok_back);
	CHECK(stable, "CRC unstable");
	CHECK((st & PIPE_UNDERRUN) == 0, "display FIFO underrun: %#x", st);
	CHECK(c1 != c0 && c1 == c2, "same picture, different CRC");
	for (i = 0; i < 4; i++) {
		CHECK(cx[i][0] != c1, "pixel %u,%u is not shown", px[i][0],
		    px[i][1]);
		CHECK(cx[i][1] == c1, "pixel %u,%u not restored", px[i][0],
		    px[i][1]);
	}
	CHECK(c3 == c0, "firmware mode not restored");
out:
	fb_destroy(&fb[0]);
	fb_destroy(&fb[1]);
	arc_wait_idle();
}

#include "arcfbio_netbsd.h"
#include "arc_gpu_netbsd.h"
#include "arc_vbl_netbsd.h"
#include "arc_rcs_netbsd.h"
#include "arc_sched_netbsd.h"
#include "arc_gem_netbsd.h"

/* ---- text console at the native resolution --------------------------- */

/*
 * arcfb: a pseudo-device carrying a genfb(4) text display on a pinned VRAM
 * buffer. The firmware's genfb0 at pci cannot detach, so this becomes a second
 * wsdisplay. genfb has no detach and vcons keeps a drawing thread, so once
 * attached it stays until reboot and the module refuses to unload.
 */
static struct {
	bool		active;
	unsigned int	pipe;
	struct arc_fb	fb, fb2;
	struct arc_mode	fw, nat;
	uint32_t	fw_surf, w, h, stride;
	int		sysctl_crc, sysctl_status;	/* node identity only */
	int		headless;	/* no monitor, for tests in a VM */
	bus_addr_t	pa;
	void		*va, *va2;	/* va2: emulated card only */
	kmutex_t	crc_lock, gpu_lock;
	bool		gpu;		/* copy engine usable */
	bus_dma_segment_t sh[SHADOW_SEGS], shdma[SHADOW_SEGS];
	int		nsh;
	void		*shva;
	struct sysctllog *log;
} con;

static const struct cfiattrdata arcfb_wsattr = {
	"wsemuldisplaydev", 2, { { "console", "-1", -1 }, { "kbdmux", "1", 1 } }
};
static const struct cfiattrdata *const arcfb_attrs[] = { &arcfb_wsattr, NULL };
static CFDRIVER_DECL(arcfb, DV_DULL, arcfb_attrs);

/* The engine hangs: X and the console go on without it. */
static void
arcfb_gpu_off(void)
{
	gpu_dump("console copy hangs, engine switched off");
	con.gpu = false;
	(void)gpu_reset();
	flip_home();
}

static int
arcfb_send(const struct arcfb_send *c)
{
	struct arcfb_box b[ARCFB_MAXBOX];
	uint32_t i;
	int err;

	if (!con.gpu)
		return ENODEV;
	if (c->n > ARCFB_MAXBOX || (c->flags & ~ARCFB_VSYNC))
		return EINVAL;
	if (c->n > 0 && (err = copyin(c->box, b, c->n * sizeof(b[0]))) != 0)
		return err;
	for (i = 0; i < c->n; i++)
		if (b[i].w == 0 || b[i].h == 0 || b[i].x + b[i].w > con.w ||
		    b[i].y + b[i].h > con.h)
			return EINVAL;
	mutex_enter(&con.gpu_lock);
	err = con.gpu ? gpu_state() : ENODEV;
	if (err == ETIMEDOUT)
		arcfb_gpu_off();
	if (err == 0 && c->n > 0) {
		if ((c->flags & ARCFB_VSYNC) && flip_ready())
			flip_send(b, c->n, con.stride);
		else {
			flip_home();
			gpu_send(b, c->n, con.stride);
		}
	}
	mutex_exit(&con.gpu_lock);
	return err;
}

/* Before the text console draws again, the last order must be finished. */
static void
arcfb_wait(void)
{
	int err = EAGAIN;

	mutex_enter(&con.gpu_lock);
	while (con.gpu && ((err = gpu_state()) == EAGAIN || err == EBUSY))
		DELAY(10);
	if (con.gpu && err != 0)
		arcfb_gpu_off();
	mutex_exit(&con.gpu_lock);
}

/* The shadow: 2 MiB blocks, so that the engine can use large pages. */
static bool
arcfb_shadow(size_t bytes)
{
	bus_dmamap_t map;
	int i, n;

	if (bytes > SZ_32M)
		return false;
	for (i = 0; i < howmany(bytes, SZ_2M); i++)
		if (bus_dmamem_alloc(arc.dmat, SZ_2M, SZ_2M, 0, &con.sh[i], 1,
		    &n, BUS_DMA_WAITOK) != 0)
			goto fail;
	n = i;
	if (bus_dmamem_map(arc.dmat, con.sh, n, n * SZ_2M, &con.shva,
	    BUS_DMA_WAITOK) != 0)
		goto fail;
	memset(con.shva, 0, n * SZ_2M);
	/* The addresses for the card; the map stays loaded for good. */
	if (bus_dmamap_create(arc.dmat, n * SZ_2M, n, SZ_2M, SZ_2M,
	    BUS_DMA_WAITOK, &map) != 0 ||
	    bus_dmamap_load(arc.dmat, map, con.shva, n * SZ_2M, NULL,
	    BUS_DMA_WAITOK | BUS_DMA_WRITE) != 0 || map->dm_nsegs != n) {
		printf("arc: gpu: shadow not usable for DMA\n");
		return false;		/* a small leak, once */
	}
	for (i = 0; i < n; i++)
		con.shdma[i] = map->dm_segs[i];
	con.nsh = n;
	pci_conf_write(arc.pc, arc.tag, PCI_COMMAND_STATUS_REG,
	    pci_conf_read(arc.pc, arc.tag, PCI_COMMAND_STATUS_REG) |
	    PCI_COMMAND_MASTER_ENABLE);
	return true;
fail:
	while (--i >= 0)
		bus_dmamem_free(arc.dmat, &con.sh[i], 1);
	return false;
}

static int
arcfb_ioctl(void *v, void *vs, u_long cmd, void *data, int flag, struct lwp *l)
{
	if (cmd == WSDISPLAYIO_GTYPE) {
		*(u_int *)data = WSDISPLAY_TYPE_PCIMISC;
		return 0;
	}
	if (cmd == ARCFBIO_SEND)
		return arcfb_send(data);
	if (cmd == WSDISPLAYIO_SMODE) {
		arcfb_wait();
		flip_home();
	}
	return EPASSTHROUGH;
}

static paddr_t
arcfb_mmap(void *v, void *vs, off_t off, int prot)
{
	if (off >= ARCFB_SHADOW_OFF &&
	    off < ARCFB_SHADOW_OFF + (off_t)con.nsh * SZ_2M)
		return bus_dmamem_mmap(arc.dmat, con.sh, con.nsh,
		    off - ARCFB_SHADOW_OFF, prot, BUS_DMA_WAITOK);
	if (off < 0 || off >= (off_t)con.stride * con.h)
		return -1;
	return bus_space_mmap(arc.memt, con.pa, off, prot,
	    BUS_SPACE_MAP_LINEAR | BUS_SPACE_MAP_PREFETCHABLE);
}

static int
arcfb_match(device_t parent, cfdata_t cf, void *aux)
{
	return 1;
}

static void
arcfb_attach(device_t parent, device_t self, void *aux)
{
	struct genfb_softc *sc = device_private(self);
	prop_dictionary_t d = device_properties(self);
	struct genfb_ops ops = {
		.genfb_ioctl = arcfb_ioctl, .genfb_mmap = arcfb_mmap };

	aprint_normal_dev(self, "Intel Arc, %ux%u\n", con.w, con.h);
	sc->sc_dev = self;
	prop_dictionary_set_uint32(d, "width", con.w);
	prop_dictionary_set_uint32(d, "height", con.h);
	prop_dictionary_set_uint32(d, "depth", 32);
	prop_dictionary_set_uint32(d, "linebytes", con.stride);
	prop_dictionary_set_uint64(d, "address", con.pa);
	prop_dictionary_set_uint64(d, "virtual_address", (uintptr_t)con.va);
	/* Reading VRAM runs at a few MB/s: scroll in a copy in RAM. */
	prop_dictionary_set_bool(d, "enable_shadowfb", true);
	prop_dictionary_set_bool(d, "is_console", false);
	genfb_init(sc);
	if (sc->sc_width == 0 || genfb_attach(sc, &ops) != 0)
		aprint_error_dev(self, "genfb attach failed\n");
}

CFATTACH_DECL_NEW(arcfb, sizeof(struct genfb_softc), arcfb_match, arcfb_attach,
    NULL, NULL);
static struct cfdata arcfb_cf = {
	.cf_name = "arcfb", .cf_atname = "arcfb", .cf_unit = 0,
	.cf_fstate = FSTATE_STAR,
};

/* hw.arc.crc, hw.arc.pipestatus: what the display really scans out. */
static int
con_sysctl(SYSCTLFN_ARGS)
{
	struct sysctlnode node = *rnode;
	bool want_crc = rnode->sysctl_data == &con.sysctl_crc;
	uint32_t v = 0;
	bool ok = true;

	if (arc.fake)		/* a real engine finishes by itself */
		arcfb_wait();
	mutex_enter(&con.crc_lock);
	if (want_crc)
		ok = pipe_crc(con.pipe, &v);
	else
		v = rd(PIPESTATUS(con.pipe));
	mutex_exit(&con.crc_lock);
	if (!ok)
		return EAGAIN;		/* picture changed while measuring */
	node.sysctl_data = &v;
	return sysctl_lookup(SYSCTLFN_CALL(&node));
}

/* hw.arc.gpufreq: the clock of the GPU now, in MHz. */
static int
freq_sysctl(SYSCTLFN_ARGS)
{
	struct sysctlnode node = *rnode;
	int v = arc.fake ? 0 : freq_now();

	node.sysctl_data = &v;
	return sysctl_lookup(SYSCTLFN_CALL(&node));
}

/*
 * Give the keyboards to our screen. wsdisplay_common_attach() (sys/dev/wscons/
 * wsdisplay.c) made mux 1 point to it, but keyboards that already serve another
 * display refuse to move, and the console keyboard always does
 * (wskbd_set_display() in wskbd.c). Nobody can see the old screen any more.
 */
static void
con_take_keyboards(void)
{
	struct wsmux_softc *mux = wsmux_getmux(1);
	struct wsevsrc *me;
	int s, n = 0;

	if (mux == NULL || mux->sc_base.me_dispdv == NULL)
		return;
	s = spltty();
	TAILQ_FOREACH(me, &mux->sc_cld, me_next)
		if (me->me_ops->type == WSMUX_KBD && me->me_dispdv != NULL) {
			me->me_dispdv = mux->sc_base.me_dispdv;
			n++;
		}
	splx(s);
	printf("arc: %d keyboard(s) moved to %s\n", n,
	    device_xname(mux->sc_base.me_dispdv));
}

/* Emulated card: do flips show exactly what is in the shadow? */
static void
con_flip_test(void)
{
	static const struct arcfb_box b[] = { { 0, 0, 64, 64 },
	    { 100, 50, 300, 20 }, { 90, 60, 40, 40 }, { 1000, 1000, 8, 1 } };
	uint32_t *sh = con.shva, x, y;
	unsigned int i, k;
	int err;

	for (i = 0; i < 9; i++) {
		const struct arcfb_box *c = &b[i % __arraycount(b)];

		for (y = c->y; y < c->y + c->h; y++)
			for (x = c->x; x < c->x + c->w; x++)
				sh[y * (con.stride / 4) + x] = i << 20 | y << 8 | x;
		if (i == 6) {		/* as if X stopped, others drew */
			static const struct arcfb_box r = { 700, 300, 50, 50 };

			flip_home();
			for (y = r.y; y < r.y + r.h; y++)
				for (x = r.x; x < r.x + r.w; x++)
					sh[y * (con.stride / 4) + x] = 0xabcdef;
			arcfb_wait();
			mutex_enter(&con.gpu_lock);
			gpu_send(&r, 1, con.stride);
			mutex_exit(&con.gpu_lock);
			arcfb_wait();
		}
		mutex_enter(&con.gpu_lock);
		for (k = 0; k < 100 && (err = gpu_state()) != 0; k++)
			kpause("arcflip", false, 1, NULL);
		CHECK(err == 0, "flip %u: before: %d", i, err);
		if (err == 0)
			flip_send(c, 1, con.stride);
		for (k = 0; k < 100 && (err = gpu_state()) != 0; k++)
			kpause("arcflip", false, 1, NULL);
		mutex_exit(&con.gpu_lock);
		CHECK(err == 0, "flip %u: %d", i, err);
		CHECK(rd(PLANE_SURFLIVE(con.pipe)) == vbl.surf[vbl.front],
		    "flip %u: not shown", i);
		CHECK(memcmp(vbl.front ? con.va2 : con.va, sh,
		    con.stride * con.h) == 0, "flip %u: buffer %u differs", i,
		    vbl.front);
	}
	CHECK(vbl.n_forced == 0, "%ju flips not confirmed",
	    (uintmax_t)vbl.n_forced);
	arcfb_wait();
	flip_home();
	memset(sh, 0, con.stride * con.h);
}

/* A second screen buffer. Without it, or a vblank interrupt, pictures tear. */
static void
con_flip_init(unsigned int p, bool headless, size_t bytes)
{
	uint64_t pa;

	if (!con.gpu)
		return;
	if (fb_create(&con.fb2, bytes, ARC_GGTT_SLOT + SZ_64M) != 0) {
		printf("arc: no memory for a second screen buffer\n");
		return;
	}
	pa = arc_res_offset(con.fb2.bo->resource, 0);
	if (arc.fake) {
		con.va2 = __UNVOLATILE(ioremap_wc(arc.vram_pa + pa, bytes));
		if (con.va2 == NULL)
			return;
		memset(con.va2, 0, bytes);
	}
	if (!gpu_map_fb2(pa, con.va2))
		return;
	flip_init(con.fb.slot, con.fb2.slot, con.w, con.h, !headless);
	if (arc.fake)
		con_flip_test();
}

static int
arc_console(unsigned int p, bool headless)
{
	const struct sysctlnode *top;
	size_t bytes;
	int err;

	con.pipe = p;
	con.headless = headless;
	if (headless) {
		con.w = 3840;
		con.h = 2160;
	} else {
		con.w = (rd(TRANS_HTOTAL(p)) & 0xffff) + 1;
		con.h = (rd(TRANS_VTOTAL(p)) & 0xffff) + 1;
	}
	con.stride = roundup(con.w * 4, 64);
	con.fw_surf = rd(PLANE_SURF(p));
	bytes = roundup((size_t)con.stride * con.h, SZ_1M);
	if (!headless && !native_mode(p, con.w, con.h, con.stride, SZ_128M,
	    &con.fw, &con.nat))
		return ENXIO;
	err = fb_create(&con.fb, bytes, ARC_GGTT_SLOT);
	if (err)
		return err < 0 ? -err : err;
	con.pa = arc.vram_pa + arc_res_offset(con.fb.bo->resource, 0);
	con.va = __UNVOLATILE(ioremap_wc(con.pa, bytes));
	if (con.va == NULL) {
		err = ENOMEM;
		goto fail;
	}
	memset(con.va, 0, bytes);
	wmb();
	if (!headless && !mode_set(p, &con.nat, con.fb.slot)) {
		err = EIO;
		goto fail_mode;
	}
	if (!arc.fake)
		wr(PIPESTATUS(p), PIPE_UNDERRUN);

	err = config_cfdriver_attach(&arcfb_cd);
	if (err)
		goto fail_mode;
	err = config_cfattach_attach("arcfb", &arcfb_ca);
	if (err) {
		config_cfdriver_detach(&arcfb_cd);
		goto fail_mode;
	}
	if (config_attach_pseudo(&arcfb_cf) == NULL) {
		config_cfattach_detach("arcfb", &arcfb_ca);
		config_cfdriver_detach(&arcfb_cd);
		err = ENXIO;
		goto fail_mode;
	}
	con.active = true;		/* no way back from here */
	con_take_keyboards();

	mutex_init(&con.crc_lock, MUTEX_DEFAULT, IPL_NONE);
	mutex_init(&con.gpu_lock, MUTEX_DEFAULT, IPL_NONE);
	vbl_init(p, headless || arc.fake, &con.crc_lock);
	/* Without the engine the console works the same, only slower. */
	con.gpu = gpu_init() == 0 && arcfb_shadow(bytes) &&
	    gpu_map_fb(con.pa - arc.vram_pa, con.va, bytes, con.shdma,
	    con.shva);
	con_flip_init(p, headless, bytes);
	printf("arc: gpu: sending pictures to the console %s\n",
	    con.gpu ? "available" : "NOT available");
	if (sysctl_createv(&con.log, 0, NULL, &top, 0, CTLTYPE_NODE, "arc",
	    NULL, NULL, 0, NULL, 0, CTL_HW, CTL_CREATE, CTL_EOL) == 0) {
		sysctl_createv(&con.log, 0, &top, NULL, CTLFLAG_HEX,
		    CTLTYPE_INT, "crc", NULL, con_sysctl, 0, &con.sysctl_crc, 0,
		    CTL_CREATE, CTL_EOL);
		sysctl_createv(&con.log, 0, &top, NULL, CTLFLAG_HEX,
		    CTLTYPE_INT, "pipestatus", NULL, con_sysctl, 0, &con.sysctl_status, 0,
		    CTL_CREATE, CTL_EOL);
		sysctl_createv(&con.log, 0, &top, NULL, 0,
		    CTLTYPE_INT, "gpufreq", NULL, freq_sysctl, 0, NULL, 0,
		    CTL_CREATE, CTL_EOL);
		sysctl_createv(&con.log, 0, &top, NULL, 0,
		    CTLTYPE_INT, "headless", NULL, NULL, 0, &con.headless, 0,
		    CTL_CREATE, CTL_EOL);
	}
	return 0;

fail_mode:
	if (!headless)
		mode_set(p, &con.fw, con.fw_surf);
	iounmap(con.va);
fail:
	fb_destroy(&con.fb);
	arc_wait_idle();
	return err;
}

/* ---- attach, detach ---------------------------------------------------- */

static int
arc_match(const struct pci_attach_args *pa)
{
	return pa->pa_id == PCI_ID_CODE(0x8086, 0x56a0) ||
	    pa->pa_id == PCI_ID_CODE(0x1af4, 0x1110);
}

static int
arc_vram_probe(void)
{
	uint32_t range, ccs;
	uint64_t total, usable, dsm;
	int i;

	if (rd(GU_CNTL) == 0xffffffff || !(rd(GU_CNTL) & LMEM_INIT))
		return ENXIO;
	wr(FORCEWAKE_GT, 0x00010001);
	for (i = 0; i < 1000 && !(rd(FORCEWAKE_ACK_GT) & 1); i++)
		DELAY(50);
	range = rd(XEHP_TILE0_ADDR_RANGE);
	ccs = rd(XEHP_FLAT_CCS_BASE);
	wr(FORCEWAKE_GT, 0x00010000);
	total = (uint64_t)((range & 0xffff) >> 8) << 30;
	usable = (uint64_t)(ccs >> 8) << 16;
	dsm = ((uint64_t)rd(GEN12_DSMBASE + 4) << 32 | rd(GEN12_DSMBASE)) &
	    ~(uint64_t)(SZ_1M - 1);
	printf("arc: VRAM %ju MiB, compression data from %ju MiB, stolen from "
	    "%ju MiB, BAR %ju MiB\n", (uintmax_t)(total >> 20),
	    (uintmax_t)(usable >> 20), (uintmax_t)(dsm >> 20),
	    (uintmax_t)(arc.bar_size >> 20));
	if (i == 1000 || usable == 0 || usable > total || dsm > total ||
	    dsm < SZ_1G)
		return ENXIO;
	arc.vram_size = MIN(MIN(usable, dsm), arc.bar_size);
	return 0;
}

static void
arc_detach(void)
{
	int err;

	if (arc.have_ttm) {
		drain_workqueue(arc.bdev.wq);
		if (arc.have_vram) {
			err = i915_ttm_buddy_man_fini(&arc.bdev, TTM_PL_VRAM);
			CHECK(err == 0, "VRAM fini %d", err);
		}
		if (arc.have_tt)
			ttm_range_man_fini_nocheck(&arc.bdev, TTM_PL_TT);
		ttm_device_fini(&arc.bdev);
		drm_vma_offset_manager_destroy(&arc.vma);
	}
	if (arc.mmio != NULL) {
		if (arc.fake)
			uvm_km_free(kernel_map, (vaddr_t)arc.mmio,
			    ARC_MMIO_SIZE, UVM_KMF_WIRED);
		else
			iounmap(__UNVOLATILE(arc.mmio));
	}
}

static int
arc_attach(void)
{
	struct pci_attach_args pa;
	bus_addr_t addr;
	bus_size_t size;
	int flags, err;

	memset(&arc, 0, sizeof(arc));
	if (!pci_find_device(&pa, arc_match))
		return ENODEV;
	arc.pa = pa;
	arc.fake = PCI_VENDOR(pa.pa_id) != 0x8086;
	if (!(pci_conf_read(pa.pa_pc, pa.pa_tag, PCI_COMMAND_STATUS_REG) &
	    PCI_COMMAND_MEM_ENABLE) ||
	    pci_mapreg_info(pa.pa_pc, pa.pa_tag, PCI_BAR(2),
	    pci_mapreg_type(pa.pa_pc, pa.pa_tag, PCI_BAR(2)), &arc.vram_pa,
	    &arc.bar_size, &flags) != 0)
		return ENXIO;
	arc.memt = pa.pa_memt;
	arc.dmat = pci_dma64_available(&pa) ? pa.pa_dmat64 : pa.pa_dmat;
	arc.pc = pa.pa_pc;
	arc.tag = pa.pa_tag;
	arc.iomap.base = arc.vram_pa;
	arc.iomap.size = arc.bar_size;
	if (arc.fake) {
		arc.mmio = (volatile uint8_t *)uvm_km_alloc(kernel_map,
		    ARC_MMIO_SIZE, 0, UVM_KMF_WIRED | UVM_KMF_ZERO);
		if (arc.mmio != NULL)
			arc_fake_init();
	} else {
		if (pci_mapreg_info(pa.pa_pc, pa.pa_tag, PCI_BAR(0),
		    pci_mapreg_type(pa.pa_pc, pa.pa_tag, PCI_BAR(0)), &addr,
		    &size, &flags) != 0 || size != ARC_MMIO_SIZE)
			return ENXIO;
		arc.mmio = ioremap(addr, size);
	}
	if (arc.mmio == NULL)
		return ENOMEM;
	printf("arc: %s, GGMS %#x\n", arc.fake ? "emulated card" : "Arc A770",
	    (pci_conf_read(pa.pa_pc, pa.pa_tag, SNB_GMCH_CTRL) >> 6) & 3);
	err = arc_vram_probe();
	if (err)
		return err;

	drm_vma_offset_manager_init(&arc.vma, 0x100000, 0x1000000);
	err = ttm_device_init(&arc.bdev, &arc_ttm_funcs, NULL, NULL, &arc.vma,
	    false, false);
	if (err)
		return -err;
	arc.have_ttm = true;
	err = ttm_range_man_init_nocheck(&arc.bdev, TTM_PL_TT, true, 1u << 18);
	if (err)
		return -err;
	arc.have_tt = true;
	/* DG2 maps VRAM in 64 KiB pages: intel_region_lmem.c, HAS_64K_PAGES. */
	err = i915_ttm_buddy_man_init(&arc.bdev, TTM_PL_VRAM, false,
	    arc.vram_size, arc.vram_size, SZ_64K, SZ_4K);
	if (err)
		return -err;
	arc.have_vram = true;
	return -i915_ttm_buddy_man_reserve(ttm_manager_type(&arc.bdev,
	    TTM_PL_VRAM), 0, ARC_LOW_RESERVED);
}

static int
arc_run(bool display, bool native, bool console, bool gputest, bool render,
    bool headless,
    unsigned int hold)
{
	int err, p;

	err = drm_buddy_module_init();
	if (err)
		return -err;
	err = arc_attach();
	if (err) {
		printf("arc: attach failed: %d\n", err);
	} else {
		p = report_display();
		if (p >= 0 && !display)
			dump_mode(p);
		if (p >= 0 && !firmware_fb_reserved(p)) {
			console = false;
			CHECK(false, "firmware framebuffer is not in the "
			    "reserved area; no further tests");
			display = false;
		} else if (!console) {
			t_vram_all();
			t_vram_fragmented();
			if (gputest && arc.fails == 0)
				t_gpu();
			if (gputest && arc.fails == 0)
				t_rcs();
			if (gputest && native && p >= 0 && arc.fails == 0)
				t_gpu_show(p, hold);
		}
		if (display) {
			CHECK(p >= 0, "no active display");
			if (p >= 0)
				t_display(p, native ? 1 : hold);
			if (p >= 0 && native && arc.fails == 0)
				t_native(p, hold);
		}
		if (console) {
			int cerr = headless ? arc_console(0, true) :
			    p >= 0 ? arc_console(p, false) : ENXIO;
			CHECK(cerr == 0, "console: %d", cerr);
		}
		/* 3D is an extra: the console works without it. */
		if (render && !arc.fake && arc.fails == 0 &&
		    (con.active ? con.gpu : gpu_init() == 0)) {
			int rerr = gem_start();
			if (!con.active)
				CHECK(rerr == 0, "3D: %d", rerr);
			else if (rerr != 0)
				printf("arc: no 3D: %d\n", rerr);
			if (rerr != 0 && !con.active)
				gpu_fini();
		}
	}
	if (err != 0 || arc.fails != 0) {
		err = err ? err : EIO;
		printf("arc: FAILED, %u checks, %u failures\n", arc.checks,
		    arc.fails);
	} else {
		printf("arc: PASSED, %u checks\n", arc.checks);
		return 0;
	}
	arc_detach();
	drm_buddy_module_exit();
	return err;
}

MODULE(MODULE_CLASS_DRIVER, arc_lx, "drmkms_ttm_lx,pci");

static int
arc_lx_modcmd(modcmd_t cmd, void *arg)
{
	bool display = false, native = false, console = false, gputest = false;
	bool render = false, headless = false;
	int64_t hold = 0;

	switch (cmd) {
	case MODULE_CMD_INIT:
		if (arg != NULL) {
			(void)prop_dictionary_get_bool((prop_dictionary_t)arg,
			    "display", &display);
			(void)prop_dictionary_get_bool((prop_dictionary_t)arg,
			    "native", &native);
			(void)prop_dictionary_get_bool((prop_dictionary_t)arg,
			    "console", &console);
			(void)prop_dictionary_get_bool((prop_dictionary_t)arg,
			    "gpu", &gputest);
			(void)prop_dictionary_get_bool((prop_dictionary_t)arg,
			    "render", &render);
			/* A console on no monitor: X on a passed-through card. */
			(void)prop_dictionary_get_bool((prop_dictionary_t)arg,
			    "headless", &headless);
			(void)prop_dictionary_get_bool((prop_dictionary_t)arg,
			    "fakehd", &fakehd);
			(void)prop_dictionary_get_int64((prop_dictionary_t)arg,
			    "hold", &hold);
		}
		return arc_run(display, native, console, gputest, render,
		    headless,
		    MIN(MAX(hold, 0), 60));
	case MODULE_CMD_FINI:
		if (con.active || gem_stop() != 0)
			return EBUSY;
		gpu_fini();
		arc_detach();
		drm_buddy_module_exit();
		return 0;
	default:
		return ENOTTY;
	}
}
