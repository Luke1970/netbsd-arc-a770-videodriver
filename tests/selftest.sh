#!/bin/sh
# selftest.sh - run ttm_lx_selftest in KVM (as root). Args: number of parallel VMs.
W=$(cd "$(dirname "$0")/.." && pwd); O=${OBJ:-$W/build/nbsd-obj}/sys/modules; n=${1:-1}; L=$W/tests/kvm/logs
mkdir -p "$L"; pids=""; bars=""
trap 'rm -f $bars' EXIT
for i in $(seq "$n"); do
	# A 16 GiB PCI memory BAR like the Arc A770's, backed by a sparse file.
	bar=$(mktemp /dev/shm/ttmbar.XXXXXX); truncate -s 16G "$bar"; bars="$bars $bar"
	QEMU_EXTRA="-object memory-backend-file,id=vram,mem-path=$bar,size=16G,share=on -device ivshmem-plain,memdev=vram" \
	LOG=$L/selftest-$i.log EXTRA=$O/ttm_lx_selftest/ttm_lx_selftest.kmod \
	    "$W/tests/kvm/kvm-test.sh" "$O/drmkms_ttm_lx/drmkms_ttm_lx.kmod" \
	    "$W/tests/kvm/ttm-selftest.cmds" > "$L/selftest-$i.out" 2>&1 & pids="$pids $!"
done
rc=0; for p in $pids; do wait "$p" || rc=1; done
for i in $(seq "$n"); do echo "VM $i: $(tail -n 1 "$L/selftest-$i.out") | $(grep -aoE 'ttm-selftest: (PASSED|FAILED).*' "$L/selftest-$i.log" | head -n 1)"; done
exit $rc
