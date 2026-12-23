#!/bin/sh
# installed-test.sh [user] - check the installed Arc console after a normal
# boot: driver, login prompt, X through startx as an ordinary user. Run as root.
U=${1:-root}; PATH=$PATH:/usr/X11R7/bin; export PATH
bad=0; check() { if [ "$2" "$3" "$4" ]; then echo "ok   $1 ($2 $3 $4)"; else echo "FAIL $1 ($2 $3 $4)"; bad=1; fi; }
crc() { sleep 1; sysctl -n hw.arc.crc; }
i=0; until pgrep -f '^[^ ]*/getty .*ttyF0|^getty .*ttyF0' > /dev/null || [ $i -gt 40 ]; do sleep 1; i=$((i + 1)); done
echo "kernel $(uname -r), $(sysctl -n machdep.booted_kernel)"
modstat -n arc_lx | grep -q arc_lx; check "driver loaded" $? -eq 0
[ ! -e /var/db/arcvideo.starting ]; check "start finished" $? -eq 0
pgrep -f '^[^ ]*/getty .*ttyF0|^getty .*ttyF0' > /dev/null; check "login prompt on ttyF0" $? -eq 0
dmesg | grep 'keyboard(s) moved' | tail -1; dmesg | grep -q '[1-9][0-9]* keyboard(s) moved'; check "keyboards moved" $? -eq 0
a=$(crc)
ps -ax -o tty,command | grep ttyF0 | grep -v grep
rm -f /var/log/Xorg.0.log
# vsync-many (a file: the order of the states): many vsync runs with the X driver next to
# this script, which writes a trace. arcvideo makes 90-arc.conf again at the next boot.
H=$(cd "$(dirname "$0")" && pwd); XC=/etc/X11/xorg.conf.d/90-arc.conf
if [ -f $H/vsync-many ]; then
	mkdir -p $H/mod/drivers; cp $H/arc_drv.so $H/mod/drivers/; rm -f $H/x.trace
	sed 's,^	Driver "arc",&\
	Option "Trace" "'$H'/x.trace",' $XC > $H/90.conf && cat $H/90.conf > $XC
	printf 'Section "Files"\n\tModulePath "%s/mod"\n\tModulePath "/usr/X11R7/lib/modules"\nEndSection\n' $H >> $XC
fi
if [ $U = root ]; then startx > /tmp/startx.out 2>&1 & else su - $U -c startx > /tmp/startx.out 2>&1 & fi
h=$(eval echo ~$U)
i=0; until XAUTHORITY=$h/.Xauthority DISPLAY=:0 xdpyinfo > /tmp/xinfo 2>/dev/null || [ $i -gt 30 ]; do sleep 1; i=$((i + 1)); done
d=$(sed -n 's/ *dimensions: *\([0-9x]*\).*/\1/p' /tmp/xinfo); check "startx as $U: size" "$d" = 3840x2160
grep -q 'GPU copies on' /var/log/Xorg.0.log; check "X uses the arc driver with the GPU" $? -eq 0
grep -q 'Option "Protocol" "wskbd"' /var/log/Xorg.0.log; check "X reads the keyboard device" $? -eq 0
sleep 5; b=$(crc); check "X is visible" "$b" != "$a"
# 3D as that user. An emulated card has none.
if [ -c /dev/arc3d ]; then
	if [ $U = root ]; then /usr/arc3d/bin/arc3d-test > /tmp/3d.out 2>&1; else su - $U -c /usr/arc3d/bin/arc3d-test > /tmp/3d.out 2>&1; fi
	r=$?; cat /tmp/3d.out; check "3D programs as $U" $r -eq 0
	v="DISPLAY=:0 /usr/arc3d/bin/arc3d /usr/arc3d/bin/vsync 1"
	if [ $U = root ]; then sh -c "$v" > /tmp/vs.out 2>&1; else su - $U -c "env $v" > /tmp/vs.out 2>&1; fi
	r=$?; cat /tmp/vs.out; check "frames in step with the monitor, no tearing" $r -eq 0
	d=$(sysctl -n hw.arc.pipestatus); check "no display underrun" $(( d & 0x9c000000 )) -eq 0
else	# in a VM: run-multi.py presses keys after TYPE-NOW
	rm -f /tmp/keys; k="DISPLAY=:0 xev -geometry 3840x2160+0+0 -event keyboard"
	if [ $U = root ]; then sh -c "$k" > /tmp/keys 2>&1 & else su - $U -c "env $k" > /tmp/keys 2>&1 & fi
	sleep 2; echo TYPE-NOW > /dev/console; echo TYPE-NOW > /dev/dty00; sleep 5; pkill xev
	k=$(sed -n '/^KeyPress/,/^$/s/.*keysym 0x[0-9a-f]*, \(.\)).*/\1/p' /tmp/keys | tr -d '\n')
	check "keys arrive in X" "$k" = abcdef
fi
if [ ! -c /dev/arc3d ] && dmesg | grep -q 'arc: rcs:'; then check "/dev/arc3d exists" 1 -eq 0; fi
# The same without and with the compositor of the desktop.
[ ! -f $H/vsync-many ] || { STATES=$(cat $H/vsync-many); export STATES; }
if [ -f $H/vsync-compositor.sh ] && { [ -c /dev/arc3d ] || [ -f $H/vsync-stub ]; }; then
	sh $H/vsync-compositor.sh $U; check "in step without a compositor" $? -eq 0
fi
# The drawing itself; in a VM only with the stand-ins of a rehearsal.
if [ -f $H/installed-3d.sh ] && [ ! -f $H/vsync-many ] && { [ -c /dev/arc3d ] || [ -f $H/scene-stub ]; }; then
	sh $H/installed-3d.sh $U; check "drawing and Firefox" $? -eq 0
fi
ps -ax -o user,comm | grep -E '(X|ctwm|xterm|twm)'
# pkill matches the name with its path here; xinit ends the X server, whatever
# desktop the user has.
pkill 'xinit$'; i=0; while pgrep '/X$' > /dev/null && [ $i -lt 10 ]; do sleep 1; i=$((i + 1)); done
pgrep '/X$' > /dev/null; check "X has ended" $? -ne 0
c=$(crc); check "text console returns, unchanged" "$c" = "$a"
grep -a 'sent by' /var/log/Xorg.0.log
if [ -f $H/vsync-many ]; then
	grep -q "trace to $H/x.trace on" /var/log/Xorg.0.log && [ -s $H/x.trace ]; check "trace written, $(wc -l < $H/x.trace) lines" $? -eq 0
fi
[ $bad -eq 0 ] || tail -20 /tmp/startx.out
[ $bad -eq 0 ] && echo "INSTALLED TEST PASSED" || echo "INSTALLED TEST FAILED"
exit $bad
