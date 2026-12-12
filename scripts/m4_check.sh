#!/bin/sh
# M4 acceptance, driven from the host (TARGET and RAKSHAK_DIR from .env).
#   m4_check.sh isolate [kill_at_s] [down_s]   spad; kill telemd at sim time kill_at_s (default 25), start it again down_s later (default 12);
#                                              prints how the bridge saw it and simd's summary (the train must still stop before S2)
# The bridge and a watcher are started on the host for the run (unless something already listens on 7401) and stopped after.
set -eu
. "$(dirname "$0")/rk_env.sh"
[ -n "${TARGET-}" ] || { echo "set TARGET in .env" >&2; exit 2; }
DIR=${RAKSHAK_DIR:-/data/rakshak}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
MODE=${1:-isolate}; KILL_AT=${2:-25}; DOWN=${3:-12}
[ "$MODE" = isolate ] || { echo "usage: $0 isolate [kill_at_s] [down_s]" >&2; exit 2; }
TMP=$(mktemp -d)
BRIDGE_PID=""
cleanup() {
  [ -n "$BRIDGE_PID" ] && kill -- "-$BRIDGE_PID" 2>/dev/null || true
  [ -n "${WATCH_PID-}" ] && kill -- "-$WATCH_PID" 2>/dev/null || true
}
trap cleanup EXIT
if ! (ss -ltn 2>/dev/null | grep -q ':7401 '); then
  (cd "$ROOT/host/bridge" && setsid sh -c "exec npx tsx src/index.ts" >"$TMP/bridge.log" 2>&1 & echo $! >"$TMP/bridge.pid")
  BRIDGE_PID=$(cat "$TMP/bridge.pid")
  sleep 3
fi
(cd "$ROOT/host/bridge" && setsid sh -c "exec npx tsx src/watch.ts ws://localhost:7401" >"$TMP/watch.log" 2>&1 & echo $! >"$TMP/watch.pid")
WATCH_PID=$(cat "$TMP/watch.pid")

ssh -o BatchMode=yes "root@$TARGET" "KILL_AT=$KILL_AT DOWN=$DOWN R=$DIR sh -s" <<'REMOTE'
L=/tmp/rakshak/logs
simt() { tail -1 $L/simd.csv 2>/dev/null | cut -d, -f1; }
$R/bin/start_dev.sh spad >/dev/null
n=0; while :; do t=$(simt); case "$t" in ''|t_s) ;; *) [ "${t%.*}" -ge "$KILL_AT" ] && break;; esac; sleep 1; n=$((n+1)); [ $n -gt 300 ] && { echo "sim never reached t=$KILL_AT"; break; }; done
echo "=== killing telemd (simd.csv is block-buffered, so the sim times printed from it lag by a few seconds; the watcher below has the exact ones)"
$R/bin/faultctl kill telemd
sleep 1; pidin -p telemd 2>/dev/null | grep -q telemd && echo "telemd STILL RUNNING" || echo "telemd gone"
echo "=== telemd down for $DOWN s; simd and the vital processes carry on"
sleep $DOWN
on -p 10r -C 0 -u 1002:1002 $R/bin/telemd -p 7400 >$L/telemd2.out 2>&1 &
sleep 2
pidin -F "%N %p %u" 2>/dev/null | grep telemd
echo "=== telemd restarted"
n=0; while pidin -p simd 2>/dev/null | grep -q simd; do sleep 2; n=$((n+2)); [ $n -gt 400 ] && { echo "TIMEOUT waiting for simd"; break; }; done
sleep 2
echo "=== simd summary (the last line is this run): scenario,stop position,EOA at stop,margin,max speed,first I/W/SB/EB,latch counts"
tail -1 $L/summary.csv
echo "=== simd stdout"; cat $L/simd.out
$R/bin/stop.sh >/dev/null
REMOTE
sleep 1
echo "=== what a browser client of the bridge saw (link changes, hello, tick rate around them)"
grep -E "link|hello|websocket|ticks/s" "$TMP/watch.log" | awk '/link|hello|websocket/ {print; next} {n++; if (n%5==1) print}' | head -80
echo "=== bridge log"; [ -f "$TMP/bridge.log" ] && cat "$TMP/bridge.log" || echo "(bridge was already running)"
