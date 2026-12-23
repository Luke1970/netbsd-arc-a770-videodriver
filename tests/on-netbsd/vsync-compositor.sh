#!/bin/sh
# vsync-compositor.sh <user> - while that user's Xfce session runs on :0: is
# vsync.c in step with the monitor without the compositor of xfwm4, and with it?
# Order: off, on, off. Called by installed-test.sh, as root. Exit 0: every state
# was reached and the runs without a compositor passed; with it, only reported.
# The user's own setting is put back at the end. STATES: another order, for many runs.
# Rehearsal in a VM, without 3D: vsync-stub next to this file stands in for vsync.
U=${1:?user}; H=$(cd "$(dirname "$0")" && pwd); W=/tmp/arc-vsync
PATH=$PATH:/usr/pkg/bin:/usr/X11R7/bin; export PATH
V="/usr/arc3d/bin/arc3d /usr/arc3d/bin/vsync 1"
[ ! -f $H/vsync-stub ] || { V="sh $H/vsync-stub"; echo "REHEARSAL: no real vsync"; }
bad=0; res() { if [ $1 -eq 0 ]; then echo "ok   $2"; else echo "FAIL $2"; bad=1; fi; }
rm -rf $W; mkdir -p $W
p=$(pgrep -u $U 'xfwm4$' | head -1)
[ -n "$p" ] || { echo "no xfwm4: nothing to compare"; exit 0; }
cc -o $W/cm-owner $H/cm-owner.c -I/usr/X11R7/include -L/usr/X11R7/lib -Wl,-R/usr/X11R7/lib -lX11 || { echo "FAIL cc cm-owner.c"; exit 1; }
chmod -R a+rX $W
# The session's own D-Bus: another one would have another xfconfd.
bus=$(ps -p $p -e -ww -o command | tr ' ' '\n' | sed -n 's/^DBUS_SESSION_BUS_ADDRESS=//p' | head -1)
echo "xfwm4 $p, D-Bus: ${bus:-not found}"
[ -n "$bus" ] || { echo "FAIL no D-Bus address"; exit 1; }
e="env DISPLAY=:0 PATH=$PATH DBUS_SESSION_BUS_ADDRESS='$bus'"
as() { if [ $U = root ]; then sh -c "$e $1"; else su - $U -c "$e $1"; fi; }
Q="xfconf-query -c xfwm4 -p /general/use_compositing"
old=$(as "$Q" 2>/dev/null); echo "the user's setting: ${old:-none}"
restore() {
	case $old in
	true|false) as "$Q -s $old" ;;
	*) as "$Q -r" ;;
	esac
}
trap 'restore; exit 1' HUP INT TERM
state() {	# <off|on>: switch, and wait until the compositor has followed
	case $1 in on) v=true ;; *) v=false ;; esac
	as "$Q -n -t bool -s $v"
	i=0; until [ "$(as $W/cm-owner)" = $1 ] || [ $i -ge 10 ]; do sleep 1; i=$((i + 1)); done
	[ "$(as $W/cm-owner)" = $1 ]
}
for s in ${STATES:-off on off}; do
	echo "== compositor $s"
	state $s; r=$?; res $r "compositor is $s"; [ $r -eq 0 ] || continue
	sleep 2
	as "timeout -k 5 60 $V" > $W/out 2>&1; r=$?; cat $W/out
	if [ $s = off ]; then res $r "frames in step, compositor off"
	else echo "info frames in step, compositor on: exit $r"; fi
done
restore; now=$(as "$Q" 2>/dev/null); [ "$now" = "$old" ]; res $? "the user's setting is back (${now:-none})"
[ $bad -eq 0 ] && echo "vsync-compositor: PASSED" || echo "vsync-compositor: FAILED"
exit $bad
