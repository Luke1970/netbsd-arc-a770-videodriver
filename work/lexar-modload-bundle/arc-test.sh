#!/bin/sh
# arc-test.sh - run ttm_lx_selftest on the real Arc A770 and log to this ESP.
#
# Run as root under the "Arc TTM test (11.99.11)" kernel:
#     mount -t msdos /dev/dkN /mnt        (dkN: dmesg | grep 'EFI NetBSD')
#     sh /mnt/arc-ttm/arc-test.sh
#
# Stops at the first failing step. Each step is flushed to disk before the next,
# so the log survives a crash. Sources: work/fase2-ttm/selftest, work/arc-lx.
set -u
# QUICK=1 (KVM rehearsal): same checks, pictures held for 1 second.
if [ -n "${QUICK:-}" ]; then H4=1 H5=1 H6=1 H7=1; else H4=5 H5=10 H6=15 H7=15; fi
HERE=$(cd "$(dirname "$0")" && pwd)
LOG=$HERE/logs/arc-test-$(date +%Y%m%d-%H%M%S).log
mkdir -p "$HERE/logs"
say() { echo "$*"; echo "$*" >> "$LOG"; }
flush() { dmesg > "$LOG.dmesg"; sync; sync; sleep 1; }

say "arc-test $(date)"; uname -a >> "$LOG"
case "$(uname -r)" in 11.99.11) ;; *)
	say "WRONG KERNEL $(uname -r): reboot, choose 'Arc TTM test (11.99.11)'"
	exit 1;; esac
flush
finish() {
	modunload ttm_lx_selftest 2>/dev/null; modunload arc_lx 2>/dev/null
	modunload drmkms_ttm_lx >> "$LOG" 2>&1; say "unload rc=$?"
	flush; say "RESULT: $1"; sync
	echo "Log: $LOG"; echo "You can reboot now."
	exit "$2"
}
modload "$HERE/modules/drmkms_ttm_lx/drmkms_ttm_lx.kmod" >> "$LOG" 2>&1
rc=$?; say "load TTM rc=$rc"; flush
[ $rc -eq 0 ] || finish "FAILED: TTM did not load" 1

# Steps: name, module, modload options. Later steps need the earlier ones.
ARC=$HERE/modules/arc_lx/arc_lx.kmod
SELF=$HERE/modules/ttm_lx_selftest/ttm_lx_selftest.kmod
step() { # number, description, module name, modload arguments
	n=$1; say "step $n: $2"; m=$3; shift 3; sync
	modload "$@" >> "$LOG" 2>&1
	rc=$?; say "step $n rc=$rc"; flush
	[ $rc -eq 0 ] || finish "FAILED in step $n" 1
	modunload $m >> "$LOG" 2>&1; rc=$?
	[ $rc -eq 0 ] || finish "FAILED to unload after step $n" 1
}
step 1 "memory tests, read the Arc's registers" ttm_lx_selftest "$SELF"
step 2 "memory tests in 8 MiB of video memory" ttm_lx_selftest -b vram=true "$SELF"
step 3 "all video memory, read the display state" arc_lx "$ARC"
step 4 "show our own picture for 5 seconds" arc_lx -b display=true -i hold=$H4 "$ARC"
step 5 "native resolution, picture for 10 seconds" arc_lx -b display=true -b native=true -i hold=$H5 "$ARC"
step 6 "GPU copy engine, then drawing on the screen" arc_lx -b gpu=true -b native=true -i hold=$H5 "$ARC"
# The console cannot be unloaded: this must stay the last step before a reboot.
say "step 7: text console at the native resolution"; sync
modload -b console=true -b render=true "$ARC" >> "$LOG" 2>&1
rc=$?; say "step 7 load rc=$rc"; flush
[ $rc -eq 0 ] || finish "FAILED in step 7" 1
timeout -k 5 120 sh "$HERE/con-test.sh" $H6 > "$LOG.con" 2>&1; rc=$?
cat "$LOG.con" | tee -a "$LOG"; say "step 7 rc=$rc"; flush
[ $rc -eq 0 ] || finish "FAILED in step 7" 1
cp "$HERE/fbbench" /tmp/fbbench && /tmp/fbbench /tmp/arcdev/tty 2>&1 | tee -a "$LOG"; flush
say "step 8: X at the native resolution"; sync
timeout -k 5 120 sh "$HERE/x-test.sh" $H7 > "$LOG.x" 2>&1; rc=$?
cat "$LOG.x" | tee -a "$LOG"; cp /tmp/arc-x/X.log "$LOG.Xorg" 2>/dev/null
say "step 8 rc=$rc"; flush
[ $rc -eq 0 ] || finish "FAILED in step 8" 1
say "step 9: X with the arc driver, GPU off and on"; sync
timeout -k 5 120 sh "$HERE/x-accel.sh" > "$LOG.accel" 2>&1; rc=$?
cat "$LOG.accel" | tee -a "$LOG"; cp /tmp/arc-x/arc-on.log "$LOG.arc-on" 2>/dev/null
say "step 9 rc=$rc"; flush
[ $rc -eq 0 ] || finish "FAILED in step 9" 1
maj=$(sysctl -n kern.drivers | tr '[' '\n' | sed -n 's/^\([0-9]*\) .*arc3d.*/\1/p')
if [ -n "$maj" ]; then
	say "step 9b: 3D programs in X"; sync
	rm -f /dev/arc3d; mknod -m 666 /dev/arc3d c $maj 0
	tar -xpf "$HERE/arc3d.tar" -C / && rc=0 || rc=1; say "unpack rc=$rc"
	MESA_SHADER_CACHE_DISABLE=true HOLD=$H6 timeout -k 5 200 sh "$HERE/x-3d.sh" > "$LOG.3d" 2>&1; rc=$?
	cat "$LOG.3d" | tee -a "$LOG"; cp /tmp/arc-x/arc-3d.log "$LOG.arc-3d" 2>/dev/null
	say "step 9b rc=$rc"; flush
	[ $rc -eq 0 ] || finish "FAILED in step 9b" 1
	say "step 9c: speed of the CPU and the GPU"; sync
	MESA_SHADER_CACHE_DISABLE=true timeout -k 5 60 sh "$HERE/speed.sh" 2>&1 | tee -a "$LOG"
	/usr/arc3d/bin/robust 2>&1 | tee -a "$LOG" | tail -1; flush
	tail -5 "$LOG" | grep -q 'robust: PASSED' || finish "FAILED in step 9c" 1
elif [ -n "${QUICK:-}" ]; then say "step 9b: emulated card, no 3D"
else finish "FAILED: no 3D device" 1; fi
say "step 10: arc-desktop.sh, as started by hand"; sync
rm -f /tmp/arc-x/desk
( PATH=$PATH:/usr/X11R7/bin; i=0
  until DISPLAY=:0 xdpyinfo 2>/dev/null | grep dimensions: > /tmp/arc-x/desk || [ $i -gt 30 ]; do sleep 1; i=$((i + 1)); done
  sleep $H7; ps -ax -o comm | grep -E '(^|/)(ctwm|xterm)' >> /tmp/arc-x/desk; pkill ctwm ) &
timeout -k 5 120 sh "$HERE/arc-desktop.sh" > "$LOG.desk" 2>&1
wait $!
cat /tmp/arc-x/desk >> "$LOG"; rc=1
grep -q 3840x2160 /tmp/arc-x/desk && grep -q ctwm /tmp/arc-x/desk && grep -q xterm /tmp/arc-x/desk && grep -q "GPU copies on" /tmp/arc-x/desk.log && rc=0
grep "sent by" /tmp/arc-x/desk.log >> "$LOG"
say "step 10 rc=$rc"; flush
[ $rc -eq 0 ] || finish "FAILED in step 10" 1
flush; say "RESULT: PASSED"; sync
echo "Log: $LOG"; echo "The 4K console stays on until you reboot."
exit 0
