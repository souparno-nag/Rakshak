#!/bin/sh
# Launch Rakshak without SLM (brief 13.4). Run as root on the target.  usage: start_dev.sh [scenario]
# Each process runs as its own user and priority, pinned to its CPU (rk_launch.sh, brief 7.2). Output goes to /tmp/rakshak/logs/<name>.out.
R=${RAKSHAK_DIR:-/data/rakshak}; S=${1:-spad}
case "$S" in -h|--help) echo "usage: start_dev.sh [scenario]   (normal spad spad_sbfail curve_overspeed base campaign radio_loss rear_end adhesion_ai adhesion_ai_sbfail; default spad; NO_ADVISOR=1: without advisord)"; exit 0;; esac
D=$(dirname "$0")
"$D/stop.sh" >/dev/null 2>&1 || true            # a clean slate: old shared memory is owned by other users
[ -x "$R/bin/braked" ] || { echo "start_dev.sh: $R/bin/braked missing (deploy first)" >&2; exit 1; }
mkdir -p /tmp/rakshak/run /tmp/rakshak/logs
chmod 1777 /tmp/rakshak/run /tmp/rakshak/logs              # processes run as different users
rm -f /tmp/rakshak/run/* /tmp/rakshak/logs/*.csv /tmp/rakshak/logs/*.out
[ -f /tmp/rakshak/logs/summary.csv ] && chmod 666 /tmp/rakshak/logs/summary.csv
. "$D/rk_launch.sh"
$R/bin/faultctl init                                   # creates /rakshak_fault (all clear)
rk_start braked
waitfor /dev/rakshak/brake 5 || { echo "start_dev.sh: braked did not come up" >&2; exit 1; }
rk_start simd "$S"
rk_start trackd "$S"
waitfor /dev/shmem/rakshak_world 5 || { echo "start_dev.sh: simd did not create the world" >&2; exit 1; }
rk_start atp-a
rk_start atp-b
rk_start inputd
if [ -x "$R/bin/telemd" ]; then rk_start telemd; fi
# The adhesion advisor (N2, non-vital). NO_ADVISOR=1 leaves it out: the channels then use K_safe 0.9 (the "advisor off" run of adhesion_ai).
if [ -x "$R/bin/advisord" ] && [ "${NO_ADVISOR:-0}" != 1 ]; then rk_start advisord; fi
echo "start_dev.sh: scenario $S started"
