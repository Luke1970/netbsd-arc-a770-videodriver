#!/bin/sh
# arc-desktop.sh - start the 4K console and an X desktop on the Arc by hand.
# As root on the 11.99.11 test kernel, with the EFI NetBSD partition on /mnt:
#     sh /mnt/arc-ttm/arc-desktop.sh
# Leaving the window manager returns to the 4K text console, which stays until
# the next reboot. Nothing is installed. The GPU sends the picture to the screen
# (driver arc_drv.so); "arc-desktop.sh wsfb" uses NetBSD's own driver instead.
H=$(cd "$(dirname "$0")" && pwd)
[ "$(uname -r)" = 11.99.11 ] || { echo "boot 'Arc TTM test (11.99.11)' first"; exit 1; }
if ! modstat -n arc_lx | grep -q arc_lx; then
	modload "$H/modules/drmkms_ttm_lx/drmkms_ttm_lx.kmod" &&
	modload -b console=true "$H/modules/arc_lx/arc_lx.kmod" || exit 1
fi
sh "$H/con-test.sh" 0 || exit 1
T=/tmp/arc-x; mkdir -p $T/mod/drivers
if [ "${1:-}" != wsfb ] && cp "$H/arc_drv.so" $T/mod/drivers/; then
	cat > $T/desk.conf <<EOF
Section "Files"
	ModulePath "$T/mod"
	ModulePath "/usr/X11R7/lib/modules"
EndSection
Section "ServerFlags"
	Option "AllowMouseOpenFail" "true"
EndSection
Section "InputClass"
	Identifier "Arc keyboard"
	MatchIsKeyboard "on"
	Option "Protocol" "wskbd"
	Option "Device" "/dev/wskbd"
EndSection
Section "Device"
	Identifier "Arc"
	Driver "arc"
	Option "device" "/tmp/arcdev/tty"
EndSection
Section "Screen"
	Identifier "Screen0"
	Device "Arc"
	DefaultDepth 24
EndSection
EOF
	PATH=$PATH:/usr/X11R7/bin; export PATH
	echo 'xterm -fs 20 -fa Mono & exec ctwm' > $T/xinitrc
	rm -f $T/desk.log
	xinit $T/xinitrc -- /usr/X11R7/bin/X :0 -config $T/desk.conf -logfile $T/desk.log -nolisten tcp
	grep -q 'GPU copies' $T/desk.log && exit 0
	echo "the arc driver did not start; trying wsfb"; tail -5 $T/desk.log
fi
exec sh "$H/x-test.sh" desktop
