/* New code for the NetBSD Arc driver, not from Linux. */
/*
 * i915_gem.h - minimal stand-in so that i915_ttm_buddy_manager.c (Linux 6.6)
 * builds without the whole i915 header tree. Only GEM_BUG_ON is needed.
 */
#ifndef _ARC_COMPAT_I915_GEM_H_
#define _ARC_COMPAT_I915_GEM_H_
#include <sys/systm.h>
#define GEM_BUG_ON(x)	KASSERT(!(x))
#endif
