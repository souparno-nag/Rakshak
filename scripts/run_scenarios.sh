#!/bin/sh
# Run the scenarios, the isolation runs and the single-fault runs on the target, fetch the logs, write docs/RESULTS.md.
# usage: run_scenarios.sh [run ...]      default: all (about an hour: the runs go at real time)
#   runs: normal spad spad_sbfail curve_overspeed radio_loss rear_end adhesion_ai_off adhesion_ai_on adhesion_ai_sbfail_off adhesion_ai_sbfail_on iso_telemd_kill iso_hog49 iso_hog51
#         fault_kill_atp_a fault_kill_atp_b fault_stall_atp_a fault_corrupt_a fault_kill_inputd fault_kill_braked perm secpol
# Env: NO_DEPLOY=1 skips copying the build to the target; NO_SUMMARY=1 skips writing docs/RESULTS.md.
set -eu
. "$(dirname "$0")/rk_env.sh"
[ -n "${TARGET-}" ] || { echo "set TARGET in .env" >&2; exit 2; }
case "${1-}" in -h|--help) sed -n 2,8p "$0" | sed 's/^# \?//'; exit 0;; esac
ROOT=$(cd "$(dirname "$0")/.." && pwd)
DIR=${RAKSHAK_DIR:-/data/rakshak}
RUNS=${*:-"normal spad spad_sbfail curve_overspeed radio_loss rear_end adhesion_ai_off adhesion_ai_on adhesion_ai_sbfail_off adhesion_ai_sbfail_on iso_telemd_kill iso_hog49 iso_hog51 fault_kill_atp_a fault_kill_atp_b fault_stall_atp_a fault_corrupt_a fault_kill_inputd fault_kill_braked perm secpol"}
[ "${NO_DEPLOY-}" = 1 ] || "$ROOT/scripts/deploy.sh" >/dev/null
mkdir -p "$ROOT/build/runs"
for r in $RUNS; do
    ssh -o BatchMode=yes "root@$TARGET" "sh $DIR/bin/rk_run.sh $r" | tee "$ROOT/build/runs/$r.console"
    "$ROOT/scripts/fetch_logs.sh" "$r"
done
[ "${NO_SUMMARY-}" = 1 ] || python3 "$ROOT/tools/summarize_runs.py" "$ROOT/build/runs" -o "$ROOT/docs/RESULTS.md"
