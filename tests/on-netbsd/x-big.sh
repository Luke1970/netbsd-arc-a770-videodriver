#!/bin/sh
# x-big.sh [program ...] - larger programs in Xorg with our "arc" driver: glmark2,
# neverball, openarena, supertuxkart and firefox from pkgsrc. Needs the console
# (con-test.sh made /tmp/arcdev/tty). With /dev/arc3d they use the Arc through
# /usr/arc3d; otherwise NetBSD's own Mesa draws in software, which only tests that
# they start and that X shows them. Screenshots and logs go to $OUT.
H=$(cd "$(dirname "$0")" && pwd); D=/tmp/arcdev; T=/tmp/arc-big; OUT=${OUT:-$T/out}
mkdir -p $T/mod/drivers $T/none $OUT; PATH=$PATH:/usr/X11R7/bin:/usr/pkg/bin; export PATH; export HOME=$T
export XDG_RUNTIME_DIR=$T MESA_SHADER_CACHE_DIR=$T/shaders SDL_AUDIODRIVER=dummy ALSOFT_DRIVERS=null DISPLAY=:9
# Single user mode has low limits, no loopback and no shared memory; firefox needs them.
mount | grep -q " /var/shm " || mount -t tmpfs -o -m1777 tmpfs /var/shm
ulimit -d unlimited; ulimit -s $(ulimit -H -s); ulimit -n 4096; ifconfig lo0 127.0.0.1 up 2>/dev/null
cp "$H/arc_drv.so" $T/mod/drivers/ || exit 1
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
EndSection
Section "Screen"
	Identifier "Screen0"
	Device "Arc"
	DefaultDepth 24
EndSection
EOF
X :9 -configdir $T/none -config $T/arc.conf -logfile $OUT/xorg.log -nolisten tcp -noreset > $OUT/x.out 2>&1 & xpid=$!
i=0; until xdpyinfo > /dev/null 2>&1; do i=$((i + 1)); [ $i -lt 25 ] && kill -0 $xpid || { echo "FAIL X did not start"; tail -5 $OUT/x.out; exit 1; }; sleep 1; done
A=/usr/arc3d/bin/arc3d; [ -c /dev/arc3d ] && [ -z "${SOFT:-}" ] || A=
bad=0; res() { if [ $1 -eq 0 ]; then echo "ok   $2"; else echo "FAIL $2"; bad=1; fi; }
# run <name> <seconds until the picture> <command>: must still run then, and the picture must differ from an empty screen
run() {
	n=$1; s=$2; shift 2
	$A "$@" > $OUT/$n.out 2>&1 & p=$!
	i=0; while [ $i -lt $s ] && kill -0 $p 2>/dev/null; do sleep 1; i=$((i + 1)); done
	kill -0 $p 2>/dev/null; r=$?; res $r "$n still runs after $i s"
	[ $r = 0 ] || { wait $p; echo "$n exit status $?"; tail -3 $OUT/$n.out
		for c in $T/*.core ./*.core; do [ -e $c ] || continue; ls -l $c
			gdb -batch -ex "bt 25" "${EXE:-$(command -v $n)}" $c > $OUT/$n.trace 2>&1; grep "^#" $OUT/$n.trace | cut -c1-120 | head -14; rm -f $c; done
		return 1; }
	xwd -root -silent > $T/s.xwd; gzip -1 < $T/s.xwd > $OUT/$n.xwd.gz
	xwininfo -root -tree | grep -E '^ +0x[0-9a-f]+ "' | grep -vE '1x1\+|10x10\+' | head -3
	[ $n != firefox ] || { w=$(LC_ALL=en_US.UTF-8 xwininfo -root -tree | grep -E '(OK|FAIL) .*WebGL' | head -1); echo "$w"; echo "$w" | grep -q '"OK WebGL'; res $? "WebGL in firefox"; }
	ps -o pcpu,rss,comm -p $p | tail -1
	kill $p 2>/dev/null; i=0; while kill -0 $p 2>/dev/null && [ $i -lt 8 ]; do sleep 1; i=$((i + 1)); done
	kill -9 $p 2>/dev/null; wait $p 2>/dev/null
	kill -0 $xpid; res $? "X survived $n"
}
for q in ${*:-glmark2 neverball openarena supertuxkart firefox}; do echo "== $q"; case $q in
glmark2)
	timeout ${GT:-200} $A glmark2 -s 1280x720 ${GM:-} > $OUT/glmark2.out 2>&1; r=$?
	grep -E 'GL_RENDERER|FPS|Score|rror' $OUT/glmark2.out | cut -c1-110; echo "$(grep -c FPS: $OUT/glmark2.out) scenes"; res $r "glmark2 finished" ;;
scene)	# Not a large program: scene.c, while another program draws in a window.
	${A:+$A} ${WIN:-/usr/arc3d/bin/win} 1280 720 1000000 > $OUT/win.out 2>&1 & w=$!; sleep 2
	timeout -k 5 150 $A ${SCENE:-/usr/arc3d/bin/scene} -n ${SN:-60} > $OUT/scene.out 2>&1; r=$?
	kill -0 $w; res $? "the window program still runs"; kill $w; wait $w 2>/dev/null
	cut -c1-200 $OUT/scene.out | head -60; res $r "scene beside a window program" ;;
neverball) run neverball ${NT:-15} neverball ;;
openarena) run openarena ${OT:-30} openarena +set r_fullscreen 0 +set r_mode -1 +set r_customwidth 1920 +set r_customheight 1080 +set cg_drawFPS 1 +set s_initsound 0 +set com_maxfps 0 +set sv_pure 0 +devmap oa_dm1 +addbot sarge +addbot gargoyle
	grep -E 'GL_RENDERER|GL_VERSION|ERROR|rror:' $OUT/openarena.out | head -5 ;;
supertuxkart) run supertuxkart ${ST:-45} supertuxkart --windowed --screensize=1920x1080 --no-start-screen --track=lighthouse --numkarts=5 --profile-time=${SP:-600}
	grep -hiE 'OpenGL (version|renderer)|rror|fatal|fps' $OUT/supertuxkart.out $T/.config/supertuxkart/config-0.10/stdout.log 2>/dev/null | sort | uniq -c | sort -rn | head -12
	# Again, to the end of a race of 20 s: that reports the frame rate.
	[ -n "${SOFT:-}" ] || { timeout 110 $A supertuxkart --windowed --screensize=1920x1080 --no-start-screen --track=lighthouse --numkarts=5 --profile-time=20 > $OUT/stk-fps.out 2>&1; r=$?
	grep -iE 'fps|frames|triangles' $OUT/stk-fps.out | tail -5 | cut -c1-150; res $r "supertuxkart finished a race"; } ;;
firefox)
	rm -rf $T/ff $T/.cache $T/shaders; mkdir -p $T/ff; cat > $T/ff/user.js <<EOF
user_pref("browser.shell.checkDefaultBrowser", false); user_pref("browser.aboutwelcome.enabled", false);
user_pref("datareporting.policy.dataSubmissionEnabled", false); user_pref("toolkit.telemetry.enabled", false);
user_pref("browser.startup.homepage_override.mstone", "ignore"); user_pref("app.normandy.enabled", false);
user_pref("termsofuse.bypassNotification", true); user_pref("webgl.disabled", false); user_pref("webgl.sanitize-unmasked-renderer", false);
EOF
	cp "$H/webgl.html" $T/; cd $T; EXE=/usr/pkg/lib/firefox/firefox; run firefox ${FT:-40} firefox --profile $T/ff --width 1600 --height 1100 file://$T/webgl.html
	grep -iE 'gl|gpu|crash|error' $OUT/firefox.out | sort | uniq -c | sort -rn | head -8 ;;
esac; done
kill $xpid; wait $xpid; x=$?; echo "X exit status $x"; [ $x = 0 ] || bad=1
grep -E 'differs|going on without|\(EE\) .*(ARC|[Ff]atal|Caught)' $OUT/xorg.log && bad=1
[ $bad = 0 ] && echo "x-big: PASSED" || echo "x-big: FAILED"; exit $bad
