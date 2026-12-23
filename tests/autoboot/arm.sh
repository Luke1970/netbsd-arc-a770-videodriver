#!/bin/bash
# arm.sh [--installed [--vsync-many]] [--reboot] - prepare ONE automatic Arc test boot; with
# --reboot also start it. --installed: boot menu item 1, the installed system.
# --vsync-many: 40 vsync runs with a trace of build/xorg/arc_drv.so, not installed.
# Order: BootNext -> NetBSD bootloader -> boot.cfg default 4 (test kernel) ->
# rc.local -> autorun.sh -> reboot -> rEFInd -> Fedora -> arc-resume.service.
# Limit: at most MAX boots until boots.count is removed by hand.
set -euo pipefail
item=4 mode=test go= many=
for o; do case $o in --installed) item=1 mode=installed;; --vsync-many) many=1;; --reboot) go=1;; *) echo "arm.sh: $o?"; exit 1;; esac; done
A=$(cd "$(dirname "$0")" && pwd); MAX=37
count=$(cat "$A/boots.count" 2>/dev/null || echo 0)
[ "$count" -lt "$MAX" ] || { echo "limit of $MAX automatic boots reached"; exit 1; }
! pgrep qemu-system >/dev/null || { echo "a VM is running"; exit 1; }
D=$(readlink -f /dev/disk/by-id/nvme-*YOUR-DISK-SERIAL | sort -u | head -1)
[ "$(lsblk -dno PARTLABEL "${D}p2")" = "EFI NetBSD" ]
! grep -q "^$D" /proc/mounts || { echo "Lexar is mounted"; exit 1; }
guid=$(lsblk -dno PARTUUID "${D}p2")
entry=$(efibootmgr -v | grep -i "$guid" | grep -i 'bootx64.efi' | sed -n 's/^Boot\([0-9A-Fa-f]\{4\}\).*/\1/p' | head -1)
[ -n "$entry" ] || { echo "no firmware entry for the NetBSD bootloader"; exit 1; }
M=$(mktemp -d); mount "${D}p2" "$M"; trap 'mountpoint -q "$M" && umount "$M"; rmdir "$M"' EXIT
mkdir -p "$M/arc-ttm/autorun"
cp -f "$A/autorun.sh" "$M/arc-ttm/autorun/"
cp -f "$A"/../installed-test.sh "$A"/../on-netbsd/{installed-3d.sh,scene.sh,webgl.html,vsync-compositor.sh,cm-owner.c} "$M/arc-ttm/"
rm -f "$M"/arc-ttm/{scene,stream,vsync}-stub	# of a rehearsal
rm -f "$M"/arc-ttm/{vsync-many,arc_drv.so}
if [ -n "$many" ]; then
	[ $mode = installed ] || { echo "--vsync-many needs --installed"; exit 1; }
	cp "$A/../../build/xorg/arc_drv.so" "$M/arc-ttm/"
	for i in $(seq 20); do echo off on; done > "$M/arc-ttm/vsync-many"
fi
echo "$mode $(date)" > "$M/arc-ttm/autorun/RUN"
sync; umount "$M"
# The loader's "esp:" is the first EFI partition of the disk, not its own one
# (sys/arch/i386/stand/efiboot/devopen.c), so the menu is on p1.
mount "${D}p1" "$M"
cfg=$M/EFI/NetBSD/boot.cfg
[ "$(grep '^menu=' "$cfg" | sed -n 4p | cut -d: -f1)" = "menu=Arc TTM test (11.99.11)" ] || { echo "boot.cfg item 4 is not the test kernel"; exit 1; }
sed -i 's/^default=.*/default='$item'/' "$cfg"
grep -q "^default=$item" "$cfg"
sync; umount "$M"
[ -n "$go" ] || { echo "prepared (no BootNext, no reboot); entry $entry"; exit 0; }
date > "$A/RESUME"
echo $((count + 1)) > "$A/boots.count"
efibootmgr -n "$entry" | grep BootNext
sync; systemctl reboot
