/* New code for the NetBSD Arc driver, not from Linux. */
/*
 * drm/drm_cache.h - NetBSD shim override (Arc A770 / DG2 port, Phase 2).
 * Pulls in NetBSD's own header via #include_next and adds drm_memcpy_from_wc
 * (iosys_map form) used by ttm_bo_util. Implementation in the glue C file.
 * Upstream reference: Linux include/drm/drm_cache.h.
 */
#ifndef _TTMSHIM_DRM_CACHE_H_
#define _TTMSHIM_DRM_CACHE_H_

#include_next <drm/drm_cache.h>

struct iosys_map;
void drm_memcpy_from_wc(struct iosys_map *dst, const struct iosys_map *src,
    unsigned long len);

#endif /* _TTMSHIM_DRM_CACHE_H_ */
