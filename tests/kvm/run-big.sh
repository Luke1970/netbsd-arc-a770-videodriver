#!/bin/bash
# run-big.sh [program ...] - x-big.sh in KVM on an emulated card, drawn in software.
# Needs build/bigprog/usrpkg.img, made with bigprog-install.cmds. Several at a time are
# fine with other OUTD (not with REAL=1): the disk image is only read. Pictures: $OUTD/*.png.
cd "$(dirname "$0")/../.."; O=$PWD/build/nbsd-obj/sys/modules; B=$PWD/tests/on-netbsd; G=$PWD/build/bigprog
# REAL=1: with the real Arc instead (real-arc.sh: the monitor is dark meanwhile).
OUTD=$(realpath -m "${OUTD:-$G/soft}"); rm -rf "$OUTD"; mkdir -p "$OUTD"
bar=$(mktemp /dev/shm/bara.XXXXXX); c=$(mktemp); trap 'rm -f $bar $c $OUTD/out.img' EXIT; truncate -s 16G $bar
truncate -s 1G "$OUTD/out.img"; mkfs.vfat -F 32 "$OUTD/out.img" > /dev/null; sed "s/\$BIG/$*/" tests/kvm/bigprog-soft.cmds > $c
Q="-drive file=$OUTD/out.img,format=raw,if=none,id=o -device nvme,serial=OUT,drive=o -drive file=$G/usrpkg.img,format=raw,if=none,id=u,readonly=on -device nvme,serial=UP,drive=u"
export MEM=${MEM:-5G} SMP=${SMP:-8} CMDT=${CMDT:-200} KT=${KT:-240} LOG=$OUTD/serial.log
export EXTRA="$O/arc_lx/arc_lx.kmod $PWD/build/xorg/arc_drv.so $B/con-test.sh $B/x-big.sh $B/webgl.html"
if [ -n "${REAL:-}" ]; then
	sed "s/\$BIG/$*/" tests/kvm/bigprog-real.cmds > $c
	EXTRA="$EXTRA $PWD/build/mesa/arc3d.tar" QEMU_EXTRA=$Q tests/kvm/real-arc.sh $c; r=$?
else
	QEMU_EXTRA="-object memory-backend-file,id=vram,mem-path=$bar,size=16G,share=on -device ivshmem-plain,memdev=vram $Q" tests/kvm/kvm-test.sh $O/drmkms_ttm_lx/drmkms_ttm_lx.kmod $c </dev/null; r=$?
fi
mcopy -n -i "$OUTD/out.img" '::*' "$OUTD/"; for f in "$OUTD"/*.xwd.gz; do [ -e "$f" ] && zcat "$f" | magick xwd:- -resize 50% "${f%.xwd.gz}.png"; done; exit $r
