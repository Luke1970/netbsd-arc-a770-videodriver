#!/bin/bash
# t.sh [commands] - build the module, run the 3D test on the real Arc in KVM
cd "$(dirname "$0")/../.."; EXTRA="$PWD/build/mesa/arc3d.tar" tests/kvm/real-build-run.sh "${1:-$PWD/tests/kvm/real-3d.cmds}"
