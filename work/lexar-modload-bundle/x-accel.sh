#!/bin/sh
# x-accel.sh [verify] - test Xorg with our "arc" driver on the 4K console: the
# same drawing with and without the GPU must give the same pipe CRC. Then time
# both. Run after con-test.sh, as root. "verify" also compares all of the screen
# with the shadow after every update (only for an emulated card).
H=$(cd "$(dirname "$0")" && pwd); D=/tmp/arcdev; T=/tmp/arc-x
mkdir -p $T/mod/drivers $T/none; PATH=$PATH:/usr/X11R7/bin; export PATH; export HOME=$T
[ -c $D/tty ] || { echo "x-accel: run con-test.sh first"; exit 1; }
cp "$H/arc_drv.so" $T/mod/drivers/ && cp "$H/xscroll" $T/ || exit 1
# An empty option value means "on" to X. Reading back is 2 MB/s on the card.
CUR=; V=off; [ "${1:-}" = verify ] && V=on
bad=0; check() { if [ "$2" "$3" "$4" ]; then echo "ok   $1 ($2 $3 $4)"; else echo "FAIL $1 ($2 $3 $4)"; bad=1; fi; }
startx() { # Accel, Verify
	cat > $T/arc.conf <<EOF
Section "Files"
	ModulePath "$T/mod"
	ModulePath "/usr/X11R7/lib/modules"
EndSection
Section "ServerFlags"
	Option "AllowMouseOpenFail" "true"
	Option "BlankTime" "0"
EndSection
Section "Device"
	Identifier "Arc"
	Driver "arc"
	Option "device" "$D/tty"
	Option "Accel" "$1"
	Option "Verify" "$2"
EndSection
Section "Screen"
	Identifier "Screen0"
	Device "Arc"
	DefaultDepth 24
EndSection
EOF
	X :9 -configdir $T/none -config $T/arc.conf -logfile $T/arc-$1.log -nolisten tcp $CUR -noreset > $T/arc-$1.out 2>&1 &
	xpid=$!; export DISPLAY=:9; i=0
	until xdpyinfo > /dev/null 2>&1; do
		i=$((i + 1)); if [ $i -gt 20 ] || ! kill -0 $xpid 2>/dev/null; then
			echo "FAIL X with the arc driver did not start (Accel $1)"
			tail -5 $T/arc-$1.out; grep '(EE)' $T/arc-$1.log; kill $xpid 2>/dev/null; return 1
		fi; sleep 1; done
}
stopx() { kill $xpid; wait $xpid; echo "X exit status $?"; }
for a in off on; do
	startx $a $V || exit 1
	$T/xscroll check > $T/check.out & c=$!
	i=0; until grep -q ready $T/check.out || [ $i -gt 60 ]; do sleep 1; i=$((i + 1)); done
	sleep 1; eval "crc_$a=$(sysctl -n hw.arc.crc)"
	# Without the pointer in the way the picture must differ: it is visible.
	[ $a = on ] && { DISPLAY=:9 $T/xscroll warp; sleep 1; w=$(sysctl -n hw.arc.crc); check "the mouse pointer is visible" "$w" != "$crc_on"; }
	kill $c 2>/dev/null; wait $c 2>/dev/null
	echo "Accel $a:"; [ -n "${1:-}" ] || $T/xscroll time
	grep -q "GPU copies $a, verify $V" $T/arc-$a.log; check "driver options as asked" $? -eq 0
	stopx; grep 'sent by the CPU' $T/arc-$a.log | sed 's/^[^:]*: //'
	grep -E 'differs|going on without|no GPU' $T/arc-$a.log && bad=1
done
check "same picture with and without the GPU" "$crc_on" = "$crc_off"
grep -q 'by the GPU [1-9]' $T/arc-on.log; check "the GPU was used" $? -eq 0
st=$(sysctl -n hw.arc.pipestatus); check "no display underrun" $(( st & 0x9c000000 )) -eq 0
exit $bad
