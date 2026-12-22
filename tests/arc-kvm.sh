#!/bin/bash
# arc-kvm.sh [nVMs] - run arc_lx on an emulated 16 GiB card in KVM (as root).
cd "$(dirname "$0")/.."; O=${OBJ:-$PWD/build/nbsd-obj}/sys/modules; L=tests/kvm/logs; bars=""; pids=""; rc=0
trap 'rm -f $bars' EXIT
for i in $(seq "${1:-1}"); do
	bar=$(mktemp /dev/shm/arcbar.XXXXXX); truncate -s 16G "$bar"; bars="$bars $bar"
	QEMU_EXTRA="-object memory-backend-file,id=vram,mem-path=$bar,size=16G,share=on -device ivshmem-plain,memdev=vram" \
	LOG=$L/arc-$i.log EXTRA="$O/arc_lx/arc_lx.kmod" \
	    tests/kvm/kvm-test.sh $O/drmkms_ttm_lx/drmkms_ttm_lx.kmod tests/kvm/arc-lx.cmds </dev/null > $L/arc-$i.out 2>&1 &
	pids="$pids $!"
done
i=0; for p in $pids; do i=$((i+1)); wait $p || rc=1; echo "VM $i: $(tail -1 $L/arc-$i.out) | $(grep -aoE 'arc: (PASSED|FAILED).*' $L/arc-$i.log | tr '\r\n' '  ')"; done
exit $rc
