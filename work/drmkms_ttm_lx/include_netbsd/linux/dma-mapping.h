/* New code for the NetBSD Arc driver, not from Linux. */
/*
 * linux/dma-mapping.h - NetBSD shim override (Arc A770 / DG2 port, Phase 2).
 * Pulls in NetBSD's own linux/dma-mapping.h via #include_next and adds the
 * Linux DMA API the new TTM pool uses and NetBSD's shim lacks (its GEM/old-TTM
 * paths used bus_dma directly). Prototypes only; implementations belong in the
 * forthcoming glue C file (bus_dma based). Upstream: Linux
 * include/linux/dma-mapping.h.
 */
#ifndef _TTMSHIM_LINUX_DMA_MAPPING_H_
#define _TTMSHIM_LINUX_DMA_MAPPING_H_

#include_next <linux/dma-mapping.h>

#ifndef DMA_ATTR_FORCE_CONTIGUOUS
#define DMA_ATTR_FORCE_CONTIGUOUS	0UL
#endif

struct page;

dma_addr_t dma_map_page(struct device *dev, struct page *page,
    size_t offset, size_t size, enum dma_data_direction dir);
void dma_unmap_page(struct device *dev, dma_addr_t addr, size_t size,
    enum dma_data_direction dir);
int dma_mapping_error(struct device *dev, dma_addr_t addr);
void *dma_alloc_attrs(struct device *dev, size_t size, dma_addr_t *dma_handle,
    unsigned int gfp, unsigned long attrs);
void dma_free_attrs(struct device *dev, size_t size, void *cpu_addr,
    dma_addr_t dma_handle, unsigned long attrs);

#endif /* _TTMSHIM_LINUX_DMA_MAPPING_H_ */
