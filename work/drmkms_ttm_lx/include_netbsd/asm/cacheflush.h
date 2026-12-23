/* New code for the NetBSD Arc driver, not from Linux. */
/*
 * asm/cacheflush.h - Phase-3 i915 probe compat shim (NetBSD).
 *
 * The upstream Linux i915 (gt/intel_engine.h) includes <asm/cacheflush.h> for
 * CPU cache-line flush primitives. NetBSD's drm2 shim has no asm/cacheflush.h;
 * the actual cache helper the driver calls (drm_clflush_virt_range) lives in
 * <drm/drm_cache.h>, which NetBSD provides. This shim only needs to satisfy the
 * include and expose clflush building blocks for x86. See NetBSD x86/cpufunc.h.
 */
#ifndef _ASM_CACHEFLUSH_H_SHIM_
#define _ASM_CACHEFLUSH_H_SHIM_
#include <asm/page.h>
/* x86 clflush is exposed by NetBSD via drm/drm_cache.h; nothing else required
 * by the device-info/pci compile path. Intentionally minimal for the probe. */
#endif /* _ASM_CACHEFLUSH_H_SHIM_ */
