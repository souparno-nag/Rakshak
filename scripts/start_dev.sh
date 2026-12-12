#!/bin/sh
# Launch Rakshak without SLM (brief 13.4). Run as root on the target.  usage: start_dev.sh [scenario]
# Each process runs as its own user and priority, pinned to its CPU (brief 7.2). Output goes to /tmp/rakshak/logs/<name>.out.
R=${RAKSHAK_DIR:-/data/rakshak}; S=${1:-spad}
case "$S" in -h|--help) echo "usage: start_dev.sh [scenario]   (normal spad spad_sbfail base campaign radio_loss; default spad)"; exit 0;; esac
"$(dirname "$0")/stop.sh" >/dev/null 2>&1 || true            # a clean slate: old shared memory is owned by other users
[ -x "$R/bin/braked" ] || { echo "start_dev.sh: $R/bin/braked missing (deploy first)" >&2; exit 1; }
mkdir -p /tmp/rakshak/run /tmp/rakshak/logs
chmod 1777 /tmp/rakshak/run /tmp/rakshak/logs              # processes run as different users
rm -f /tmp/rakshak/run/* /tmp/rakshak/logs/*.csv /tmp/rakshak/logs/*.out
[ -f /tmp/rakshak/logs/summary.csv ] && chmod 666 /tmp/rakshak/logs/summary.csv
L=/tmp/rakshak/logs
$R/bin/faultctl init                                   # creates /rakshak_fault (all clear)
on -p 55f -C 1                $R/bin/braked -u 1001 -g 1001 >$L/braked.out 2>&1 &
waitfor /dev/rakshak/brake 5 || { echo "start_dev.sh: braked did not come up" >&2; exit 1; }
on -p 54f -C 0 -u 1004:1004   $R/bin/simd   -s "$S" >$L/simd.out 2>&1 &
on -p 30f -C 0 -u 1004:1004   $R/bin/trackd -s "$S" >$L/trackd.out 2>&1 &
waitfor /dev/shmem/rakshak_world 5 || { echo "start_dev.sh: simd did not create the world" >&2; exit 1; }
on -p 50f -C 2 -u 1001:1001   $R/bin/atp -c A >$L/atp-a.out 2>&1 &
on -p 50f -C 3 -u 1001:1001   $R/bin/atp -c B >$L/atp-b.out 2>&1 &
# inputd sends pulses to the channels of another user: that needs the CONNECTION ability (not in brief 13.4; found on the VM)
on -p 52f -C 1 -A connection,allow,nonroot -u 1003:1003 $R/bin/inputd >$L/inputd.out 2>&1 &
if [ -x "$R/bin/telemd" ]; then on -p 10r -C 0 -u 1002:1002 $R/bin/telemd -p 7400 >$L/telemd.out 2>&1 & fi
echo "start_dev.sh: scenario $S started"
