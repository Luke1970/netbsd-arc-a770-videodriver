# Makefile - module "ttm_lx_selftest" (Arc A770 / DG2 port, Phase 2)
#
# Functional self-test for drmkms_ttm_lx; see
# tests/ttm_lx_selftest/ttm_lx_selftest.c. Same include setup as
# sys/modules/drmkms_ttm_lx/Makefile, including the ttmlx_ namespace header.

.include "../Makefile.inc"        # sets ${S} (sys dir) + common/include + DIAGNOSTIC

# Staging roots in the project tree (outside the NetBSD src tree):
# The directory "work" of the project. The default is right for a copy of this
# file in build/nbsd-src/sys/modules/*.
ARC_TOP?=	${.CURDIR}/../../../../../work
LINUX=	${ARC_TOP}/../build/linux-6.6	# made by scripts/linux-source.sh
WTTM=	${ARC_TOP}/drmkms_ttm_lx
OTHER=	${ARC_TOP}/third-party

# --- Overrides FIRST: Linux drm/ttm headers, then the extra compat shims ---
CPPFLAGS+=	-I${LINUX}/include		# <drm/ttm/*.h>, <drm/drm_buddy.h>
CPPFLAGS+=	-I${WTTM}/include_netbsd	# new code: headers that NetBSD lacks
CPPFLAGS+=	-I${OTHER}/openbsd/include

.include "../drmkms/Makefile.inc" # THEN the standard drm2 include paths + -D's

KMOD=	ttm_lx_selftest

.PATH:	${ARC_TOP}/../tests/ttm_lx_selftest
.PATH:	${WTTM}
CPPFLAGS+=	-I${WTTM}            # for "ttm_debug_netbsd.h"
# Rename all global ttm_* symbols to ttmlx_*: GENERIC has the old drm2 TTM built
# in, and sys/kern/subr_kobj.c rejects modules that redefine kernel symbols.
CPPFLAGS+=	-include ${WTTM}/ttm_namespace_netbsd.h

# Reduce warning noise; we are hunting REAL errors, not style:
WARNS=	1
CWARNFLAGS+=	-Wno-missing-field-initializers
CWARNFLAGS+=	-Wno-shadow
CWARNFLAGS+=	-Wno-unused-function
CWARNFLAGS+=	-Wno-unused-variable
# void* pointer arithmetic is a GNU extension the TTM code relies on; NetBSD's
# strict build makes it an error. Allow it for the probe (the real port builds
# imported Linux source with relaxed warnings too).
CWARNFLAGS+=	-Wno-pointer-arith
# Linux uses %llu for u64; on NetBSD/LP64 u64 is unsigned long. The real port
# fixes the format strings; tolerate the mismatch for the probe.
CWARNFLAGS+=	-Wno-format

SRCS=	ttm_lx_selftest.c

.include <bsd.kmodule.mk>
