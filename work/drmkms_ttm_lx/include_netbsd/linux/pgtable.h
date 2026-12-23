/* New code for the NetBSD Arc driver, not from Linux. */
/*
 * linux/pgtable.h - OpenBSD's version, with what TTM needs besides.
 */
#ifndef _TTMSHIM_LINUX_PGTABLE_H_
#define _TTMSHIM_LINUX_PGTABLE_H_

#include_next <linux/pgtable.h>
#include <linux/mm_types.h>	/* pgprot_t for drm/ttm/ttm_caching.h */

/*
 * NetBSD's pgprot_t holds VM_PROT_* bits plus PMAP_* cache flags, which vmap()
 * passes to pmap_kenter_pa(9); see sys/uvm/uvm_pmap.h.
 * boot_cpu_data.x86 is only used as ">3", which is true on amd64.
 */
#include <uvm/uvm_extern.h>
static inline pgprot_t
pgprot_writecombine(pgprot_t prot)
{
	return (prot & ~PMAP_CACHE_MASK) | PMAP_WRITE_COMBINE;
}
static inline pgprot_t
pgprot_noncached(pgprot_t prot)
{
	return (prot & ~PMAP_CACHE_MASK) | PMAP_NOCACHE;
}
static const struct ttmshim_boot_cpu_data { int x86; } boot_cpu_data __unused = {
	.x86 = 6
};

#endif
