#!/bin/bash
# deploy.sh prepare|write - (re)install the driver, X driver and 3D on the
# Lexar's NetBSD through a VM. Run as root.
# prepare: install into an overlay; boot a copy of it multi-user in KVM with an
#   emulated card and run installed-test.sh. The disk is not written, except for
#   the test order that autoboot/arm.sh leaves on the EFI partition.
# write: save the blocks that change, then write the overlay to the disk.
set -euo pipefail
P=$(cd "$(dirname "$0")/.." && pwd); K=$P/kvm-test; O=$P/nbsd-obj/sys/modules; W=${TMPDIR:-/tmp}/arc-deploy
D=$(readlink -f /dev/disk/by-id/nvme-*YOUR-DISK-SERIAL | sort -u | head -1)
! grep -q "^$D" /proc/mounts || { echo "Lexar is mounted"; exit 1; }
! pgrep qemu-system >/dev/null || { echo "a VM is running"; exit 1; }
case ${1:-} in
prepare)
	rm -rf "$W"; mkdir -p "$W/iso/boot/grub"; cd "$W"
	"$P/autoboot/arm.sh" --installed
	qemu-img create -q -f qcow2 -F raw -b "$D" ov.qcow2
	truncate -s 64M fat.img; mkfs.vfat -F 16 fat.img >/dev/null
	mcopy -i fat.img "$P"/install/{install.sh,arcvideo,arcgetty} "$P/arc-x/arc_drv.so" "$P/3d/arc3d.tar" "$O"/{arc_lx/arc_lx,drmkms_ttm_lx/drmkms_ttm_lx}.kmod ::
	BOOT=$K/boot.iso POWEROFF=1 timeout 60 python3 "$K/run.py" "$P/install/install.cmds" wedge:netbsd-root </dev/null > run.out || true
	[ "$(grep -c "RC=0_'" run.out)" = "$(grep -c . "$P/install/install.cmds")" ] && grep -q 'clean exit' run.out || { cat run.out; exit 1; }
	mv ov.qcow2 inst.qcow2; qemu-img create -q -f qcow2 -F qcow2 -b inst.qcow2 ov.qcow2
	cp "$P/lexar-modload-bundle/netbsd-11.99.11-GENERIC" iso/boot/netbsd
	sed 's/ -a -s / -a /' "$K/grub.cfg" > iso/boot/grub/grub.cfg
	grub2-mkrescue -d /usr/lib/grub/i386-pc -o multi.iso iso >/dev/null 2>&1
	MT=${MT:-60} python3 "$K/run-multi.py" </dev/null | tee multi.out
	grep -q 'powered off' multi.out
	# the test wrote its log to the copy's EFI partition
	s=$(lsblk -bnro PARTLABEL,START "$D" | sed -n 's/^EFI\\x20NetBSD //p')
	qemu-img convert -O raw --image-opts "driver=raw,offset=$((s * 512)),size=536870912,file.driver=qcow2,file.file.filename=ov.qcow2" p2.img
	f=$(mdir -b -i p2.img ::/arc-ttm/logs | tr -d '\r' | grep -E 'installed-[0-9-]*\.log$' | sort | tail -1)
	mcopy -o -i p2.img "$f" inst.log; cat inst.log; grep -q 'INSTALLED TEST PASSED' inst.log
	sha256sum inst.qcow2 > ok; echo "PREPARED" ;;
write)
	cd "$W"; sha256sum -c --quiet ok
	B=$P/install/backup-blocks/$(date +%Y%m%d-%H%M%S); mkdir -p "$B"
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
	cmp "$M/etc/rc.d/arcvideo" "$P/install/arcvideo"; cmp "$M/usr/X11R7/lib/modules/drivers/arc_drv.so" "$P/arc-x/arc_drv.so"
	for m in arc_lx drmkms_ttm_lx; do cmp "$M/stand/amd64/11.99.11/modules/$m/$m.kmod" "$O/$m/$m.kmod"; done
	diff -r --no-dereference "$P/3d/pack/usr/arc3d" "$M/usr/arc3d"
	chown -R user: "$P/install"; rm ok; echo "WRITTEN and checked" ;;
*) echo "deploy.sh prepare|write"; exit 1 ;;
esac
