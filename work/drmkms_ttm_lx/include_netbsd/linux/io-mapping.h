/* New code for the NetBSD Arc driver, not from Linux. */
/*
 * linux/io-mapping.h - NetBSD shim override (Arc A770 / DG2 port, Phase 2).
 * Pulls in NetBSD's own linux/io-mapping.h (which has the older _atomic names)
 * and adds the _local aliases newer TTM uses. Same semantics on a kernel with
 * no preemptible kmap. Upstream: Linux include/linux/io-mapping.h.
 */
#ifndef _TTMSHIM_LINUX_IO_MAPPING_H_
#define _TTMSHIM_LINUX_IO_MAPPING_H_

#include_next <linux/io-mapping.h>

/*
 * NetBSD's io_mapping_map_atomic_wc() allows one mapping at a time, while TTM
 * holds source and destination together. Implemented in the glue C file.
 */
void *ttm_nb_io_mapping_map_local_wc(struct io_mapping *, unsigned long);
void ttm_nb_io_mapping_unmap_local(const void *);
#define io_mapping_map_local_wc		ttm_nb_io_mapping_map_local_wc
#define io_mapping_unmap_local		ttm_nb_io_mapping_unmap_local

#endif /* _TTMSHIM_LINUX_IO_MAPPING_H_ */
