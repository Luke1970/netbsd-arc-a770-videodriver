/* New code for the NetBSD Arc driver, not from Linux. */
/*
 * linux/gfp.h - NetBSD shim override for the DRM/TTM Linux-compat layer.
 * Part of the Arc A770 / DG2 port (Phase 2); see notes/fase2-ttm-shim-gap.md.
 *
 * Pulls in NetBSD's own linux/gfp.h (GFP_* flags) via #include_next and adds
 * the Linux page-allocation API that NetBSD's shim lacks (its GEM/old-TTM paths
 * used uvm/bus_dma directly and never needed it). The new TTM page pool
 * (drm/ttm/ttm_pool.c) does use it.
 *
 * Only prototypes/thin inlines here; the out-of-line implementations belong in
 * the forthcoming glue C file (planned linux_gfp_uvm.c) built on
 * uvm_pglistalloc()/uvm_pglistfree(), mirroring OpenBSD's inteldrm gfp.c.
 * Upstream reference: Linux include/linux/gfp.h.
 */
#ifndef _TTMSHIM_LINUX_GFP_H_
#define _TTMSHIM_LINUX_GFP_H_

#include_next <linux/gfp.h>

/* Allocation hints NetBSD's gfp.h lacks; harmless to treat as no-ops here. */
#ifndef __GFP_NOMEMALLOC
#define __GFP_NOMEMALLOC	0
#endif
#ifndef __GFP_KSWAPD_RECLAIM
#define __GFP_KSWAPD_RECLAIM	0
#endif

struct page *alloc_pages(unsigned int gfp_mask, unsigned int order);
struct page *alloc_pages_node(int nid, unsigned int gfp_mask, unsigned int order);
void __free_pages(struct page *page, unsigned int order);

static inline struct page *alloc_page(unsigned int gfp_mask)
{
	return alloc_pages(gfp_mask, 0);
}

static inline void __free_page(struct page *page)
{
	__free_pages(page, 0);
}

#endif /* _TTMSHIM_LINUX_GFP_H_ */
