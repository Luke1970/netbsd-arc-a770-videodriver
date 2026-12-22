#!/bin/bash
# collect.sh [--kernel] - put everything that install.sh needs in
# build/arc-install.tar, to be copied to the NetBSD machine. --kernel: also the
# kernel that was built, with its modules; needed unless NetBSD already runs
# exactly that version.
set -euo pipefail
cd "$(dirname "$0")/.."; O=build/nbsd-obj/sys/modules
V=$(sed -n 's/^#define[[:space:]]*__NetBSD_Version__.*NetBSD \([0-9.]*[0-9]\).*/\1/p' build/nbsd-src/sys/sys/param.h); [ -n "$V" ]
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; D=$T/arc-install; mkdir "$D"
echo "$V" > "$D/version"
cp scripts/install/{install.sh,arcvideo,arcgetty} build/xorg/arc_drv.so $O/{arc_lx/arc_lx,drmkms_ttm_lx/drmkms_ttm_lx}.kmod "$D/"
if [ -e build/mesa/arc3d.tar ]; then cp build/mesa/arc3d.tar "$D/"; else echo "without 3D: there is no build/mesa/arc3d.tar"; fi
if [ "${1:-}" = --kernel ]; then
	cp build/nbsd-obj/sys/arch/amd64/compile/GENERIC/netbsd "$D/netbsd.arc"
	tar -C "build/nbsd-obj/destdir.amd64/stand/amd64/$V/modules" --owner=0 --group=0 -czf "$D/modules.tgz" .
fi
tar -C "$T" --owner=0 --group=0 -cf build/arc-install.tar arc-install
echo "build/arc-install.tar for NetBSD $V:"; tar -tvf build/arc-install.tar
