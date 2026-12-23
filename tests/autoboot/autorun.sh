#!/bin/sh
# autorun.sh - started by /etc/rc.local on the test kernel, with the EFI NetBSD
# partition on /mnt. Runs arc-test.sh once, then reboots; the firmware's normal
# boot order leads back to Fedora.
A=/mnt/arc-ttm
mode=$(cat $A/autorun/RUN)
rm -f $A/autorun/RUN			# first: never run twice
# The boot menu is on the first EFI partition (labelled "EFI OpenBSD").
cfgdk=$(dmesg | sed -n 's/.*\(dk[0-9]*\) at .*"EFI OpenBSD".*/\1/p' | tail -1)
mkdir -p /tmp/cfg
if mount -t msdos /dev/$cfgdk /tmp/cfg; then
	c=/tmp/cfg/EFI/NetBSD/boot.cfg
	sed 's/^default=.*/default=1/' $c > /tmp/boot.cfg && [ -s /tmp/boot.cfg ] && cat /tmp/boot.cfg > $c
	umount /tmp/cfg
fi
echo "started $(date)" > $A/autorun/STATUS
sync; sync
# If userland gets stuck, reboot anyway.
( sleep 1200; case $mode in *installed*) exit;; esac; echo "timeout $(date)" >> $A/autorun/STATUS; dmesg > $A/logs/timeout.dmesg; sync; reboot -n ) &
sysctl -w ddb.onpanic=0
# "installed": test the installed system instead. That needs the login prompts,
# which come after rc.local, so go on in the background.
case $mode in *installed*)
	mkdir -p /tmp/arc-inst; cp $A/installed-test.sh /tmp/arc-inst/
	for f in installed-3d.sh scene.sh webgl.html vsync-compositor.sh cm-owner.c vsync-many arc_drv.so scene-stub stream-stub vsync-stub; do [ ! -f $A/$f ] || cp $A/$f /tmp/arc-inst/; done
	chmod -R a+rX /tmp/arc-inst
	dk=$(mount | sed -n 's,^\(/dev/dk[0-9]*\) on /mnt .*,\1,p')
	# save <text>: keep what there is of the logs, also after a hang
	save() {
		mkdir -p /tmp/p2; mount -t msdos $dk /tmp/p2; L=/tmp/p2/arc-ttm/logs/installed-$(date +%Y%m%d-%H%M%S).log
		cp /tmp/inst.log $L; dmesg > $L.dmesg; cp /var/log/Xorg.0.log $L.Xorg; cp /var/run/rc.log $L.rc
		[ ! -f /tmp/arc-inst/x.trace ] || gzip -c /tmp/arc-inst/x.trace > $L.xtrace.gz
		for f in /tmp/arc-3d/out/*; do [ ! -f $f ] || cp $f $L.3d-${f##*/}; done
		echo "$1 $(date)" >> /tmp/p2/arc-ttm/autorun/STATUS
		sync; umount /tmp/p2
	}
	( sh /tmp/arc-inst/installed-test.sh user > /tmp/inst.log 2>&1; rc=$?
	: > /tmp/inst.done; save "finished rc=$rc"
	shutdown -r now "arc test done" ) < /dev/null > /dev/null 2>&1 &
	( sleep ${LIMIT:-1080}; [ -e /tmp/inst.done ] || save timeout; sync; reboot -n ) < /dev/null > /dev/null 2>&1 &
	exit 0
esac
sh $A/arc-test.sh
echo "finished rc=$? $(date)" >> $A/autorun/STATUS
sync; sync
cd /; umount /mnt
shutdown -r now "arc test done"
sleep 120
