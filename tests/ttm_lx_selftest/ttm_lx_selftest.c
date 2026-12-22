/*
 * ttm_lx_selftest.c - functional self-test for the new (Linux 6.6) TTM on
 * NetBSD. Part of the Intel Arc A770 (DG2) port.
 *
 * A separate module that consumes drmkms_ttm_lx.kmod the way a DRM driver
 * would. Loading it runs all tests; modload(8) fails with EIO if any check
 * fails, so it can be used directly from tests/kvm. Two passes:
 *   1. "VRAM" is wired kernel memory. Needs no device at all.
 *   2. "VRAM" is a window in a PCI memory BAR, mapped with ioremap*(). Used for
 *      a QEMU ivshmem-plain device, or for an Arc A770 when the module is
 *      loaded with "modload -b vram=true ttm_lx_selftest". Without that flag an
 *      Arc is only inspected, not written to.
 *
 * On an Arc, 8 MiB at BAR offset 4 GiB + 64 MiB is overwritten. That is VRAM
 * nothing uses while no GPU driver runs: the boot framebuffer is at the start
 * and the stolen/GGTT area at the end. arc_window_ok() verifies this from the
 * registers Linux i915 uses (gt/intel_region_lmem.c, setup_lmem()).
 *
 * NOT covered: device DMA (bus_dma), userspace mmap faults (ttm_bo_vm.c).
 *
 * API reference: Linux 6.6 include/drm/ttm/{ttm_bo,ttm_device,ttm_resource}.h;
 * NetBSD kthread(9), module(9), uvm_km(9).
 */
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/module.h>
#include <sys/kthread.h>
#include <sys/cprng.h>
#include <sys/bus.h>
#include <sys/cpu.h>
#include <sys/xcall.h>
#include <uvm/uvm_extern.h>
#include <uvm/uvm_page.h>

#include <machine/cpufunc.h>
#include <machine/pmap_private.h>
#include <machine/specialreg.h>

#include <dev/pci/pcireg.h>
#include <dev/pci/pcivar.h>
#include <prop/proplib.h>

#include <linux/mm.h>
#include <linux/gfp.h>
#include <linux/highmem.h>
#include <linux/slab.h>
#include <linux/atomic.h>
#include <linux/dma-fence.h>
#include <linux/dma-resv.h>
#include <linux/io.h>
#include <linux/io-mapping.h>
#include <linux/iosys-map.h>
#include <linux/scatterlist.h>
#include <linux/shmem_fs.h>
#include <linux/vmalloc.h>
#include <linux/workqueue.h>
#include <drm/drm_cache.h>
#include <drm/drm_gem.h>
#include <drm/drm_vma_manager.h>
#include <drm/ttm/ttm_bo.h>
#include <drm/ttm/ttm_device.h>
#include <drm/ttm/ttm_placement.h>
#include <drm/ttm/ttm_range_manager.h>
#include <drm/ttm/ttm_resource.h>
#include <drm/ttm/ttm_tt.h>

MODULE(MODULE_CLASS_MISC, ttm_lx_selftest, "drmkms_ttm_lx");

#define	VRAM_PAGES	2048u			/* 8 MiB */
#define	MB_PAGES	256u			/* 1 MiB */

static unsigned int st_checks, st_fails;

#define	CHECK(cond, fmt, ...) do {					\
	atomic_inc_uint(&st_checks);					\
	if (!(cond)) {							\
		atomic_inc_uint(&st_fails);				\
		printf("ttm-selftest: FAIL %s:%d: %s: " fmt "\n",	\
		    __func__, __LINE__, #cond, ##__VA_ARGS__);		\
	}								\
} while (0)

/* ---- fake device ------------------------------------------------------ */

static struct ttm_device st_bdev;
static struct drm_vma_offset_manager st_vma;
static vaddr_t st_vram;			/* pass 1: kernel memory */
static paddr_t st_bar_pa;		/* pass 2: CPU address of the window */
static const char *st_pass = "ram";
static struct dma_fence *st_move_fence;	/* makes the next move "accelerated" */
static enum ttm_caching st_caching = ttm_cached;
static volatile unsigned int st_live;	/* BOs not destroyed yet */

static const struct ttm_place pl_sys = { .mem_type = TTM_PL_SYSTEM };
static const struct ttm_place pl_tt = { .mem_type = TTM_PL_TT };
static const struct ttm_place pl_vram = { .mem_type = TTM_PL_VRAM };
static const struct ttm_place pl_top = { .mem_type = TTM_PL_VRAM,
    .flags = TTM_PL_FLAG_TOPDOWN };
static const struct ttm_place pl_low = { .mem_type = TTM_PL_VRAM,
    .lpfn = MB_PAGES };

static struct ttm_placement
mkpl(const struct ttm_place *p)
{
	return (struct ttm_placement){ .num_placement = 1, .placement = p,
	    .num_busy_placement = 1, .busy_placement = p };
}

static struct ttm_tt *
st_tt_create(struct ttm_buffer_object *bo, uint32_t flags)
{
	struct ttm_tt *tt = kzalloc(sizeof(*tt), GFP_KERNEL);

	if (tt != NULL && ttm_tt_init(tt, bo, flags, st_caching, 0) != 0) {
		kfree(tt);
		tt = NULL;
	}
	return tt;
}

static void
st_tt_destroy(struct ttm_device *bdev, struct ttm_tt *tt)
{
	ttm_tt_fini(tt);
	kfree(tt);
}

static void
st_evict_flags(struct ttm_buffer_object *bo, struct ttm_placement *pl)
{
	*pl = mkpl(&pl_sys);
}

static int
st_move(struct ttm_buffer_object *bo, bool evict, struct ttm_operation_ctx *ctx,
    struct ttm_resource *new_mem, struct ttm_place *hop)
{
	struct ttm_resource *old = bo->resource;
	int ret;

	if (old == NULL || (old->mem_type == TTM_PL_SYSTEM && bo->ttm == NULL)) {
		ttm_bo_move_null(bo, new_mem);
		return 0;
	}
	if (old->mem_type != TTM_PL_VRAM && new_mem->mem_type != TTM_PL_VRAM) {
		ret = ttm_bo_wait_ctx(bo, ctx);
		if (ret == 0)
			ttm_bo_move_null(bo, new_mem);
		return ret;
	}
	if (st_move_fence != NULL && !evict)
		return ttm_bo_move_accel_cleanup(bo, st_move_fence, evict,
		    false, new_mem);
	return ttm_bo_move_memcpy(bo, ctx, new_mem);
}

static int
st_io_reserve(struct ttm_device *bdev, struct ttm_resource *mem)
{
	if (mem->mem_type != TTM_PL_VRAM)
		return 0;
	if (st_bar_pa != 0) {
		/* No premapped address: TTM must ioremap it. */
		mem->bus.addr = NULL;
		mem->bus.offset = st_bar_pa +
		    ((phys_addr_t)mem->start << PAGE_SHIFT);
	} else {
		mem->bus.addr = (void *)(st_vram +
		    ((vaddr_t)mem->start << PAGE_SHIFT));
		mem->bus.offset = ((phys_addr_t)mem->start + 1) << PAGE_SHIFT;
	}
	mem->bus.is_iomem = true;
	mem->bus.caching = ttm_write_combined;
	return 0;
}

static const struct ttm_device_funcs st_funcs = {
	.ttm_tt_create = st_tt_create,
	.ttm_tt_destroy = st_tt_destroy,
	.eviction_valuable = ttm_bo_eviction_valuable,
	.evict_flags = st_evict_flags,
	.move = st_move,
	.io_mem_reserve = st_io_reserve,
};

static void
st_bo_destroy(struct ttm_buffer_object *bo)
{
	dma_resv_fini(&bo->base._resv);
	kfree(bo);
	atomic_dec_uint(&st_live);
}

/* Returns the BO unreserved, or NULL with *errp set. */
static struct ttm_buffer_object *
st_bo_new(enum ttm_bo_type type, unsigned int pages, const struct ttm_place *p,
    int *errp)
{
	struct ttm_buffer_object *bo = kzalloc(sizeof(*bo), GFP_KERNEL);
	struct ttm_placement pl = mkpl(p);
	int ret;

	bo->base.size = (size_t)pages << PAGE_SHIFT;
	dma_resv_init(&bo->base._resv);
	drm_vma_node_reset(&bo->base.vma_node);
	atomic_inc_uint(&st_live);
	/* On failure TTM drops the last reference, which frees the BO. */
	ret = ttm_bo_init_validate(&st_bdev, bo, type, &pl, 0, false, NULL,
	    NULL, st_bo_destroy);
	if (errp != NULL)
		*errp = ret;
	return ret ? NULL : bo;
}

static int
st_bo_move(struct ttm_buffer_object *bo, const struct ttm_place *p)
{
	struct ttm_operation_ctx ctx = { false, false };
	struct ttm_placement pl = mkpl(p);
	int ret;

	ret = ttm_bo_reserve(bo, false, false, NULL);
	if (ret)
		return ret;
	ret = ttm_bo_validate(bo, &pl, &ctx);
	ttm_bo_unreserve(bo);
	return ret;
}

/* Fill or verify a whole BO through its CPU mapping. Returns bad words. */
static unsigned long
st_bo_pattern(struct ttm_buffer_object *bo, uint32_t seed, bool write)
{
	unsigned long i, bad = 0, n = bo->base.size / sizeof(uint32_t);
	struct iosys_map map;
	uint32_t *p;
	int ret;

	ret = ttm_bo_reserve(bo, false, false, NULL);
	if (ret)
		return ~0UL;
	iosys_map_clear(&map);
	ret = ttm_bo_vmap(bo, &map);
	if (ret) {
		ttm_bo_unreserve(bo);
		return ~0UL;
	}
	p = map.is_iomem ? map.vaddr_iomem : map.vaddr;
	for (i = 0; i < n; i++) {
		uint32_t v = seed ^ (uint32_t)(i * 2654435761u);

		if (write)
			p[i] = v;
		else if (p[i] != v)
			bad++;
	}
	ttm_bo_vunmap(bo, &map);
	ttm_bo_unreserve(bo);
	return bad;
}

/* Wait until every BO has been destroyed (delayed deletes run in bdev->wq). */
static bool
st_wait_idle(void)
{
	int i;

	for (i = 0; i < 300 && st_live != 0; i++)
		kpause("ttmst", false, mstohz(10), NULL);
	return st_live == 0;
}

/* ---- tests ------------------------------------------------------------ */

static void
t_pages(void)
{
	unsigned int order, i;

	for (order = 0; order <= 10; order++) {
		struct page *pg = alloc_pages(GFP_KERNEL, order);
		paddr_t pa;

		CHECK(pg != NULL, "order %u", order);
		if (pg == NULL)
			continue;
		pa = VM_PAGE_TO_PHYS(&pg->p_vmp);
		for (i = 0; i < (1u << order); i++) {
			if (VM_PAGE_TO_PHYS(&pg[i].p_vmp) != pa + ptoa(i))
				break;
			memset(page_address(&pg[i]), 0xa5, PAGE_SIZE);
		}
		CHECK(i == (1u << order), "order %u not contiguous", order);
		CHECK(virt_to_page(page_address(pg)) == pg,
		    "order %u: pg %p va %p back %p", order, pg,
		    page_address(pg), virt_to_page(page_address(pg)));
		__free_pages(pg, order);

		pg = alloc_pages(GFP_KERNEL | __GFP_ZERO | GFP_DMA32, order);
		CHECK(pg != NULL, "dma32 order %u", order);
		if (pg == NULL)
			continue;
		pa = VM_PAGE_TO_PHYS(&pg->p_vmp);
		CHECK(pa + ptoa(1u << order) <= 0x100000000ULL,
		    "dma32 pa %#lx", (unsigned long)pa);
		for (i = 0; i < (PAGE_SIZE << order) / 8; i++)
			if (((uint64_t *)page_address(pg))[i] != 0)
				break;
		CHECK(i == (PAGE_SIZE << order) / 8, "order %u not zeroed",
		    order);
		__free_pages(pg, order);
	}
}

/* An iomem copy must copy, not silently skip. */
static void
t_memcpy_wc(void)
{
	uint8_t *a = kzalloc(PAGE_SIZE, GFP_KERNEL);
	uint8_t *b = kzalloc(PAGE_SIZE, GFP_KERNEL);
	struct iosys_map src, dst;

	memset(a, 0x5a, PAGE_SIZE);
	iosys_map_set_vaddr_iomem(&src, a);
	iosys_map_set_vaddr(&dst, b);
	drm_memcpy_from_wc(&dst, &src, PAGE_SIZE);
	CHECK(memcmp(a, b, PAGE_SIZE) == 0, "iomem -> memory lost data");
	memset(b, 0, PAGE_SIZE);
	iosys_map_set_vaddr(&src, a);
	iosys_map_set_vaddr_iomem(&dst, b);
	drm_memcpy_from_wc(&dst, &src, PAGE_SIZE);
	CHECK(memcmp(a, b, PAGE_SIZE) == 0, "memory -> iomem lost data");
	kfree(a);
	kfree(b);
}

static void
t_bo_basic(void)
{
	static const struct ttm_place *const pls[] = { &pl_sys, &pl_tt,
	    &pl_vram };
	unsigned int c, t, i;
	int err;

	for (c = ttm_uncached; c <= ttm_cached; c++) {
		st_caching = c;
		for (t = 0; t < 3; t++) {
			for (i = 1; i <= 1025; i = i * 4 + 1) {
				struct ttm_buffer_object *bo;

				bo = st_bo_new(ttm_bo_type_kernel, i, pls[t],
				    &err);
				CHECK(bo != NULL, "err %d", err);
				if (bo == NULL)
					continue;
				CHECK(bo->resource->mem_type ==
				    pls[t]->mem_type, "in %u",
				    bo->resource->mem_type);
				CHECK(st_bo_pattern(bo, i, true) == 0, "write");
				CHECK(st_bo_pattern(bo, i, false) == 0,
				    "caching %u type %u pages %u", c, t, i);
				ttm_bo_put(bo);
			}
		}
	}
	st_caching = ttm_cached;
}

/* User-visible BOs need zeroed pages, also when recycled from the WC pool. */
static void
t_bo_zeroed(void)
{
	struct ttm_buffer_object *bo;
	struct iosys_map map;
	unsigned int c, i;
	int err, round;

	for (c = ttm_uncached; c <= ttm_cached; c++) {
		st_caching = c;
		for (round = 0; round < 3; round++) {
			bo = st_bo_new(ttm_bo_type_device, 37, &pl_tt, &err);
			CHECK(bo != NULL, "err %d", err);
			if (bo == NULL)
				break;
			CHECK(drm_vma_node_start(&bo->base.vma_node) != 0,
			    "no mmap offset");
			ttm_bo_reserve(bo, false, false, NULL);
			err = ttm_bo_vmap(bo, &map);
			CHECK(err == 0, "vmap %d", err);
			if (err == 0) {
				for (i = 0; i < 37 * PAGE_SIZE / 8; i++)
					if (((uint64_t *)map.vaddr)[i] != 0)
						break;
				CHECK(i == 37 * PAGE_SIZE / 8,
				    "caching %u round %d dirty at %u", c,
				    round, i);
				memset(map.vaddr, 0xff, 37 * PAGE_SIZE);
				ttm_bo_vunmap(bo, &map);
			}
			ttm_bo_unreserve(bo);
			ttm_bo_put(bo);
		}
	}
	st_caching = ttm_cached;
}

/* Unmapping part of a BO must leave neighbouring mappings alone. */
static void
t_kmap_partial(void)
{
	struct ttm_buffer_object *bo;
	struct ttm_bo_kmap_obj m[8];
	unsigned int i, j;
	paddr_t pa;
	int err;

	bo = st_bo_new(ttm_bo_type_kernel, 64, &pl_tt, &err);
	CHECK(bo != NULL, "err %d", err);
	if (bo == NULL)
		return;
	CHECK(st_bo_pattern(bo, 7, true) == 0, "write");
	ttm_bo_reserve(bo, false, false, NULL);
	for (i = 0; i < 8; i++) {
		err = ttm_bo_kmap(bo, i * 8 + 1, i == 7 ? 1 : 3, &m[i]);
		CHECK(err == 0, "kmap %u err %d", i, err);
		if (err == 0)
			CHECK(*(uint32_t *)m[i].virtual ==
			    (7 ^ (uint32_t)((i * 8 + 1) * (PAGE_SIZE / 4) *
			    2654435761u)), "wrong page mapped (%u)", i);
	}
	for (i = 0; i < 7; i++) {
		ttm_bo_kunmap(&m[i]);
		for (j = i + 1; j < 7; j++)
			CHECK(pmap_extract(pmap_kernel(),
			    (vaddr_t)m[j].virtual, &pa),
			    "unmapping %u also unmapped %u", i, j);
	}
	ttm_bo_kunmap(&m[7]);
	CHECK(ttm_bo_kmap(bo, 63, 2, &m[0]) == -EINVAL, "range check");
	ttm_bo_unreserve(bo);
	ttm_bo_put(bo);
}

/*
 * Does va map exactly these pages, in this order? Compares every page's
 * physical address, then writes through va and reads back through the direct
 * map, so a mistake in the mapping cannot hide itself. Returns bad pages.
 */
static unsigned int
st_check_mapping(void *va, struct page **pages, unsigned int n, uint32_t seed)
{
	unsigned int i, bad = 0;
	paddr_t pa;

	for (i = 0; i < n; i++)
		if (!pmap_extract(pmap_kernel(), (vaddr_t)va +
		    (vaddr_t)i * PAGE_SIZE, &pa) || pa != page_to_phys(pages[i]))
			bad++;
	if (bad != 0)
		return bad;	/* do not write through a wrong mapping */
	for (i = 0; i < n; i++) {
		volatile uint32_t *w = (volatile uint32_t *)((char *)va +
		    (size_t)i * PAGE_SIZE);

		w[0] = seed + i;
		w[PAGE_SIZE / 4 - 1] = ~(seed + i);
	}
	wmb();
	for (i = 0; i < n; i++) {
		volatile uint32_t *r = page_address(pages[i]);

		if (r[0] != seed + i || r[PAGE_SIZE / 4 - 1] != ~(seed + i))
			bad++;
	}
	return bad;
}

/* Number of physically contiguous runs in a page array. */
static unsigned int
st_runs(struct page **pages, unsigned int n)
{
	unsigned int i, runs = 1;

	for (i = 1; i < n; i++)
		if (page_to_phys(pages[i]) !=
		    page_to_phys(pages[i - 1]) + PAGE_SIZE)
			runs++;
	return runs;
}

/*
 * Mappings of pages that are not physically contiguous: every page must be
 * entered, not only the first run. First vmap() itself on an order that is
 * certain to have no two neighbours, then whole and partial BO mappings.
 */
static void
t_vmap_scattered(void)
{
	enum { N = 64, BOPAGES = 341 };		/* 341 = 256+64+16+4+1 */
	struct page *pg, *pages[N], **orig;
	struct ttm_buffer_object *bo;
	struct ttm_bo_kmap_obj m;
	struct iosys_map map;
	unsigned int i, c, runs, first, len;
	void *va;
	int err;

	pg = alloc_pages(GFP_KERNEL, 6);
	CHECK(pg != NULL, "no pages");
	if (pg == NULL)
		return;
	for (i = 0; i < N; i++)
		pages[i] = &pg[(i * 37) % N];	/* a permutation, step 37 */
	CHECK(st_runs(pages, N) == N, "runs %u", st_runs(pages, N));
	va = vmap(pages, N, 0, PAGE_KERNEL);
	CHECK(va != NULL, "vmap");
	if (va != NULL) {
		CHECK((i = st_check_mapping(va, pages, N, 0x1000)) == 0,
		    "%u wrong pages", i);
		vunmap(va, N);
	}
	__free_pages(pg, 6);

	/*
	 * How scattered a BO is depends on the allocator (one run or five were
	 * seen), so shuffle its page array while it is mapped. TTM must get the
	 * original order back before it frees the pages.
	 */
	orig = kcalloc(BOPAGES, sizeof(*orig), GFP_KERNEL);
	for (c = ttm_uncached; c <= ttm_cached; c++) {
		st_caching = c;
		bo = st_bo_new(ttm_bo_type_kernel, BOPAGES, &pl_tt, &err);
		CHECK(bo != NULL, "err %d", err);
		if (bo == NULL)
			continue;
		ttm_bo_reserve(bo, false, false, NULL);
		iosys_map_clear(&map);
		err = ttm_bo_vmap(bo, &map);
		CHECK(err == 0, "vmap %d", err);
		if (err == 0) {
			ttm_bo_vunmap(bo, &map);	/* now it has pages */
			runs = st_runs(bo->ttm->pages, BOPAGES);
			memcpy(orig, bo->ttm->pages, BOPAGES * sizeof(*orig));
			for (i = 0; i < BOPAGES; i++)
				bo->ttm->pages[i] = orig[(i * 37) % BOPAGES];
			printf("ttm-selftest: caching %u: %u pages, %u runs, "
			    "shuffled %u\n", c, (unsigned)BOPAGES, runs,
			    st_runs(bo->ttm->pages, BOPAGES));
			CHECK(st_runs(bo->ttm->pages, BOPAGES) > BOPAGES / 2,
			    "not scattered, nothing tested");
			err = ttm_bo_vmap(bo, &map);
			CHECK(err == 0, "vmap %d", err);
		}
		if (err == 0) {
			CHECK((i = st_check_mapping(map.vaddr, bo->ttm->pages,
			    BOPAGES, 0x2000)) == 0, "%u wrong pages", i);
			ttm_bo_vunmap(bo, &map);
			/* Windows that start and end inside different runs. */
			for (first = 1; first < BOPAGES; first += 50) {
				len = min(100u, BOPAGES - first);
				err = ttm_bo_kmap(bo, first, len, &m);
				CHECK(err == 0, "kmap %u+%u: %d", first, len,
				    err);
				if (err)
					continue;
				CHECK((i = st_check_mapping(m.virtual,
				    bo->ttm->pages + first, len,
				    0x3000 + first)) == 0,
				    "%u wrong pages in %u+%u", i, first, len);
				ttm_bo_kunmap(&m);
			}
		}
		if (orig[0] != NULL)
			memcpy(bo->ttm->pages, orig, BOPAGES * sizeof(*orig));
		memset(orig, 0, BOPAGES * sizeof(*orig));
		ttm_bo_unreserve(bo);
		ttm_bo_put(bo);
	}
	kfree(orig);
	st_caching = ttm_cached;
}

static void
t_move(void)
{
	static const struct ttm_place *const seq[] = { &pl_vram, &pl_sys,
	    &pl_tt, &pl_vram, &pl_tt, &pl_sys, &pl_vram, &pl_top, &pl_low };
	struct ttm_buffer_object *bo;
	unsigned int i;
	int err;

	bo = st_bo_new(ttm_bo_type_kernel, 200, &pl_tt, &err);
	CHECK(bo != NULL, "err %d", err);
	if (bo == NULL)
		return;
	CHECK(st_bo_pattern(bo, 0xdead, true) == 0, "write");
	for (i = 0; i < __arraycount(seq); i++) {
		err = st_bo_move(bo, seq[i]);
		CHECK(err == 0, "step %u err %d", i, err);
		CHECK(bo->resource->mem_type == seq[i]->mem_type, "step %u", i);
		CHECK(st_bo_pattern(bo, 0xdead, false) == 0,
		    "data lost in step %u", i);
	}
	ttm_bo_put(bo);
}

static void
t_evict(void)
{
	struct ttm_buffer_object *bo[13], *extra;
	unsigned int i, invram = 0;
	int err;

	/* 13 MiB of buffers through 8 MiB of VRAM; number 0 is pinned. */
	for (i = 0; i < 13; i++) {
		bo[i] = st_bo_new(ttm_bo_type_kernel, MB_PAGES, &pl_vram, &err);
		CHECK(bo[i] != NULL, "bo %u err %d", i, err);
		if (bo[i] == NULL)
			continue;
		CHECK(st_bo_pattern(bo[i], 100 + i, true) == 0, "write");
		if (i == 0) {
			ttm_bo_reserve(bo[0], false, false, NULL);
			ttm_bo_pin(bo[0]);
			ttm_bo_unreserve(bo[0]);
		}
	}
	for (i = 0; i < 13; i++) {
		if (bo[i] == NULL)
			continue;
		invram += bo[i]->resource->mem_type == TTM_PL_VRAM;
		CHECK(st_bo_pattern(bo[i], 100 + i, false) == 0,
		    "bo %u corrupted by eviction", i);
	}
	CHECK(invram == 8, "%u in VRAM", invram);
	CHECK(bo[0] && bo[0]->resource->mem_type == TTM_PL_VRAM,
	    "pinned bo was evicted");
	CHECK(ttm_resource_manager_usage(ttm_manager_type(&st_bdev,
	    TTM_PL_VRAM)) == (uint64_t)VRAM_PAGES << PAGE_SHIFT, "usage");

	/* Bigger than what eviction can free: must fail cleanly. */
	extra = st_bo_new(ttm_bo_type_kernel, VRAM_PAGES, &pl_vram, &err);
	CHECK(extra == NULL && err == -ENOMEM, "err %d", err);

	for (i = 0; i < 13; i++) {
		if (bo[i] == NULL)
			continue;
		CHECK(st_bo_pattern(bo[i], 100 + i, false) == 0, "bo %u", i);
		if (i == 0) {
			ttm_bo_reserve(bo[0], false, false, NULL);
			ttm_bo_unpin(bo[0]);
			ttm_bo_unreserve(bo[0]);
		}
		ttm_bo_put(bo[i]);
	}
	CHECK(st_wait_idle(), "%u left", st_live);
	CHECK(ttm_resource_manager_usage(ttm_manager_type(&st_bdev,
	    TTM_PL_VRAM)) == 0, "VRAM usage not back to 0");
}

/* Out to an anonymous UVM object and back in on the next CPU access. */
static void
t_swap(void)
{
	struct ttm_operation_ctx ctx = { false, false };
	struct ttm_buffer_object *bo;
	unsigned int c, round;
	int err;

	for (c = ttm_uncached; c <= ttm_cached; c++) {
		st_caching = c;
		bo = st_bo_new(ttm_bo_type_kernel, 77, &pl_tt, &err);
		CHECK(bo != NULL, "err %d", err);
		if (bo == NULL)
			continue;
		CHECK(st_bo_pattern(bo, 55 + c, true) == 0, "write");
		for (round = 0; round < 3; round++) {
			err = ttm_device_swapout(&st_bdev, &ctx, GFP_KERNEL);
			CHECK(err == 77, "swapout returned %d", err);
			CHECK(bo->ttm->page_flags & TTM_TT_FLAG_SWAPPED,
			    "not swapped");
			CHECK(!ttm_tt_is_populated(bo->ttm), "pages kept");
			CHECK(st_bo_pattern(bo, 55 + c, false) == 0,
			    "caching %u round %u: data lost", c, round);
			CHECK(!(bo->ttm->page_flags & TTM_TT_FLAG_SWAPPED),
			    "still swapped");
		}
		/* Freeing a swapped-out BO must free its storage. */
		err = ttm_device_swapout(&st_bdev, &ctx, GFP_KERNEL);
		CHECK(err == 77, "swapout returned %d", err);
		ttm_bo_put(bo);
	}
	st_caching = ttm_cached;
}

/* ---- fences ----------------------------------------------------------- */

static spinlock_t st_flock;
static volatile unsigned int st_fences;

static const char *
st_fname(struct dma_fence *f)
{
	return "ttm-selftest";
}

static bool
st_fenable(struct dma_fence *f)
{
	return true;
}

static void
st_frelease(struct dma_fence *f)
{
	atomic_dec_uint(&st_fences);
	dma_fence_free(f);
}

static const struct dma_fence_ops st_fops = {
	.get_driver_name = st_fname,
	.get_timeline_name = st_fname,
	.enable_signaling = st_fenable,
	.release = st_frelease,
};

static struct dma_fence *
st_fence_new(void)
{
	struct dma_fence *f = kzalloc(sizeof(*f), GFP_KERNEL);

	atomic_inc_uint(&st_fences);
	dma_fence_init(f, &st_fops, &st_flock, dma_fence_context_alloc(1), 1);
	return f;
}

static unsigned int
st_count_fences(struct dma_resv *resv, enum dma_resv_usage usage)
{
	struct dma_resv_iter it;
	struct dma_fence *f;
	unsigned int n = 0;

	dma_resv_iter_begin(&it, resv, usage);
	dma_resv_for_each_fence_unlocked(&it, f)
		n++;
	dma_resv_iter_end(&it);
	return n;
}

/*
 * Linux 6.x usage semantics (include/linux/dma-resv.h): waiting for a usage
 * waits for all fences of that usage and of every stronger one, and adding a
 * fence never drops an unsignalled fence of another context.
 */
static void
t_resv_usage(void)
{
	struct dma_fence *k = st_fence_new(), *r = st_fence_new();
	struct dma_resv resv;

	/* KERNEL first, then READ; READ signals first. */
	dma_resv_init(&resv);
	dma_resv_lock(&resv, NULL);
	dma_resv_reserve_fences(&resv, 2);
	dma_resv_add_fence(&resv, k, DMA_RESV_USAGE_KERNEL);
	dma_resv_add_fence(&resv, r, DMA_RESV_USAGE_READ);
	CHECK(st_count_fences(&resv, DMA_RESV_USAGE_BOOKKEEP) == 2, "iter");
	CHECK(st_count_fences(&resv, DMA_RESV_USAGE_KERNEL) == 1, "iter");
	CHECK(!dma_resv_test_signaled(&resv, DMA_RESV_USAGE_KERNEL), "k busy");
	dma_fence_signal(r);
	CHECK(!dma_resv_test_signaled(&resv, DMA_RESV_USAGE_BOOKKEEP),
	    "busy KERNEL fence hidden behind a signalled READ fence");
	CHECK(dma_resv_wait_timeout(&resv, DMA_RESV_USAGE_BOOKKEEP, false, 2)
	    == 0, "wait did not wait for the KERNEL fence");
	dma_fence_signal(k);
	CHECK(dma_resv_test_signaled(&resv, DMA_RESV_USAGE_BOOKKEEP), "idle");
	dma_resv_unlock(&resv);
	dma_resv_fini(&resv);
	dma_fence_put(k);
	dma_fence_put(r);

	/* READ first, then KERNEL; KERNEL signals first. */
	k = st_fence_new();
	r = st_fence_new();
	dma_resv_init(&resv);
	dma_resv_lock(&resv, NULL);
	dma_resv_reserve_fences(&resv, 2);
	dma_resv_add_fence(&resv, r, DMA_RESV_USAGE_READ);
	dma_resv_add_fence(&resv, k, DMA_RESV_USAGE_KERNEL);
	dma_fence_signal(k);
	CHECK(st_count_fences(&resv, DMA_RESV_USAGE_BOOKKEEP) == 1, "iter");
	CHECK(dma_resv_test_signaled(&resv, DMA_RESV_USAGE_KERNEL), "k done");
	CHECK(!dma_resv_test_signaled(&resv, DMA_RESV_USAGE_BOOKKEEP),
	    "adding a KERNEL fence dropped a busy READ fence");
	dma_fence_signal(r);
	dma_resv_unlock(&resv);
	dma_resv_fini(&resv);
	dma_fence_put(k);
	dma_fence_put(r);
}

/* "GPU" move and delete while busy: memory stays until the fence signals. */
static void
t_fenced(void)
{
	struct ttm_resource_manager *man = ttm_manager_type(&st_bdev,
	    TTM_PL_VRAM);
	struct ttm_buffer_object *bo;
	struct dma_fence *f;
	int err;

	/* Accelerated VRAM -> TT move: a ghost keeps the VRAM until done. */
	bo = st_bo_new(ttm_bo_type_kernel, 64, &pl_vram, &err);
	CHECK(bo != NULL, "err %d", err);
	if (bo != NULL) {
		f = st_fence_new();
		st_move_fence = f;
		err = st_bo_move(bo, &pl_tt);
		st_move_fence = NULL;
		CHECK(err == 0, "accel move %d", err);
		CHECK(ttm_resource_manager_usage(man) == 64 * PAGE_SIZE,
		    "VRAM freed while the move is busy");
		dma_fence_signal(f);
		dma_fence_put(f);
		ttm_bo_put(bo);
		CHECK(st_wait_idle(), "%u left", st_live);
	}

	/* Delete a busy BO. */
	bo = st_bo_new(ttm_bo_type_kernel, 64, &pl_vram, &err);
	CHECK(bo != NULL, "err %d", err);
	if (bo != NULL) {
		f = st_fence_new();
		ttm_bo_reserve(bo, false, false, NULL);
		dma_resv_reserve_fences(bo->base.resv, 1);
		dma_resv_add_fence(bo->base.resv, f, DMA_RESV_USAGE_WRITE);
		ttm_bo_unreserve(bo);
		ttm_bo_put(bo);
		kpause("ttmst", false, mstohz(50), NULL);
		CHECK(st_live == 1, "busy bo destroyed early");
		CHECK(ttm_resource_manager_usage(man) == 64 * PAGE_SIZE,
		    "VRAM of busy bo freed early");
		dma_fence_signal(f);
		dma_fence_put(f);
		CHECK(st_wait_idle(), "%u left", st_live);
	}
	drain_workqueue(st_bdev.wq);
	CHECK(ttm_resource_manager_usage(man) == 0, "VRAM leaked: %lu",
	    (unsigned long)ttm_resource_manager_usage(man));
}

/* ---- concurrency ------------------------------------------------------ */

#define	NTHR	4
static atomic_long_t st_counter;

static void
th_atomic(void *arg)
{
	int i;

	for (i = 0; i < 1000000; i++) {
		atomic_long_add(3, &st_counter);
		atomic_long_sub(2, &st_counter);
	}
	kthread_exit(0);
}

static void
th_bo(void *arg)
{
	static const struct ttm_place *const pls[] = { &pl_sys, &pl_tt,
	    &pl_vram };
	uint32_t id = (uint32_t)(uintptr_t)arg;
	int i, err;

	for (i = 0; i < (st_bar_pa ? 15 : 150); i++) {
		uint32_t r = cprng_fast32();
		struct ttm_buffer_object *bo;

		bo = st_bo_new(ttm_bo_type_kernel, 1 + r % 600, pls[r % 3],
		    &err);
		/* VRAM can be exhausted by BOs other threads have locked. */
		CHECK(bo != NULL || err == -ENOMEM || err == -EBUSY,
		    "thread %u err %d", id, err);
		if (bo == NULL)
			continue;
		CHECK(st_bo_pattern(bo, r, true) == 0, "write");
		err = st_bo_move(bo, pls[(r >> 8) % 3]);
		CHECK(err == 0 || err == -ENOMEM || err == -EBUSY,
		    "thread %u move err %d", id, err);
		CHECK(st_bo_pattern(bo, r, false) == 0,
		    "thread %u round %d corrupted", id, i);
		ttm_bo_put(bo);
	}
	kthread_exit(0);
}

static void
st_run_threads(void (*fn)(void *))
{
	lwp_t *l[NTHR];
	unsigned int i;

	for (i = 0; i < NTHR; i++)
		if (kthread_create(PRI_NONE, KTHREAD_MPSAFE | KTHREAD_MUSTJOIN,
		    NULL, fn, (void *)(uintptr_t)i, &l[i], "ttmst%u", i) != 0)
			l[i] = NULL;
	for (i = 0; i < NTHR; i++) {
		CHECK(l[i] != NULL, "kthread_create");
		if (l[i] != NULL)
			kthread_join(l[i]);
	}
}

static void
t_atomic_long(void)
{
	atomic_long_set(&st_counter, 0);
	st_run_threads(th_atomic);
	CHECK(atomic_long_read(&st_counter) == NTHR * 1000000L,
	    "lost updates: %ld", atomic_long_read(&st_counter));
}

static void
t_threads(void)
{
	st_run_threads(th_bo);
	CHECK(st_wait_idle(), "%u left", st_live);
}

/* ---- PCI BAR as VRAM -------------------------------------------------- */

#define	BAR_WIN_SIZE	((bus_size_t)VRAM_PAGES << PAGE_SHIFT)
#define	BAR_WIN_OFF	((4ULL << 30) + (64ULL << 20))

static unsigned long
usec_since(const struct timeval *t0)
{
	struct timeval t;

	microuptime(&t);
	timersub(&t, t0, &t);
	return MAX(1, (unsigned long)t.tv_sec * 1000000 + t.tv_usec);
}

/* Bytes per microsecond is MB/s. Only meaningful on real hardware. */
static void
bar_speed(const char *what, volatile uint64_t *p, size_t len)
{
	unsigned long w, r;
	struct timeval t0;
	uint64_t sum = 0;
	size_t i;

	microuptime(&t0);
	for (i = 0; i < len / 8; i++)
		p[i] = i;
	wmb();
	sum += p[0];		/* posted writes have arrived */
	w = usec_since(&t0);
	microuptime(&t0);
	for (i = 0; i < len / 8; i++)
		sum += p[i];
	r = usec_since(&t0);
	CHECK(sum == (uint64_t)(len / 8) * (len / 8 - 1) / 2, "bad data");
	printf("ttm-selftest: speed %s (cpu%u): write %lu MB/s, read %lu MB/s\n",
	    what, cpu_index(curcpu()),
	    len / w, len / r);
}

/* drm_memcpy_from_wc() from the aperture, left filled by bar_speed(). */
static void
bar_stream(void *wc, size_t len)
{
	struct iosys_map src, dst;
	struct timeval t0;
	uint64_t *buf = kmem_alloc(len, KM_SLEEP);
	unsigned int bad = 0;
	unsigned long us;
	size_t i;

	iosys_map_set_vaddr_iomem(&src, wc);
	iosys_map_set_vaddr(&dst, buf);
	microuptime(&t0);
	drm_memcpy_from_wc(&dst, &src, len);
	us = usec_since(&t0);
	for (i = 0; i < len / 8; i++)
		bad += buf[i] != i;
	CHECK(bad == 0, "%u bad words", bad);
	printf("ttm-selftest: speed streaming read (cpu%u): %lu MB/s\n",
	    cpu_index(curcpu()), len / us);
	kmem_free(buf, len);
}

/*
 * Memory type selection, Intel SDM Vol.3A, "Page Attribute Table (PAT)":
 * PWT/PCD/PAT in the PTE index IA32_PAT, a register that exists per CPU. NetBSD
 * uses entry 1 (PWT) for WC; after reset that entry is WT, which on top of an
 * uncachable MTRR is plain uncached.
 */
static uint64_t st_pat[MAXCPUS];

static void
st_read_pat(void *a, void *b)
{
	st_pat[cpu_index(curcpu())] = rdmsr(MSR_CR_PAT);
}

static void
t_pat(void)
{
	volatile uint32_t *uc, *wc;
	unsigned int i, bad = 0;
	pt_entry_t puc, pwc;

	xc_wait(xc_broadcast(0, st_read_pat, NULL, NULL));
	for (i = 0; i < ncpu; i++) {
		if (((st_pat[i] >> 8) & 7) != 1) {	/* 1 = WC */
			bad++;
			printf("ttm-selftest: cpu%u: IA32_PAT %#jx, no WC\n", i,
			    (uintmax_t)st_pat[i]);
		}
	}
	printf("ttm-selftest: cpu0 IA32_PAT %#jx\n", (uintmax_t)st_pat[0]);
	CHECK(bad == 0, "write-combining is not set up on %u of %u CPUs", bad,
	    ncpu);

	uc = ioremap(st_bar_pa, PAGE_SIZE);
	wc = ioremap_wc(st_bar_pa, PAGE_SIZE);
	if (uc != NULL && wc != NULL) {
		puc = *kvtopte((vaddr_t)uc);
		pwc = *kvtopte((vaddr_t)wc);
		CHECK((puc & (PTE_PWT | PTE_PCD | PTE_PAT)) ==
		    (PTE_PWT | PTE_PCD), "UC pte %#jx", (uintmax_t)puc);
		CHECK((pwc & (PTE_PWT | PTE_PCD | PTE_PAT)) == PTE_PWT,
		    "WC pte %#jx", (uintmax_t)pwc);
	}
	iounmap(__UNVOLATILE(uc));
	iounmap(__UNVOLATILE(wc));
}

static void
t_ioremap(void)
{
	volatile uint32_t *uc, *wc, *odd, *pg[16];
	const unsigned int words = BAR_WIN_SIZE / 4;
	unsigned int i, bad = 0;
	paddr_t pa;

	uc = ioremap(st_bar_pa, BAR_WIN_SIZE);
	wc = ioremap_wc(st_bar_pa, BAR_WIN_SIZE);
	odd = ioremap(st_bar_pa + 3 * PAGE_SIZE + 0x124, PAGE_SIZE);
	CHECK(uc && wc && odd, "%p %p %p", uc, wc, odd);
	if (uc == NULL || wc == NULL || odd == NULL)
		goto out;
	CHECK(pmap_extract(pmap_kernel(), (vaddr_t)&wc[words - 1], &pa) &&
	    pa == st_bar_pa + BAR_WIN_SIZE - 4, "pa %#lx", (unsigned long)pa);

	/* Written through one mapping, read through the other. */
	for (i = 0; i < words; i++)
		wc[i] = i ^ 0x5aa5c33c;
	wmb();
	for (i = 0; i < words; i += 61)
		bad += uc[i] != (i ^ 0x5aa5c33c);
	CHECK(bad == 0, "%u bad words", bad);
	i = (3 * PAGE_SIZE + 0x124) / 4;
	CHECK(odd[0] == (i ^ 0x5aa5c33c), "unaligned mapping: %#x", odd[0]);
	odd[1] = 0x12345678;
	CHECK(uc[i + 1] == 0x12345678, "unaligned write: %#x", uc[i + 1]);

	/* Many mappings, released in a different order. */
	for (i = 0; i < 16; i++) {
		pg[i] = ioremap_wc(st_bar_pa + i * 16 * PAGE_SIZE, PAGE_SIZE);
		CHECK(pg[i] != NULL, "%u", i);
		if (pg[i])
			pg[i][0] = 0xb0b00000 + i;
	}
	wmb();
	for (i = 0; i < 16; i++) {
		unsigned int k = (i * 7) % 16;

		CHECK(uc[k * 16 * PAGE_SIZE / 4] == 0xb0b00000 + k, "%u", k);
		iounmap(__UNVOLATILE(pg[k]));
		CHECK(!pmap_extract(pmap_kernel(), (vaddr_t)pg[k], &pa),
		    "%u still mapped", k);
	}
	/* Speed with a single mapping, so no alias can influence the type. */
	iounmap(__UNVOLATILE(uc));
	iounmap(__UNVOLATILE(wc));
	wc = NULL;
	uc = ioremap(st_bar_pa, BAR_WIN_SIZE);
	CHECK(uc != NULL, "ioremap");
	if (uc != NULL)
		bar_speed("uncached", (volatile uint64_t *)uc, 256 * 1024);
	iounmap(__UNVOLATILE(uc));
	uc = NULL;
	wc = ioremap_wc(st_bar_pa, BAR_WIN_SIZE);
	CHECK(wc != NULL, "ioremap_wc");
	if (wc != NULL) {
		bar_speed("write-combining", (volatile uint64_t *)wc,
		    256 * 1024);
		bar_stream(__UNVOLATILE(wc), 256 * 1024);
	}
out:
	iounmap(__UNVOLATILE(uc));
	iounmap(__UNVOLATILE(wc));
	iounmap(__UNVOLATILE(odd));
}

/* Page-wise copy inside VRAM, as i915 does for lmem objects. */
static void
t_iomap_iter(void)
{
	struct ttm_kmap_iter_iomap dst, src;
	struct x86_bus_dmamap *dm;
	struct io_mapping iom;
	struct sg_table st;
	uint32_t *p;
	unsigned int i, bad = 0;
	const unsigned int n = 32;

	memset(&iom, 0, sizeof(iom));
	iom.base = st_bar_pa;
	iom.size = BAR_WIN_SIZE;
	dm = kmem_zalloc(sizeof(*dm), KM_SLEEP);
	dm->dm_nsegs = 1;
	dm->dm_segs[0].ds_addr = 0x100000;	/* arbitrary device address */
	dm->dm_segs[0].ds_len = BAR_WIN_SIZE;
	memset(&st, 0, sizeof(st));
	st.nents = 1;
	st.sgl[0].sg_dmamap = dm;

	p = ioremap_wc(st_bar_pa, BAR_WIN_SIZE);
	CHECK(p != NULL, "ioremap");
	if (p != NULL) {
		for (i = 0; i < n * PAGE_SIZE / 4; i++)
			p[i] = i * 31 + 7;
		wmb();
		/* The window start corresponds to device address 0x100000. */
		ttm_kmap_iter_iomap_init(&src, &iom, &st, 0x100000);
		/* dst: same table, shifted by n pages through "start". */
		ttm_kmap_iter_iomap_init(&dst, &iom, &st,
		    0x100000 - n * PAGE_SIZE);
		ttm_move_memcpy(false, n, &dst.base, &src.base);
		wmb();
		for (i = 0; i < n * PAGE_SIZE / 4; i++)
			bad += p[n * PAGE_SIZE / 4 + i] != i * 31 + 7;
		CHECK(bad == 0, "%u bad words", bad);
		iounmap(p);
	}
	kmem_free(dm, sizeof(*dm));
}

/* ---- Arc A770 checks --------------------------------------------------- */

/*
 * Offsets and fields: Linux 6.6 drivers/gpu/drm/i915/i915_reg.h (GU_CNTL) and
 * gt/intel_gt_regs.h (the others).
 */
#define	ARC_GU_CNTL		0x101010
#define	 ARC_LMEM_INIT		__BIT(7)
#define	ARC_TILE0_ADDR_RANGE	0x4900
#define	ARC_FLAT_CCS_BASE	0x4910
#define	ARC_FORCEWAKE_GT	0xa188
#define	ARC_FORCEWAKE_ACK_GT	0x130044
#define	ARC_MMIO_SIZE		0x200000

static bool
arc_window_ok(volatile uint8_t *mmio, uint64_t barsize, uint64_t fboff)
{
#define	RD(r)	(*(volatile uint32_t *)(mmio + (r)))
	uint32_t cntl, range, ccs;
	uint64_t total, usable;
	int i;

	cntl = RD(ARC_GU_CNTL);
	/* Wake the GT domain (masked-bit write) so 0x4900/0x4910 read back. */
	RD(ARC_FORCEWAKE_GT) = 0x00010001;
	for (i = 0; i < 1000 && !(RD(ARC_FORCEWAKE_ACK_GT) & 1); i++)
		DELAY(50);
	printf("ttm-selftest: arc: GU_CNTL %#x, forcewake %s\n", cntl,
	    i < 1000 ? "ok" : "TIMEOUT");
	range = RD(ARC_TILE0_ADDR_RANGE);
	ccs = RD(ARC_FLAT_CCS_BASE);
	RD(ARC_FORCEWAKE_GT) = 0x00010000;

	total = (uint64_t)((range & 0xffff) >> 8) << 30;
	usable = (uint64_t)(ccs >> 8) << 16;
	printf("ttm-selftest: arc: range %#x ccs %#x: %ju MiB, usable %ju MiB, "
	    "BAR %ju MiB\n", range, ccs, (uintmax_t)(total >> 20),
	    (uintmax_t)(usable >> 20), (uintmax_t)(barsize >> 20));
	if (cntl == 0xffffffff || !(cntl & ARC_LMEM_INIT))
		return false;
	if (usable == 0 || usable > total || usable < (8ULL << 30))
		return false;
	return barsize >= BAR_WIN_OFF + BAR_WIN_SIZE &&
	    usable >= BAR_WIN_OFF + BAR_WIN_SIZE && fboff < (1ULL << 30);
#undef RD
}

/* The register decoding, against a fake register block. */
static void
t_arc_decode(void)
{
	vaddr_t va = uvm_km_alloc(kernel_map, ARC_MMIO_SIZE, 0,
	    UVM_KMF_WIRED | UVM_KMF_ZERO);
	volatile uint8_t *m = (volatile uint8_t *)va;
#define	WR(r, v)	(*(volatile uint32_t *)(m + (r)) = (v))

	CHECK(va != 0, "alloc");
	if (va == 0)
		return;
	WR(ARC_FORCEWAKE_ACK_GT, 1);
	WR(ARC_GU_CNTL, ARC_LMEM_INIT);
	WR(ARC_TILE0_ADDR_RANGE, 16 << 8);
	WR(ARC_FLAT_CCS_BASE, ((0x3f8000000ULL >> 16) << 8) | 1);
	CHECK(arc_window_ok(m, 16ULL << 30, 0), "good card refused");
	CHECK(!arc_window_ok(m, 256ULL << 20, 0), "small BAR accepted");
	WR(ARC_FLAT_CCS_BASE, 0);
	CHECK(!arc_window_ok(m, 16ULL << 30, 0), "no CCS base accepted");
	WR(ARC_FLAT_CCS_BASE, 0xffffffff);
	WR(ARC_TILE0_ADDR_RANGE, 0xffffffff);
	WR(ARC_GU_CNTL, 0xffffffff);
	CHECK(!arc_window_ok(m, 16ULL << 30, 0), "dead card accepted");
#undef WR
	uvm_km_free(kernel_map, va, ARC_MMIO_SIZE, UVM_KMF_WIRED);
}

static int
st_pci_match(const struct pci_attach_args *pa)
{
	/* QEMU ivshmem-plain, docs/specs/ivshmem-spec.rst; Arc A770. */
	return pa->pa_id == PCI_ID_CODE(0x1af4, 0x1110) ||
	    pa->pa_id == PCI_ID_CODE(0x8086, 0x56a0);
}

/* Sets st_bar_pa if there is a device whose BAR may be written to. */
static void
st_find_bar(bool allow_arc)
{
	struct pci_attach_args pa;
	bus_addr_t addr, mmioaddr;
	bus_size_t size, mmiosize;
	pcireg_t type;
	int flags;
	void *mmio;
	bool ok;

	st_bar_pa = 0;
	if (!pci_find_device(&pa, st_pci_match)) {
		printf("ttm-selftest: no PCI device for the BAR pass\n");
		return;
	}
	type = pci_mapreg_type(pa.pa_pc, pa.pa_tag, PCI_BAR(2));
	if (PCI_MAPREG_TYPE(type) != PCI_MAPREG_TYPE_MEM ||
	    pci_mapreg_info(pa.pa_pc, pa.pa_tag, PCI_BAR(2), type, &addr, &size,
	    &flags) != 0 || addr == 0 ||
	    !(pci_conf_read(pa.pa_pc, pa.pa_tag, PCI_COMMAND_STATUS_REG) &
	    PCI_COMMAND_MEM_ENABLE)) {
		CHECK(false, "BAR 2 is not usable");
		return;
	}
	printf("ttm-selftest: PCI %04x:%04x BAR 2 at %#jx size %#jx\n",
	    PCI_VENDOR(pa.pa_id), PCI_PRODUCT(pa.pa_id), (uintmax_t)addr,
	    (uintmax_t)size);

	if (PCI_VENDOR(pa.pa_id) == 0x8086) {
		type = pci_mapreg_type(pa.pa_pc, pa.pa_tag, PCI_BAR(0));
		if (pci_mapreg_info(pa.pa_pc, pa.pa_tag, PCI_BAR(0), type,
		    &mmioaddr, &mmiosize, &flags) != 0 ||
		    mmiosize < ARC_MMIO_SIZE ||
		    (mmio = ioremap(mmioaddr, ARC_MMIO_SIZE)) == NULL) {
			CHECK(false, "cannot map the registers");
			return;
		}
		ok = arc_window_ok(mmio, size, 0);
		iounmap(mmio);
		CHECK(ok, "unexpected VRAM layout, not touching it");
		if (!ok || !allow_arc) {
			printf("ttm-selftest: arc: VRAM not written%s\n",
			    ok ? " (load with -b vram=true)" : "");
			return;
		}
	} else if (size < BAR_WIN_OFF + BAR_WIN_SIZE) {
		CHECK(false, "BAR too small");
		return;
	}
	st_bar_pa = addr + BAR_WIN_OFF;
}

/* ---- setup, teardown, runner ------------------------------------------ */

static int
st_dev_init(void)
{
	int err;

	drm_vma_offset_manager_init(&st_vma, 0x100000, 0x1000000);
	err = ttm_device_init(&st_bdev, &st_funcs, NULL, NULL, &st_vma, false,
	    false);
	if (err)
		return err;
	err = ttm_range_man_init_nocheck(&st_bdev, TTM_PL_TT, true, 1u << 18);
	if (err == 0)
		err = ttm_range_man_init_nocheck(&st_bdev, TTM_PL_VRAM, false,
		    VRAM_PAGES);
	return err;
}

static void
st_dev_fini(void)
{
	int err;

	CHECK(st_wait_idle(), "%u BOs left", st_live);
	drain_workqueue(st_bdev.wq);
	CHECK(atomic_read(&ttm_glob.bo_count) == 0, "bo_count %d",
	    atomic_read(&ttm_glob.bo_count));
	err = ttm_range_man_fini_nocheck(&st_bdev, TTM_PL_VRAM);
	CHECK(err == 0, "VRAM fini %d", err);
	err = ttm_range_man_fini_nocheck(&st_bdev, TTM_PL_TT);
	CHECK(err == 0, "TT fini %d", err);
	ttm_device_fini(&st_bdev);
	drm_vma_offset_manager_destroy(&st_vma);
}

/* Repeated full device lifetimes must not lose pages. */
static void
t_leak(void)
{
	struct ttm_buffer_object *bo;
	int64_t before, after;
	int round, i, err;

	before = uvm_availmem(false);
	for (round = 0; round < 8; round++) {
		err = st_dev_init();
		CHECK(err == 0, "init %d", err);
		if (err)
			return;
		for (i = 0; i < 6; i++) {
			st_caching = i % 3;
			bo = st_bo_new(ttm_bo_type_kernel, 1000 + i, &pl_tt,
			    &err);
			CHECK(bo != NULL, "err %d", err);
			if (bo == NULL)
				continue;
			CHECK(st_bo_pattern(bo, i, true) == 0, "write");
			ttm_bo_put(bo);
		}
		st_caching = ttm_cached;
		st_dev_fini();
	}
	after = uvm_availmem(false);
	/* 48 buffers = 48k pages went through; allow for unrelated noise. */
	CHECK(before - after < 1000, "lost %jd pages",
	    (intmax_t)(before - after));
}

static const struct st_test {
	const char *name;
	void (*fn)(void);
	bool baronly, ramonly;
} st_tests[] = {
	{ "pages", t_pages, .ramonly = true },
	{ "memcpy_wc", t_memcpy_wc, .ramonly = true },
	{ "atomic_long", t_atomic_long, .ramonly = true },
	{ "resv_usage", t_resv_usage, .ramonly = true },
	{ "arc_decode", t_arc_decode, .ramonly = true },
	{ "pat", t_pat, .baronly = true },
	{ "ioremap", t_ioremap, .baronly = true },
	{ "iomap_iter", t_iomap_iter, .baronly = true },
	{ "vmap_scattered", t_vmap_scattered, .ramonly = true },
	{ "bo_basic", t_bo_basic },
	{ "bo_zeroed", t_bo_zeroed },
	{ "move", t_move },
	{ "evict", t_evict },
	{ "swap", t_swap },
	{ "fenced", t_fenced },
	{ "threads", t_threads },
	{ "kmap_partial", t_kmap_partial },
};

static void
st_one(const char *name, void (*fn)(void))
{
	const unsigned int before = st_fails;
	struct timeval t0;

	printf("ttm-selftest: run  %s/%s\n", st_pass, name);
	microuptime(&t0);
	fn();
	printf("ttm-selftest: %s %s/%s (%lu ms)\n",
	    st_fails == before ? "ok  " : "BAD ", st_pass, name,
	    usec_since(&t0) / 1000);
}

static int
st_run_pass(const char *pass)
{
	unsigned int i;
	int err;

	st_pass = pass;
	err = st_dev_init();
	if (err) {
		printf("ttm-selftest: device init failed: %d\n", err);
		return EIO;
	}
	for (i = 0; i < __arraycount(st_tests); i++) {
		if (st_bar_pa ? st_tests[i].ramonly : st_tests[i].baronly)
			continue;
		st_one(st_tests[i].name, st_tests[i].fn);
	}
	st_dev_fini();
	return 0;
}

static int
st_run(bool allow_arc)
{
	int err;

	st_checks = st_fails = 0;
	spin_lock_init(&st_flock);
	st_vram = uvm_km_alloc(kernel_map, (vsize_t)VRAM_PAGES << PAGE_SHIFT, 0,
	    UVM_KMF_WIRED | UVM_KMF_ZERO);
	if (st_vram == 0)
		return ENOMEM;
	st_bar_pa = 0;
	err = st_run_pass("ram");
	if (err == 0) {
		st_one("leak", t_leak);
		st_find_bar(allow_arc);
		if (st_bar_pa != 0)
			err = st_run_pass("bar");
	}
	if (err)
		atomic_inc_uint(&st_fails);
	CHECK(st_fences == 0, "%u fences leaked", st_fences);
	uvm_km_free(kernel_map, st_vram, (vsize_t)VRAM_PAGES << PAGE_SHIFT,
	    UVM_KMF_WIRED);
	printf("ttm-selftest: %s, %u checks, %u failures\n",
	    st_fails ? "FAILED" : "PASSED", st_checks, st_fails);
	return st_fails ? EIO : 0;
}

static int
ttm_lx_selftest_modcmd(modcmd_t cmd, void *arg)
{
	bool vram = false;

	switch (cmd) {
	case MODULE_CMD_INIT:
		if (arg != NULL)
			(void)prop_dictionary_get_bool((prop_dictionary_t)arg,
			    "vram", &vram);
		return st_run(vram);
	case MODULE_CMD_FINI:
		return 0;
	default:
		return ENOTTY;
	}
}
