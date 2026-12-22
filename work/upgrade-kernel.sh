#!/bin/bash
# upgrade-kernel.sh - make the Arc driver ready for another NetBSD kernel.
#
#   upgrade-kernel.sh list               versions on trunk, newest first
#   upgrade-kernel.sh build <version>    fetch that source, build kernel + modules
#   upgrade-kernel.sh test <version>     (root) test the result in KVM
#   upgrade-kernel.sh <version>          (root) build and test
#   upgrade-kernel.sh install <version>  (root) write it to the NetBSD disk, next to
#                                        the kernels that are there; asks first
#
# <version>: 11.99.12, trunk, or a commit. Everything goes to kernels/<version>/;
# nbsd-src, nbsd-obj and nbsd-tools are only read. X driver and Mesa do not
# depend on the kernel version and are not rebuilt.
# --tools (with build): always rebuild the cross tools.
# A build error here usually means that NetBSD changed a kernel interface: adapt
# the driver source, then run the same command again.
set -euo pipefail
W=$(cd "$(dirname "$0")" && pwd); cd "$W"
API=https://api.github.com/repos/NetBSD/src/commits; RAW=https://raw.githubusercontent.com/NetBSD/src
J=${J:-$(nproc)}; tools=; args=()
for a; do case $a in --tools) tools=1;; -h|--help) sed -n '2,/^set/p' "$0" | sed '$d;s/^# \{0,1\}//'; exit;; *) args+=("$a");; esac; done
set -- "${args[@]}"
die() { echo "upgrade-kernel: $*" >&2; exit 1; }
owner=$(stat -c %U "$W")
user() { if [ "$(id -un)" = "$owner" ]; then "$@"; else sudo -u "$owner" "$@"; fi; }
root() { [ "$(id -u)" = 0 ] || die "$1 needs root"; }
step() { echo "[$(date +%T)] $*"; }
verof() { sed -n 's/^#define[[:space:]]*__NetBSD_Version__.*NetBSD \([0-9.]*[0-9]\).*/\1/p'; }

# "version commit" for each version on trunk: the last commit before the next one.
versions() {
	local up=trunk last= sha v
	for sha in $(curl -fsS --max-time 30 "$API?path=sys/sys/param.h&sha=trunk&per_page=${1:-15}" | python3 -c 'import json,sys
for c in json.load(sys.stdin): print(c["sha"])'); do
		v=$(curl -fsS --max-time 30 "$RAW/$sha/sys/sys/param.h" | verof)
		[ -n "$v" ] || continue
		[ "$v" = "$last" ] || echo "$v $up"
		last=$v; up=$sha^
	done
}
resolve() {	# version, trunk or commit -> commit
	local r=$1
	case $r in *.*) r=$(versions 40 | awk -v v="$r" '$1 == v {print $2; exit}'); [ -n "$r" ] || die "version $1 not found on trunk";; esac
	case $r in
	trunk) git ls-remote https://github.com/NetBSD/src.git refs/heads/trunk | cut -f1 ;;
	*^) curl -fsS --max-time 30 "$API/${r%^}" | python3 -c 'import json,sys; print(json.load(sys.stdin)["parents"][0]["sha"])' ;;
	*) echo "$r" ;;
	esac
}
setdir() {	# kernels/<version or commit>
	N=$1; K=$W/kernels/$N
	[ -s "$K/version" ] || die "$N is not built yet"
	V=$(cat "$K/version"); O=$K/obj/sys/modules
}

build() {
	N=$1; K=$W/kernels/$N; user mkdir -p "$K"
	if [ ! -e "$K/src/build.sh" ]; then
		step "looking up $N"; c=$(resolve "$N"); [ -n "$c" ] || die "no commit for $N"
		step "fetching $c"
		user git -C nbsd-src fetch -q --depth 1 origin "$c"
		user git -C nbsd-src worktree prune
		user git -C nbsd-src worktree add -q --detach "$K/src" "$c"
	fi
	V=$(verof < "$K/src/sys/sys/param.h"); [ -n "$V" ] || die "no version in param.h"
	case $N in *.*) [ "$V" = "$N" ] || die "source is $V, not $N";; esac
	new=$(user git -C "$K/src" rev-parse HEAD); old=$(user git -C nbsd-src rev-parse HEAD)
	step "NetBSD $V, commit $new"
	B=(./build.sh -U -u -j "$J" -m amd64 -T "$K/tools" -O "$K/obj" -D "$K/obj/destdir.amd64" -V MKCTF=no)
	run() { (cd "$K/src" && user nice "${B[@]}" "$1") > "$K/$2.log" 2>&1 || { grep -aE 'error[: ]|undefined|\*\*\*' "$K/$2.log" | head -30; die "$1 failed, see $K/$2.log"; }; }
	# build.sh writes paths into the nbmake wrapper, so each version has its own tools.
	if [ ! -e "$K/tools/.ready" ]; then
		if [ -z "$tools" ] && user git -C nbsd-src diff --quiet "$old" "$new" -- tools \
		    external/gpl3/gcc external/gpl3/binutils usr.bin/config usr.bin/make \
		    ':!*.[1-9]' ':!usr.bin/make/unit-tests'; then
			step "cross tools unchanged: copying"
			rm -rf "$K/tools"; user cp -a --reflink=auto nbsd-tools "$K/tools"
		else step "building cross tools (minutes)"; run tools tools; fi
		user touch "$K/tools/.ready"
	fi
	step "building the GENERIC kernel"; run kernel=GENERIC kernel
	step "building NetBSD's modules"; run modules modules
	step "building the Arc modules"
	for m in drmkms_ttm_lx arc_lx ttm_lx_selftest; do
		user mkdir -p "$K/src/sys/modules/$m"
		user cp "nbsd-src/sys/modules/$m/Makefile" "$K/src/sys/modules/$m/"
	done
	user env SRC="$K/src" OBJ="$K/obj" TOOLS="$K/tools" ./build-module.sh drmkms_ttm_lx arc_lx ttm_lx_selftest
	user cp "$K/obj/sys/arch/amd64/compile/GENERIC/netbsd" "$K/netbsd"
	user tar -C "$K/obj/destdir.amd64/stand/amd64/$V/modules" --owner=0 --group=0 -czf "$K/modules.tgz" .
	step "checking symbols"
	fase2-ttm/preflight.sh "$K/netbsd" "$K/obj/sys/modules/drmkms_ttm_lx/drmkms_ttm_lx.kmod"
	# Boot disk for the VMs: GRUB with this kernel
	rm -rf "$K/iso"; user mkdir -p "$K/iso/boot/grub"
	user cp "$K/netbsd" "$K/iso/boot/netbsd"; user cp kvm-test/grub.cfg "$K/iso/boot/grub/"
	user grub2-mkrescue -d /usr/lib/grub/i386-pc -o "$K/boot.iso" "$K/iso" > /dev/null 2>&1
	rm -rf "$K/iso" "$K/TESTED"; echo "$new" | user tee "$K/commit" > /dev/null
	echo "$V" | user tee "$K/version" > /dev/null
	step "BUILT $K"
}

tests() {
	root test; setdir "$1"; L=$K/logs; user mkdir -p "$L"; rm -f "$K/TESTED"
	export OBJ=$K/obj BOOT=$K/boot.iso
	step "testing $V in four VMs"
	ls=(selftest arc accel installed); pids=()
	./selftest.sh > "$L/selftest.out" 2>&1 & pids+=($!)
	./arc-kvm.sh > "$L/arc.out" 2>&1 & pids+=($!)
	LOG=$L/accel.log kvm-test/run-accel.sh > "$L/accel.out" 2>&1 & pids+=($!)
	install/deploy.sh prepare "$N" > "$L/installed.out" 2>&1 & pids+=($!)
	bad=0
	for i in 0 1 2 3; do
		if wait "${pids[$i]}"; then echo "  passed  ${ls[$i]}"; else echo "  FAILED  ${ls[$i]}: $L/${ls[$i]}.out"; tail -5 "$L/${ls[$i]}.out"; bad=1; fi
	done
	chown -R "$owner:" "$L"
	[ $bad = 0 ] || die "$V is NOT ready"
	sha256sum "$K/netbsd" "$O"/{arc_lx/arc_lx,drmkms_ttm_lx/drmkms_ttm_lx}.kmod > "$K/TESTED"
	step "TESTED: $V works in KVM. The real card has not been used."
}

inst() {
	root install; setdir "$1"
	[ -e "$K/TESTED" ] && sha256sum -c --quiet "$K/TESTED" || die "run 'test $N' first"
	read -r -p "Write NetBSD $V with the Arc driver to the NetBSD disk? Type yes: " a
	[ "$a" = yes ] || die "nothing written"
	# Always from the present state of the disk.
	step "preparing and testing the installation in a VM"
	install/deploy.sh prepare "$N" > "$K/logs/install.out" 2>&1 || { tail -20 "$K/logs/install.out"; die "nothing written"; }
	install/deploy.sh write "$N"
}

case ${1:-} in
list) versions 30 | sed 's/ .*//' ;;
build) build "${2:?version}" ;;
test) tests "${2:?version}" ;;
install) inst "${2:?version}" ;;
[0-9a-f]*|trunk) root "building and testing"; build "$1"; tests "$1" ;;
*) die "see --help" ;;
esac; exit
