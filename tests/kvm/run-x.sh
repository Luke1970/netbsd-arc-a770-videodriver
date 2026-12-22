#!/bin/bash
# run-x.sh - KVM test of the 4K console and X (arc-x.cmds) on an emulated card.
cd "$(dirname "$0")/../.."; O=${OBJ:-$PWD/build/nbsd-obj}/sys/modules; B=$PWD/tests/on-netbsd
bar=$(mktemp /dev/shm/barx.XXXXXX); trap 'rm -f $bar' EXIT; truncate -s 16G $bar
QEMU_EXTRA="-object memory-backend-file,id=vram,mem-path=$bar,size=16G,share=on -device ivshmem-plain,memdev=vram" LOG=${LOG:-tests/kvm/logs/x.log} EXTRA="${ARC:-$O/arc_lx/arc_lx.kmod} $B/con-test.sh $B/x-test.sh $PWD/build/xorg/fbbench" tests/kvm/kvm-test.sh $O/drmkms_ttm_lx/drmkms_ttm_lx.kmod tests/kvm/arc-x.cmds </dev/null
