/* New code for the NetBSD Arc driver, not from Linux. */
/*
 * drm/drm_managed.h - NetBSD shim (Arc A770 / DG2 port, Phase 2).
 *
 * NetBSD's drm2 has no drm_managed.h. The new TTM uses exactly one entry of
 * the managed-resource API, in ttm_bo_vm.c: drmm_add_action_or_reset(), to
 * schedule a cleanup callback that runs when the drm_device is torn down.
 * Provide the minimal declaration; the implementation lives in the glue C
 * file. Upstream reference: Linux include/drm/drm_managed.h.
 */
#ifndef _TTMSHIM_DRM_MANAGED_H_
#define _TTMSHIM_DRM_MANAGED_H_

struct drm_device;
typedef void (*drmres_release_t)(struct drm_device *dev, void *res);

int drmm_add_action_or_reset(struct drm_device *dev, drmres_release_t action,
    void *data);

#endif /* _TTMSHIM_DRM_MANAGED_H_ */
