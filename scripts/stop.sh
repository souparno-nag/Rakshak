#!/bin/sh
# Stop everything Rakshak started and clear its shared memory (run as root on the target).
# slm goes first: while it runs it would start every killed component again.
slay -f slm >/dev/null 2>&1; sleep 1
for p in advisord telemd inputd atp trackd simd braked cpuhog; do slay -f $p >/dev/null 2>&1; done
sleep 1
rm -f /dev/shmem/rakshak_* /tmp/rakshak/run/*
echo "stop.sh: stopped"
