#!/bin/bash
# after-logout.sh [dry] - wait until nobody is logged in, then test the Mesa that
# was built on NetBSD (3d/arc3d-native.tar) on the real Arc in KVM, and give the
# screen back. Start it as a service, because logging out ends the terminal:
#   systemd-run --unit=arc-test --collect -p RuntimeMaxSec=3000 /usr/bin/bash .../after-logout.sh
# "dry" does not wait and does not use the card: it tests everything up to there.
# Results: a new directory in tests/kvm/logs/ for each run.
set -uo pipefail
K=$(cd "$(dirname "$0")" && pwd); W=$(cd "$K/../.." && pwd); O=$W/build/nbsd-obj/sys/modules; B=$W/tests/on-netbsd
mode=${1:-real}; D=$K/logs/native-mesa-$mode-$(date +%H%M%S)
mkdir -p "$D"; exec > "$D/run.log" 2>&1
say() { echo "$(date +%T) $*"; [ "$mode" = dry ] || printf '\r\n*** Arc test: %s\r\n' "$*" > /dev/tty1; }
if [ "$mode" = dry ]; then
	run() { "$K/kvm-test.sh" "$O/drmkms_ttm_lx/drmkms_ttm_lx.kmod" "$1"; }
else
	run() { "$K/real-arc.sh" "$1"; }	# refuses by itself when the GPU is in use
	n=0; free=0
	# Free means free for 5 seconds.
	while [ $free -lt 5 ]; do
		if [ -z "$(who)" ] && ! fuser -s /dev/dri/* 2>/dev/null; then free=$((free + 1)); else free=0; fi
		n=$((n + 1)); [ $n -lt 1800 ] || { say "nobody logged out in 30 minutes, not run"; exit 1; }
		sleep 1
	done
	say "starts now; the screen goes dark for a few minutes. Please wait."
	sleep 2
fi
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; mkdir "$T/native" "$T/linux"
cp "$W/build/mesa/arc3d-native.tar" "$T/native/arc3d.tar"; cp "$W/build/mesa/arc3d.tar" "$T/linux/arc3d.tar"
M="$W/build/xorg/arc_drv.so $B/x-3d.sh $B/con-test.sh $O/arc_lx/arc_lx.kmod"
bad=0
t() {	# name, archive, commands
	echo "=== $1"; export KT=300 LOG="$D/$1.log" EXTRA="$T/$2/arc3d.tar $M"
	if run "$K/$3" > "$D/$1.out" 2>&1 && grep -q 'KVM TEST PASS' "$D/$1.out"; then echo "PASSED $1"; else echo "FAILED $1"; bad=1; fi
	grep -aE 'KVM TEST|Arc back|in use|logged' "$D/$1.out"
}
t windows-native native real-x3d.cmds
t draw-native native real-3d.cmds
t draw-linux linux real-3d.cmds
[ $bad = 0 ] && r="PASSED" || r="FAILED"
echo "ALL: $r"; say "$r. You can log in again."; exit $bad
