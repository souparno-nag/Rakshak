#!/bin/sh
# N5: does telemetry still work under the security policy (telem_t has no connection to braked_t; telemd reads /rakshak_brake_out)?
# Runs spad on the target (rk_run.sh) while the bridge and a WebSocket client (what the DMI is) are connected on the host, and prints what the
# client received: link state, ticks per second, braked's state and heartbeat from the ticks, and whether the train stopped before S2.
# usage: n5_dmi_check.sh      (TARGET and RAKSHAK_DIR from .env; needs Node 20 and npm install in host/bridge)
set -eu
. "$(dirname "$0")/rk_env.sh"
[ -n "${TARGET-}" ] || { echo "set TARGET in .env" >&2; exit 2; }
DIR=${RAKSHAK_DIR:-/data/rakshak}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
TMP=$(mktemp -d)
cleanup() { for p in ${BP-} ${CP-}; do kill -- "-$p" 2>/dev/null || true; done; }
trap cleanup EXIT
if ss -ltn 2>/dev/null | grep -q ':7401 '; then echo "n5_dmi_check.sh: something already listens on 7401; stop it first" >&2; exit 2; fi
(cd "$ROOT/host/bridge" && setsid sh -c "exec npx tsx src/index.ts" >"$TMP/bridge.log" 2>&1 & echo $! >"$TMP/bp")
BP=$(cat "$TMP/bp"); sleep 3
cat >"$ROOT/host/bridge/.n5_capture.mjs" <<'JS'
import { WebSocket } from "ws";
const ws = new WebSocket("ws://localhost:7401");
let ticks = 0, up = [], states = new Set(), hb0 = null, hb1 = null, withBrake = 0, t0 = Date.now(), last = null, maxFront = 0, perSec = [];
ws.on("message", (d) => { const m = JSON.parse(d.toString());
  if (m.type === "link") up.push(((Date.now() - t0) / 1000).toFixed(0) + "s telemd=" + m.telemd);
  if (m.type === "tick") { ticks++; last = m; if (m.braked) { withBrake++; states.add(m.braked.state); hb0 ??= m.braked.heartbeat; hb1 = m.braked.heartbeat; }
    if (m.trainA && m.trainA.front > maxFront) maxFront = m.trainA.front; } });
setInterval(() => { perSec.push(ticks); ticks = 0; }, 1000);
const stop = () => { const run = perSec.filter((n) => n > 0);
  console.log("link events: " + up.join(", "));
  console.log("seconds with ticks: " + run.length + ", ticks/s median " + run.sort((a, b) => a - b)[Math.floor(run.length / 2)]);
  console.log("ticks that carried braked: " + withBrake + ", braked states seen: " + [...states].join(",") + ", heartbeat " + hb0 + " -> " + hb1);
  console.log("last tick: t=" + last?.t + " front=" + last?.trainA?.front?.toFixed(0) + " m, braked.state=" + last?.braked?.state + ", max front seen " + maxFront.toFixed(0) + " m");
  process.exit(0); };
process.on("SIGTERM", stop); process.on("SIGINT", stop);
JS
(cd "$ROOT/host/bridge" && setsid sh -c "exec node .n5_capture.mjs" >"$TMP/capture.log" 2>&1 & echo $! >"$TMP/cp")
CP=$(cat "$TMP/cp"); sleep 1
ssh -o BatchMode=yes "root@$TARGET" "sh $DIR/bin/rk_run.sh spad" | tee "$TMP/run.log" | tail -3
kill -TERM "$CP" 2>/dev/null || true; sleep 1
echo "=== what the bridge client received during the run"; cat "$TMP/capture.log"
echo "=== bridge log"; cat "$TMP/bridge.log" | head -12
rm -f "$ROOT/host/bridge/.n5_capture.mjs"
