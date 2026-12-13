#!/bin/sh
# Does config/rakshak-slm.xml reproduce start_dev.sh?  Run as root on the target.  usage: rk_launch_compare.sh [scenario]
# Starts the system with each launcher, records for every process its priority and policy, uid, gid, CPU mask and abilities
# (pidin), and diffs the two lists. A server thread takes its client's priority while it handles a message, so the priority is
# sampled 40 times and the highest value is the one that counts. Writes /tmp/rakshak/launch_compare.txt.
R=${RAKSHAK_DIR:-/data/rakshak}; S=${1:-spad}
D=$(dirname "$0"); O=/tmp/rakshak
snap() {   # snap <file>
    { echo "start order (by pid):"; for n in braked simd trackd atp inputd telemd advisord; do for pid in $(pidin -p $n -F "%a" | sed 1d); do
        echo "$pid $n$(pidin -p $pid -F '%i' | sed -n 's/.*Runmask *: *0x0*\([0-9a-f]*\).*/ cpumask=\1/p' | head -1)"; done; done | sort -n | sed 's/^[0-9]* /  /'; } >$1
    for n in braked simd trackd atp inputd telemd advisord; do
        for pid in $(pidin -p $n -F "%a" | sed 1d); do
            best=0; pol=f; i=0
            while [ $i -lt 40 ]; do
                p=$(pidin -p $pid -F "%p" | sed 1d | tr -d ' '); v=${p%[a-z]}
                [ -n "$v" ] && [ "$v" -gt "$best" ] && { best=$v; pol=${p#$v}; }
                i=$((i+1))
            done
            echo "## $n prio=$best$pol $(pidin -p $pid -F '%U %V %i' | sed 1d | tr -s ' \n\t' ' ')"
            pidin -p $pid -F "%k" | sed 1d | sed 's/^ *//' | tr -s ' ' | sort
        done
    done >>$1
}
sh "$D/start_dev.sh" "$S" >/dev/null && sleep 2 && snap $O/launch_dev.txt
sh "$D/start_slm.sh" "$S" >/dev/null && sleep 2 && snap $O/launch_slm.txt
sh "$D/stop.sh" >/dev/null
# The script starts its processes as background jobs, so their pids need not follow the order written in start_dev.sh; under
# slm the order is the dependency chain. The attributes are compared with diff, the slm order with the script's written order.
WANT="braked simd trackd atp atp inputd telemd advisord"
GOT=$(sed -n '2,/^## /p' $O/launch_slm.txt | grep -v '^#' | sed 's/^ *//; s/ cpumask=.*//' | tr '\n' ' ' | sed 's/ $//')
{
    echo "processes: $(grep -c '^##' $O/launch_dev.txt) with start_dev.sh, $(grep -c '^##' $O/launch_slm.txt) under slm"
    echo "start order under slm (by pid): $GOT"
    grep '^##' $O/launch_slm.txt
    sed '1,/^## /{/^## /!d}' $O/launch_dev.txt >$O/launch_dev.attr; sed '1,/^## /{/^## /!d}' $O/launch_slm.txt >$O/launch_slm.attr
    if [ "$GOT" = "$WANT" ] && diff $O/launch_dev.attr $O/launch_slm.attr >$O/launch_diff.txt; then
        echo "RESULT: identical priority, policy, uid, gid, runmask and abilities for every process; slm starts them in the order of start_dev.sh ($WANT)"
    else
        echo "RESULT: DIFFERENT (want order: $WANT)"; cat $O/launch_diff.txt
    fi
} | tee $O/launch_compare.txt
