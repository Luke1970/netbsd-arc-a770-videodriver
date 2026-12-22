/*
 * ttm_netbsd_glue.c - NetBSD glue for the Linux 6.6 TTM core.
 *
 * Part of the Intel Arc A770 (DG2) port to NetBSD. The imported TTM core
 * (ttm_pool.c, ttm_resource.c, ttm_device.c, ttm_bo*.c, ttm_tt.c) calls a set
 * of Linux-compat symbols that NetBSD's drm2 shim does not already provide
 * (the old TTM allocated through bus_dma/uao directly, under NetBSD-native
 * names). This file supplies those symbols. Where a NetBSD primitive exists
 * the glue is a thin wrapper; where it does not, the path is a placeholder
 * that logs once via TTM_NB_TODO so it is visible during bring-up.
 *
 * Symbols already implemented elsewhere in the drmkms modules (dma_resv old
 * API, io_mapping, kmap, bus_dma) are resolved at module load and are only
 * *wrapped* here, not reimplemented.
 *
 * References:
 *   - NetBSD uvm_pglistalloc(9), pmap(9) PMAP_DIRECT_MAP (x86),
 *     VM_PAGE_TO_PHYS / PHYS_TO_VM_PAGE (uvm/uvm_page.h).
 *   - NetBSD linux/dma-resv.h (old exclusive/shared +_rcu reservation API).
 *   - Linux include/linux/{gfp,mm,highmem,dma-resv}.h for the expected
 *     semantics of the symbols implemented below.
 */

#include <sys/cdefs.h>
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/kmem.h>
#include <sys/queue.h>
#include <sys/sysctl.h>
#include <sys/module.h>
#include <sys/errno.h>
#include <sys/mutex.h>
#include <sys/rbtree.h>
#include <sys/atomic.h>
#include <sys/cpu.h>
#include <sys/xcall.h>

#include <machine/cpufunc.h>
#include <machine/cpuvar.h>
#include <machine/specialreg.h>
#include <x86/fpu.h>

#include <dev/mm.h>		/* mm_md_direct_mapped_phys() */

#include <uvm/uvm_extern.h>
#include <uvm/uvm_page.h>
#include <uvm/uvm_pglist.h>

#include <linux/mm.h>
#include <linux/gfp.h>
#include <linux/highmem.h>
#include <linux/scatterlist.h>
#include <linux/dma-mapping.h>
#include <linux/dma-fence.h>
#include <linux/dma-resv.h>
#include <linux/sched.h>
#include <linux/slab.h>
#include <linux/io.h>
#include <linux/io-mapping.h>
#include <asm/set_memory.h>
#include <linux/iosys-map.h>
#include <linux/shmem_fs.h>
#include <linux/debugfs.h>

#include <drm/drm_vma_manager.h>
#include <drm/drm_cache.h>
#include <drm/drm_managed.h>

#include "ttm_netbsd_debug.h"

/* ---- NetBSD module registration -------------------------------------- */

/*
 * The imported Linux ttm_module.c uses module_init()/module_exit(), which the
 * NetBSD module loader ignores. Provide a NetBSD MODULE() so drmkms_ttm_lx can
 * actually be modload(8)ed. It is a driver-class library module that depends on
 * the drmkms core (for the drm/dma_resv/uvm-compat symbols resolved at load).
 * Modelled on NetBSD's own drm2/ttm/ttm_module.c.
 */
MODULE(MODULE_CLASS_DRIVER, drmkms_ttm_lx, "drmkms");

void ttm_device_module_init(void);	/* ttm_device.c */
void ttm_device_module_fini(void);

static void ttm_nb_iomap_init(void);
static void ttm_nb_pat_init(void);
static int ttm_nb_iomap_fini(void);

static int
drmkms_ttm_lx_modcmd(modcmd_t cmd, void *arg)
{
	switch (cmd) {
	case MODULE_CMD_INIT:
		ttm_device_module_init();
		ttm_nb_iomap_init();
		ttm_nb_pat_init();
		TTM_NB_LOG(TTM_NB_INFO,
		    "drmkms_ttm_lx loaded: new (Linux 6.6) TTM core + glue");
		return 0;
	case MODULE_CMD_AUTOUNLOAD:
		return EBUSY;
	case MODULE_CMD_FINI:
		if (ttm_nb_iomap_fini() != 0)
			return EBUSY;
		ttm_device_module_fini();
		return 0;
	default:
		return ENOTTY;
	}
}

/* ---- glue debug knob ------------------------------------------------- */

unsigned int ttm_nb_debug = TTM_NB_INFO;

SYSCTL_SETUP(sysctl_ttm_nb_setup, "ttm-nb glue debug sysctl")
{
	/*
	 * hw.ttmnb_debug: runtime bitmask, see ttm_netbsd_debug.h. Auto-run
	 * when this file is linked into a module whose modcmd invokes the
	 * SYSCTL_SETUP link set; otherwise ttm_nb_debug is patchable via ddb.
	 */
	sysctl_createv(clog, 0, NULL, NULL,
	    CTLFLAG_READWRITE, CTLTYPE_INT, "ttmnb_debug",
	    SYSCTL_DESCR("Intel Arc/TTM NetBSD glue debug bitmask"),
	    NULL, 0, &ttm_nb_debug, 0,
	    CTL_HW, CTL_CREATE, CTL_EOL);
}

/* ---- single-node NUMA backing (see linux/mmzone.h shim) -------------- */

/*
 * ttm_pool derives a default pool size from NODE_DATA(0)->node_zones[0]
 * managed-page count. NetBSD is non-NUMA; expose the whole managed page
 * count as node 0. Set from uvmexp at first use.
 */
unsigned long linux_numa_node0;

static void
ttm_nb_numa_init(void)
{
	if (linux_numa_node0 == 0) {
		linux_numa_node0 = uvmexp.npages;
		TTM_NB_LOG(TTM_NB_INFO, "numa node0 managed pages = %lu",
		    linux_numa_node0);
	}
}

/* ---- struct page helpers -------------------------------------------- */

/*
 * NetBSD's struct page aliases a uvm vm_page via its p_vmp member
 * (container_of in linux/shmem_fs.h). Translate both ways through the
 * physical address and the amd64 direct map.
 */

static inline paddr_t
ttm_nb_page_to_phys(const struct page *page)
{
	/* uvm_vm_page_to_phys() takes a non-const vm_page; the read is pure. */
	return VM_PAGE_TO_PHYS(&((struct page *)page)->p_vmp);
}

/*
 * The PMAP_DIRECT_MAP macros of sys/arch/x86/include/pmap.h are only visible
 * under _KERNEL_OPT, which modules are not built with, so use the function
 * mm_md_direct_mapped_phys() (sys/arch/x86/x86/mm_md.c or machdep.c), as
 * sys/external/bsd/drm2/linux/linux_kmap.c does.
 */
void *
page_address(const struct page *page)
{
	const paddr_t pa = ttm_nb_page_to_phys(page);
	vaddr_t va;

	if (!mm_md_direct_mapped_phys(pa, &va))
		panic("%s: pa %#lx is not direct-mapped", __func__,
		    (unsigned long)pa);
	return (void *)va;
}

struct page *
virt_to_page(const void *kaddr)
{
	paddr_t pa;

	/*
	 * Do not use trunc_page()/round_page() in this file: linux/mm.h
	 * redefines PAGE_MASK to the inverse of NetBSD's, which breaks them.
	 */
	if (!pmap_extract(pmap_kernel(), (vaddr_t)kaddr, &pa))
		return NULL;
	return container_of(PHYS_TO_VM_PAGE(pa), struct page, p_vmp);
}

void
clear_page(void *kaddr)
{
	memset(kaddr, 0, PAGE_SIZE);
}

void
clear_highpage(struct page *page)
{
	clear_page(page_address(page));
}

void
copy_highpage(struct page *to, struct page *from)
{
	memcpy(page_address(to), page_address(from), PAGE_SIZE);
}

void
mark_page_accessed(struct page *page)
{
	/* LRU aging hint only; NetBSD manages page aging itself. */
	TTM_NB_LOG(TTM_NB_TRACE, "mark_page_accessed %p (noop)", page);
}

void
put_page(struct page *page)
{
	/*
	 * TTM pool pages are object-less and wired; there is no Linux-style
	 * page refcount to drop. Callers use put_page only on the error path
	 * right after alloc_pages, so release the single page here.
	 * Runtime-TODO: verify no double-free once the pool DMA path is live.
	 */
	TTM_NB_LOG(TTM_NB_DBG, "put_page %p -> free one page", page);
	__free_pages(page, 0);
}

/* ---- page allocation (uvm_pglistalloc) ------------------------------- */

struct page *
alloc_pages(unsigned int gfp, unsigned int order)
{
	struct pglist mlist;
	struct vm_page *vmp;
	paddr_t high = ~(paddr_t)0;
	int npages = 1 << order;
	/*
	 * TTM tries high orders first with __GFP_NORETRY and falls back to
	 * smaller ones, so those must fail quickly instead of making
	 * uvm_pglistalloc(9) reclaim memory until a contiguous run appears.
	 */
	const int waitok = (gfp & __GFP_NORETRY) == 0;
	int i;

	ttm_nb_numa_init();

	/* Honor the one constraint TTM actually uses. */
	if ((gfp & __GFP_DMA32) != 0)
		high = 0xffffffffUL;

	TAILQ_INIT(&mlist);
	/* nsegs = 1 => physically contiguous run of 2^order pages. */
	if (uvm_pglistalloc((psize_t)npages << PAGE_SHIFT, 0, high,
	    PAGE_SIZE, 0, &mlist, 1, waitok) != 0) {
		TTM_NB_LOG(TTM_NB_DBG, "alloc_pages order=%u FAILED", order);
		return NULL;
	}
	vmp = TAILQ_FIRST(&mlist);

	if ((gfp & __GFP_ZERO) != 0) {
		/* Zero through the amd64 direct map (no extra pmap dep). */
		for (i = 0; i < npages; i++)
			memset(page_address(
			    container_of(&vmp[i], struct page, p_vmp)),
			    0, PAGE_SIZE);
	}
	TTM_NB_LOG(TTM_NB_DBG, "alloc_pages order=%u pa=%#lx", order,
	    (unsigned long)VM_PAGE_TO_PHYS(vmp));
	return container_of(vmp, struct page, p_vmp);
}

struct page *
alloc_pages_node(int nid, unsigned int gfp, unsigned int order)
{
	/* Single node: ignore nid (see linux/numa.h shim). */
	(void)nid;
	return alloc_pages(gfp, order);
}

void
__free_pages(struct page *page, unsigned int order)
{
	struct pglist mlist;
	int npages = 1 << order;
	int i;

	TAILQ_INIT(&mlist);
	for (i = 0; i < npages; i++)
		TAILQ_INSERT_TAIL(&mlist, &page[i].p_vmp, pageq.queue);
	uvm_pglistfree(&mlist);
	TTM_NB_LOG(TTM_NB_DBG, "__free_pages order=%u", order);
}

/* ---- short-lived single-page mappings -------------------------------- */

/*
 * Map one physical page with the given PMAP_* cache flags (0 = write-back).
 * Each call has its own KVA, so any number may be held at once. That costs a
 * TLB shootdown per page. Runtime-TODO: a per-CPU window if it shows up in
 * profiles.
 */
static void *
ttm_nb_map_page(paddr_t pa, u_int cacheflags)
{
	vaddr_t va;

	va = uvm_km_alloc(kernel_map, PAGE_SIZE, 0,
	    UVM_KMF_VAONLY | UVM_KMF_WAITVA);
	pmap_kenter_pa(va, pa, VM_PROT_READ | VM_PROT_WRITE, cacheflags);
	pmap_update(pmap_kernel());
	return (void *)va;
}

static void
ttm_nb_unmap_page(const void *vaddr)
{
	/* linux/mm.h's PAGE_MASK is the inverse of NetBSD's, see above. */
	vaddr_t va = (vaddr_t)vaddr & ~(vaddr_t)(PAGE_SIZE - 1);

	pmap_kremove(va, PAGE_SIZE);
	pmap_update(pmap_kernel());
	uvm_km_free(kernel_map, va, PAGE_SIZE, UVM_KMF_VAONLY);
}

void *
kmap_local_page_prot(struct page *page, pgprot_t prot)
{
	if ((prot & PMAP_CACHE_MASK) == 0)
		return page_address(page);
	return ttm_nb_map_page(ttm_nb_page_to_phys(page),
	    prot & PMAP_CACHE_MASK);
}

void
kunmap_local(const void *vaddr)
{
	paddr_t pa;

	/* The direct map is permanent. */
	if (mm_md_direct_mapped_io(__UNCONST(vaddr), &pa))
		return;
	ttm_nb_unmap_page(vaddr);
}

/* linux/io-mapping.h: one write-combined page of a device aperture. */
void *
ttm_nb_io_mapping_map_local_wc(struct io_mapping *map, unsigned long offset)
{
	KASSERT(offset <= map->size - PAGE_SIZE);
	return ttm_nb_map_page(map->base + offset, PMAP_WRITE_COMBINE);
}

void
ttm_nb_io_mapping_unmap_local(const void *vaddr)
{
	ttm_nb_unmap_page(vaddr);
}

/* ---- page cache attributes (asm/set_memory.h) ------------------------ */

/*
 * Linux changes the attribute of the linear mapping itself. NetBSD keeps the
 * direct map write-back and applies WC/UC in the mapping that is used, so a
 * page has aliases with different types. Intel SDM Vol.3A, "Programming the
 * PAT", requires flushing the caches when a page changes type; do that here,
 * so no stale or dirty line of the direct map survives the transition.
 */
static int
ttm_nb_flush_pages(struct page **pages, int n)
{
	drm_clflush_pages(pages, n);
	return 0;
}

int
set_pages_array_wc(struct page **pages, int n)
{
	return ttm_nb_flush_pages(pages, n);
}

int
set_pages_array_uc(struct page **pages, int n)
{
	return ttm_nb_flush_pages(pages, n);
}

int
set_pages_wb(struct page *page, int n)
{
	int i;

	for (i = 0; i < n; i++)
		drm_clflush_virt_range(page_address(page + i), PAGE_SIZE);
	return 0;
}

/* ---- scatterlist ----------------------------------------------------- */

struct scatterlist *
sg_next(struct scatterlist *sg)
{
	/* No chained tables in the TTM pool path yet. */
	TTM_NB_TODO("sg_next: assumes a non-chained scatterlist");
	return sg + 1;
}

/* ---- dma_resv: map the Linux 6.x usage API onto NetBSD's old API ----- */

int
dma_resv_reserve_fences(struct dma_resv *obj, unsigned int num_fences)
{
	return dma_resv_reserve_shared(obj, num_fences);
}

/*
 * NetBSD's reservation object (sys/external/bsd/drm2/linux/linux_dma_resv.c)
 * has the Linux 5.x model: one exclusive fence plus a list of shared ones.
 * Adding an exclusive fence there drops all others, and a waiter for
 * "shared" ignores the exclusive fence if there is any shared one, because the
 * old rule was that every new fence comes after the ones it replaces. The
 * Linux 6.x usage API (include/linux/dma-resv.h) promises neither, so both
 * have to be made up for here, or TTM would free memory that is still in use.
 *
 * KERNEL and WRITE map to exclusive, READ and BOOKKEEP to shared.
 */
void
dma_resv_add_fence(struct dma_resv *obj, struct dma_fence *fence,
    enum dma_resv_usage usage)
{
	struct dma_fence *excl, **shared;
	unsigned int i, n;
	int error;

	if (usage != DMA_RESV_USAGE_KERNEL && usage != DMA_RESV_USAGE_WRITE) {
		dma_resv_add_shared_fence(obj, fence);
		return;
	}

	/* Take references to everything add_excl_fence would drop. */
	error = dma_resv_get_fences_rcu(obj, &excl, &n, &shared);
	if (error) {
		/* Out of memory: wait for the others instead of losing them. */
		(void)dma_resv_wait_timeout(obj, DMA_RESV_USAGE_BOOKKEEP,
		    false, MAX_SCHEDULE_TIMEOUT);
		dma_resv_add_excl_fence(obj, fence);
		return;
	}
	dma_resv_add_excl_fence(obj, fence);

	/*
	 * The emptied list kept its capacity, so the old shared fences fit.
	 */
	for (i = 0; i < n; i++) {
		if (shared[i]->context != fence->context &&
		    !dma_fence_is_signaled(shared[i]))
			dma_resv_add_shared_fence(obj, shared[i]);
		dma_fence_put(shared[i]);
	}
	kfree(shared);

	/*
	 * A busy older exclusive fence of another context has no slot in this
	 * model. Rare (TTM waits or uses one context per engine), so wait.
	 */
	if (excl != NULL) {
		if (excl->context != fence->context &&
		    !dma_fence_is_signaled(excl))
			(void)dma_fence_wait(excl, false);
		dma_fence_put(excl);
	}
}

long
dma_resv_wait_timeout(struct dma_resv *obj, enum dma_resv_usage usage,
    bool intr, unsigned long timeout)
{
	long ret;

	/* The exclusive fence first, always; see above. */
	ret = dma_resv_wait_timeout_rcu(obj, false, intr, timeout);
	if (ret <= 0 || usage < DMA_RESV_USAGE_READ)
		return ret;
	return dma_resv_wait_timeout_rcu(obj, true, intr,
	    timeout == 0 ? 0 : (unsigned long)ret);
}

bool
dma_resv_test_signaled(struct dma_resv *obj, enum dma_resv_usage usage)
{
	if (!dma_resv_test_signaled_rcu(obj, false))
		return false;
	return usage < DMA_RESV_USAGE_READ ||
	    dma_resv_test_signaled_rcu(obj, true);
}

/*
 * Unlocked fence iterator: works on a snapshot that holds a reference to each
 * fence. Unlike Linux it does not restart when the object changes meanwhile,
 * which its users must tolerate anyway as they do not hold the lock.
 */
void
dma_resv_iter_begin(struct dma_resv_iter *cursor, struct dma_resv *obj,
    enum dma_resv_usage usage)
{
	memset(cursor, 0, sizeof(*cursor));
	cursor->obj = obj;
	cursor->usage = usage;
}

void
dma_resv_iter_end(struct dma_resv_iter *cursor)
{
	unsigned int i;

	for (i = 0; i < cursor->nfences; i++)
		dma_fence_put(cursor->fences[i]);
	kfree(cursor->fences);
	cursor->fences = NULL;
	cursor->nfences = 0;
	cursor->fence = NULL;
}

struct dma_fence *
dma_resv_iter_next_unlocked(struct dma_resv_iter *cursor)
{
	/* Like Linux, skip fences that have signalled. */
	while (cursor->index < cursor->nfences) {
		cursor->fence = cursor->fences[cursor->index++];
		if (!dma_fence_is_signaled(cursor->fence))
			return cursor->fence;
	}
	return cursor->fence = NULL;
}

struct dma_fence *
dma_resv_iter_first_unlocked(struct dma_resv_iter *cursor)
{
	struct dma_fence *excl = NULL;
	int error;

	dma_resv_iter_end(cursor);
	cursor->index = 0;
	if (cursor->usage < DMA_RESV_USAGE_READ) {
		excl = dma_resv_get_excl_rcu(cursor->obj);
		if (excl == NULL)
			return NULL;
		cursor->fences = kmalloc(sizeof(excl), GFP_KERNEL);
		cursor->fences[0] = excl;
		cursor->nfences = 1;
	} else {
		/* With a NULL fencep the exclusive fence is in the array. */
		error = dma_resv_get_fences_rcu(cursor->obj, NULL,
		    &cursor->nfences, &cursor->fences);
		if (error) {
			printf("ttm-nb: %s: error %d\n", __func__, error);
			cursor->nfences = 0;
			cursor->fences = NULL;
			return NULL;
		}
	}
	return dma_resv_iter_next_unlocked(cursor);
}

/* ---- drm vma / cache ------------------------------------------------- */

void
drm_vma_node_unmap(struct drm_vma_offset_node *node,
    struct address_space *file_mapping)
{
	(void)node;
	(void)file_mapping;
	/* Used to drop userspace CPU mappings on buffer move/evict. */
	TTM_NB_TODO("drm_vma_node_unmap: no userspace mapping teardown yet");
}

void
drm_vma_node_reset(struct drm_vma_offset_node *node)
{
	/* NetBSD's node also holds a rwlock(9) and an rbtree(3) of files. */
	drm_vma_node_init(node);
}

/*
 * Streaming load from write-combining memory: MOVNTDQA fetches a whole line at
 * a time, where a plain load is one uncached PCIe read each. Intel SDM Vol.2,
 * "MOVNTDQA"; Linux 6.6 drivers/gpu/drm/drm_cache.c does the same. src must be
 * 16-byte aligned and len a multiple of 64.
 */
static void
ttm_nb_memcpy_stream(char *d, const char *s, size_t len)
{
	size_t n;

	while (len > 0) {
		/* fpu_kern_enter() blocks preemption: at most a page a time. */
		n = MIN(len, PAGE_SIZE);
		len -= n;
		fpu_kern_enter();
		for (; n > 0; n -= 64, s += 64, d += 64) {
			__asm volatile(
			    "movntdqa   (%0), %%xmm0\n\t"
			    "movntdqa 16(%0), %%xmm1\n\t"
			    "movntdqa 32(%0), %%xmm2\n\t"
			    "movntdqa 48(%0), %%xmm3\n\t"
			    "movups %%xmm0,   (%1)\n\t"
			    "movups %%xmm1, 16(%1)\n\t"
			    "movups %%xmm2, 32(%1)\n\t"
			    "movups %%xmm3, 48(%1)"
			    : : "r" (s), "r" (d) : "memory");
		}
		fpu_kern_leave();
	}
}

void
drm_memcpy_from_wc(struct iosys_map *dst, const struct iosys_map *src,
    unsigned long len)
{
	/* Device memory is in ordinary KVA on x86, so both kinds are pointers. */
	const char *s = src->is_iomem ? src->vaddr_iomem : src->vaddr;
	char *d = dst->is_iomem ? dst->vaddr_iomem : dst->vaddr;
	size_t n = 0;

	if (((uintptr_t)s & 15) == 0 && (cpu_feature[1] & CPUID2_SSE41)) {
		n = len & ~63UL;
		/* Order against earlier stores, which may be in WC buffers. */
		x86_mfence();
		ttm_nb_memcpy_stream(d, s, n);
	}
	if (n < len)
		memcpy(d + n, s + n, len - n);
}

/* ---- write-combining on every CPU -------------------------------------- */

/*
 * NetBSD 11.99.11 bug: cpu_attach() (sys/arch/x86/x86/cpu.c) calls pat_init()
 * for each CPU, but always runs on the boot CPU, and cpu_hatch() does not call
 * it. The other CPUs keep the reset value of IA32_PAT, where the entry the
 * pmap uses for WC means WT, i.e. uncached for a PCI BAR. Load the boot CPU's
 * value on all of them. Sequence: Intel SDM Vol.3A, "Programming the PAT" and
 * "MTRR Considerations in MP Systems". With a kernel that has
 * patches/x86-pat-init-ap.diff this finds nothing to do.
 */
static uint64_t ttm_nb_pat_want;
static unsigned int ttm_nb_pat_fixed;

static void
ttm_nb_pat_read_xc(void *a, void *b)
{
	ttm_nb_pat_want = rdmsr(MSR_CR_PAT);
}

static void
ttm_nb_pat_fix_xc(void *a, void *b)
{
	u_long psl, cr0;

	if (rdmsr(MSR_CR_PAT) == ttm_nb_pat_want)
		return;
	kpreempt_disable();
	psl = x86_read_psl();
	x86_disable_intr();
	cr0 = rcr0();
	lcr0((cr0 | CR0_CD) & ~CR0_NW);
	wbinvd();
	tlbflushg();
	wrmsr(MSR_CR_PAT, ttm_nb_pat_want);
	wbinvd();
	tlbflushg();
	lcr0(cr0);
	x86_write_psl(psl);
	kpreempt_enable();
	atomic_inc_uint(&ttm_nb_pat_fixed);
}

static void
ttm_nb_pat_init(void)
{
	xc_wait(xc_unicast(0, ttm_nb_pat_read_xc, NULL, NULL,
	    &cpu_info_primary));
	if (((ttm_nb_pat_want >> 8) & 7) != 1) {
		printf("ttm-nb: boot CPU has no write-combining PAT entry\n");
		return;
	}
	xc_wait(xc_broadcast(0, ttm_nb_pat_fix_xc, NULL, NULL));
	printf("ttm-nb: write-combining enabled on %u more CPUs\n",
	    ttm_nb_pat_fixed);
}

/* ---- io remap (device BAR / VRAM mapping) ---------------------------- */

/*
 * Map device memory by CPU physical address, as Linux ioremap() does. This
 * deliberately bypasses bus_space_map(9): on x86 that claims the range in an
 * extent, which fails while genfb(4) still has the boot framebuffer mapped at
 * the start of the same BAR. The caller owns the device, so no other
 * arbitration is lost. iounmap() is not told the size, hence the tree.
 */
struct ttm_nb_iomap {
	struct rb_node	im_node;
	vaddr_t		im_va;		/* page-aligned start; the key */
	vsize_t		im_size;	/* page-aligned size */
};

static int
ttm_nb_iomap_cmp(void *cookie, const void *va, const void *vb)
{
	const struct ttm_nb_iomap *a = va, *b = vb;

	return a->im_va < b->im_va ? -1 : a->im_va > b->im_va;
}

static int
ttm_nb_iomap_cmp_key(void *cookie, const void *vn, const void *vk)
{
	const struct ttm_nb_iomap *n = vn;
	const vaddr_t *k = vk;

	return n->im_va < *k ? -1 : n->im_va > *k;
}

static const rb_tree_ops_t ttm_nb_iomap_ops = {
	.rbto_compare_nodes = ttm_nb_iomap_cmp,
	.rbto_compare_key = ttm_nb_iomap_cmp_key,
	.rbto_node_offset = offsetof(struct ttm_nb_iomap, im_node),
};

static kmutex_t ttm_nb_iomap_lock;
static rb_tree_t ttm_nb_iomaps;
static unsigned int ttm_nb_niomaps;

static void
ttm_nb_iomap_init(void)
{
	mutex_init(&ttm_nb_iomap_lock, MUTEX_DEFAULT, IPL_NONE);
	rb_tree_init(&ttm_nb_iomaps, &ttm_nb_iomap_ops);
}

/* EBUSY while a consumer still has device memory mapped. */
static int
ttm_nb_iomap_fini(void)
{
	if (ttm_nb_niomaps != 0) {
		printf("ttm-nb: %u ioremap mappings leaked\n", ttm_nb_niomaps);
		return EBUSY;
	}
	mutex_destroy(&ttm_nb_iomap_lock);
	return 0;
}

static void *
ttm_nb_ioremap(paddr_t pa, size_t size, u_int cacheflags)
{
	const vaddr_t off = pa & (PAGE_SIZE - 1);
	struct ttm_nb_iomap *im;
	vsize_t sz, i;
	vaddr_t va;

	if (size == 0 || pa + size < pa)
		return NULL;
	pa -= off;
	sz = PAGE_ALIGN(size + off);
	va = uvm_km_alloc(kernel_map, sz, 0, UVM_KMF_VAONLY | UVM_KMF_NOWAIT);
	if (va == 0)
		return NULL;
	for (i = 0; i < sz; i += PAGE_SIZE)
		pmap_kenter_pa(va + i, pa + i, VM_PROT_READ | VM_PROT_WRITE,
		    cacheflags);
	pmap_update(pmap_kernel());

	im = kmem_alloc(sizeof(*im), KM_SLEEP);
	im->im_va = va;
	im->im_size = sz;
	mutex_enter(&ttm_nb_iomap_lock);
	(void)rb_tree_insert_node(&ttm_nb_iomaps, im);
	ttm_nb_niomaps++;
	mutex_exit(&ttm_nb_iomap_lock);
	TTM_NB_LOG(TTM_NB_DBG, "ioremap pa=%#lx size=%#lx flags=%#x",
	    (unsigned long)pa, (unsigned long)sz, cacheflags);
	return (void *)(va + off);
}

void *
ioremap(phys_addr_t offset, size_t size)
{
	return ttm_nb_ioremap(offset, size, PMAP_NOCACHE);
}

void *
ioremap_wc(phys_addr_t offset, size_t size)
{
	return ttm_nb_ioremap(offset, size, PMAP_WRITE_COMBINE);
}

void *
ioremap_cache(phys_addr_t offset, size_t size)
{
	return ttm_nb_ioremap(offset, size, PMAP_WRITE_BACK);
}

void
iounmap(void *addr)
{
	const vaddr_t va = (vaddr_t)addr & ~(vaddr_t)(PAGE_SIZE - 1);
	struct ttm_nb_iomap *im;

	if (addr == NULL)
		return;
	mutex_enter(&ttm_nb_iomap_lock);
	im = rb_tree_find_node(&ttm_nb_iomaps, &va);
	if (im != NULL) {
		rb_tree_remove_node(&ttm_nb_iomaps, im);
		ttm_nb_niomaps--;
	}
	mutex_exit(&ttm_nb_iomap_lock);
	if (im == NULL)
		panic("%s: %p was not mapped by ioremap", __func__, addr);
	pmap_kremove(va, im->im_size);
	pmap_update(pmap_kernel());
	uvm_km_free(kernel_map, va, im->im_size, UVM_KMF_VAONLY);
	kmem_free(im, sizeof(*im));
}

void *
memremap(resource_size_t offset, size_t size, unsigned long flags)
{
	/* Linux tries WB, then WT, then WC; WB always works on x86. */
	if (flags & (MEMREMAP_WB | MEMREMAP_WT))
		return ttm_nb_ioremap(offset, size, PMAP_WRITE_BACK);
	if (flags & MEMREMAP_WC)
		return ttm_nb_ioremap(offset, size, PMAP_WRITE_COMBINE);
	return NULL;
}

void
memunmap(void *addr)
{
	iounmap(addr);
}

/* ---- dma mapping (bus_dma) ------------------------------------------- */

/*
 * TTM's DMA pool maps pages for device DMA. Real glue uses bus_dmamap_*;
 * placeholders for now. dma_mapping_error reports success so the non-DMA
 * pool path (the default on a discrete GPU with its own VRAM) proceeds.
 */
dma_addr_t
dma_map_page(struct device *dev, struct page *page, size_t offset,
    size_t size, enum dma_data_direction dir)
{
	(void)dev; (void)offset; (void)size; (void)dir;
	TTM_NB_TODO("dma_map_page: bus_dma not wired; returns phys");
	return (dma_addr_t)ttm_nb_page_to_phys(page);
}

void
dma_unmap_page(struct device *dev, dma_addr_t addr, size_t size,
    enum dma_data_direction dir)
{
	(void)dev; (void)addr; (void)size; (void)dir;
}

int
dma_mapping_error(struct device *dev, dma_addr_t addr)
{
	(void)dev; (void)addr;
	return 0;
}

/* ---- misc ------------------------------------------------------------ */

/* synchronize_shrinkers() is a no-op static inline in the shrinker.h shim. */

/*
 * Swap storage. Linux uses an unlinked shmem file; here it is an anonymous UVM
 * object, uao_create(9), whose pages the pagedaemon can write to swap. struct
 * file is only an opaque handle for it in ttm_tt.c.
 */
struct file *
shmem_file_setup(const char *name, loff_t size, unsigned long flags)
{
	return (struct file *)uao_create(PAGE_ALIGN(size), 0);
}

void
fput(struct file *file)
{
	uao_detach((struct uvm_object *)file);
}

/* Copy one page to (out = true) or from the swap object. */
int
ttm_nb_swap_copy(struct file *file, unsigned long i, struct page *page,
    bool out)
{
	struct uvm_object *uobj = (struct uvm_object *)file;
	struct page *sp;

	/* Reads the page in from swap if needed, and wires it. */
	sp = shmem_read_mapping_page_gfp(uobj, i, GFP_KERNEL);
	if (IS_ERR(sp))
		return PTR_ERR(sp);
	if (out) {
		copy_highpage(sp, page);
		set_page_dirty(sp);
	} else {
		copy_highpage(page, sp);
	}
	uvm_obj_unwirepages(uobj, i << PAGE_SHIFT, (i + 1) << PAGE_SHIFT);
	return 0;
}

/* ---- drm managed resources (ttm_bo_vm fault fallback) ---------------- */

int
drmm_add_action_or_reset(struct drm_device *dev, drmres_release_t action,
    void *data)
{
	/*
	 * Registers a teardown callback tied to the drm_device lifetime. Used
	 * once, to free the fault dummy page. Not wired to a NetBSD teardown
	 * list yet, so report success without registering (the single dummy
	 * page is reclaimed when the device's page pool is torn down).
	 * Runtime-TODO: hook into a real device-managed release list.
	 */
	(void)dev; (void)action; (void)data;
	TTM_NB_TODO("drmm_add_action_or_reset: cleanup not registered");
	return 0;
}

/* ---- vmalloc_to_page (pmap lookup) ----------------------------------- */

struct page *
vmalloc_to_page(const void *addr)
{
	paddr_t pa;

	if (pmap_extract(pmap_kernel(), (vaddr_t)addr, &pa))
		return container_of(PHYS_TO_VM_PAGE(pa), struct page, p_vmp);
	TTM_NB_LOG(TTM_NB_DBG, "vmalloc_to_page %p: not mapped", addr);
	return NULL;
}

/* ---- dma coherent alloc (bus_dma) — placeholder ---------------------- */

/*
 * The DMA (coherent) pool path. A discrete GPU with its own VRAM uses the
 * non-DMA pool by default, so these are placeholders for now; real glue uses
 * bus_dmamem_alloc + bus_dmamem_map. Returning NULL makes the DMA pool report
 * allocation failure rather than hand out a bad pointer.
 */
void *
dma_alloc_attrs(struct device *dev, size_t size, dma_addr_t *dma_handle,
    unsigned int gfp, unsigned long attrs)
{
	(void)dev; (void)size; (void)gfp; (void)attrs;
	TTM_NB_TODO("dma_alloc_attrs: bus_dmamem not wired");
	if (dma_handle != NULL)
		*dma_handle = 0;
	return NULL;
}

void
dma_free_attrs(struct device *dev, size_t size, void *cpu_addr,
    dma_addr_t dma_handle, unsigned long attrs)
{
	(void)dev; (void)size; (void)cpu_addr; (void)dma_handle; (void)attrs;
}

/* ---- debugfs (TTM debug nodes) — no-op ------------------------------- */

/*
 * TTM creates debugfs nodes for pool/resource statistics. NetBSD has no
 * debugfs; make these no-ops. Statistics remain reachable via the glue log
 * (hw.ttmnb_debug) and, later, sysctl.
 */
struct dentry *
debugfs_create_dir(const char *name, struct dentry *parent)
{
	(void)name; (void)parent;
	return NULL;
}

void
debugfs_remove(struct dentry *dentry)
{
	(void)dentry;
}

void
debugfs_create_atomic_t(const char *name, unsigned short mode,
    struct dentry *parent, atomic_t *value)
{
	(void)name; (void)mode; (void)parent; (void)value;
}
