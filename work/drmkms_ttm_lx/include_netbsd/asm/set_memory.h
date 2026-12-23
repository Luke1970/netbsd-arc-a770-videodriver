/* New code for the NetBSD Arc driver, not from Linux. */
/*
 * asm/set_memory.h - NetBSD shim for the DRM/TTM Linux-compat layer.
 * Part of the Arc A770 / DG2 port (Phase 2); see notes/fase2-ttm-shim-gap.md.
 *
 * Linux arch/x86/include/asm/set_memory.h changes the cache attribute of the
 * kernel linear mapping. On NetBSD the attribute is applied in each mapping
 * (PMAP_WRITE_COMBINE / PMAP_NOCACHE in pgprot_t); these functions only flush
 * the caches for the change of type. Implementation: ttm_glue_netbsd.c.
 */
#ifndef _ASM_SET_MEMORY_H_
#define _ASM_SET_MEMORY_H_

struct page;

int set_pages_wb(struct page *page, int numpages);
int set_pages_array_wc(struct page **pages, int numpages);
int set_pages_array_uc(struct page **pages, int numpages);

#endif /* _ASM_SET_MEMORY_H_ */
