# Makefile - module "arc_lx": Intel Arc A770 (DG2) driver under construction.
# Sources in the project tree: work/arc_lx (own code), work/arc_lx/linux (Linux
# 6.6, near-verbatim). Needs drmkms_ttm_lx. Build with scripts/build-module.sh.

.include "../Makefile.inc"

# The directory "work" of the project. The default is right for a copy of this
# file in build/nbsd-src/sys/modules/*.
ARC_TOP?=	${.CURDIR}/../../../../../work
WLX=	${ARC_TOP}/drmkms_ttm_lx/linux
WSHIM=	${ARC_TOP}/drmkms_ttm_lx/shim
WGLUE=	${ARC_TOP}/drmkms_ttm_lx/glue
WARC=	${ARC_TOP}/arc_lx

CPPFLAGS+=	-I${WARC}/compat -I${WARC}/include -I${WARC}/linux
CPPFLAGS+=	-I${WLX}/include
CPPFLAGS+=	-I${WSHIM}/include

.include "../drmkms/Makefile.inc"

KMOD=	arc_lx
.PATH:	${WARC} ${WARC}/linux
CPPFLAGS+=	-include ${WGLUE}/ttm_lx_namespace.h

WARNS=	1
CWARNFLAGS+=	-Wno-missing-field-initializers -Wno-shadow
CWARNFLAGS+=	-Wno-unused-function -Wno-unused-variable
CWARNFLAGS+=	-Wno-pointer-arith -Wno-format

SRCS=	arc_lx.c drm_buddy.c i915_ttm_buddy_manager.c

.include <bsd.kmodule.mk>
