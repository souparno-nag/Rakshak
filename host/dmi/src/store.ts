/* Telemetry state: one WebSocket to the bridge, reconnecting every second, and the data the screen needs kept between ticks
 * (events, the speed trace and the I/W/SB/EB markers for the observer graph). applyMessage() is a plain function so it can
 * be tested without a socket. React reads it with useSyncExternalStore (see useTelemetry in hooks.ts). */
import type { Command, EventMsg, Hello, Incoming, Tick, Curve } from "./protocol";

export interface TracePoint { t: number; pos: number; v: number }                 // actual position (m) and speed (m/s)
export type MarkerKind = "I" | "W" | "SB" | "EB";
export interface Marker { kind: MarkerKind; t: number; pos: number; v: number }

export interface Snapshot {
  ws: "connecting" | "open" | "closed";
  telemdUp: boolean;               // the bridge's view of its link to telemd
  lastTickWall: number;            // performance.now() when the last tick arrived, 0 = none yet
  hello: Hello | null;
  tick: Tick | null;
  curve: Curve | null;             // the latest curve samples (they arrive at 2 Hz, with some ticks)
  curveAll: Curve | null;          // the samples of the same target put together, so the graph keeps the part behind the train
  events: EventMsg[];
  history: TracePoint[];
  markers: Marker[];
  version: number;
  // bookkeeping
  prevEvents: EventMsg[] | null;   // events from before a new hello, merged in if the run continues (telemd restarted), dropped if it is a new run
  maxEventId: number;
  uid: number;
  curveKey: string;
  curveMap: Map<number, [number, number, number]>;      // x -> [vperm, vebi, vebi at K 0.9 (NaN: none)]
}

export const MAX_EVENTS = 300;
export const MAX_HISTORY = 20000;

export function emptySnapshot(): Snapshot {
  return { ws: "connecting", telemdUp: false, lastTickWall: 0, hello: null, tick: null, curve: null, curveAll: null, events: [], history: [], markers: [], version: 0,
    prevEvents: null, maxEventId: 0, uid: 0, curveKey: "", curveMap: new Map() };
}

const MARKER_OF: Record<string, MarkerKind | undefined> = { "STATUS:IndS": "I", "STATUS:WaS": "W", "CMD:SB": "SB", "CMD:EB": "EB" };

function nearestPoint(history: TracePoint[], t: number): TracePoint | undefined {
  // history is ordered by t; the last point at or before t, else the first
  let best: TracePoint | undefined;
  for (let i = history.length - 1; i >= 0; i--) {
    const p = history[i]!;
    if (p.t <= t + 0.05) { best = p; break; }
  }
  return best;
}

function addMarker(s: Snapshot, e: EventMsg): void {
  if (!e.src.startsWith("atp.")) return;
  const kind = MARKER_OF[`${e.code}:${e.detail}`];
  if (!kind) return;
  if (s.markers.some((m) => m.kind === kind && Math.abs(m.t - e.t) < 0.5)) return;      // the other channel's copy
  const first = s.history[0];
  if (!first || e.t < first.t - 1) return;                                              // before we started watching: position unknown
  const p = nearestPoint(s.history, e.t);
  if (p) s.markers.push({ kind, t: e.t, pos: p.pos, v: p.v });
}

function stamp(s: Snapshot, e: EventMsg): EventMsg {
  return { ...e, uid: ++s.uid };
}

/* Accumulate the curve samples of one target: later samples replace earlier ones at the same position. */
function accumulateCurve(s: Snapshot, c: Curve): void {
  const key = `${c.tgt_kind}:${c.tgt_pos}:${c.tgt_v}:${c.k_safe}:${c.vebi_ref ? 1 : 0}`;
  if (key !== s.curveKey) {
    s.curveKey = key;
    s.curveMap = new Map();
  }
  for (let i = 0; i < c.x.length; i++) s.curveMap.set(c.x[i]!, [c.vperm[i]!, c.vebi[i]!, c.vebi_ref?.[i] ?? NaN]);
  const xs = [...s.curveMap.keys()].sort((a, b) => a - b);
  const all: Curve = { ...c, x: xs, vperm: xs.map((x) => s.curveMap.get(x)![0]!), vebi: xs.map((x) => s.curveMap.get(x)![1]!) };
  if (c.vebi_ref) all.vebi_ref = xs.map((x) => s.curveMap.get(x)![2]!);
  else delete all.vebi_ref;
  s.curveAll = all;
}

export function applyMessage(s: Snapshot, m: Incoming, wallMs: number): void {
  switch (m.type) {
    case "link":
      s.telemdUp = m.telemd;
      break;
    case "hello":
      // telemd's own history of recent events. A restarted telemd only knows braked's ring, so what we already had is kept
      // until the next tick shows whether the run continues (merge) or a new run began (drop).
      s.hello = m;
      s.prevEvents = s.events.length > 0 ? s.events : null;
      s.events = m.events.slice(-MAX_EVENTS).map((e) => stamp(s, e));
      s.maxEventId = m.events.reduce((mx, e) => Math.max(mx, e.id), 0);
      for (const e of s.events) addMarker(s, e);
      break;
    case "history":
      // the bridge's trace of this run: it is at least as complete as ours. Markers we already have stay.
      s.history = m.points.map(([t, pos, v]) => ({ t, pos, v }));
      for (const e of s.events) addMarker(s, e);
      break;
    case "event":
      if (m.id > s.maxEventId) {
        s.maxEventId = m.id;
        s.events.push(stamp(s, m));
        if (s.events.length > MAX_EVENTS) s.events.splice(0, s.events.length - MAX_EVENTS);
        addMarker(s, m);
      }
      break;
    case "tick": {
      const last = s.tick;
      const newRun = !!last && m.t < last.t - 0.5;        // simulation time went backwards
      if (newRun) {
        s.history = [];
        s.markers = [];
        s.curve = null;
        s.curveAll = null;
        s.curveKey = "";
        s.curveMap = new Map();
        s.prevEvents = null;
      } else if (s.prevEvents) {
        // the run continues (telemd restarted): the events we had come back, de-duplicated against the new telemd's list
        const fresh = s.events;
        const merged = [...fresh];
        for (const o of s.prevEvents) {
          if (!fresh.some((h) => h.src === o.src && h.code === o.code && h.detail === o.detail && Math.abs(h.t - o.t) < 1)) merged.push(o);
        }
        merged.sort((a, b) => a.t - b.t || (a.uid ?? 0) - (b.uid ?? 0));
        s.events = merged.slice(-MAX_EVENTS);
        s.prevEvents = null;
      }
      s.tick = m;
      s.lastTickWall = wallMs;
      s.telemdUp = true;
      if (m.curve) {
        s.curve = m.curve;
        accumulateCurve(s, m.curve);
      }
      if (m.trainA) {
        const h = s.history[s.history.length - 1];
        const p = { t: m.t, pos: m.trainA.front, v: m.trainA.v };
        if (!h || Math.abs(p.pos - h.pos) >= 3 || Math.abs(p.v - h.v) >= 0.3 || p.t - h.t >= 1) {
          s.history.push(p);
          if (s.history.length > MAX_HISTORY) s.history.splice(0, s.history.length - MAX_HISTORY);
        }
      }
      break;
    }
  }
  s.version++;
}

type Listener = () => void;

export class Store {
  private snap: Snapshot = emptySnapshot();
  private view: Snapshot = { ...this.snap };
  private listeners = new Set<Listener>();
  private ws: WebSocket | null = null;
  private timer: ReturnType<typeof setTimeout> | undefined;
  private raf: number | undefined;
  private stopped = false;

  constructor(private readonly url: string) {}

  subscribe = (l: Listener): (() => void) => {
    this.listeners.add(l);
    return () => this.listeners.delete(l);
  };

  getSnapshot = (): Snapshot => this.view;

  private publish(): void {
    // one new object per change so React sees it; the arrays inside are shared and only appended to
    this.view = { ...this.snap };
    for (const l of this.listeners) l();
  }

  start(): void {
    this.stopped = false;
    this.open();
  }

  stop(): void {
    this.stopped = true;
    if (this.timer) clearTimeout(this.timer);
    if (this.raf !== undefined) cancelAnimationFrame(this.raf);
    this.ws?.close();
  }

  private open(): void {
    if (this.stopped) return;
    this.snap.ws = "connecting";
    this.publish();
    let ws: WebSocket;
    try {
      ws = new WebSocket(this.url);
    } catch {
      this.retry();
      return;
    }
    this.ws = ws;
    ws.onopen = () => {
      this.snap.ws = "open";
      this.publish();
    };
    ws.onmessage = (ev) => {
      let m: Incoming;
      try {
        m = JSON.parse(String(ev.data)) as Incoming;
      } catch {
        return;
      }
      applyMessage(this.snap, m, performance.now());
      // ticks come at 20 Hz: publish at most once per animation frame
      if (m.type === "tick") {
        if (this.raf === undefined) this.raf = requestAnimationFrame(() => { this.raf = undefined; this.publish(); });
      } else {
        this.publish();
      }
    };
    const down = () => {
      if (this.ws !== ws) return;
      this.ws = null;
      this.snap.ws = "closed";
      this.snap.telemdUp = false;
      this.publish();
      this.retry();
    };
    ws.onclose = down;
    ws.onerror = () => ws.close();
  }

  private retry(): void {
    if (this.stopped || this.timer) return;
    this.timer = setTimeout(() => { this.timer = undefined; this.open(); }, 1000);
  }

  /* Returns false when the command could not be sent (link down): the button should then look disabled anyway. */
  send(cmd: Command): boolean {
    if (this.ws && this.ws.readyState === WebSocket.OPEN && this.snap.telemdUp) {
      this.ws.send(JSON.stringify(cmd));
      return true;
    }
    return false;
  }
}
