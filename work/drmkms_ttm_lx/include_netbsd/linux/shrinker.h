/* New code for the NetBSD Arc driver, not from Linux. */
/*
 * linux/shrinker.h - NetBSD shim override (Arc A770 / DG2 port, Phase 2).
 * NetBSD's shrinker API predates Linux 6.6: register_shrinker takes only the
 * shrinker, and SHRINK_EMPTY / synchronize_shrinkers do not exist. Bridge them
 * minimally. Upstream: Linux include/linux/shrinker.h.
 */
#ifndef _TTMSHIM_LINUX_SHRINKER_H_
#define _TTMSHIM_LINUX_SHRINKER_H_

#include_next <linux/shrinker.h>

/* Swallow the printf-style name arguments of Linux 6.6 register_shrinker.
 * The inner call is blue-painted, so it resolves to NetBSD's 1-arg function. */
#define register_shrinker(shrinker, ...)	register_shrinker(shrinker)

#ifndef SHRINK_EMPTY
#define SHRINK_EMPTY	(~0UL - 1)	/* "nothing to scan", distinct from SHRINK_STOP */
#endif

static inline void synchronize_shrinkers(void) { }

#endif /* _TTMSHIM_LINUX_SHRINKER_H_ */
