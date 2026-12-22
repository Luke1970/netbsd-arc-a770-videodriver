#!/bin/sh
# speed.sh - where does the time go? CPU clock, GPU clock while busy, frames.
# Run with the console and 3D up, before or without X.
B=/usr/arc3d/bin; export MESA_SHADER_CACHE_DISABLE=true HOME=/tmp
sysctl machdep.cpu 2>/dev/null; sysctl -n hw.arc.gpufreq
$B/cpuspeed; $B/cpuspeed
$B/tri 512 20000 > /tmp/tri.$$ & p=$!; sleep .5; echo "GPU busy: $(sysctl -n hw.arc.gpufreq) MHz"; wait $p; grep 'per second' /tmp/tri.$$
$B/tri 4096 1000 | grep 'per second'
sleep 1; echo "GPU idle: $(sysctl -n hw.arc.gpufreq) MHz"
$B/cpuspeed
