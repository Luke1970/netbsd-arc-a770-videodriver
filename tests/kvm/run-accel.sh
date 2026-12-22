#!/bin/bash
# run-accel.sh - KVM test of the arc X driver on an emulated card.
# ARC=other arc_lx.kmod, DRV=other arc_drv.so (for mutants), LOG=serial log.
cd "$(dirname "$0")/../.."; O=${OBJ:-$PWD/build/nbsd-obj}/sys/modules; B=$PWD/tests/on-netbsd
bar=$(mktemp /dev/shm/bara.XXXXXX); trap 'rm -f $bar' EXIT; truncate -s 16G $bar
QEMU_EXTRA="-object memory-backend-file,id=vram,mem-path=$bar,size=16G,share=on -device ivshmem-plain,memdev=vram" KT=105 LOG=${LOG:-tests/kvm/logs/accel.log} EXTRA="${ARC:-$O/arc_lx/arc_lx.kmod} ${DRV:-$PWD/build/xorg/arc_drv.so} $PWD/build/xorg/xscroll $B/con-test.sh $B/x-accel.sh" tests/kvm/kvm-test.sh $O/drmkms_ttm_lx/drmkms_ttm_lx.kmod ${CMDS:-tests/kvm/arc-accel.cmds} </dev/null
