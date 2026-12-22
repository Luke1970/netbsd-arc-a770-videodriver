#!/bin/bash
# collect.sh [--kernel] - put everything that install.sh needs in
# work/arc-install.tar, to be copied to the NetBSD machine. --kernel: also the
# kernel that was built, with its modules; needed unless NetBSD already runs
# exactly that version.
set -euo pipefail
cd "$(dirname "$0")/.."; O=nbsd-obj/sys/modules
V=$(sed -n 's/^#define[[:space:]]*__NetBSD_Version__.*NetBSD \([0-9.]*[0-9]\).*/\1/p' nbsd-src/sys/sys/param.h); [ -n "$V" ]
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; D=$T/arc-install; mkdir "$D"
echo "$V" > "$D/version"
cp install/{install.sh,arcvideo,arcgetty} arc-x/arc_drv.so $O/{arc_lx/arc_lx,drmkms_ttm_lx/drmkms_ttm_lx}.kmod "$D/"
if [ -e 3d/arc3d.tar ]; then cp 3d/arc3d.tar "$D/"; else echo "without 3D: there is no 3d/arc3d.tar"; fi
if [ "${1:-}" = --kernel ]; then
	cp nbsd-obj/sys/arch/amd64/compile/GENERIC/netbsd "$D/netbsd.arc"
	tar -C "nbsd-obj/destdir.amd64/stand/amd64/$V/modules" --owner=0 --group=0 -czf "$D/modules.tgz" .
fi
tar -C "$T" --owner=0 --group=0 -cf arc-install.tar arc-install
echo "work/arc-install.tar for NetBSD $V:"; tar -tvf arc-install.tar
