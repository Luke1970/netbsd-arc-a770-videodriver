#!/bin/bash
# installed-rehearsal.sh [ok|bad|hang] [tag] - rehearse "arm.sh --installed" in KVM, on a
# copy-on-write layer over the Lexar's NetBSD (the disk is only read). An emulated card
# has no 3D: stand-ins take the place of scene and stream. bad: they report wrong
# pictures, so the test must fail; tag: for several at a time; hang: they hang, and the time limit must save the logs.
# MANY=1: as arm.sh --vsync-many.
set -euo pipefail
how=${1:-ok}; tag=$how${2:-}; K=$(cd "$(dirname "$0")" && pwd); T=$K/..; W=${TMPDIR:-/tmp}/arc-rehearsal-$tag
D=$(readlink -f /dev/disk/by-id/nvme-*YOUR-DISK-SERIAL | sort -u | head -1)
! grep -q "^$D" /proc/mounts || { echo "Lexar is mounted"; exit 1; }
rm -rf "$W"; mkdir -p "$W/iso/boot/grub"; cd "$W"
qemu-img create -q -f qcow2 -F raw -b "$D" ov.qcow2
cp "$T/on-netbsd/netbsd-11.99.11-GENERIC" iso/boot/netbsd
sed 's/ -a -s / -a /' "$K/grub.cfg" > iso/boot/grub/grub.cfg
grub2-mkrescue -d /usr/lib/grub/i386-pc -o multi.iso iso >/dev/null 2>&1
s=$(lsblk -bnro PARTLABEL,START "$D" | sed -n 's/^EFI\\x20NetBSD //p')
p2="driver=raw,offset=$((s * 512)),size=536870912,file.driver=qcow2,file.file.filename=ov.qcow2"
qemu-img convert -O raw --image-opts "$p2" p2.img
case $how in
ok)	printf '#!/bin/sh\necho "ok   stand-in: 1 frames, 0 wrong"\n' > scene-stub ;;
bad)	printf '#!/bin/sh\necho "FAIL stand-in: 1 frames, 1 wrong"; exit 1\n' > scene-stub ;;
hang)	printf '#!/bin/sh\ntrap "" TERM; sleep 1000\n' > scene-stub ;;
esac
cp scene-stub stream-stub
# vsync: as if the compositor were the cause, so both answers are seen
printf '#!/bin/sh\ns=$(/tmp/arc-vsync/cm-owner); echo "stand-in vsync: compositor $s"; [ $s = off ]\n' > vsync-stub
[ $how != bad ] || printf '#!/bin/sh\necho "FAIL stand-in vsync"; exit 1\n' > vsync-stub
chmod 755 *-stub
echo "installed $(date)" > RUN; cp "$T/autoboot/autorun.sh" .
[ $how != hang ] || sed -i 's/LIMIT:-1080/LIMIT:-60/' autorun.sh
mmd -D s -i p2.img ::/arc-ttm/autorun 2>/dev/null || true
mcopy -o -i p2.img RUN autorun.sh ::/arc-ttm/autorun/
mcopy -o -i p2.img "$T/installed-test.sh" "$T"/on-netbsd/{installed-3d.sh,scene.sh,webgl.html,vsync-compositor.sh,cm-owner.c} scene-stub stream-stub vsync-stub ::/arc-ttm/
if [ -n "${MANY:-}" ]; then
	echo off on off on > vsync-many
	mcopy -o -i p2.img vsync-many "$T/../build/xorg/arc_drv.so" ::/arc-ttm/
fi
mdir -b -i p2.img ::/arc-ttm/logs | tr -d '\r' | sort > before
qemu-img convert -n -f raw --target-image-opts p2.img "$p2"
sed "s,/dev/shm/bar-multi,/dev/shm/bar-multi-$tag," "$K/run-multi.py" > run-multi.py
MT=${MT:-240} python3 run-multi.py </dev/null
qemu-img convert -O raw --image-opts "$p2" p2.img; mkdir logs
mdir -b -i p2.img ::/arc-ttm/logs | tr -d '\r' | sort | comm -13 before - | while read -r f; do mcopy -i p2.img "$f" logs/ </dev/null; done
mtype -i p2.img ::/arc-ttm/autorun/STATUS; ls -la logs; cat logs/installed-*[0-9].log
