#!/bin/sh
# Fault campaign: 8 fault types x N injections on the 'campaign' scenario, logs fetched, docs/RESULTS.md rewritten.
# usage: fault_campaign.sh [N]     (default 10)
# Env: SUPERVISOR=slm (default) runs the system under slm, which starts every killed process again; the script restarts nothing.
#      SUPERVISOR=script uses start_dev.sh and lets the script on the target restart what it kills.
#      NO_DEPLOY=1, NO_SUMMARY=1 as in run_scenarios.sh.
set -eu
. "$(dirname "$0")/rk_env.sh"
[ -n "${TARGET-}" ] || { echo "set TARGET in .env" >&2; exit 2; }
case "${1-}" in -h|--help) sed -n 2,7p "$0" | sed 's/^# \?//'; exit 0;; esac
ROOT=$(cd "$(dirname "$0")/.." && pwd)
DIR=${RAKSHAK_DIR:-/data/rakshak}
N=${1:-10}
[ "${NO_DEPLOY-}" = 1 ] || "$ROOT/scripts/deploy.sh" >/dev/null
mkdir -p "$ROOT/build/runs"
ssh -o BatchMode=yes "root@$TARGET" "SUPERVISOR=${SUPERVISOR:-slm} sh $DIR/bin/rk_campaign.sh $N" | tee "$ROOT/build/runs/campaign_${SUPERVISOR:-slm}.console"
case "${SUPERVISOR:-slm}" in slm) "$ROOT/scripts/fetch_logs.sh" campaign;; *) "$ROOT/scripts/fetch_logs.sh" campaign_script;; esac
[ "${NO_SUMMARY-}" = 1 ] || python3 "$ROOT/tools/summarize_runs.py" "$ROOT/build/runs" -o "$ROOT/docs/RESULTS.md"
