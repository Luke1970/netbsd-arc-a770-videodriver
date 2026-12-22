#!/bin/sh
# x-test.sh [seconds] - run Xorg with wsfb(4x) on the 4K console of arc_lx and
# check with the pipe CRC that the monitor shows it. Run after con-test.sh, as
# root. Nothing outside /tmp is changed. Exit status 0 = all checks passed.
D=/tmp/arcdev; T=/tmp/arc-x; mkdir -p $T $D 2>/dev/null || { echo "x-test: /tmp is not writable"; exit 1; }
PATH=$PATH:/usr/X11R7/bin; export PATH; export HOME=$T
[ -c $D/tty ] || { echo "x-test: run con-test.sh first"; exit 1; }
cat > $T/xorg.conf <<EOF
Section "ServerFlags"
	Option "AllowMouseOpenFail" "true"
	Option "BlankTime" "0"
	Option "DPMS" "false"
EndSection
Section "Device"
	Identifier "Arc"
	Driver "wsfb"
	Option "device" "$D/tty"
EndSection
Section "Screen"
	Identifier "Screen0"
	Device "Arc"
	DefaultDepth 24
EndSection
EOF
bad=0; check() { if [ "$2" "$3" "$4" ]; then echo "ok   $1 ($2 $3 $4)"; else echo "FAIL $1 ($2 $3 $4)"; bad=1; fi; }
crc() { sleep 1; sysctl -n hw.arc.crc; }
printf '\033[0m\033[H\033[J' > $D/tty; text=$(crc)
if [ "${1:-}" = desktop ]; then
	echo 'xterm -fs 20 -fa Mono & exec ctwm' > $T/xinitrc
	exec xinit $T/xinitrc -- /usr/X11R7/bin/X :0 -config $T/xorg.conf -logfile $T/X.log -nolisten tcp
fi
X :9 -config $T/xorg.conf -logfile $T/X.log -nolisten tcp -nocursor -noreset > $T/X.out 2>&1 &
xpid=$!; export DISPLAY=:9
i=0; until xdpyinfo > $T/info 2>/dev/null; do
	i=$((i + 1)); if [ $i -gt 20 ] || ! kill -0 $xpid; then
		echo "FAIL X did not start"; tail -5 $T/X.out; grep -E '\((EE|WW)\)|WSFB' $T/X.log | tail -30; kill $xpid; exit 1
	fi; sleep 1; done
dim=$(sed -n 's/ *dimensions: *\([0-9x]*\).*/\1/p' $T/info)
check "X runs at full resolution" "$dim" = 3840x2160
xsetroot -solid '#204060'; a=$(crc)
xsetroot -solid '#205060'; b=$(crc)
xsetroot -solid '#204060'; c=$(crc)
check "X is what the monitor shows" "$a" != "$text"
check "another colour changes the picture" "$b" != "$a"
check "same colour gives the same picture" "$c" = "$a"
xterm -geometry 80x24-0-0 -e sleep 1000 & tpid=$!
sleep 1; d=$(crc); check "window in the bottom right corner" "$d" != "$a"
kill $tpid; e=$(crc); check "clean after closing it" "$e" = "$a"
ctwm > $T/ctwm.out 2>&1 & 
xterm -fa Mono -fs 20 -geometry 90x30+300+200 -e sh -c 'uname -a; echo; dmesg | grep arc; sleep 1000' &
sleep "${1:-1}"
if [ "${1:-1}" -gt 5 ]; then x11perf -display :9 -repeat 1 -time 2 -rect500 -scroll500 2>/dev/null | grep '/sec' ; fi
st=$(sysctl -n hw.arc.pipestatus)
check "no display underrun" $(( st & 0x9c000000 )) -eq 0
kill $xpid; wait $xpid; echo "X exit status $?"
printf '\033[0m\033[H\033[J' > $D/tty; f=$(crc)
check "text console returns" "$f" = "$text"
grep -E '\(EE\)|WSFB\(0\): (Vid|Using|"|x|disp)' $T/X.log | head
exit $bad
