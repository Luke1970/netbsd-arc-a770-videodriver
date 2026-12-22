#!/bin/sh
# preflight.sh - static load check for drmkms_ttm_lx.kmod (Arc A770 port).
#
# Mimics what the NetBSD module loader checks in sys/kern/subr_kobj.c:
#   1. every undefined module symbol exists in the kernel (or in an extra kmod)
#   2. no global module symbol is already defined there (kobj_checksyms())
# and, specific to this port:
#   3. no un-renamed ttm_* symbol is left (see glue/ttm_lx_namespace.h)
#
# Usage: preflight.sh <netbsd-kernel> <module.kmod> [already-loaded.kmod ...]
set -eu
W=$(cd "$(dirname "$0")/.." && pwd)
NM="$W/build/nbsd-tools/bin/x86_64--netbsd-nm"
kernel=$1; mod=$2; shift 2
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
# Weak symbols do not count: the loader does not find them (pmap_enter).
defs() { "$NM" "$1" | awk '$2 ~ /^[A-Z]$/ && $2 !~ /[UWV]/ {print $3}'; }
for f in "$kernel" "$@"; do defs "$f"; done | sort -u > "$T/k"
defs "$mod" | sort -u > "$T/m"
"$NM" -u "$mod" | awk '{print $NF}' | sort -u > "$T/u"
[ -s "$T/k" ] && [ -s "$T/m" ] || { echo "no symbols read" >&2; exit 2; }
rc=0
check() { # title, file
	n=$(wc -l < "$2"); echo "$1: $n"
	if [ "$n" -gt 0 ]; then sed 's/^/    /' "$2"; rc=1; fi
}
comm -13 "$T/k" "$T/u" > "$T/unres"; check "unresolved symbols" "$T/unres"
comm -12 "$T/k" "$T/m" > "$T/dup";   check "redefined symbols" "$T/dup"
cat "$T/m" "$T/u" | grep '^ttm_' | grep -v '^ttm_nb_' > "$T/ns" || true
check "ttm_* symbols outside the ttmlx_ namespace" "$T/ns"
[ $rc -eq 0 ] && echo "preflight OK" || echo "preflight FAILED"
exit $rc
