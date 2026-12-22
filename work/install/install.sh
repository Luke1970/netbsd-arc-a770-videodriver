#!/bin/sh
# install.sh <dir with the files> - install the Arc driver on NetBSD/amd64. The
# file "version" there says for which kernel version (uname -r). Run as root.
# Adds files; changes only rc.conf and ttys, keeping *.pre-arc copies. A kernel
# that comes along (netbsd.arc) becomes /netbsd.arc-<version>, next to the others.
set -e
F=$1; V=$(cat $F/version); [ -n "$V" ]; M=/stand/amd64/$V/modules
[ -f $F/netbsd.arc ] && install -c -m 555 -o root -g wheel $F/netbsd.arc /netbsd.arc-$V
mkdir -p $M
[ -f $F/modules.tgz ] && tar -xzpf $F/modules.tgz -C $M
for m in drmkms_ttm_lx arc_lx; do
	mkdir -p $M/$m; install -c -m 444 -o root -g wheel $F/$m.kmod $M/$m/$m.kmod
done
chown -R root:wheel $M
install -c -m 555 -o root -g wheel $F/arcvideo /etc/rc.d/arcvideo
install -c -m 555 -o root -g wheel $F/arcgetty /usr/libexec/arcgetty
install -c -m 555 -o root -g wheel $F/arc_drv.so /usr/X11R7/lib/modules/drivers/arc_drv.so
# 3D: Mesa for this driver, only in /usr/arc3d
[ -f $F/arc3d.tar ] && rm -rf /usr/arc3d && tar -xpf $F/arc3d.tar -C /
[ -f /etc/rc.conf.pre-arc ] || cp -p /etc/rc.conf /etc/rc.conf.pre-arc
[ -f /etc/ttys.pre-arc ] || cp -p /etc/ttys /etc/ttys.pre-arc
grep -q '^arcvideo=' /etc/rc.conf || echo 'arcvideo=YES' >> /etc/rc.conf
grep -q '^ttyF0' /etc/ttys || printf 'ttyF0\t"/usr/libexec/arcgetty Pc"\t\twsvt25\ton secure\n' >> /etc/ttys
[ -c /dev/ttyF0 ] && [ -c /dev/ttyFcfg ]
