#!/bin/sh
# M2 check on the target: simd and inputd together, no braked yet.
# usage: m2_demo.sh [seconds] [scenario]    (uses TARGET and RAKSHAK_DIR from .env; run `make qnx` and `make deploy` first)
set -eu
. "$(dirname "$0")/rk_env.sh"
SECS=${1:-150}
SCEN=${2:-spad}
[ -n "${TARGET-}" ] || { echo "set TARGET in .env" >&2; exit 2; }
DIR=${RAKSHAK_DIR:-/data/rakshak}
ssh -o BatchMode=yes "root@$TARGET" "SECS=$SECS SCEN=$SCEN DIR=$DIR sh -s" <<'REMOTE'
set -u
slay -f inputd simd >/dev/null 2>&1
rm -f /dev/shmem/rakshak_* /tmp/rakshak/logs/* /tmp/rakshak/run/*
mkdir -p /tmp/rakshak/logs /tmp/rakshak/run
# inputd first (it waits for the world), CPU 1, 52 FIFO; simd CPU 0, 54 FIFO (brief 7.2)
on -C 1 -p 52f $DIR/bin/inputd -T $((SECS + 2)) > /tmp/rakshak/logs/inputd.out 2>&1 &
sleep 1
on -C 0 -p 54f $DIR/bin/simd -s $SCEN -T $SECS --no-brake-interface > /tmp/rakshak/logs/simd.out 2>&1
sleep 3
echo "=== processes after the run (should be none) ==="; pidin -p inputd; pidin -p simd
echo "=== pid files ==="; ls /tmp/rakshak/run
echo "=== simd.out ==="; cat /tmp/rakshak/logs/simd.out
echo "=== inputd.out ==="; cat /tmp/rakshak/logs/inputd.out
echo "=== summary.csv ==="; cat /tmp/rakshak/logs/summary.csv
echo "=== slog2info (simd and inputd, tags and SPAD) ==="
slog2info 2>/dev/null | grep -E "simd|inputd" | grep -E "TAG|SPAD|SUMMARY|start|stop" | tail -12
echo "=== inputd.csv every 10 s ==="; awk -F, 'NR==1 || NR%10==2' /tmp/rakshak/logs/inputd.csv
REMOTE
