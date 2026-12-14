#!/bin/sh
# N5 demo: who may connect to braked_t? Run as root on a target with the security policy, with the system running (start_dev.sh).
# The same uid 1001, which owns /dev/rakshak/brake (mode 0600), tries to open it as different types; probe only opens, it sends no vote.
# Sections start with "--- " (tools/summarize_runs.py reads them).  usage: rk_secpol_demo.sh
R=${RAKSHAK_DIR:-/data/rakshak}
P=$R/bin/probe
[ -e /proc/boot/secpol.bin ] || { echo "rk_secpol_demo.sh: no security policy on this target (/proc/boot/secpol.bin)" >&2; exit 1; }
echo "--- policy"; secpol -Q
echo "--- types of the running processes"; pidin -f an_ | grep -E "braked|simd|trackd|/atp|inputd|telemd|advisord"
echo "--- uid 1001 as atp_t (the type of the real channels): open /dev/rakshak/brake"; on -T atp_t -u 1001:1001 $P /dev/rakshak/brake
for t in sim_t input_t advisor_t; do
    echo "--- uid 1001 as $t: open /dev/rakshak/brake"; on -T $t -u 1001:1001 $P /dev/rakshak/brake
done
echo "--- uid 1001 without a type (the operator's type user_root_t): open /dev/rakshak/brake"; on -u 1001:1001 $P /dev/rakshak/brake
echo "--- uid 0 without a type: open /dev/rakshak/brake"; $P /dev/rakshak/brake
echo "--- uid 1001 as sim_t, control: open /dev/null"; on -T sim_t -u 1001:1001 $P /dev/null
echo "--- uid 1002 as telem_t: read /dev/rakshak/brake-status (telemd gets braked's state from shared memory, so telem_t has no connection to braked_t)"; on -T telem_t -u 1002:1002 $P -r /dev/rakshak/brake-status
echo "--- uid 1002 as sim_t: read /dev/rakshak/brake-status"; on -T sim_t -u 1002:1002 $P -r /dev/rakshak/brake-status
echo "--- uid 1001 as telem_t: open /dev/rakshak/brake"; on -T telem_t -u 1001:1001 $P /dev/rakshak/brake
echo "--- uid 1002 as atp_t, control for the file modes: brake (0600, owner 1001) and brake-status (0444)"
on -T atp_t -u 1002:1002 $P /dev/rakshak/brake; on -T atp_t -u 1002:1002 $P -r /dev/rakshak/brake-status
echo "--- braked afterwards (from its shared memory: the real channels still vote, nothing latched)"; $R/bin/faultctl status
pidin -f an_ | grep -c "/atp" | sed 's/^/atp processes running: /'
