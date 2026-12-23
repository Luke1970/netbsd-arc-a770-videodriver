#!/bin/bash
# after-logout-scene.sh - wait until nobody is logged in, then run tests/3d/scene.c on the
# real Arc in KVM: mode by mode, what fails again with Mesa's debug switches, and beside a
# program in X. A wrong picture does not stop the test. Start it as a service:
#   systemd-run --unit=arc-scene --collect -p RuntimeMaxSec=7200 /usr/bin/bash .../after-logout-scene.sh
set -uo pipefail
K=$(cd "$(dirname "$0")" && pwd); P=$(cd "$K/../.." && pwd); O=$P/build/nbsd-obj/sys/modules
D=$K/logs/scene-real-$(date +%m%d-%H%M%S); mkdir -p "$D"; exec > "$D/run.log" 2>&1
say() { echo "$(date +%T) $*"; printf '\r\n*** Arc test: %s\r\n' "$*" > /dev/tty1; }
tlb() { sleep 5; echo "i915 TLB errors since boot: $(journalctl -k -b | grep -c 'TLB invalidation did not')"; }
home() { [ "$(basename "$(readlink /sys/bus/pci/devices/0000:03:00.0/driver)")" = i915 ]; }
echo "waiting for logout"; n=0; free=0
while [ $free -lt 5 ]; do	# free means free for 5 seconds
	if [ -z "$(who)" ] && ! fuser -s /dev/dri/* 2>/dev/null; then free=$((free + 1)); else free=0; fi
	n=$((n + 1)); [ $n -lt 3600 ] || { say "nobody logged out in 60 minutes, not run"; exit 1; }
	sleep 1
done
say "starts now; the screen goes dark, 2 to 20 minutes. Please wait."; sleep 2; tlb
EXTRA="$O/arc_lx/arc_lx.kmod $P/build/mesa/arc3d.tar $P/tests/on-netbsd/scene.sh" MEM=8G SMP=8 KT=1000 CMDT=700 LOG=$D/scene.log "$K/real-arc.sh" "$K/real-scene.cmds" > "$D/scene.out" 2>&1
grep -aE 'KVM TEST|Arc back|in use|logged|CRASHED' "$D/scene.out"
grep -aE '^(== |ok |FAIL|     draw|scene|renderer)|arc.*(hang|FAIL|reset)' "$D/scene.log" | cut -c1-240
tlb
if home; then
	echo "=== beside a program in X $(date +%T)"
	REAL=1 MEM=8G CMDT=240 KT=300 OUTD=$D/x "$K/run-big.sh" scene > "$D/x.log" 2>&1
	grep -aE 'KVM TEST|Arc back|in use|logged|CRASHED' "$D/x.log"; grep -aE '^(ok|FAIL|scene)' "$D/x/serial.log" | cut -c1-240; tlb
fi
chown -R user:user "$D"; home && r="Finished" || r="Finished, but the Arc did not come back: please reboot"
home || MORE=
[ -z "${MORE:-}" ] || r="$r part 1; part 2 follows, please do NOT log in yet"
[ -n "${MORE:-}" ] && say "$r" || say "$r. You can log in again."
home
