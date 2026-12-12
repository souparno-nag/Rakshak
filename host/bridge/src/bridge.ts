/* The bridge: one TCP connection to telemd (NDJSON, port 7400) re-exposed as a WebSocket server (port 7401), one JSON
 * message per frame. It reconnects to telemd every second. It adds one message of its own,
 *   {"type":"link","telemd":true|false,"target":"host:port","since_ms":...}
 * sent to every client when the telemd link changes and to a new client on connect, so the DMI can say "link lost" at
 * once instead of waiting for ticks to stop. A new client first gets the cached hello (its events list kept up to date
 * with the events seen since), the speed trace of the run ({"type":"history"}), the last tick with curve samples and the
 * last tick, so a page opened or reloaded mid-run is complete at once.
 * Nothing here is vital: a slow WebSocket client loses ticks, never events, and cannot slow telemd or other clients. */
import net from "node:net";
import { WebSocketServer, WebSocket } from "ws";
import { Trace } from "./trace.js";

export interface BridgeOptions {
  target: string;          // telemd host
  tcpPort?: number;        // default 7400
  wsPort?: number;         // default 7401 (0 = pick a free port, see Bridge.wsPort)
  wsHost?: string;         // default 0.0.0.0
  reconnectMs?: number;    // default 1000
  silenceMs?: number;      // no data from telemd for this long = dead link; default 2000
  maxEvents?: number;      // events kept for a new client; default 200
  log?: (msg: string) => void;
}

export interface Bridge {
  readonly wsPort: number;
  close(): Promise<void>;
  telemdUp(): boolean;
}

const COMMAND_TYPES = new Set(["pilot", "ack", "sos", "override"]);
const MAX_WS_BACKLOG = 512 * 1024;   // bytes queued for one client before its ticks are dropped

export function startBridge(opts: BridgeOptions): Promise<Bridge> {
  const tcpPort = opts.tcpPort ?? 7400;
  const reconnectMs = opts.reconnectMs ?? 1000;
  const silenceMs = opts.silenceMs ?? 2000;
  const maxEvents = opts.maxEvents ?? 200;
  const log = opts.log ?? (() => {});
  const targetName = `${opts.target}:${tcpPort}`;

  let sock: net.Socket | undefined;
  let up = false;
  let upSince = Date.now();
  let closed = false;
  let retryTimer: NodeJS.Timeout | undefined;
  let silenceTimer: NodeJS.Timeout | undefined;
  let lastData = 0;
  let hello: Record<string, unknown> | undefined;
  let helloEvents: unknown[] = [];
  let lastTick: string | undefined;
  let lastCurveTick: string | undefined;   // the latest tick that carried curve samples (they come at 2 Hz)
  const trace = new Trace();

  const wss = new WebSocketServer({ host: opts.wsHost ?? "0.0.0.0", port: opts.wsPort ?? 7401 });

  const linkMsg = () => JSON.stringify({ type: "link", telemd: up, target: targetName, since_ms: Date.now() - upSince });

  function send(ws: WebSocket, data: string, droppable: boolean): void {
    if (ws.readyState !== WebSocket.OPEN) return;
    if (droppable && ws.bufferedAmount > MAX_WS_BACKLOG) return;
    ws.send(data);
  }

  function broadcast(data: string, droppable: boolean): void {
    for (const ws of wss.clients) send(ws, data, droppable);
  }

  function helloMsg(): string | undefined {
    return hello ? JSON.stringify({ ...hello, events: helloEvents }) : undefined;
  }

  function setUp(next: boolean): void {
    if (up === next) return;
    up = next;
    upSince = Date.now();
    log(next ? `telemd connected (${targetName})` : `telemd link lost (${targetName})`);
    broadcast(linkMsg(), false);
  }

  function onLine(line: string): void {
    if (line === "") return;
    // Ticks are the bulk of the traffic: forward them untouched. Hello and events are parsed to keep the cache.
    if (line.startsWith('{"type":"tick"')) {
      lastTick = line;
      if (line.includes('"curve":{')) lastCurveTick = line;
      trace.push(line);
      broadcast(line, true);
      return;
    }
    if (line.startsWith('{"type":"hello"')) {
      try {
        const h = JSON.parse(line) as Record<string, unknown>;
        helloEvents = Array.isArray(h["events"]) ? (h["events"] as unknown[]) : [];
        delete h["events"];
        hello = h;
        lastTick = undefined;
        lastCurveTick = undefined;
        broadcast(helloMsg() ?? line, false);
      } catch {
        log("bad hello line from telemd, ignored");
      }
      return;
    }
    if (line.startsWith('{"type":"event"')) {
      try {
        helloEvents.push(JSON.parse(line));
        if (helloEvents.length > maxEvents) helloEvents.splice(0, helloEvents.length - maxEvents);
      } catch {
        return;
      }
    }
    broadcast(line, false);
  }

  function scheduleRetry(): void {
    if (closed || retryTimer) return;
    retryTimer = setTimeout(() => {
      retryTimer = undefined;
      connect();
    }, reconnectMs);
  }

  function connect(): void {
    if (closed) return;
    const s = net.createConnection({ host: opts.target, port: tcpPort });
    sock = s;
    s.setNoDelay(true);
    s.setKeepAlive(true, 1000);
    s.setTimeout(3000, () => s.destroy());   // covers a connect that never completes
    let buf = "";
    let gone = false;
    const lost = (why: string) => {
      if (gone) return;
      gone = true;
      if (silenceTimer) clearInterval(silenceTimer);
      silenceTimer = undefined;
      if (sock === s) sock = undefined;
      if (up) log(`telemd connection ended: ${why}`);
      setUp(false);
      scheduleRetry();
    };
    s.on("connect", () => {
      s.setTimeout(0);
      lastData = Date.now();
      setUp(true);
      silenceTimer = setInterval(() => {
        if (Date.now() - lastData > silenceMs) s.destroy(new Error("no data from telemd"));
      }, 500);
    });
    s.on("data", (chunk: Buffer) => {
      lastData = Date.now();
      buf += chunk.toString("utf8");
      let nl: number;
      while ((nl = buf.indexOf("\n")) >= 0) {
        const line = buf.slice(0, nl);
        buf = buf.slice(nl + 1);
        onLine(line);
      }
      if (buf.length > 1_000_000) buf = "";   // a line that long is garbage
    });
    s.on("error", (e) => lost(e.message));
    s.on("close", () => lost("closed"));
  }

  wss.on("connection", (ws, req) => {
    log(`dmi connected from ${req.socket.remoteAddress ?? "?"} (${wss.clients.size})`);
    ws.send(linkMsg());
    const h = helloMsg();
    if (h && up) {
      ws.send(h);
      if (trace.length > 0) ws.send(trace.message());
      if (lastCurveTick && lastCurveTick !== lastTick) ws.send(lastCurveTick);
      if (lastTick) ws.send(lastTick);
    }
    ws.on("message", (data) => {
      const text = data.toString();
      if (text.length > 400 || !sock || !up) return;
      let t: unknown;
      try {
        t = (JSON.parse(text) as { type?: unknown }).type;
      } catch {
        return;
      }
      if (typeof t === "string" && COMMAND_TYPES.has(t)) sock.write(text.replace(/[\r\n]+/g, " ") + "\n");
    });
    ws.on("error", () => ws.terminate());
    ws.on("close", () => log(`dmi disconnected (${wss.clients.size})`));
  });

  return new Promise<Bridge>((resolveStart, rejectStart) => {
    wss.once("error", rejectStart);
    wss.once("listening", () => {
      const addr = wss.address();
      const wsPort = typeof addr === "object" && addr ? addr.port : (opts.wsPort ?? 7401);
      log(`websocket listening on ${opts.wsHost ?? "0.0.0.0"}:${wsPort}, telemd at ${targetName}`);
      connect();
      resolveStart({
        wsPort,
        telemdUp: () => up,
        close: () =>
          new Promise<void>((done) => {
            closed = true;
            if (retryTimer) clearTimeout(retryTimer);
            if (silenceTimer) clearInterval(silenceTimer);
            sock?.destroy();
            for (const ws of wss.clients) ws.terminate();
            wss.close(() => done());
          }),
      });
    });
  });
}
