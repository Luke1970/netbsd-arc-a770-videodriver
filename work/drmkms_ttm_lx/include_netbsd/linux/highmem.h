/* New code for the NetBSD Arc driver, not from Linux. */
/*
 * linux/highmem.h - NetBSD shim override for the DRM/TTM Linux-compat layer.
 * Part of the Arc A770 / DG2 port (Phase 2); see notes/fase2-ttm-shim-gap.md.
 *
 * Pulls in NetBSD's own linux/highmem.h via #include_next and only adds
 * PageHighMem, which NetBSD's shim lacks. amd64 is a 64-bit, fully direct-
 * mapped platform: there is no high memory, so PageHighMem() is always false.
 * Upstream reference: Linux include/linux/page-flags.h (PageHighMem).
 */
#ifndef _TTMSHIM_LINUX_HIGHMEM_H_
#define _TTMSHIM_LINUX_HIGHMEM_H_

#include_next <linux/highmem.h>
#include <linux/mm_types.h>	/* pgprot_t */

/* Local (non-preemptible) kmap helpers + highpage copy the TTM tt path uses. */
void *kmap_local_page_prot(struct page *page, pgprot_t prot);
void kunmap_local(const void *vaddr);
void copy_highpage(struct page *to, struct page *from);

#ifndef PageHighMem
#define PageHighMem(p)	(0)
#endif

#endif /* _TTMSHIM_LINUX_HIGHMEM_H_ */
