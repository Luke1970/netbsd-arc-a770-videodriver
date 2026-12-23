/* New code for the NetBSD Arc driver, not from Linux. */
/*
 * linux/atomic.h - NetBSD shim override (Arc A770 / DG2 port, Phase 2).
 * Pulls in NetBSD's own linux/atomic.h via #include_next and adds the
 * atomic_long add/sub helpers the TTM pool uses. Upstream: Linux
 * include/linux/atomic.h; built on NetBSD atomic_add(9). Like Linux, these
 * void operations imply no memory ordering.
 */
#ifndef _TTMSHIM_LINUX_ATOMIC_H_
#define _TTMSHIM_LINUX_ATOMIC_H_

#include <sys/atomic.h>
#include_next <linux/atomic.h>

static inline void atomic_long_add(long d, atomic_long_t *a)
{
	atomic_add_long(&a->al_v, d);
}
static inline void atomic_long_sub(long d, atomic_long_t *a)
{
	atomic_add_long(&a->al_v, -d);
}

#endif /* _TTMSHIM_LINUX_ATOMIC_H_ */
