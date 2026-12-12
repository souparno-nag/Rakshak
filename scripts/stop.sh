#!/bin/sh
# Stop everything Rakshak started and clear its shared memory (run as root on the target).
for p in telemd inputd atp trackd simd braked cpuhog; do slay -f $p >/dev/null 2>&1; done
sleep 1
rm -f /dev/shmem/rakshak_* /tmp/rakshak/run/*
echo "stop.sh: stopped"
