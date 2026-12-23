#!/bin/sh
# installed-3d.sh <user> - on the installed system, while that user's X session
# runs on :0: is the drawing right (scene.c, stream.c: every pixel compared), and
# does Firefox draw a WebGL page? Called by installed-test.sh, as root. The
# screenshot and the programs' output go to /tmp/arc-3d/out.
# Rehearsal in a VM, without 3D: scene-stub and stream-stub next to this file
# take the place of the two programs, and Firefox draws in software.
U=${1:?user}; H=$(cd "$(dirname "$0")" && pwd); W=/tmp/arc-3d; O=$W/out
B=/usr/arc3d/bin; A=$B/arc3d; SCENE=$B/scene; STREAM=$B/stream
[ -f $H/scene-stub ] && { A=; SCENE=$H/scene-stub; STREAM=$H/stream-stub; echo "REHEARSAL: no real 3D"; }
bad=0; res() { if [ $1 -eq 0 ]; then echo "ok   $2"; else echo "FAIL $2"; bad=1; fi; }
rm -rf $W; mkdir -p $O $W/ff; cp $H/scene.sh $H/webgl.html $W/
as() { if [ $U = root ]; then sh -c "$1"; else su - $U -c "$1"; fi; }
# verdicts <file> <how many>: that many "== name: exit 0" lines, nothing else
verdicts() {
	grep -E '^==|[^ ] wrong|FAIL' $1 | grep -v ' 0 wrong' | cut -c1-150
	[ $(grep -c '^==.*: exit 0$' $1) -eq $2 ] && [ $(grep -c '^==' $1) -eq $2 ]
}
cat > $W/ff/user.js <<'EOF'
user_pref("browser.shell.checkDefaultBrowser", false); user_pref("browser.aboutwelcome.enabled", false);
user_pref("datareporting.policy.dataSubmissionEnabled", false); user_pref("toolkit.telemetry.enabled", false);
user_pref("browser.startup.homepage_override.mstone", "ignore"); user_pref("app.normandy.enabled", false);
user_pref("termsofuse.bypassNotification", true); user_pref("webgl.disabled", false); user_pref("webgl.sanitize-unmasked-renderer", false);
EOF
chown -R $U $W

as "SCENE=$SCENE N=60 T=25 sh $W/scene.sh modes" > $O/modes.out 2>&1
verdicts $O/modes.out 12; res $? "scene: 12 ways of drawing, every pixel right"
# scene.sh sets its own limits for these two: at most 2 minutes each
as "SCENE=$SCENE sh $W/scene.sh together" > $O/together.out 2>&1
verdicts $O/together.out 2; res $? "scene: all in one program, and four programs at once"
as "MESA_SHADER_CACHE_DISABLE=true timeout -k 5 60 $STREAM 200" > $O/stream.out 2>&1; r=$?
grep -E 'wrong|PASSED|FAILED' $O/stream.out | cut -c1-120; res $r "stream: new data in every frame, every pixel right"

# A profile of its own: the user's Firefox settings are not touched. NetBSD's own
# software drawing (swrast_dri.so) sometimes crashes Firefox while it starts, so try
# up to three times and keep the trace; on the real card a crash is a failure.
x="export DISPLAY=:0;"; crashes=0; t=
for try in 1 2 3; do
	as "$x ulimit -c unlimited; cd $W; exec $A firefox --no-remote --profile $W/ff file://$W/webgl.html" > $O/firefox$try.out 2>&1 &
	p=$!; i=0
	while [ $i -lt 60 ] && kill -0 $p 2>/dev/null; do
		sleep 2; i=$((i + 2))
		t=$(as "$x LC_ALL=en_US.UTF-8 xwininfo -root -tree" 2>/dev/null | grep -oE '"(OK|FAIL) .*WebGL[^"]*' | head -1); [ -n "$t" ] && break 2
	done
	kill -0 $p 2>/dev/null && break
	wait $p; echo "firefox ended by itself after $i s, status $?"; crashes=$((crashes + 1))
	for c in $W/*.core; do [ -f $c ] || continue
		gdb -batch -ex "bt 25" /usr/pkg/lib/firefox/firefox $c > $O/firefox$try.trace 2>&1
		grep '^#' $O/firefox$try.trace | cut -c1-130 | head -8; rm -f $c
	done
done
echo "firefox after $i s: ${t:-no result}"
case $t in '"OK WebGL'*) r=0 ;; *) r=1 ;; esac
[ -f $H/scene-stub ] || case $t in *'Arc(tm) A770'*) ;; *) r=1 ;; esac
res $r "WebGL in Firefox"
[ $crashes -eq 0 ] || [ -f $H/scene-stub ]; res $? "Firefox did not crash ($crashes)"
sleep 4; as "$x xwd -root -silent" > $W/s.xwd 2>$O/xwd.err; gzip -1 < $W/s.xwd > $O/firefox.xwd.gz
[ $(wc -c < $W/s.xwd) -gt 1000000 ]; res $? "screenshot"
pkill -TERM -f "profile $W/ff"; i=0; while pgrep -f "profile $W/ff" > /dev/null && [ $i -lt 10 ]; do sleep 1; i=$((i + 1)); done
pkill -KILL -f "profile $W/ff"; rm -f $W/s.xwd
as "$x xdpyinfo" > /dev/null 2>&1; res $? "X survived"
if dmesg | grep -v ', 0 hangs' | grep -iE 'WARNING: .*(ttm|drm|dma)|arc: FAIL|unit . \(by|leaked|hangs|refused'; then r=1; else r=0; fi
res $r "no hangs or errors in the kernel log"
[ $bad -eq 0 ] && echo "installed-3d: PASSED" || echo "installed-3d: FAILED"
exit $bad
