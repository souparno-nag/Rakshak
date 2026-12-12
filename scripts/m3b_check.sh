#!/bin/sh
# M3b acceptance runs on the target, driven from the host (uses TARGET and RAKSHAK_DIR from .env).
# usage: m3b_check.sh run <scenario>     start_dev.sh <scenario>, wait for simd to finish, print the evidence
#        m3b_check.sh kill-b             'base' with atp-b killed mid-run, restarted by hand, pilot auto-ACK resyncs
#        m3b_check.sh perm               device permissions as uid 1002
set -eu
. "$(dirname "$0")/rk_env.sh"
[ -n "${TARGET-}" ] || { echo "set TARGET in .env" >&2; exit 2; }
DIR=${RAKSHAK_DIR:-/data/rakshak}
MODE=${1:-run}; SCEN=${2:-spad}
ssh -o BatchMode=yes "root@$TARGET" "MODE=$MODE SCEN=$SCEN R=$DIR sh -s" <<'REMOTE'
L=/tmp/rakshak/logs
wait_simd() { n=0; while pidin -p simd 2>/dev/null | grep -q simd; do sleep 2; n=$((n+2)); [ $n -gt ${1:-400} ] && { echo "TIMEOUT waiting for simd"; return 1; }; done; sleep 3; }
show() {
  echo "=== priorities (pidin)"; pidin -F "%N %p" 2>/dev/null | grep -E "braked|simd|trackd|atp|inputd" | sort | uniq
  echo "=== simd summary (this run)"; tail -1 $L/summary.csv
  echo "=== simd stdout"; cat $L/simd.out
  echo "=== channel A transitions (pid $PA)"; slog2info 2>/dev/null | grep -E "atp_a.$PA" | grep -E "k=[0-9]+ mode" | sed 's/^[A-Za-z]* [0-9]* //' | head -${1:-14}
  [ -n "${PB2-}" ] && { echo "=== restarted channel B (pid $PB2)"; slog2info 2>/dev/null | grep -E "atp_b.$PB2" | sed 's/^[A-Za-z]* [0-9]* //' | head -6; }
  echo "=== braked events"; cat $L/braked.csv
  echo "=== faultctl status"; $R/bin/faultctl status
}
case "$MODE" in
run)
  $R/bin/start_dev.sh "$SCEN" >/dev/null; sleep 2; PA=$(cat /tmp/rakshak/run/atp-a.pid)
  wait_simd 400; show 16
  $R/bin/stop.sh >/dev/null ;;
kill-b)
  $R/bin/start_dev.sh base >/dev/null; sleep 2; PA=$(cat /tmp/rakshak/run/atp-a.pid); PB=$(cat /tmp/rakshak/run/atp-b.pid)
  # wait until the train is moving at speed, then kill channel B
  n=0; while :; do v=$(tail -1 $L/simd.csv 2>/dev/null | cut -d, -f3); case "$v" in [5-9][0-9].*|1[0-9][0-9].*) break;; esac; sleep 1; n=$((n+1)); [ $n -gt 200 ] && { echo "train never reached 50 km/h"; break; }; done
  echo "=== kill atp-b at: $(tail -1 $L/simd.csv)"
  $R/bin/faultctl kill atp-b
  sleep 2
  echo "=== braked right after the kill"; cat /dev/rakshak/brake-status
  echo "=== wait for standstill, then restart atp -c B by hand"
  n=0; while :; do v=$(tail -1 $L/simd.csv | cut -d, -f3); [ "$v" = "0.00" ] && break; sleep 1; n=$((n+1)); [ $n -gt 120 ] && break; done
  echo "standstill reached: $(tail -1 $L/simd.csv)"
  on -p 50f -C 3 -u 1001:1001 $R/bin/atp -c B >$L/atp-b2.out 2>&1 &
  sleep 2; PB2=$(cat /tmp/rakshak/run/atp-b.pid)
  wait_simd 400; show 24
  $R/bin/stop.sh >/dev/null ;;
perm)
  $R/bin/start_dev.sh spad >/dev/null; sleep 3
  echo "=== ls -l /dev/rakshak"; ls -l /dev/rakshak
  echo "=== as uid 1002: cat /dev/rakshak/brake"; on -u 1002:1002 cat /dev/rakshak/brake; echo "exit=$?"
  echo "=== as uid 1002: devctl-capable open for write"; on -u 1002:1002 sh -c 'echo x > /dev/rakshak/brake'; echo "exit=$?"
  echo "=== as uid 1002: cat /dev/rakshak/brake-status"; on -u 1002:1002 cat /dev/rakshak/brake-status; echo "exit=$?"
  echo "=== as uid 1001 (the ATP user): open works"; on -u 1001:1001 sh -c 'exec 3</dev/rakshak/brake && echo opened'
  $R/bin/stop.sh >/dev/null ;;
esac
REMOTE
