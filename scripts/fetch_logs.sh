#!/bin/sh
# Fetch run logs from the target (TARGET and RAKSHAK_DIR from .env).  usage: fetch_logs.sh [run ...]
# All of /tmp/rakshak/logs/<run>/ goes to build/runs/<run>/; the small evidence files (summary, braked and fault logs, run
# notes, the braked status and the permission check) are also copied to docs/runs/<run>/ so they can be committed.
set -eu
. "$(dirname "$0")/rk_env.sh"
[ -n "${TARGET-}" ] || { echo "set TARGET in .env" >&2; exit 2; }
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OPTS="-o BatchMode=yes -o ConnectTimeout=5"
RUNS=${*:-$(ssh $OPTS "root@$TARGET" 'cd /tmp/rakshak/logs && for d in */; do [ -d "$d" ] && echo "${d%/}"; done')}
mkdir -p "$ROOT/build/runs" "$ROOT/docs/runs"
for r in $RUNS; do
    rm -rf "$ROOT/build/runs/$r"
    scp -q -r $OPTS "root@$TARGET:/tmp/rakshak/logs/$r" "$ROOT/build/runs/$r"
    mkdir -p "$ROOT/docs/runs/$r"
    for f in summary.csv braked.csv faults.csv campaign.csv run.meta braked_status.txt perm.txt secpol.txt slm_status.txt slm_slog2.txt trace.csv launch_compare.txt; do
        [ -f "$ROOT/build/runs/$r/$f" ] && cp "$ROOT/build/runs/$r/$f" "$ROOT/docs/runs/$r/"
    done
    if [ "$r" = rear_end ]; then   # N1: the verdict is judged from channel A's per-frame log, the plant's trace and the wayside's, so they are kept too
        for f in atp-a.csv simd.csv trackd.csv; do [ -f "$ROOT/build/runs/$r/$f" ] && cp "$ROOT/build/runs/$r/$f" "$ROOT/docs/runs/$r/"; done
    fi
    case "$r" in adhesion_*)   # N2: the per-frame log is big; keep what changes (mode, status, command, K) and the plant's trace once a second
        awk -F, 'NR==1 || $3!=pm || $4!=ps || $5!=pc || $18!=pk {print; pm=$3; ps=$4; pc=$5; pk=$18}' "$ROOT/build/runs/$r/atp-a.csv" >"$ROOT/docs/runs/$r/atp-a-changes.csv"
        awk -F, 'NR==1 || (NR-1)%10==0' "$ROOT/build/runs/$r/simd.csv" >"$ROOT/docs/runs/$r/simd-1hz.csv"
        [ -f "$ROOT/build/runs/$r/advisord.csv" ] && cp "$ROOT/build/runs/$r/advisord.csv" "$ROOT/docs/runs/$r/" ;;
    esac
    echo "fetched $r"
done
