/* New code for the NetBSD Arc driver, not from Linux. */
/*
 * linux/mutex.h - NetBSD shim override (Arc A770 / DG2 port, Phase 2).
 * Pulls in NetBSD's own linux/mutex.h and adds DEFINE_MUTEX, which it lacks.
 * Linux statically initialises the mutex; NetBSD's struct mutex needs a
 * runtime mutex_init(). Runtime-TODO (NetBSD): the module init must
 * linux_mutex_init() each DEFINE_MUTEX'd mutex before first use.
 * Upstream: Linux include/linux/mutex.h.
 */
#ifndef _TTMSHIM_LINUX_MUTEX_H_
#define _TTMSHIM_LINUX_MUTEX_H_

#include_next <linux/mutex.h>

#ifndef DEFINE_MUTEX
#define DEFINE_MUTEX(name)	struct mutex name
#endif

#endif /* _TTMSHIM_LINUX_MUTEX_H_ */
