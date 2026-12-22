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
( sleep 900; echo "timeout $(date)" >> $A/autorun/STATUS; dmesg > $A/logs/timeout.dmesg; sync; reboot -n ) &
sysctl -w ddb.onpanic=0
# "installed": test the installed system instead. That needs the login prompts,
# which come after rc.local, so go on in the background.
case $mode in *installed*)
	cp $A/installed-test.sh /tmp/
	dk=$(mount | sed -n 's,^\(/dev/dk[0-9]*\) on /mnt .*,\1,p')
	( sh /tmp/installed-test.sh user > /tmp/inst.log 2>&1; rc=$?
	mkdir -p /tmp/p2; mount -t msdos $dk /tmp/p2; L=/tmp/p2/arc-ttm/logs/installed-$(date +%Y%m%d-%H%M%S).log
	cp /tmp/inst.log $L; dmesg > $L.dmesg; cp /var/log/Xorg.0.log $L.Xorg; cp /var/run/rc.log $L.rc
	echo "finished rc=$rc $(date)" >> /tmp/p2/arc-ttm/autorun/STATUS
	sync; umount /tmp/p2; shutdown -r now "arc test done" ) < /dev/null > /dev/null 2>&1 &
	exit 0
esac
sh $A/arc-test.sh
echo "finished rc=$? $(date)" >> $A/autorun/STATUS
sync; sync
cd /; umount /mnt
shutdown -r now "arc test done"
sleep 120
