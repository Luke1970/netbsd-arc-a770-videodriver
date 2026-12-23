/* New code for the NetBSD Arc driver, not from Linux. */
/*
 * linux/bitops.h - NetBSD shim override (Arc A770 / DG2 port, Phase 2).
 * Pulls in NetBSD's own linux/bitops.h via #include_next and adds __fls
 * (zero-based index of the most-significant set bit). Upstream: Linux
 * include/linux/bitops.h; built on NetBSD fls64().
 */
#ifndef _TTMSHIM_LINUX_BITOPS_H_
#define _TTMSHIM_LINUX_BITOPS_H_

#include_next <linux/bitops.h>

#ifndef __fls
static inline unsigned long __fls(unsigned long x)
{
	return fls64(x) - 1;
}
#endif

#endif /* _TTMSHIM_LINUX_BITOPS_H_ */
