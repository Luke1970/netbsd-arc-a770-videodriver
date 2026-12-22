#!/bin/bash
# readme-test.sh build|install|commands - do what README.md says, literally.
# build: (ordinary user, in a fresh clone) run the ```sh blocks for Linux.
# install <live image>: (root) boot NetBSD's own live image (a qcow2 overlay of
#   it) with the new kernel, run the blocks for NetBSD, reboot through NetBSD's
#   boot loader and menu, and run installed-test.sh with an emulated card.
#   Image: images/NetBSD-*-amd64-live.img.gz of a NetBSD release, unpacked.
# commands linux|netbsd: only show them.
set -euo pipefail
T=$(cd "$(dirname "$0")/../.." && pwd); K=$T/work/kvm-test
blocks() { python3 - "$T/README.md" "$1" <<'P'
import re,sys
t=open(sys.argv[1]).read(); t=t[t.index("## Building"):t.index("## A new kernel")]
for b in re.findall(r"^```sh\n(.*?)^```", t, re.S|re.M):
    n=b.startswith("# on NetBSD")
    if n==(sys.argv[2]=="netbsd"): print(b if n else "(\n"+b+")")
P
}
case ${1:-} in
commands) blocks "$2" ;;
build) cd "$T"; blocks linux > /tmp/readme-build.$$; time bash -eux /tmp/readme-build.$$; rm /tmp/readme-build.$$ ;;
install)
	W=$(mktemp -d); trap 'rm -rf "$W"' EXIT; img=$(realpath "$2"); cd "$W"
	qemu-img create -q -f qcow2 -F raw -b "$img" ov.qcow2 8G
	# The image is full. At its first start it grows to the size of the disk and
	# reboots, which ends this VM.
	timeout 100 qemu-system-x86_64 -enable-kvm -cpu host -smp 4 -m 2G -display none -no-reboot -nic none \
	    -drive file=ov.qcow2,format=qcow2,if=none,id=l -device nvme,serial=LEX,drive=l
	mkdir -p iso/boot/grub; cp "$T/work/nbsd-obj/sys/arch/amd64/compile/GENERIC/netbsd" iso/boot/; cp "$K/grub.cfg" iso/boot/grub/
	grub2-mkrescue -d /usr/lib/grub/i386-pc -o boot.iso iso > /dev/null 2>&1
	{ echo "set -ex"; blocks netbsd; } > steps.sh
	truncate -s 256M fat.img; mkfs.vfat -F 16 fat.img > /dev/null
	mcopy -i fat.img steps.sh "$T/work/arc-install.tar" "$T/work/install/installed-test.sh" ::
	cat > c.cmds <<'C'
fsck_ffs -p /dev/r$(sysctl -n kern.root_device); mount -u -o rw / && df -h /
mount -t msdos /dev/ld1d /mnt && cp /mnt/arc-install.tar /mnt/installed-test.sh /root/
cd /root && sh /mnt/steps.sh
ls -l /netbsd* && head -3 /boot.cfg && tail -1 /etc/ttys && grep arcvideo /etc/rc.conf
echo '(export HOME=/root; sh /root/installed-test.sh root > /root/it.log 2>&1; cat /root/it.log > /dev/dty00; sync; shutdown -p now) &' >> /etc/rc.local
umount /mnt; cd /; sync; mount -u -o ro /
C
	BOOT=$W/boot.iso POWEROFF=1 timeout 120 python3 "$K/run.py" c.cmds "${ROOTDEV:-wedge:NBImgRoot}" < /dev/null | tee run.out || true
	tr -d '\r' < serial.log > "${LOG:-/tmp/readme-install.log}"
	[ "$(grep -c "RC=0_'" run.out)" = "$(grep -c . c.cmds)" ] || { tail -40 serial.log; exit 1; }
	# From here on NetBSD starts by itself: disk, boot loader, menu, kernel.
	# Its console is the (invisible) screen, as on a PC; the report comes by serial line.
	BOOTDISK=1 MT=${MT:-100} python3 "$K/run-multi.py" < /dev/null
	tr -d '\r' < multi.log >> "${LOG:-/tmp/readme-install.log}"
	tr -d '\r' < multi.log | grep -aE '^kernel|^(ok|FAIL) |INSTALLED TEST'
	grep -aq 'INSTALLED TEST PASSED' multi.log ;;
*) sed -n '2,/^set/p' "$0" | sed '$d;s/^# \{0,1\}//'; exit 1 ;;
esac
