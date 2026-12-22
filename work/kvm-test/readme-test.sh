#!/bin/bash
# readme-test.sh native|build|install|commands - do what README.md says, literally.
# native <live image>: (root) the way on NetBSD itself: in NetBSD's own live image
#   run the ```sh blocks, reboot, and run installed-test.sh with an emulated card.
# build: (ordinary user, in a fresh clone) run the blocks for Linux.
# install <live image>: (root) install the result of "build", reboot through
#   NetBSD's boot menu into the new kernel, same test.
# commands native|linux|netbsd: only show them.
# Image: images/NetBSD-*-amd64-live.img.gz of a NetBSD release, unpacked. The VM is
# first started with BOOT (an ISO as in kvm-test.sh) or the kernel of "build".
# KEEP=<file> with native: save the Mesa that was built on NetBSD.
# LOCAL=1 with native: take the driver from this directory instead of GitHub.
set -euo pipefail
T=$(cd "$(dirname "$0")/../.." && pwd); K=$T/work/kvm-test
blocks() { python3 - "$T/README.md" "$1" <<'P'
import re,sys
t=open(sys.argv[1]).read(); w=sys.argv[2]
def sec(a,b): return t[t.index("\n## "+a+"\n"):t.index("\n## "+b+"\n")]
s=sec("Building and installing on NetBSD","Which files are needed") if w=="native" else sec("Cross-building on Linux","Testing these instructions")
for b in re.findall(r"^```sh\n(.*?)^```", s, re.S|re.M):
    n=b.startswith("# on NetBSD")
    if w=="native" or n==(w=="netbsd"): print("(\n"+b+")" if w=="linux" else b)
P
}
case ${1:-} in
commands) blocks "$2" ;;
build) cd "$T"; blocks linux > /tmp/readme-build.$$; time bash -eux /tmp/readme-build.$$; rm /tmp/readme-build.$$ ;;
native|install)
	mode=$1; W=$(mktemp -d); srv=; trap '[ -z "$srv" ] || kill $srv; rm -rf "$W"' EXIT; img=$(realpath "$2"); cd "$W"
	qemu-img create -q -f qcow2 -F raw -b "$img" ov.qcow2 12G
	# The image is full. At its first start it grows to the size of the disk and
	# reboots, which ends this VM.
	timeout 100 qemu-system-x86_64 -enable-kvm -cpu host -smp 4 -m 2G -display none -no-reboot -nic none \
	    -drive file=ov.qcow2,format=qcow2,if=none,id=l -device nvme,serial=LEX,drive=l
	if [ -z "${BOOT:-}" ]; then
		mkdir -p iso/boot/grub; cp "$T/work/nbsd-obj/sys/arch/amd64/compile/GENERIC/netbsd" iso/boot/; cp "$K/grub.cfg" iso/boot/grub/
		grub2-mkrescue -d /usr/lib/grub/i386-pc -o boot.iso iso > /dev/null 2>&1; BOOT=$W/boot.iso
	fi
	truncate -s 256M fat.img; mkfs.vfat -F 16 fat.img > /dev/null
	mcopy -i fat.img "$T/work/install/installed-test.sh" ::
	{ echo "set -ex"; if [ $mode = native ]; then blocks native; else blocks netbsd; fi; } > steps.sh
	if [ $mode = native ]; then
		if [ -n "${LOCAL:-}" ]; then
			mkdir www; tar -C "$T" --exclude=./.git --exclude='./work/nbsd-*' --exclude=./work/kernels --transform 's,^\.,netbsd-arc-a770-videodriver-main,' -czf www/main.tar.gz .
			python3 -m http.server -b 127.0.0.1 -d www 8765 > /dev/null 2>&1 & srv=$!
			sed -i 's,https://github.com/[^ ]*/main.tar.gz,http://10.0.2.2:8765/main.tar.gz,' steps.sh
		fi
		QE="-netdev user,id=n -device e1000,netdev=n"; get="dhcpcd -q -4 -w wm0 && sh /etc/rc.d/certctl_init onestart"	# as a normal start does
		# Does everything load, with all symbols, from the right places?
		mcopy -i fat.img "$K/mesa-loads.sh" ::; chk="sh /mnt/mesa-loads.sh"
		export SMP=${SMP:-12} MEM=${MEM:-6G}
	else QE=; chk=true; get="cp /mnt/arc-install.tar /root/"; mcopy -i fat.img "$T/work/arc-install.tar" ::; fi
	mcopy -i fat.img steps.sh ::
	cat > c.cmds <<C
fsck_ffs -p /dev/r\$(sysctl -n kern.root_device); mount -u -o rw / && df -h /
mount -t msdos /dev/ld1d /mnt && cp /mnt/installed-test.sh /mnt/steps.sh /root/ && $get
cd /root && sh /root/steps.sh
$chk
ls -l /netbsd* /stand/amd64/*/modules/arc_lx && head -3 /boot.cfg && tail -1 /etc/ttys && grep arcvideo /etc/rc.conf
echo '(export HOME=/root; sh /root/installed-test.sh root > /root/it.log 2>&1; cat /root/it.log > /dev/dty00; sync; shutdown -p now) &' >> /etc/rc.local
umount /mnt; cd /; pkill dhcpcd; sleep 2; sync; mount -u -o ro /
C
	[ -z "${KEEP:-}" ] || sed -i 's,^umount /mnt;,cp /var/tmp/netbsd-arc-a770-videodriver-main/work/3d/arc3d.tar /mnt/;&,' c.cmds
	sed -i '3s,$, || { tail -60 /var/tmp/netbsd-arc*/work/3d/*-native.log; false; },' c.cmds
	BOOT=$BOOT QEMU_EXTRA=$QE CMDT=1500 POWEROFF=1 timeout 1800 python3 "$K/run.py" c.cmds "${ROOTDEV:-wedge:NBImgRoot}" < /dev/null | tee run.out || true
	tr -d '\r' < serial.log > "${LOG:-/tmp/readme-install.log}"
	[ "$(grep -c "RC=0_'" run.out)" = "$(grep -c . c.cmds)" ] || { tail -40 serial.log; exit 1; }
	[ -z "${KEEP:-}" ] || mcopy -n -o -i fat.img ::arc3d.tar "$KEEP"
	# From here on NetBSD starts by itself: disk, boot loader, menu, kernel.
	# Its console is the (invisible) screen, as on a PC; the report comes by serial line.
	BOOTDISK=1 MT=${MT:-100} python3 "$K/run-multi.py" < /dev/null
	tr -d '\r' < multi.log >> "${LOG:-/tmp/readme-install.log}"
	tr -d '\r' < multi.log | grep -aE '^kernel|^(ok|FAIL) |INSTALLED TEST'
	grep -aq 'INSTALLED TEST PASSED' multi.log ;;
*) sed -n '2,/^set/p' "$0" | sed '$d;s/^# \{0,1\}//'; exit 1 ;;
esac
