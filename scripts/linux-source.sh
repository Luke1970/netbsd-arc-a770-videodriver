#!/bin/sh
# linux-source.sh - make build/linux-6.6: the files of Linux in
# work/third-party/linux-6.6 with our changes, work/patches/linux-6.6.patch.
# Does nothing when both are the same as last time. The build scripts run it.
#
# linux-source.sh diff - the other way: to change a Linux file, edit it in
# build/linux-6.6, build and test, and then make the patch again with this.
set -eu
cd "$(dirname "$0")/../work"; O=third-party/linux-6.6; P=patches/linux-6.6.patch; N=../build/linux-6.6
sum() { { (cd $O && find . -type f | sort | xargs cat); cat $P; } | cksum; }
if [ "${1:-}" = diff ]; then
	mkdir -p ../build/diff; rm -rf ../build/diff/a ../build/diff/b
	cp -R $O ../build/diff/a; cp -R $N ../build/diff/b
	rm -f ../build/diff/b/.made-from; find ../build/diff/b -name '*.orig' -exec rm -f {} +
	(cd ../build/diff && diff -ru a b || [ $? = 1 ]) |
	    sed -e '/^diff -ru /d' -e 's/^\(--- a[^[:space:]]*\).*/\1/' -e 's/^\(+++ b[^[:space:]]*\).*/\1/' > $P.new
	mv -f $P.new $P; rm -rf ../build/diff; sum > $N/.made-from
	echo "work/$P: $(grep -cE '^[+]([^+]|$)' $P) lines added, $(grep -cE '^-([^-]|$)' $P) removed"
	exit
fi
if [ -f $N/.made-from ] && [ "$(sum)" = "$(cat $N/.made-from)" ]; then exit; fi
rm -rf $N.new; mkdir -p ../build; cp -R $O $N.new
if ! (cd $N.new && patch -s -p1) < $P; then echo "linux-source: the patch does not fit" >&2; exit 1; fi
find $N.new -name '*.orig' -exec rm -f {} +
sum > $N.new/.made-from
if [ -d $N ]; then rm -rf $N.old; mv $N $N.old; fi	# in case it held changes that are not in the patch yet
mv $N.new $N
echo "build/linux-6.6: Linux's files with work/$P"
