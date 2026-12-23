#!/bin/sh
# con-test.sh [seconds] - exercise the 4K text console (arc_lx -b console=true)
# through wsdisplay1 and check with the pipe CRC that the monitor shows it.
# Usage as root; exit status 0 = all checks passed.
D=/tmp/arcdev; mkdir -p $D 2>/dev/null || { mount -t tmpfs tmpfs /tmp && mkdir -p $D; }
dv=$(dmesg | sed -n 's/^\[[^]]*\] *\(wsdisplay[0-9]*\) at arcfb0.*/\1/p' | tail -1)
[ -n "$dv" ] || { echo "con-test: no wsdisplay at arcfb0"; exit 1; }
u=${dv#wsdisplay}
maj=$(ls -l /dev/ttyE0 | sed 's/,.*//;s/.* //')
rm -f $D/tty $D/cfg
mknod $D/tty c $maj $((u * 256)) && mknod $D/cfg c $maj $((u * 256 + 255)) || exit 1
# On a second run the screen is there already.
wsconscfg -f $D/cfg -e vt100 0 2>/dev/null || (: > $D/tty) || exit 1
crc() { sleep 1; sysctl -n hw.arc.crc; }
clear() { printf '\033[0m\033[H\033[J' > $D/tty; }
bad=0; check() { if [ "$2" "$3" "$4" ]; then echo "ok   $1 ($2 $3 $4)"; else echo "FAIL $1 ($2 $3 $4)"; bad=1; fi; }
exec 3> $D/tty				# keep the tty open
clear; a=$(crc); [ -n "$a" ] || { echo "FAIL no CRC"; exit 1; }
printf 'NetBSD on the Intel Arc A770\r\n' > $D/tty; b=$(crc)
check "text changes the picture" "$b" != "$a"
clear; c=$(crc); check "clearing restores it" "$c" = "$a"
s=$(stty -f $D/tty size 2>/dev/null); echo "size (rows columns): $s"
rows=${s% *}
printf "\033[${rows};1Hlast line" > $D/tty; d=$(crc)
check "last line is visible" "$d" != "$a"
i=0; while [ $i -lt 5 ]; do dmesg > $D/tty; i=$((i + 1)); done
e=$(crc); check "scrolling changes the picture" "$e" != "$a"
clear; f=$(crc); check "clean after scrolling" "$f" = "$a"
printf '\033[1;32mNetBSD %s, text console at the native resolution of the Intel Arc A770\033[0m\r\n\r\n' "$(uname -r)" > $D/tty
dmesg | tail -40 > $D/tty
sleep "${1:-1}"
st=$(sysctl -n hw.arc.pipestatus); echo "pipe status $st"
# Underrun bits 31 and 28:26, see PIPE_UNDERRUN in arc_lx_netbsd.c.
check "no display underrun" $(( st & 0x9c000000 )) -eq 0
exit $bad
