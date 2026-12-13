#!/bin/sh
# Launch Rakshak under the QNX System Launch and Monitor (brief 13.5). Run as root on the target.  usage: start_slm.sh [scenario]
# Same processes, users, priorities and CPUs as start_dev.sh (config/rakshak-slm.xml); SLM also starts them again when one dies.
# Env: RAKSHAK_DIR (default /data/rakshak), SLM_RATE (restarts allowed per component, default 30/min; SLM's own default of
# 2/min would stop restarting during a fault campaign, which kills the same process many times a minute).
R=${RAKSHAK_DIR:-/data/rakshak}; S=${1:-spad}
case "$S" in -h|--help) echo "usage: start_slm.sh [scenario]   (normal spad spad_sbfail curve_overspeed base campaign radio_loss rear_end adhesion_ai adhesion_ai_sbfail; default spad)"; exit 0;; esac
D=$(dirname "$0")
L=/tmp/rakshak/logs
. "$D/rk_launch.sh"                              # rk_wait_brake
"$D/stop.sh" >/dev/null 2>&1 || true            # a clean slate: stops an earlier slm first, then the processes
for f in slm slmctl; do [ -x "$R/bin/$f" ] || { echo "start_slm.sh: $R/bin/$f missing (deploy first; it comes from the SDP)" >&2; exit 1; }; done
[ -x "$R/bin/braked" ] || { echo "start_slm.sh: $R/bin/braked missing (deploy first)" >&2; exit 1; }
[ -f "$R/config/rakshak-slm.xml" ] || { echo "start_slm.sh: $R/config/rakshak-slm.xml missing (deploy first)" >&2; exit 1; }
mkdir -p /tmp/rakshak/run /tmp/rakshak/logs "$R/config"
chmod 1777 /tmp/rakshak/run /tmp/rakshak/logs
rm -f /tmp/rakshak/run/* $L/*.csv $L/*.out
[ -f $L/summary.csv ] && chmod 666 $L/summary.csv
echo "$S" >"$R/config/scenario"; chmod 644 "$R/config/scenario"      # simd and trackd read the scenario name from here (-S)
# The XML names /data/rakshak; use the directory this copy is deployed to. The <SLM:type> lines are for a target with a security policy
# (N5, like "on -T" in rk_launch.sh); without /proc/boot/secpol.bin, or with RK_NO_TYPES=1, they are left out.
if [ -e /proc/boot/secpol.bin ] && [ "${RK_NO_TYPES:-0}" != 1 ]; then KEEP=cat; else KEEP="grep -v <SLM:type>"; fi
sed "s#/data/rakshak#$R#g" "$R/config/rakshak-slm.xml" | $KEEP >/tmp/rakshak/slm.xml
$R/bin/faultctl init                                   # creates /rakshak_fault (all clear)
$R/bin/slm -p 56 -R "${SLM_RATE:-30/min}" -vv /tmp/rakshak/slm.xml >>$L/slm.out 2>&1 </dev/null &
waitfor /dev/slm 5 || { echo "start_slm.sh: slm did not come up (see $L/slm.out)" >&2; exit 1; }
rk_wait_brake 50 || { echo "start_slm.sh: braked did not come up" >&2; exit 1; }
waitfor /dev/shmem/rakshak_world 10 || { echo "start_slm.sh: simd did not create the world" >&2; exit 1; }
n=0
while [ ! -f /tmp/rakshak/run/telemd.pid ]; do          # telemd is the last component
    sleep 1; n=$((n+1)); [ $n -ge 10 ] && { echo "start_slm.sh: telemd did not start (see $L/slm.out, slmctl listall -v)" >&2; exit 1; }
done
echo "start_slm.sh: scenario $S started under slm"
