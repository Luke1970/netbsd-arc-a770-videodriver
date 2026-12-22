#!/bin/bash
# real-build-run.sh [commands file] - build arc_lx and test it on the real Arc in KVM
set -euo pipefail
W=$(cd "$(dirname "$0")/../.." && pwd)
sudo -u user "$W/scripts/build-module.sh" arc_lx > /tmp/arc-build.log 2>&1 || { grep -E 'error|warning' /tmp/arc-build.log | head; echo "BUILD FAILED"; exit 1; }
O=$W/build/nbsd-obj/sys/modules
"$W/scripts/preflight.sh" "$W/tests/on-netbsd/netbsd-11.99.11-GENERIC" "$O/arc_lx/arc_lx.kmod" "$O/drmkms_ttm_lx/drmkms_ttm_lx.kmod" > /tmp/arc-preflight.log || { cat /tmp/arc-preflight.log; exit 1; }
EXTRA="${EXTRA:-} $W/build/nbsd-obj/sys/modules/arc_lx/arc_lx.kmod" "$W/tests/kvm/real-arc.sh" "${1:-$W/tests/kvm/real-gpu.cmds}" | grep -aE "=> b.(RC=[^0]|ddb|.*db)|TEST|Arc back|refus|in use|logged" || true
