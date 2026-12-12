/* A WebSocket client for checking the bridge without a browser: prints link changes, hello, events and the tick rate.
 * usage: npm run watch [-- ws://localhost:7401] [seconds] */
import { WebSocket } from "ws";

const url = process.argv[2]?.startsWith("ws") ? process.argv[2] : "ws://localhost:7401";
const secs = Number(process.argv.find((a, i) => i > 1 && /^\d+$/.test(a)) ?? 0);
const t0 = Date.now();
const stamp = () => ((Date.now() - t0) / 1000).toFixed(1).padStart(6);
let ticks = 0, lastTick: Record<string, unknown> | undefined;
let up = false;

function connect(): void {
  const ws = new WebSocket(url);
  ws.on("open", () => console.log(`${stamp()} s  websocket open`));
  ws.on("message", (d) => {
    const m = JSON.parse(d.toString()) as { type: string } & Record<string, unknown>;
    if (m.type === "tick") { ticks++; lastTick = m; }
    else if (m.type === "link") { up = m["telemd"] === true; console.log(`${stamp()} s  link telemd=${up}`); }
    else if (m.type === "hello") console.log(`${stamp()} s  hello scenario=${String(m["scenario"])} events=${(m["events"] as unknown[]).length}`);
    else if (m.type === "event") console.log(`${stamp()} s  event ${String(m["src"])} ${String(m["code"])} ${String(m["detail"])}`);
  });
  ws.on("close", () => { console.log(`${stamp()} s  websocket closed, retrying`); setTimeout(connect, 1000); });
  ws.on("error", () => ws.close());
}
connect();
setInterval(() => {
  const a = lastTick?.["trainA"] as { front?: number; v?: number } | null | undefined;
  console.log(`${stamp()} s  ${ticks} ticks/s  t=${String(lastTick?.["t"] ?? "-")}  front=${a?.front?.toFixed(0) ?? "-"} m  v=${a?.v !== undefined ? (a.v * 3.6).toFixed(0) : "-"} km/h`);
  ticks = 0;
}, 1000);
if (secs > 0) setTimeout(() => process.exit(0), secs * 1000);
