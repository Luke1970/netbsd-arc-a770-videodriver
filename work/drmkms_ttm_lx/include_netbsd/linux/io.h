/* New code for the NetBSD Arc driver, not from Linux. */
/*
 * linux/io.h - NetBSD shim override (Arc A770 / DG2 port, Phase 2).
 * Pulls in NetBSD's own linux/io.h via #include_next and adds the ioremap /
 * memremap family the new TTM resource code uses (NetBSD's drm maps I/O via
 * bus_space directly, so the shim lacks these). Prototypes only; the glue C
 * file implements them on bus_space_map(). Upstream: Linux include/linux/io.h.
 */
#ifndef _TTMSHIM_LINUX_IO_H_
#define _TTMSHIM_LINUX_IO_H_

#include_next <linux/io.h>

/*
 * __iomem: NetBSD has no central definition; each imported Linux driver file
 * defines it locally (often empty, e.g. i915 intel_uncore.h). TTM only needs
 * the empty annotation.
 */
#ifndef __iomem
#define __iomem
#endif

#ifndef MEMREMAP_WB
#define MEMREMAP_WB	(1 << 0)
#define MEMREMAP_WT	(1 << 1)
#define MEMREMAP_WC	(1 << 2)
#endif

void *ioremap(phys_addr_t offset, size_t size);
void *ioremap_wc(phys_addr_t offset, size_t size);
void *ioremap_cache(phys_addr_t offset, size_t size);
void iounmap(void *addr);
void *memremap(resource_size_t offset, size_t size, unsigned long flags);
void memunmap(void *addr);

#endif /* _TTMSHIM_LINUX_IO_H_ */
