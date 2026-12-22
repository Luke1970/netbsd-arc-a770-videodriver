#!/bin/sh
# mesa-loads.sh - on NetBSD: check that the installed Mesa loads. It cannot
# draw without a real card, but missing libraries and symbols show up here.
D=/usr/arc3d; bad=0; ok() { if [ $1 -eq 0 ]; then echo "ok   $2"; else echo "FAIL $2"; bad=1; fi; }
PATH=$PATH:/usr/X11R7/bin; export PATH
for f in $D/lib/lib*.so.*.* $D/lib/dri/iris_dri.so $D/bin/glx $D/bin/win $D/bin/tri; do
	ldd $f > /tmp/ldd.$$ 2>&1 && ! grep -q 'not found' /tmp/ldd.$$; ok $? "libraries of $f"
	[ -f $f ] && ! readelf -d $f | grep -iE 'r(un)?path' | grep -qE 'work|stage|build'; ok $? "no build directory in $f"
done
for f in $D/lib/lib*.so.*.* $D/lib/dri/iris_dri.so; do
	LD_BIND_NOW=1 LD_LIBRARY_PATH=$D/lib LD_PRELOAD=$f /usr/bin/true; ok $? "all symbols of $f"
done
! readelf -rW $D/lib/*.so.*.* $D/lib/dri/*.so | grep -q TLSDESC; ok $? "no TLS descriptors"
ldd $D/bin/glx | grep -q "$D/lib/libGL"; ok $? "programs use this Mesa"
rm -f /tmp/ldd.$$; [ $bad -eq 0 ] && echo "MESA LOADS"; exit $bad
