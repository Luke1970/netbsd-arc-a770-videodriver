#!/bin/sh
# load-ttm.sh - load the experimental new-TTM module on NetBSD and show how far
# init gets, with verbose logging. Part of the Intel Arc A770 (DG2) NetBSD port.
#
# PRECONDITION: you must be running the matching kernel, NetBSD 11.99.11 GENERIC
# built in this project (build/nbsd-obj/.../compile/GENERIC/netbsd), because the
# NetBSD -current module ABI is version-locked (see kern_module.c:
# module_compatible() requires an exact x.99.y match). Loading these modules on
# any other kernel build is refused with "version mismatch".
#
# This loads the module stack bottom-up. drmkms_ttm_lx only pulls in the new
# TTM core + NetBSD glue; no Arc-specific driver consumes it yet, so a clean
# load + the "drmkms_ttm_lx loaded" banner is the success criterion at this
# stage. Watch the console / dmesg for ttm-nb: lines.
#
# Run as root from the directory that contains ./modules/.
set -e

HERE=$(cd "$(dirname "$0")" && pwd)
MODDIR="$HERE/modules"

echo "== kernel =="
uname -a

echo "== enable verbose logging =="
# Driver-wide DRM debug mask (drm_dbg / DRM_DEBUG); 0x1f = most categories.
sysctl -w hw.drm2.debug=0x1f 2>/dev/null || \
	sysctl -w hw.drm.debug=0x1f 2>/dev/null || \
	echo "  (drm debug sysctl not present yet; set after drmkms loads)"

echo "== load dependency stack (bottom-up) =="
# modload resolves declared deps automatically when it can find them on the
# module path; we also keep an explicit order as a fallback. i2cexec and
# sysmon_power are base modules shipped with the kernel.
for m in drmkms_linux drmkms; do
	if modstat -n "$m" >/dev/null 2>&1; then
		echo "  $m already loaded"
	else
		echo "  modload $m"
		modload "$MODDIR/$m/$m.kmod" 2>/dev/null || modload "$m"
	fi
done

echo "== turn glue verbose logging all the way up (INFO|DBG|TRACE) =="
sysctl -w hw.ttmnb_debug=7 2>/dev/null || \
	echo "  (hw.ttmnb_debug appears once drmkms_ttm_lx is loaded; re-run after)"

echo "== load the experimental new TTM =="
modload "$MODDIR/drmkms_ttm_lx/drmkms_ttm_lx.kmod"

echo "== result =="
sysctl -w hw.ttmnb_debug=7 2>/dev/null || true
modstat | grep -E 'drmkms|ttm' || true
echo "--- last dmesg lines ---"
dmesg | tail -n 25

echo
echo "To unload:  modunload drmkms_ttm_lx"
