/* New code for the NetBSD Arc driver, not from Linux. */
/*
 * drm/drm_vma_manager.h - NetBSD shim override (Arc A770 / DG2 port, Phase 2).
 * Pulls in NetBSD's own header via #include_next and adds the two node helpers
 * the TTM bo layer uses. Implementations in the glue C file.
 * Upstream reference: Linux include/drm/drm_vma_manager.h.
 */
#ifndef _TTMSHIM_DRM_VMA_MANAGER_H_
#define _TTMSHIM_DRM_VMA_MANAGER_H_

#include_next <drm/drm_vma_manager.h>

struct address_space;
void drm_vma_node_unmap(struct drm_vma_offset_node *node,
    struct address_space *file_mapping);
void drm_vma_node_reset(struct drm_vma_offset_node *node);

#endif /* _TTMSHIM_DRM_VMA_MANAGER_H_ */
