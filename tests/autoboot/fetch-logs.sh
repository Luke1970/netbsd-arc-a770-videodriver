#!/bin/bash
# fetch-logs.sh - copy new test logs from the Lexar to build/hw-logs, show newest.
set -euo pipefail
W=$(cd "$(dirname "$0")/../.." && pwd); H=$W/build/hw-logs; mkdir -p "$H"
D=$(readlink -f /dev/disk/by-id/nvme-*YOUR-DISK-SERIAL | sort -u | head -1)
M=$(mktemp -d); trap 'mountpoint -q "$M" && umount "$M"; rmdir "$M"' EXIT
mount -o ro "${D}p2" "$M"; cat "$M/arc-ttm/autorun/STATUS"
/usr/bin/cp -n "$M"/arc-ttm/logs/* "$H/" 2>/dev/null || true; chown -R user: "$H"
L=$(ls -t "$H"/arc-test-*.log | head -1); echo "== $L"; cat "$L"
