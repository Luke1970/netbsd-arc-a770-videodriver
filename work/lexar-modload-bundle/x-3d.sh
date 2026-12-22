#!/bin/sh
# x-3d.sh - 3D programs in windows of Xorg with our "arc" driver. Needs the
# console (con-test.sh made /tmp/arcdev/tty), /dev/arc3d and /usr/arc3d. With a
# monitor the pipe CRC must also show that the 3D picture arrives there.
H=$(cd "$(dirname "$0")" && pwd); D=/tmp/arcdev; T=/tmp/arc-x; B=/usr/arc3d/bin
mkdir -p $T/mod/drivers $T/none; PATH=$PATH:/usr/X11R7/bin; export PATH; export HOME=$T
[ -c $D/tty ] && [ -c /dev/arc3d ] || { echo "x-3d: no console or no /dev/arc3d"; exit 1; }
cp "$H/arc_drv.so" $T/mod/drivers/ || exit 1
cat > $T/arc3.conf <<EOF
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
	Option "VSync" "${VSYNC:-on}"
EndSection
Section "Screen"
	Identifier "Screen0"
	Device "Arc"
	DefaultDepth 24
EndSection
EOF
startx9() {
X :9 -configdir $T/none -config $T/arc3.conf -logfile $T/arc-3d.log -nolisten tcp -noreset > $T/arc-3d.out 2>&1 & xpid=$!
export DISPLAY=:9; i=0
until xdpyinfo > /dev/null 2>&1; do
	i=$((i + 1)); if [ $i -gt 20 ] || ! kill -0 $xpid 2>/dev/null; then
		echo "FAIL X did not start"; tail -5 $T/arc-3d.out; grep '(EE)' $T/arc-3d.log; kill $xpid 2>/dev/null; return 1
	fi; sleep 1; done
}
export DISPLAY=:9; startx9 || exit 1
grep -E '3D|in step' $T/arc-3d.log; xrandr 2>&1 | head -3; xdpyinfo | grep -E 'DRI3|Present'
bad=0; r() { timeout 30 "$@" || { echo "FAIL $* ($?)"; bad=1; }; }
[ -n "$ONLY_VSYNC" ] || { r $B/win 800 600 500; r $B/win 1920 1080 300; r $B/win 3000 2000 100
$B/win 700 500 1000 0 900 700 & p=$!; r $B/win 600 400 1000; wait $p || { echo "FAIL two at once"; bad=1; }
$B/win 640 480 100000 > /dev/null 2>&1 & p=$!; sleep 2; kill -9 $p; wait $p 2>/dev/null; r $B/win 640 480 100
}
r $B/glx 1280 720 300
[ -n "$TRACE" ] || { r $B/vsync 1; r $B/vsync 1 640 480; r $B/vsync 0; }
[ -z "$TRACE" ] || { r $B/vsync 1; r $B/vsync 1; r $B/vsync 1; r $B/vsync 1; }
if a=$(sleep 1; sysctl -n hw.arc.crc 2>/dev/null) && [ -n "$a" ] && [ "$(sysctl -n hw.arc.headless)" = 0 ]; then
	$B/win 1920 1080 50 ${HOLD:-6} & p=$!; sleep 4; b=$(sysctl -n hw.arc.crc); wait $p || bad=1
	sleep 1; c=$(sysctl -n hw.arc.crc)
	[ "$b" != "$a" ] && [ "$c" = "$a" ] && echo "ok   3D window on the monitor ($a, $b, $c)" || { echo "FAIL not on the monitor ($a, $b, $c)"; bad=1; }
	st=$(sysctl -n hw.arc.pipestatus); [ $(( st & 0x9c000000 )) -eq 0 ] && echo "ok   no display underrun" || { echo "FAIL underrun $st"; bad=1; }
fi
kill $xpid; wait $xpid; x=$?; echo "X exit status $x"; [ $x = 0 ] || bad=1
grep -E 'differs|going on without|no GPU|\(EE\) .*(ARC|[Ff]atal|Caught)' $T/arc-3d.log && bad=1
# Counter-test: without VSync the monitor must get mixed pictures.
sed 's/"VSync" ".*"/"VSync" "off"/' $T/arc3.conf > $T/off.conf; mv $T/off.conf $T/arc3.conf
[ -n "$TRACE" ] || { startx9 && { TEAR=1; export TEAR; r $B/vsync 0; kill $xpid; wait $xpid; } || bad=1; }
[ $bad = 0 ] && echo "x-3d: PASSED" || echo "x-3d: FAILED"; exit $bad
