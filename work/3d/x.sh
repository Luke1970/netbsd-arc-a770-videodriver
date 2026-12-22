#!/bin/bash
# x.sh - build the module, run 3D programs in X on the real Arc in KVM (a
# console without a monitor)
# X must not see /dev/pci*: libpciaccess moves the BARs to size them, KVM aborts on that.
W=$(cd "$(dirname "$0")/.." && pwd); B=$W/lexar-modload-bundle
EXTRA="$W/3d/arc3d.tar $W/arc-x/arc_drv.so $B/x-3d.sh $B/con-test.sh" "$W/kvm-test/real-build-run.sh" "${1:-$W/kvm-test/real-x3d.cmds}"
