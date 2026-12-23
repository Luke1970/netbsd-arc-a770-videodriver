/* New code for the NetBSD Arc driver, not from Linux. */
/*
 * linux/mm.h - NetBSD shim override for the DRM/TTM Linux-compat layer.
 * Part of the Arc A770 / DG2 port (Phase 2); see notes/fase2-ttm-shim-gap.md.
 *
 * Pulls in NetBSD's own linux/mm.h via #include_next and adds the two page
 * lookup helpers the new TTM page pool needs and NetBSD's shim lacks.
 * Implementations belong in the forthcoming glue C file (see linux/gfp.h).
 * Upstream reference: Linux include/linux/mm.h (virt_to_page, vmalloc_to_page).
 */
#ifndef _TTMSHIM_LINUX_MM_H_
#define _TTMSHIM_LINUX_MM_H_

#include_next <linux/mm.h>

struct page *virt_to_page(const void *kaddr);
struct page *vmalloc_to_page(const void *addr);

/*
 * mm-fault types used by the TTM vm-fault interface in <drm/ttm/ttm_bo.h>.
 * NetBSD routes faults through uvm (ttm_bo_vm.c glue); these are just the type
 * names the prototypes need. Upstream: Linux include/linux/mm_types.h.
 */
#ifndef _TTMSHIM_VM_FAULT_T
#define _TTMSHIM_VM_FAULT_T
typedef unsigned int vm_fault_t;
struct vm_fault;
struct vm_area_struct;
#endif

/* Page content helpers (implementations in the glue C file; see linux/gfp.h). */
void *page_address(const struct page *page);
void clear_page(void *kaddr);
void clear_highpage(struct page *page);

/* Forward decls so debugfs prototypes in <drm/ttm/ttm_pool.h> etc. are visible
 * (NetBSD's shim does not pull these in early enough). */
struct seq_file;
struct dentry;

/* Page lifecycle helpers used by the TTM tt path. */
void put_page(struct page *page);
void mark_page_accessed(struct page *page);
static inline bool want_init_on_free(void) { return false; }

#endif /* _TTMSHIM_LINUX_MM_H_ */
