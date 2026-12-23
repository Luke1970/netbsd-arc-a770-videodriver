#!/bin/bash
# real-arc.sh <commands file> - run a KVM test with the REAL Arc A770 passed
# through (VFIO). Fedora lends the card for the duration: the monitor is dark
# meanwhile. No display tests: the reset takes the firmware's picture away.
#
# Refuses when somebody is logged in or uses the GPU. The IOMMU keeps the card's
# DMA inside the VM. Nothing permanent changes; a reboot restores everything.
# Environment as for kvm-test.sh (EXTRA, LOG, KT).
set -euo pipefail
K=$(cd "$(dirname "$0")" && pwd); O=$K/../../build/nbsd-obj/sys/modules; A=0000:03:00.0; P=/sys/bus/pci/devices/$A
[ "$(cat $P/device)" = 0x56a0 ] || { echo "no Arc at $A"; exit 1; }
[ "$(ls $P/iommu_group/devices | wc -l)" = 1 ] || { echo "the Arc shares its IOMMU group"; exit 1; }
! fuser -s /dev/dri/* 2>/dev/null || { echo "the GPU is in use"; exit 1; }
[ -z "$(who)" ] || { echo "somebody is logged in"; exit 1; }
vt=$(grep -l 'frame buffer' /sys/class/vtconsole/*/name | xargs -r dirname)
back() {
	set +e
	[ -e $P/driver ] && [ "$(basename "$(readlink $P/driver)")" = vfio-pci ] && echo $A > /sys/bus/pci/drivers/vfio-pci/unbind
	echo > $P/driver_override
	[ -e $P/driver ] || echo $A > /sys/bus/pci/drivers/i915/bind
	sleep 1; [ -n "$vt" ] && echo 1 > "$vt/bind"
	echo "Arc back with: $(basename "$(readlink $P/driver)")"
}
trap back EXIT
modprobe vfio-pci
[ -z "$vt" ] || echo 0 > "$vt/bind"
sync
[ ! -e $P/driver ] || timeout 20 bash -c "echo $A > $P/driver/unbind"
echo vfio-pci > $P/driver_override; echo $A > /sys/bus/pci/drivers_probe
[ "$(basename "$(readlink $P/driver)")" = vfio-pci ]
QEMU_EXTRA="-device vfio-pci,host=03:00.0,rombar=0 ${QEMU_EXTRA:-}" "$K/kvm-test.sh" "$O/drmkms_ttm_lx/drmkms_ttm_lx.kmod" "$1" </dev/null
