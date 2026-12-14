#!/bin/sh
# One named run on the target (run as root): start the system, do what the run says at the stated simulated time, wait for
# simd to finish, and collect the logs into /tmp/rakshak/logs/<run>/.  usage: rk_run.sh <run>
# Runs: normal spad spad_sbfail curve_overspeed radio_loss rear_end adhesion_ai_off adhesion_ai_on adhesion_ai_sbfail_off adhesion_ai_sbfail_on | iso_telemd_kill iso_hog49 iso_hog51 |
#       fault_kill_atp_a fault_kill_atp_b fault_stall_atp_a fault_corrupt_a fault_kill_inputd fault_kill_braked | perm secpol
# Expectations are judged afterwards by tools/summarize_runs.py; this script only injects and collects.
R=${RAKSHAK_DIR:-/data/rakshak}
L=/tmp/rakshak/logs
FC=$R/bin/faultctl
RUN=$1
. "$(dirname "$0")/rk_launch.sh"      # rk_t: the security types, when the target has a policy
INJECT_T=45        # simulated seconds: the train is at about 53 km/h, before the first indication on 'base'
[ -n "$RUN" ] && [ "$RUN" != "-h" ] || { sed -n 2,6p "$0" | sed 's/^# \?//'; exit 2; }

sim_t() { $FC status -b 2>/dev/null | sed -n 's/.*sim_t=\([0-9]*\)\..*/\1/p'; }
wait_sim() {   # wait until the simulated time is at least $1 seconds
    n=0
    while :; do
        t=$(sim_t)
        [ -n "$t" ] && [ "$t" -ge "$1" ] && return 0
        sleep 1; n=$((n+1)); [ $n -gt 900 ] && { echo "rk_run: sim never reached t=$1"; return 1; }
    done
}
simd_running() { pidin -p simd 2>/dev/null | grep -q simd; }
wait_end() {
    n=0
    while simd_running; do sleep 2; n=$((n+2)); [ $n -gt 1000 ] && { echo "rk_run: TIMEOUT waiting for simd"; return 1; }; done
    sleep 2
}

SCEN=$RUN; DESC=""; NOADV=0
case "$RUN" in
normal|spad|spad_sbfail|curve_overspeed|radio_loss|rear_end) DESC="no injection" ;;
adhesion_ai_off)        SCEN=adhesion_ai; NOADV=1; DESC="f_adh 0.75, rain, advisord not running (K_safe 0.9)" ;;
adhesion_ai_on)         SCEN=adhesion_ai; DESC="f_adh 0.75, rain, advisord running" ;;
adhesion_ai_sbfail_off) SCEN=adhesion_ai_sbfail; NOADV=1; DESC="f_adh 0.75, rain, service brake failed, advisord not running" ;;
adhesion_ai_sbfail_on)  SCEN=adhesion_ai_sbfail; DESC="f_adh 0.75, rain, service brake failed, advisord running" ;;
iso_telemd_kill)   SCEN=spad; DESC="telemd killed at t=20 s" ;;
iso_hog49)         SCEN=spad; DESC="cpuhog -p 49 -C 2,3 for 20 s from t=20 s" ;;
iso_hog51)         SCEN=base; DESC="cpuhog -p 51 -C 2 for 5 s from t=20 s" ;;
fault_kill_atp_a)  SCEN=base; DESC="kill atp-a at t=$INJECT_T s, restarted by the script" ;;
fault_kill_atp_b)  SCEN=base; DESC="kill atp-b at t=$INJECT_T s, restarted by the script" ;;
fault_stall_atp_a) SCEN=base; DESC="stall atp-a for 2 s at t=$INJECT_T s" ;;
fault_corrupt_a)   SCEN=base; DESC="corrupt channel A's state at t=$INJECT_T s" ;;
fault_kill_inputd) SCEN=base; DESC="kill inputd at t=$INJECT_T s, restarted by the script" ;;
fault_kill_braked) SCEN=base; DESC="kill braked at t=$INJECT_T s, restarted by the script" ;;
perm)               SCEN=spad; DESC="device permissions as uid 1002" ;;
secpol)             SCEN=spad; DESC="security policy: who may connect to braked_t (N5)" ;;
*) echo "rk_run: unknown run '$RUN'" >&2; exit 2 ;;
esac

echo "=== run $RUN: scenario $SCEN, $DESC"
START_HMS=$(date +%H:%M:%S)      # slog2 keeps the buffers of earlier runs; its time stamps are the target's clock
NO_ADVISOR=$NOADV $R/bin/start_dev.sh "$SCEN" >/dev/null || exit 1
sleep 2

case "$RUN" in
iso_telemd_kill) wait_sim 20; $FC kill telemd ;;
iso_hog49)       wait_sim 20; $R/bin/cpuhog -p 49 -C 2,3 -t 20 >$L/cpuhog.out 2>&1 & ;;
iso_hog51)       wait_sim 20; $R/bin/cpuhog -p 51 -C 2 -t 5 >$L/cpuhog.out 2>&1 & ;;
fault_kill_atp_a)  wait_sim $INJECT_T; $FC -w kill atp-a >$L/fault.out 2>&1; $R/bin/restart.sh atp-a >/dev/null ;;
fault_kill_atp_b)  wait_sim $INJECT_T; $FC -w kill atp-b >$L/fault.out 2>&1; $R/bin/restart.sh atp-b >/dev/null ;;
fault_stall_atp_a) wait_sim $INJECT_T; $FC -w stall atp-a 2 >$L/fault.out 2>&1 ;;
fault_corrupt_a)   wait_sim $INJECT_T; $FC -w corrupt a >$L/fault.out 2>&1 ;;
fault_kill_inputd) wait_sim $INJECT_T; $FC -w kill inputd >$L/fault.out 2>&1; $R/bin/restart.sh inputd >/dev/null ;;
fault_kill_braked) wait_sim $INJECT_T; $FC -w kill braked >$L/fault.out 2>&1; $R/bin/restart.sh braked >/dev/null ;;
esac
[ -f $L/fault.out ] && cat $L/fault.out

if [ "$RUN" = perm ]; then   # no run to wait for: check who may open the brake device. With a security policy only atp_t may connect to braked,
                                # so the file modes (uid 1002 against uid 1001) are checked as atp_t: the policy layer is the secpol run's
    sleep 3
    {
        echo "--- ls -l /dev/rakshak"; on $(rk_t atp_t) -u 1002:1002 ls -l /dev/rakshak 2>&1
        echo "--- as uid 1002: cat /dev/rakshak/brake"; on $(rk_t atp_t) -u 1002:1002 cat /dev/rakshak/brake 2>&1; echo "exit=$?"
        echo "--- as uid 1002: cat /dev/rakshak/brake-status"; on $(rk_t atp_t) -u 1002:1002 cat /dev/rakshak/brake-status 2>&1; echo "exit=$?"
        echo "--- as uid 1001 (the ATP user): open /dev/rakshak/brake"; on $(rk_t atp_t) -u 1001:1001 sh -c 'exec 3</dev/rakshak/brake && echo opened' 2>&1; echo "exit=$?"
    } >$L/perm.txt 2>&1
    cat $L/perm.txt
    sleep 1
elif [ "$RUN" = secpol ]; then   # no run to wait for: who may open the brake device, by security type
    sleep 5
    sh $R/bin/rk_secpol_demo.sh >$L/secpol.txt 2>&1
    cat $L/secpol.txt
    sleep 1
else
    wait_end
fi
D=$L/$RUN
rm -rf "$D"; mkdir -p "$D"
[ "$RUN" != perm ] && [ "$RUN" != secpol ] && { head -1 $L/summary.csv; tail -1 $L/summary.csv; } >"$D/summary.csv"
for f in $L/*.csv $L/*.out; do
    case "$f" in */summary.csv) ;; *) [ -f "$f" ] && cp "$f" "$D/" ;; esac
done
slog2info 2>/dev/null | grep -E "braked|atp_|inputd|simd|trackd|telemd|faultctl|cpuhog" | sed 's/^[A-Za-z]* [0-9]* //' | awk -v s="$START_HMS" '$1 >= s' >"$D/slog2.txt"
[ "$RUN" = perm ] && cp $L/perm.txt "$D/"
[ "$RUN" = secpol ] && cp $L/secpol.txt "$D/"
$FC status >"$D/braked_status.txt" 2>&1
{ echo "run=$RUN"; echo "scenario=$SCEN"; echo "description=$DESC"; } >"$D/run.meta"
[ -f "$D/summary.csv" ] && tail -1 "$D/summary.csv"
$R/bin/stop.sh >/dev/null
echo "=== run $RUN done"
