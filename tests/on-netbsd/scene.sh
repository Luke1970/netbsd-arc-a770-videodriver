#!/bin/sh
# scene.sh modes|together|switches - run tests/3d/scene.c on the Arc in parts, each with a
# time limit, so that a hang in one does not hide the others. Always ends with 0: a
# wrong picture is a result here. The verdicts are the lines that start with "==".
export HOME=/tmp MESA_SHADER_CACHE_DISABLE=true
S=${SCENE:-/usr/arc3d/bin/scene}; F=/tmp/scene-failed; N=${N:-120}
M="plain orphan ring uniform instance vary mesh depth clip state msaa all"
# one <name> <arguments>: prints the first lines and the verdict
one() {
	n=$1; shift
	timeout -k 5 ${T:-40} $S "$@" > /tmp/scene.out 2>&1; r=$?
	head -${L:-24} /tmp/scene.out | cut -c1-230
	echo "== $n: exit $r"; return $r
}
case $1 in
modes)	# Every mode in a program of its own.
	: > $F
	for m in $M; do one "$m" -n $N $m || echo $m >> $F; done ;;
together)	# All modes in one program with another seed; four at a time.
	L=60 T=120 one "one program" -n 60 -s 2
	L=60 T=120 one "four programs" -n 30 -s 3 -p 4 ;;
switches)	# What fails, again with parts of Mesa's work done differently.
	[ -s $F ] || echo all > $F
	for m in $(head -3 $F); do for d in none sync stall reemit nohiz noccs nofc; do
		L=2 T=30 INTEL_DEBUG=$([ $d = none ] || echo $d) one "$m, INTEL_DEBUG=$d" -n 60 $m
	done; done ;;
esac
exit 0
