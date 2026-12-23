# Makefile - EXPERIMENTAL module "drmkms_ttm_lx"  (Arc A770 / DG2 port, Phase 2)
#
# PURPOSE
#   Round 2 of the new-TTM compile-probe. Identical goal to drmkms_ttm_new, but
#   the TTM source and the drm/ttm/*.h headers are taken from UPSTREAM LINUX
#   instead of OpenBSD. Round 1 (drmkms_ttm_new) showed that OpenBSD's TTM
#   headers carry OpenBSD-isms (vm_page_t, vm_fault_t, mtx_init,
#   ttm_resource_manager_func::kern_free) that pollute the gap signal. Using the
#   Linux source matches NetBSD's own porting method (dist/drm = raw Linux + the
#   nbsd-namespace compat shim) and isolates the genuine class (A) shim gaps.
#   Findings are recorded in notes/fase2-ttm-shim-gap.md.
#
# SOURCE LAYOUT
#   ${WTTM}/*_netbsd.[ch]     new code, between TTM and NetBSD
#   ${WTTM}/include_netbsd    new code: headers that NetBSD's Linux layer lacks
#   ${LINUX}                  TTM of Linux 6.6: work/third-party/linux-6.6 with
#                             work/patches/linux-6.6.patch, put together by
#                             scripts/linux-source.sh
#   ${OTHER}/openbsd/include  small headers from OpenBSD's drm port
#
# HARDWARE DOCUMENTATION REFERENCES (register/structure level, 0BSD-licensed):
#   Intel Arc A-Series Graphics and Intel Data Center GPU Flex Series
#   Open-Source Programmer's Reference Manual, code name "Alchemist" (ACM / DG2),
#   March 2023. Relevant volumes for the TTM/VRAM foundation:
#     Vol.6  "Memory Views"             (GGTT/PPGTT, page tables, 64 KB pages)
#     Vol.7  "Memory Cache"             (MOCS / cache settings)
#     Vol.13 "SW/HW System Interface"   (MMIO, GTTMMADR aperture, stolen memory)
#   Local copies: docs/intel-prm/intel-gfx-prm-osrc-acm-vol*.pdf
#
# BUILD FRAMEWORK
#   NetBSD cross toolchain under build/nbsd-tools via the nbmake-amd64
#   wrapper. See NetBSD build.sh(1) and share/mk/bsd.kmodule.mk.
#
# INCLUDE ORDER
#   New drm/ttm headers and the extra compat-shim headers MUST precede the
#   existing drm2 include paths, so they are added BEFORE ../drmkms/Makefile.inc.
#   Only include/drm/ttm is staged from Linux (not all of include/drm), so core
#   drm headers such as <drm/drm_device.h> still resolve to NetBSD's own shim.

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

KMOD=	drmkms_ttm_lx

# Pull the new .c files from the Linux staging area:
.PATH:	${LINUX}/drivers/gpu/drm/ttm
# NetBSD glue (our own code, English-commented) implementing the Linux-compat
# symbols the new TTM needs that NetBSD's drm2 shim does not already provide.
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

# --- ROUND 2: core new files ---
# ttm_resource.c defines the central new abstractions (ttm_resource +
# ttm_resource_manager). ttm_device.c is the device-wide TTM manager (replaces
# the old ttm_bo_device) and drives the resource LRU + shrinker. ttm_pool.c is
# the new page allocator (replaces ttm_page_alloc) and embeds a list_lru. These
# three exercise the list_lru API and the io/memremap families most heavily.
SRCS+=	ttm_resource.c
SRCS+=	ttm_device.c
SRCS+=	ttm_pool.c
# Additional TTM files that already compile clean against the shim. bo_util.c,
# bo_vm.c and tt.c are intentionally left out: they still need real glue
# (vunmap arity, drm_managed.h + uvm fault path, and the uao-backed shmem swap
# path respectively) - see notes/fase2-decisions.md.
SRCS+=	ttm_range_manager.c
SRCS+=	ttm_sys_manager.c
SRCS+=	ttm_bo.c
SRCS+=	ttm_bo_util.c
SRCS+=	ttm_execbuf_util.c
SRCS+=	ttm_module.c
# ttm_tt.c builds with the shmem swap-in/swapout bodies guarded out under
# __NetBSD__ (uao-backed swap is a runtime-TODO); the TT resource manager and
# kmap iterator it also defines (ttm_tt_mgr_init, ttm_kmap_iter_tt_init) are
# needed by ttm_device.c/ttm_bo_util.c, so the file must be in the link.
SRCS+=	ttm_tt.c

# NetBSD glue providing the new Linux-compat symbols (page alloc, dma_resv
# usage-API wrappers, page_address, etc.) plus the hw.ttmnb_debug verbose knob.
SRCS+=	ttm_glue_netbsd.c

.include <bsd.kmodule.mk>
