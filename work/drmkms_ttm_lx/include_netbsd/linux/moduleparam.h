/* New code for the NetBSD Arc driver, not from Linux. */
/*
 * linux/moduleparam.h - NetBSD shim override (Arc A770 / DG2 port, Phase 2).
 * NetBSD's module_param supports int/uint/bool/charp; the TTM pool uses an
 * "ulong" parameter (page_pool_size). Map it onto uint for now.
 * Runtime-TODO (NetBSD): add a real unsigned-long module parameter type if the
 * full 64-bit range of page_pool_size must be settable.
 */
#ifndef _TTMSHIM_LINUX_MODULEPARAM_H_
#define _TTMSHIM_LINUX_MODULEPARAM_H_

#include_next <linux/moduleparam.h>

#ifndef MTYPE_ulong
#define MTYPE_ulong	MTYPE_uint
#endif

#endif /* _TTMSHIM_LINUX_MODULEPARAM_H_ */
