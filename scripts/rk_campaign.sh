#!/bin/sh
# Fault campaign on the target (run as root).  usage: rk_campaign.sh [N]    (default N = 10)
# Env SUPERVISOR=slm (default): the system runs under slm (start_slm.sh) and this script never starts a killed process; slm must.
#     SUPERVISOR=script: start_dev.sh, and this script starts killed processes again with restart.sh.
# Scenario 'campaign': the HOLD pilot keeps the train standing, S1 is red. Each of 8 fault types is injected N times with
# faultctl -w (which records frame k, whether braked or the plant's fail-safe reacted, and in how many frames). After each
# injection the script starts killed processes again and waits for the system to release itself (the pilot's auto-ACK at
# standstill). Results: /tmp/rakshak/logs/campaign/{faults.csv,campaign.csv,braked.csv,...}.
#   campaign.csv: fault,i,injected_ok,ready_before,recovered,supervisor,restarted_by,new_pid
#     restarted_by: slm or script when a killed process came back (new pid in the pid file, alive); none when it did not; - when nothing was killed.
R=${RAKSHAK_DIR:-/data/rakshak}
L=/tmp/rakshak/logs
SUP=${SUPERVISOR:-slm}
case "$SUP" in slm|script) ;; *) echo "rk_campaign: SUPERVISOR must be slm or script" >&2; exit 2;; esac
FC=$R/bin/faultctl
N=${1:-10}
case "$N" in ''|*[!0-9]*|0) echo "usage: rk_campaign.sh [N]"; exit 2;; esac

state() { $FC status -b 2>/dev/null | sed -n 's/^state=\([A-Z_]*\) .*/\1/p'; }
wait_run() {   # wait up to $1 s for braked to be in RUN; returns 0 if it is
    n=0
    while [ "$(state)" != RUN ]; do sleep 1; n=$((n+1)); [ $n -ge $1 ] && return 1; done
    return 0
}

pid_of() { cat /tmp/rakshak/run/$1.pid 2>/dev/null; }
START_HMS=$(date +%H:%M:%S)      # slog2 keeps the buffers of earlier runs
if [ "$SUP" = slm ]; then START=start_slm.sh; else START=start_dev.sh; fi
$R/bin/$START campaign >/dev/null || exit 1
sleep 3
echo "fault,i,injected_ok,ready_before,recovered,supervisor,restarted_by,new_pid" >$L/campaign.csv
wait_run 60 || echo "campaign: the system did not reach RUN at the start"
sleep 2

# type: command words ; process to restart afterwards
for spec in "kill atp-a:atp-a" "kill atp-b:atp-b" "stall atp-a 2:" "stall atp-b 2:" "corrupt a:" "corrupt b:" "kill inputd:inputd" "kill braked:braked"; do
    cmd=${spec%%:*}; again=${spec##*:}
    name=$(echo "$cmd" | awk '{print $1" "$2}')
    i=1
    while [ $i -le $N ]; do
        ready=1; wait_run 90 || ready=0
        tp=""   # kill inputd and kill braked are often restarted before they can be latched: record what braked and the frames did (trace.csv)
        case "$name" in "kill inputd"|"kill braked") $FC trace $L/trace.csv "$name:$i" & tp=$! ;; esac
        sleep 1
        old=""; [ -n "$again" ] && old=$(pid_of $again)
        $FC -w $cmd >$L/fault.out 2>&1; rc=$?
        ok=0; [ $rc -eq 0 ] && ok=1
        by=-; new=-
        if [ -n "$again" ]; then
            by=none
            if [ "$SUP" = script ]; then
                $R/bin/restart.sh $again >/dev/null; by=script
            fi
            # Did it come back (a new pid in the pid file, and that process alive: pidin, not kill -0, which the security policy refuses the operator)? Under slm nobody but slm can have done it.
            w=0
            while [ $w -lt 10 ]; do
                p=$(pid_of $again)
                if [ -n "$p" ] && [ "$p" != "$old" ] && [ -n "$(pidin -p $p -F %a 2>/dev/null | sed 1d)" ]; then new=$p; break; fi
                sleep 1; w=$((w+1))
            done
            [ "$new" = - ] && by=none
            [ "$new" != - ] && [ "$SUP" = slm ] && by=slm
        fi
        rec=1; wait_run 90 || rec=0
        if [ -n "$tp" ]; then sleep 1; kill $tp; wait $tp 2>/dev/null; fi
        echo "$name,$i,$ok,$ready,$rec,$SUP,$by,$new" >>$L/campaign.csv
        echo "$name $i/$N: $(tail -1 $L/faults.csv)  restarted_by=$by recovered=$rec"
        i=$((i+1))
    done
done

if [ "$SUP" = slm ]; then NAME=campaign; else NAME=campaign_script; fi   # two campaigns can be kept side by side
D=$L/$NAME
rm -rf "$D"; mkdir -p "$D"
for f in $L/*.csv $L/*.out; do [ -f "$f" ] && cp "$f" "$D/"; done
$FC status >"$D/braked_status.txt" 2>&1
if [ "$SUP" = slm ]; then
    $R/bin/slmctl "listall -v" >"$D/slm_status.txt" 2>&1
    # what slm itself logged: the deaths it saw, and the processes it started again
    slog2info 2>/dev/null | grep ' slm: ' | grep -E "terminated|Spawned process|repair" | sed 's/^[A-Za-z]* [0-9]* //' | awk -v s="$START_HMS" '$1 >= s' >"$D/slm_slog2.txt"
fi
{ echo "run=$NAME"; echo "scenario=campaign"; echo "description=8 fault types x $N, supervised by $SUP"; echo "n=$N"; echo "supervisor=$SUP"; } >"$D/run.meta"
$R/bin/stop.sh >/dev/null
echo "=== campaign done"
