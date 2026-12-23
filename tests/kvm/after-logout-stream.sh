#!/bin/bash
# after-logout-stream.sh - wait until nobody is logged in, then compare every pixel of
# tests/3d/stream.c on the real Arc in KVM: driver of today, build/before-multicast/arc_old.kmod
# (if there), driver of today. Then the larger programs that were drawn wrongly, for their
# pictures. Counts i915's TLB errors after each return of the card. Start it as a service:
#   systemd-run --unit=arc-stream --collect -p RuntimeMaxSec=7200 /usr/bin/bash .../after-logout-stream.sh
set -uo pipefail
K=$(cd "$(dirname "$0")" && pwd); P=$(cd "$K/../.." && pwd); O=$P/build/nbsd-obj/sys/modules
D=$K/logs/stream-real-$(date +%m%d-%H%M%S); mkdir -p "$D"; exec > "$D/run.log" 2>&1
say() { echo "$(date +%T) $*"; printf '\r\n*** Arc test: %s\r\n' "$*" > /dev/tty1; }
tlb() { sleep 5; echo "i915 TLB errors since boot: $(journalctl -k -b | grep -c 'TLB invalidation did not')"; }
home() { [ "$(basename "$(readlink /sys/bus/pci/devices/0000:03:00.0/driver)")" = i915 ]; }
n=0; free=0
while [ $free -lt 5 ]; do	# free means free for 5 seconds
	if [ -z "$(who)" ] && ! fuser -s /dev/dri/* 2>/dev/null; then free=$((free + 1)); else free=0; fi
	n=$((n + 1)); [ $n -lt 3600 ] || { say "nobody logged out in 60 minutes, not run"; exit 1; }
	sleep 1
done
say "starts now; the screen goes dark, about 8 minutes. Please wait."; sleep 2; tlb; bad=0
old=$P/build/before-multicast/arc_old.kmod; [ -e "$old" ] || old=
EXTRA="$O/arc_lx/arc_lx.kmod $old $P/build/mesa/arc3d.tar" KT=300 CMDT=120 LOG=$D/stream.log "$K/real-arc.sh" "$K/real-stream.cmds" > "$D/stream.out" 2>&1 || bad=1
grep -aE 'KVM TEST|Arc back|in use|logged|CRASHED' "$D/stream.out"
grep -aE '^(== |ok |FAIL|stream:|renderer)|register .* of unit|units with' "$D/stream.log" | cut -c1-240
tlb
for p in openarena supertuxkart firefox; do
	home || { echo "the Arc did not come back"; bad=1; break; }
	echo "=== $p $(date +%T)"
	REAL=1 MEM=8G CMDT=290 KT=340 OUTD=$D/$p "$K/run-big.sh" "$p" > "$D/$p.log" 2>&1 || { echo "FAILED $p"; bad=1; }
	grep -aE 'KVM TEST|Arc back|in use|logged|CRASHED' "$D/$p.log"; tlb
done
chown -R user:user "$D"
[ $bad = 0 ] && r=PASSED || r="FAILED (see the log)"; say "$r. You can log in again."; echo "ALL: $r"; exit $bad
