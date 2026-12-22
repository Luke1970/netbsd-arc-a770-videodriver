#!/bin/bash
# t.sh [commands] - build the module, run the 3D test on the real Arc in KVM
cd "$(dirname "$0")/.."; EXTRA="$PWD/3d/arc3d.tar" kvm-test/real-build-run.sh "${1:-$PWD/kvm-test/real-3d.cmds}"
