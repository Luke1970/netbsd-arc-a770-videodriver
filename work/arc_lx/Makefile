# Makefile - module "arc_lx": Intel Arc A770 (DG2) driver under construction.
# Sources: work/arc_lx (new code) and the buddy allocator of Linux 6.6. Needs
# drmkms_ttm_lx. Build with scripts/build-module.sh or build-on-netbsd.sh.

.include "../Makefile.inc"

# The directory "work" of the project. The default is right for a copy of this
# file in build/nbsd-src/sys/modules/*.
ARC_TOP?=	${.CURDIR}/../../../../../work
LINUX=	${ARC_TOP}/../build/linux-6.6	# made by scripts/linux-source.sh
WTTM=	${ARC_TOP}/drmkms_ttm_lx
OTHER=	${ARC_TOP}/third-party
WARC=	${ARC_TOP}/arc_lx

CPPFLAGS+=	-I${WARC}/include_netbsd -I${LINUX}/drivers/gpu/drm/i915
CPPFLAGS+=	-I${OTHER}/mesa-24.0.9/include
CPPFLAGS+=	-I${LINUX}/include		# <drm/ttm/*.h>, <drm/drm_buddy.h>
CPPFLAGS+=	-I${WTTM}/include_netbsd	# new code: headers that NetBSD lacks
CPPFLAGS+=	-I${OTHER}/openbsd/include

.include "../drmkms/Makefile.inc"
CPPFLAGS+=	-I${S}/external/bsd/drm2/dist/include/uapi/drm	# "drm.h", for Mesa's header

KMOD=	arc_lx
.PATH:	${WARC} ${LINUX}/drivers/gpu/drm ${LINUX}/drivers/gpu/drm/i915
CPPFLAGS+=	-include ${WTTM}/ttm_namespace_netbsd.h

WARNS=	1
CWARNFLAGS+=	-Wno-missing-field-initializers -Wno-shadow
CWARNFLAGS+=	-Wno-unused-function -Wno-unused-variable
CWARNFLAGS+=	-Wno-pointer-arith -Wno-format

SRCS=	arc_lx_netbsd.c drm_buddy.c i915_ttm_buddy_manager.c

.include <bsd.kmodule.mk>
