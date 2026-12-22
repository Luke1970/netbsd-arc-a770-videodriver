# Makefile - module "arc_lx": Intel Arc A770 (DG2) driver under construction.
# Sources in the project tree: work/arc-lx (own code), work/arc-lx/linux (Linux
# 6.6, near-verbatim). Needs drmkms_ttm_lx. Build with work/build-module.sh.

.include "../Makefile.inc"

# The directory "work" of the project; this one is work/nbsd-src/sys/modules/*.
ARC_TOP?=	${.CURDIR}/../../../..
WLX=	${ARC_TOP}/fase2-ttm-linux
WSHIM=	${ARC_TOP}/fase2-ttm/shim
WGLUE=	${ARC_TOP}/fase2-ttm/glue
WARC=	${ARC_TOP}/arc-lx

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
