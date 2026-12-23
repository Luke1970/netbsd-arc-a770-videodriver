/* New code for the NetBSD Arc driver, not from Linux. */
/*
 * linux/build_bug.h - NetBSD shim override (Arc A770 / DG2 port, Phase 2).
 * NetBSD's BUILD_BUG_ON maps to CTASSERT, whose bit-field width must be a
 * compile-time constant; the __builtin_constant_p()?: idiom used in
 * <drm/ttm/ttm_device.h> is not foldable there. Use Linux's function-scope
 * form instead: a non-constant condition becomes a (harmless) VLA sizeof, a
 * constant-true condition yields a negative array size and fails to compile,
 * exactly as intended. Upstream: Linux include/linux/build_bug.h.
 */
#ifndef _TTMSHIM_LINUX_BUILD_BUG_H_
#define _TTMSHIM_LINUX_BUILD_BUG_H_

#include_next <linux/build_bug.h>

#undef BUILD_BUG_ON
#define BUILD_BUG_ON(cond)	((void)sizeof(char[1 - 2 * !!(cond)]))

#endif /* _TTMSHIM_LINUX_BUILD_BUG_H_ */
