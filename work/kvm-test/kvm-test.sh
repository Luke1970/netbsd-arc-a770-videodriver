#!/bin/sh
# kvm-test.sh - load-test a NetBSD module in KVM before touching real hardware.
#
# Boots boot.iso (GRUB + the 11.99.11 GENERIC test kernel, see grub.cfg) under
# SeaBIOS, with the Lexar disk as a READ-ONLY backing file under a throw-away
# qcow2 overlay. The module is offered as /ttmlx.kmod on the FAT disk /dev/ld1d.
#
# Choices that matter:
#  - GRUB "knetbsd" passes the kernel symbol table; QEMU -kernel does not, and
#    then modload(8) cannot resolve any symbol.
#  - SeaBIOS, not OVMF: OVMF often failed to start the test boot disk, and
#    virtio disks hung under it. Hence this does NOT test the EFI boot path.
#  - The root is chosen by wedge name; dkN numbering changes between boots.
#
# Rebuild boot.iso for another kernel: put it in iso/boot/netbsd and grub.cfg in
# iso/boot/grub/, then: grub2-mkrescue -d /usr/lib/grub/i386-pc -o boot.iso iso
#
# Usage (as root): [LOG=file] [EXTRA="b.kmod c.kmod"] kvm-test.sh <module.kmod> [cmds]
# EXTRA modules are offered on the same disk under their own file name.
# BOOT: another boot disk (kernel), as made by upgrade-kernel.sh.
# Exit status 0 only if every command in the commands file returned 0.
# Do not run while a Lexar partition is mounted read-write.
set -eu
K=$(cd "$(dirname "$0")" && pwd)
mod=$(realpath "$1"); cmds=$(realpath "${2:-$K/ttm-load.cmds}")
LOG=$(realpath -m "${LOG:-$K/last-serial.log}")
disk=$(readlink -f /dev/disk/by-id/nvme-*YOUR-DISK-SERIAL | sort -u | head -n 1)
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
qemu-img create -q -f qcow2 -F raw -b "$disk" "$T/ov.qcow2"
truncate -s 64M "$T/fat.img"; mkfs.vfat -F 16 "$T/fat.img" >/dev/null
mcopy -i "$T/fat.img" "$mod" ::ttmlx.kmod
for m in ${EXTRA:-}; do mcopy -i "$T/fat.img" "$m" ::; done
cd "$T"
BOOT="${BOOT:-$K/boot.iso}" timeout "${KT:-90}" python3 "$K/run.py" "$cmds" wedge:netbsd-root > out 2>&1 || true
cat out; tr -d '\r' < serial.log > "$LOG"; echo "serial log: $LOG"
want=$(grep -c . "$cmds"); ok=$(grep -c "=> b'RC=0_'" out || true)
if [ "$ok" -eq "$want" ]; then echo "KVM TEST PASS ($ok/$want)"
else echo "KVM TEST FAIL ($ok/$want)"; exit 1; fi
