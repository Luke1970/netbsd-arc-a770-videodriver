#!/bin/bash
# stage.sh <module>... - copy KVM-tested modules to the Lexar and verify them.
set -euo pipefail
W=$(cd "$(dirname "$0")/.." && pwd); O=$W/nbsd-obj/sys/modules
D=$(readlink -f /dev/disk/by-id/nvme-*YOUR-DISK-SERIAL | sort -u | head -1)
[ "$(lsblk -dno PARTLABEL "${D}p2")" = "EFI NetBSD" ]
! grep -q "^$D" /proc/mounts || { echo "Lexar is mounted"; exit 1; }
M=$(mktemp -d); trap 'mountpoint -q "$M" && umount "$M"; rmdir "$M"' EXIT
mount "${D}p2" "$M"
for m; do mkdir -p "$M/arc-ttm/modules/$m"; /usr/bin/cp -f "$O/$m/$m.kmod" "$M/arc-ttm/modules/$m/"; done
/usr/bin/cp -f "$W"/lexar-modload-bundle/{arc-test,con-test,x-test,x-accel,x-3d,speed,arc-desktop}.sh "$M/arc-ttm/"
/usr/bin/cp -f "$W"/arc-x/{fbbench,xscroll,arc_drv.so} "$M/arc-ttm/"
/usr/bin/cp -f "$W/3d/arc3d.tar" "$M/arc-ttm/"
sync; umount "$M"; mount -o ro "${D}p2" "$M"
cmp "$W/3d/arc3d.tar" "$M/arc-ttm/arc3d.tar"
for f in fbbench xscroll arc_drv.so; do cmp "$W/arc-x/$f" "$M/arc-ttm/$f"; done
for m; do cmp "$O/$m/$m.kmod" "$M/arc-ttm/modules/$m/$m.kmod"; echo "staged $m"; done
for f in arc-test con-test x-test x-accel x-3d speed arc-desktop; do cmp "$W/lexar-modload-bundle/$f.sh" "$M/arc-ttm/$f.sh"; done
