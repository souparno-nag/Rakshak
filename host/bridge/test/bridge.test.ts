import assert from "node:assert/strict";
import net from "node:net";
import { once } from "node:events";
import { test } from "node:test";
import { WebSocket } from "ws";
import { startBridge } from "../src/bridge.js";
import { parseEnvFile, resolveTarget } from "../src/env.js";

type Msg = Record<string, unknown> & { type: string };

/* A stand-in for telemd: sends hello on connect, ticks on demand, records the lines the bridge writes to it. */
async function fakeTelemd(port = 0) {
  const received: string[] = [];
  const conns = new Set<net.Socket>();
  const server = net.createServer((c) => {
    conns.add(c);
    c.on("close", () => conns.delete(c));
    c.on("error", () => {});
    c.on("data", (d) => received.push(...d.toString().split("\n").filter(Boolean)));
    c.write(JSON.stringify({ type: "hello", version: 1, scenario: "spad", events: [{ type: "event", id: 1, code: "START" }] }) + "\n");
  });
  server.listen(port, "127.0.0.1");
  await once(server, "listening");
  const p = (server.address() as net.AddressInfo).port;
  return {
    port: p,
    received,
    tick(n: number) { for (const c of conns) c.write(JSON.stringify({ type: "tick", k: n }) + "\n"); },
    raw(s: string) { for (const c of conns) c.write(s); },
    dropClients() { for (const c of conns) c.destroy(); },
    async stop() { for (const c of conns) c.destroy(); server.close(); await once(server, "close"); },
  };
}

function collect(ws: WebSocket): Msg[] {
  const msgs: Msg[] = [];
  ws.on("message", (d) => msgs.push(JSON.parse(d.toString()) as Msg));
  return msgs;
}

async function until(cond: () => boolean, ms = 3000): Promise<void> {
  const t0 = Date.now();
  while (!cond()) {
    if (Date.now() - t0 > ms) throw new Error("timeout waiting for condition");
    await new Promise((r) => setTimeout(r, 10));
  }
}

test("forwards hello and ticks, reports the link, forwards only known commands", async () => {
  const tel = await fakeTelemd();
  const br = await startBridge({ target: "127.0.0.1", tcpPort: tel.port, wsPort: 0, wsHost: "127.0.0.1", reconnectMs: 100 });
  const ws = new WebSocket(`ws://127.0.0.1:${br.wsPort}`);
  const msgs = collect(ws);
  await once(ws, "open");
  await until(() => msgs.some((m) => m.type === "hello"));
  tel.tick(1);
  tel.tick(2);
  await until(() => msgs.filter((m) => m.type === "tick").length === 2);
  assert.equal(msgs.find((m) => m.type === "link")?.["telemd"], true);

  ws.send(JSON.stringify({ type: "ack" }));
  ws.send(JSON.stringify({ type: "pilot", mode: "manual", throttle: 3, brake: 0 }));
  ws.send(JSON.stringify({ type: "format_disk" }));
  ws.send("not json");
  await until(() => tel.received.length >= 2);
  await new Promise((r) => setTimeout(r, 50));
  assert.deepEqual(tel.received.map((l) => (JSON.parse(l) as Msg).type), ["ack", "pilot"]);

  ws.close();
  await br.close();
  await tel.stop();
});

test("a link loss is announced, and the bridge reconnects by itself", async () => {
  const tel = await fakeTelemd();
  const br = await startBridge({ target: "127.0.0.1", tcpPort: tel.port, wsPort: 0, wsHost: "127.0.0.1", reconnectMs: 100 });
  const ws = new WebSocket(`ws://127.0.0.1:${br.wsPort}`);
  const msgs = collect(ws);
  await once(ws, "open");
  await until(() => br.telemdUp());
  tel.dropClients();
  await until(() => msgs.some((m) => m.type === "link" && m["telemd"] === false));
  assert.equal(br.telemdUp(), false);
  const before = msgs.length;
  await until(() => br.telemdUp(), 3000);
  await until(() => msgs.slice(before).some((m) => m.type === "link" && m["telemd"] === true));
  await until(() => msgs.slice(before).some((m) => m.type === "hello"));   // a fresh hello after the reconnect
  ws.close();
  await br.close();
  await tel.stop();
});

test("reconnects when telemd is not there yet and when it comes back on the same port", async () => {
  const probe = await fakeTelemd();
  const port = probe.port;
  await probe.stop();
  const br = await startBridge({ target: "127.0.0.1", tcpPort: port, wsPort: 0, wsHost: "127.0.0.1", reconnectMs: 100 });
  const ws = new WebSocket(`ws://127.0.0.1:${br.wsPort}`);
  const msgs = collect(ws);
  await once(ws, "open");
  await until(() => msgs.some((m) => m.type === "link" && m["telemd"] === false));
  const tel = await fakeTelemd(port);
  await until(() => br.telemdUp(), 3000);
  await until(() => msgs.some((m) => m.type === "hello"));
  ws.close();
  await br.close();
  await tel.stop();
});

test("a client that connects later gets the hello with the events seen since, and the last tick", async () => {
  const tel = await fakeTelemd();
  const br = await startBridge({ target: "127.0.0.1", tcpPort: tel.port, wsPort: 0, wsHost: "127.0.0.1", reconnectMs: 100 });
  await until(() => br.telemdUp());
  tel.raw(JSON.stringify({ type: "event", id: 2, code: "MODE" }) + "\n");
  tel.tick(77);
  await new Promise((r) => setTimeout(r, 100));
  const ws = new WebSocket(`ws://127.0.0.1:${br.wsPort}`);
  const msgs = collect(ws);
  await once(ws, "open");
  await until(() => msgs.some((m) => m.type === "tick"));
  const h = msgs.find((m) => m.type === "hello");
  assert.ok(h);
  assert.deepEqual((h["events"] as Array<{ id: number }>).map((e) => e.id), [1, 2]);
  assert.equal(msgs.find((m) => m.type === "tick")?.["k"], 77);
  ws.close();
  await br.close();
  await tel.stop();
});

test("a silent telemd (half-open link) is treated as lost", async () => {
  const tel = await fakeTelemd();
  const br = await startBridge({ target: "127.0.0.1", tcpPort: tel.port, wsPort: 0, wsHost: "127.0.0.1", reconnectMs: 100, silenceMs: 300 });
  const ws = new WebSocket(`ws://127.0.0.1:${br.wsPort}`);
  const msgs = collect(ws);
  await once(ws, "open");
  await until(() => br.telemdUp());
  await until(() => msgs.some((m) => m.type === "link" && m["telemd"] === false), 3000);   // no ticks sent: silence
  ws.close();
  await br.close();
  await tel.stop();
});

test(".env parsing and TARGET resolution", () => {
  assert.deepEqual(parseEnvFile("# c\nTARGET=1.2.3.4\nRAKSHAK_DIR='/data/r'\n\nBAD\n"), { TARGET: "1.2.3.4", RAKSHAK_DIR: "/data/r" });
  assert.equal(resolveTarget({ TARGET: "9.9.9.9" }, "/nonexistent"), "9.9.9.9");
  assert.equal(resolveTarget({}, "/nonexistent"), undefined);
});

test("a late client also gets the speed trace and the last curve", async () => {
  const tel = await fakeTelemd();
  const br = await startBridge({ target: "127.0.0.1", tcpPort: tel.port, wsPort: 0, wsHost: "127.0.0.1", reconnectMs: 100 });
  await until(() => br.telemdUp());
  const tickLine = (t: number, front: number, v: number, curve = false) =>
    `{"type":"tick","t":${t},"k":${t * 20},"age":{"world":0},"trainA":{"front":${front},"rear":${front - 400},"v":${v},"a":0},"trainB":null${curve ? ',"curve":{"seq":1,"x":[0]}' : ""}}\n`;
  tel.raw(tickLine(1, 650, 0));
  tel.raw(tickLine(2, 700, 5, true));
  tel.raw(tickLine(3, 760, 10));
  tel.raw(tickLine(3.05, 760.1, 10));        // not enough change: not a new trace point
  await new Promise((r) => setTimeout(r, 100));
  const ws = new WebSocket(`ws://127.0.0.1:${br.wsPort}`);
  const msgs = collect(ws);
  await once(ws, "open");
  await until(() => msgs.filter((m) => m.type === "tick").length >= 2);
  assert.deepEqual(msgs.map((m) => m.type).filter((t) => t !== "link"), ["hello", "history", "tick", "tick"]);
  assert.deepEqual(msgs.find((m) => m.type === "history")?.["points"], [[1, 650, 0], [2, 700, 5], [3, 760, 10]]);
  assert.ok(msgs.filter((m) => m.type === "tick")[0]?.["curve"]);   // the curve tick comes first, then the newest tick
  ws.close();
  await br.close();
  await tel.stop();
});
