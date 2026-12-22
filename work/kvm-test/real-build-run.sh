#!/bin/bash
# real-build-run.sh [commands file] - build arc_lx and test it on the real Arc in KVM
set -euo pipefail
W=$(cd "$(dirname "$0")/.." && pwd)
sudo -u user "$W/build-module.sh" arc_lx > /tmp/arc-build.log 2>&1 || { grep -E 'error|warning' /tmp/arc-build.log | head; echo "BUILD FAILED"; exit 1; }
EXTRA="${EXTRA:-} $W/nbsd-obj/sys/modules/arc_lx/arc_lx.kmod" "$W/kvm-test/real-arc.sh" "${1:-$W/kvm-test/real-gpu.cmds}" | tail -4
