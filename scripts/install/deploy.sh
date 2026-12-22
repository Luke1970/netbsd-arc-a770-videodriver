#!/bin/bash
# deploy.sh prepare|write [version] - (re)install the driver, X driver and 3D on
# the Lexar's NetBSD through a VM. Run as root. With a version: another kernel,
# built by upgrade-kernel.sh in build/kernels/<version>/, next to the existing ones.
# prepare: install into an overlay; boot a copy of it multi-user in KVM with an
#   emulated card and run installed-test.sh. The disk is not written.
# write: save the blocks that change, then write the overlay to the disk. A new
#   kernel also gets the first place in the boot menu; the old entry stays.
set -euo pipefail
P=$(cd "$(dirname "$0")/../.." && pwd); K=$P/tests/kvm; N=${2:-}
if [ -n "$N" ]; then
	R=$P/build/kernels/$N; V=$(cat "$R/version"); O=$R/obj/sys/modules; KERN=$R/netbsd
else V=11.99.11; O=$P/build/nbsd-obj/sys/modules; KERN=$P/tests/on-netbsd/netbsd-11.99.11-GENERIC; R=; fi
W=${TMPDIR:-/tmp}/arc-deploy${N:+-$N}
# ARC_DISK: another disk, for a rehearsal on a snapshot.
D=${ARC_DISK:-$(readlink -f /dev/disk/by-id/nvme-*YOUR-DISK-SERIAL | sort -u | head -1)}
! grep -q "^$D" /proc/mounts || { echo "Lexar is mounted"; exit 1; }
# Changes whenever NetBSD has used the disk: an older overlay must not be written.
basis() { dd if="$(lsblk -rno PATH,PARTLABEL "$D" | awk '/netbsd-root/{print $1}')" bs=1M count=1 iflag=direct status=none | sha256sum; }
case ${1:-} in
prepare)
	rm -rf "$W"; mkdir -p "$W/iso/boot/grub"; cd "$W"
	# A version that is installed already would lose its working modules.
	if [ -n "$N" ]; then
		M=$(mktemp -d); mount -t ufs -o ro,ufstype=ufs2 "$(lsblk -rno PATH,PARTLABEL "$D" | awk '/netbsd-root/{print $1}')" "$M"
		have=0; [ -e "$M/stand/amd64/$V/modules/arc_lx" ] && have=1
		umount "$M"; rmdir "$M"; echo $have > have
	fi
	basis > basis
	qemu-img create -q -f qcow2 -F raw -b "$D" ov.qcow2
	truncate -s 256M fat.img; echo "$V" > version; mkfs.vfat -F 16 fat.img >/dev/null
	mcopy -i fat.img version "$P"/scripts/install/{install.sh,arcvideo,arcgetty} "$P/build/xorg/arc_drv.so" "$P/build/mesa/arc3d.tar" "$O"/{arc_lx/arc_lx,drmkms_ttm_lx/drmkms_ttm_lx}.kmod ::
	mcopy -i fat.img "$P/tests/autoboot/rc.local.new" ::rclocal.new
	[ -z "$N" ] || { mcopy -i fat.img "$R/modules.tgz" ::; mcopy -i fat.img "$KERN" ::netbsd.arc; }
	BOOT=${R:-$K}/boot.iso POWEROFF=1 timeout 60 python3 "$K/run.py" "$P/scripts/install/install.cmds" wedge:netbsd-root </dev/null > run.out || true
	[ "$(grep -c "RC=0_'" run.out)" = "$(grep -c . "$P/scripts/install/install.cmds")" ] && grep -q 'clean exit' run.out || { cat run.out; exit 1; }
	mv ov.qcow2 inst.qcow2; qemu-img create -q -f qcow2 -F qcow2 -b inst.qcow2 ov.qcow2
	cp "$KERN" iso/boot/netbsd
	sed 's/ -a -s / -a /' "$K/grub.cfg" > iso/boot/grub/grub.cfg
	grub2-mkrescue -d /usr/lib/grub/i386-pc -o multi.iso iso >/dev/null 2>&1
	# The order to run the test goes on the EFI partition of the copy only.
	s=$(lsblk -bnro PARTLABEL,START "$D" | sed -n 's/^EFI\\x20NetBSD //p')
	p2="driver=raw,offset=$((s * 512)),size=536870912,file.driver=qcow2,file.file.filename=ov.qcow2"
	qemu-img convert -O raw --image-opts "$p2" p2.img
	echo "installed $(date)" > RUN; mmd -D s -i p2.img ::/arc-ttm/autorun 2>/dev/null || true
	mcopy -o -i p2.img RUN "$P/tests/autoboot/autorun.sh" ::/arc-ttm/autorun/
	mcopy -o -i p2.img "$P/tests/installed-test.sh" ::/arc-ttm/
	qemu-img convert -n -f raw --target-image-opts p2.img "$p2"
	MT=${MT:-60} python3 "$K/run-multi.py" </dev/null | tee multi.out
	grep -q 'powered off' multi.out
	# the test wrote its log there
	qemu-img convert -O raw --image-opts "$p2" p2.img
	f=$(mdir -b -i p2.img ::/arc-ttm/logs | tr -d '\r' | grep -E 'installed-[0-9-]*\.log$' | sort | tail -1)
	mcopy -o -i p2.img "$f" inst.log; cat inst.log; grep -q 'INSTALLED TEST PASSED' inst.log
	sha256sum inst.qcow2 > ok; echo "PREPARED" ;;
write)
	! pgrep qemu-system >/dev/null || { echo "a VM is running"; exit 1; }
	cd "$W"; sha256sum -c --quiet ok
	[ "$(basis)" = "$(cat basis)" ] || { echo "the disk was used since prepare; run prepare again"; exit 1; }
	if [ -n "$N" ] && [ "$(cat have)" = 1 ]; then echo "NetBSD $V has the driver already; not replaced"; exit 1; fi
	B=$P/scripts/install/backup-blocks/$(date +%Y%m%d-%H%M%S); mkdir -p "$B"
	python3 - "$D" "$B" <<'E'
import json,subprocess,sys,os
d,b=sys.argv[1:]
m=json.loads(subprocess.check_output(["qemu-img","map","--output=json","inst.qcow2"]))
r=[(x["start"],x["length"]) for x in m if x["depth"]==0]
f=os.open(d,os.O_RDONLY)
p=[l.split() for l in subprocess.check_output(["lsblk","-bnro","PARTLABEL,START,SIZE",d],text=True).splitlines() if l.startswith("netbsd-root")][0]
lo=int(p[1])*512; hi=lo+int(p[2])
with open(b+"/blocks.bin","wb") as o:
    for s,l in r:
        assert lo<=s and s+l<=hi,("outside netbsd-root",s,l)
        os.lseek(f,s,0); n=l
        while n: x=os.read(f,min(n,1<<20)); o.write(x); n-=len(x)
json.dump({"ranges":r},open(b+"/ranges.json","w"))
print(len(r),"ranges,",sum(l for _,l in r)>>20,"MiB, all inside netbsd-root")
E
	sync; qemu-img commit -q inst.qcow2; sync; blockdev --flushbufs "$D"
	M=$(mktemp -d); mount -t ufs -o ro,ufstype=ufs2 "$(lsblk -rno PATH,PARTLABEL "$D" | awk '/netbsd-root/{print $1}')" "$M"
	trap 'umount "$M"; rmdir "$M"' EXIT
	cmp "$M/etc/rc.d/arcvideo" "$P/scripts/install/arcvideo"; cmp "$M/usr/X11R7/lib/modules/drivers/arc_drv.so" "$P/build/xorg/arc_drv.so"
	for m in arc_lx drmkms_ttm_lx; do cmp "$M/stand/amd64/$V/modules/$m/$m.kmod" "$O/$m/$m.kmod"; done
	diff -r --no-dereference "$P/build/mesa/pack/usr/arc3d" "$M/usr/arc3d"
	if [ -n "$N" ]; then
		cmp "$M/netbsd.arc-$V" "$KERN"
		# The loader reads the menu from the first EFI partition (see arm.sh).
		mcopy -i "${D}p1" ::/EFI/NetBSD/boot.cfg "$B/boot.cfg"
		python3 "$P/scripts/install/bootmenu.py" "$V" < "$B/boot.cfg" > "$B/boot.cfg.new"
		mcopy -o -i "${D}p1" "$B/boot.cfg.new" ::/EFI/NetBSD/boot.cfg; sync
		mtype -i "${D}p1" ::/EFI/NetBSD/boot.cfg | cmp - "$B/boot.cfg.new"
	fi
	chown -R user: "$P/scripts/install"; rm ok; echo "WRITTEN and checked" ;;
*) echo "deploy.sh prepare|write [version]"; exit 1 ;;
esac
