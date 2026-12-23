#!/bin/bash
# after-logout-big.sh [dry [program ...]] - wait until nobody is logged in, then run the
# larger programs (run-big.sh) on the real Arc in KVM, one VM each, and give the screen
# back. Start it as a service, because logging out ends the terminal:
#   systemd-run --unit=arc-big --collect -p RuntimeMaxSec=7200 /usr/bin/bash .../after-logout-big.sh
# "dry" does not wait and does not use the card. Results: tests/kvm/logs/big-*.
set -uo pipefail
K=$(cd "$(dirname "$0")" && pwd); mode=real; [ "${1:-}" != dry ] || { mode=dry; shift; }
D=$K/logs/big-$mode-$(date +%m%d-%H%M%S); mkdir -p "$D"; exec > "$D/run.log" 2>&1
say() { echo "$(date +%T) $*"; [ $mode = dry ] || printf '\r\n*** Arc test: %s\r\n' "$*" > /dev/tty1; }
if [ $mode = real ]; then
	n=0; free=0
	while [ $free -lt 5 ]; do	# free means free for 5 seconds
		if [ -z "$(who)" ] && ! fuser -s /dev/dri/* 2>/dev/null; then free=$((free + 1)); else free=0; fi
		n=$((n + 1)); [ $n -lt 3600 ] || { say "nobody logged out in 60 minutes, not run"; exit 1; }
		sleep 1
	done
	say "starts now; the screen goes dark, about 10 minutes. Please wait."; sleep 2; export REAL=1
fi
bad=0
for p in ${*:-glmark2 neverball openarena supertuxkart firefox}; do
	echo "=== $p $(date +%T)"
	if MEM=8G CMDT=290 KT=340 OUTD=$D/$p "$K/run-big.sh" "$p" > "$D/$p.log" 2>&1; then echo "PASSED $p"; else echo "FAILED $p"; bad=1; fi
	grep -aE 'KVM TEST|Arc back|in use|logged|CRASHED' "$D/$p.log"
	grep -aE '^(ok|FAIL|x-big|glmark2|\[|run )|WebGL|FPS|fps|Score|enderer|^#[0-9]' "$D/$p/serial.log" | grep -av '^\[ *[0-9]*\.[0-9]*\]' | cut -c1-160
	# Without the card back there is no point in going on.
	[ $mode = dry ] || [ "$(basename "$(readlink /sys/bus/pci/devices/0000:03:00.0/driver)")" = i915 ] || { echo "the Arc did not come back"; bad=1; break; }
done
chown -R user:user "$D"
[ $bad = 0 ] && r=PASSED || r="FAILED (see the log)"; say "$r. You can log in again."; echo "ALL: $r"; exit $bad
