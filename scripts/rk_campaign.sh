#!/bin/sh
# Fault campaign on the target (run as root).  usage: rk_campaign.sh [N]    (default N = 10)
# Scenario 'campaign': the HOLD pilot keeps the train standing, S1 is red. Each of 8 fault types is injected N times with
# faultctl -w (which records frame k, whether braked or the plant's fail-safe reacted, and in how many frames). After each
# injection the script starts killed processes again and waits for the system to release itself (the pilot's auto-ACK at
# standstill). Results: /tmp/rakshak/logs/campaign/{faults.csv,campaign.csv,braked.csv,...}.
#   campaign.csv: fault,i,injected_ok,ready_before,recovered
R=${RAKSHAK_DIR:-/data/rakshak}
L=/tmp/rakshak/logs
FC=$R/bin/faultctl
N=${1:-10}
case "$N" in ''|*[!0-9]*|0) echo "usage: rk_campaign.sh [N]"; exit 2;; esac

state() { $FC status -b 2>/dev/null | sed -n 's/^state=\([A-Z_]*\) .*/\1/p'; }
wait_run() {   # wait up to $1 s for braked to be in RUN; returns 0 if it is
    n=0
    while [ "$(state)" != RUN ]; do sleep 1; n=$((n+1)); [ $n -ge $1 ] && return 1; done
    return 0
}

$R/bin/start_dev.sh campaign >/dev/null || exit 1
sleep 3
echo "fault,i,injected_ok,ready_before,recovered" >$L/campaign.csv
wait_run 60 || echo "campaign: the system did not reach RUN at the start"
sleep 2

# type: command words ; process to restart afterwards
for spec in "kill atp-a:atp-a" "kill atp-b:atp-b" "stall atp-a 2:" "stall atp-b 2:" "corrupt a:" "corrupt b:" "kill inputd:inputd" "kill braked:braked"; do
    cmd=${spec%%:*}; again=${spec##*:}
    name=$(echo "$cmd" | awk '{print $1" "$2}')
    i=1
    while [ $i -le $N ]; do
        ready=1; wait_run 90 || ready=0
        sleep 1
        $FC -w $cmd >$L/fault.out 2>&1; rc=$?
        ok=0; [ $rc -eq 0 ] && ok=1
        [ -n "$again" ] && $R/bin/restart.sh $again >/dev/null
        rec=1; wait_run 90 || rec=0
        echo "$name,$i,$ok,$ready,$rec" >>$L/campaign.csv
        echo "$name $i/$N: $(tail -1 $L/faults.csv)  recovered=$rec"
        i=$((i+1))
    done
done

D=$L/campaign
rm -rf "$D"; mkdir -p "$D"
for f in $L/*.csv $L/*.out; do [ -f "$f" ] && cp "$f" "$D/"; done
$FC status >"$D/braked_status.txt" 2>&1
{ echo "run=campaign"; echo "scenario=campaign"; echo "description=8 fault types x $N"; echo "n=$N"; } >"$D/run.meta"
$R/bin/stop.sh >/dev/null
echo "=== campaign done"
