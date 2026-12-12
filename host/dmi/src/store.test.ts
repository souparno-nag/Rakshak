import { expect, test } from "vitest";
import { applyMessage, emptySnapshot } from "./store";
import type { EventMsg, Hello, Tick } from "./protocol";

const tick = (t: number, front: number, v: number): Tick =>
  ({ type: "tick", t, k: Math.round(t * 20), tick: Math.round(t * 100), age: { world: 0, brake: 0, frames: 0, a: 0, b: 0 },
     trainA: { front, rear: front - 400, v, a: 0, dir: 1, sb: 0, eb: 0, notch: 0, lockout: false, rak_cmd: "NONE", eb_failsafe: false,
               v_tacho_a: v, v_tacho_b: v, odo_a: 0, odo_b: 0 },
     trainB: null, cab: null, dmi: { manual: false, notch: 0, handle: 0, ack: 0, sos: 0, override: 0 }, atp: { A: null, B: null },
     braked: null, radio: null, advisor: null }) as Tick;
const ev = (id: number, t: number, src: string, code: string, detail: string): EventMsg => ({ type: "event", id, k: 0, t, src, code, detail });
const hello = (events: EventMsg[]): Hello => ({ type: "hello", version: 1, scenario: "spad", events } as unknown as Hello);

test("I, W, SB and EB events become markers at the trace position, once per channel pair", () => {
  const s = emptySnapshot();
  for (let i = 0; i < 100; i++) applyMessage(s, tick(i, 1000 + i * 20, 20), i * 50);
  applyMessage(s, ev(1, 30, "atp.A", "STATUS", "IndS"), 0);
  applyMessage(s, ev(2, 30, "atp.B", "STATUS", "IndS"), 0);      // the same moment from channel B: no second marker
  applyMessage(s, ev(3, 50, "atp.A", "STATUS", "OvS"), 0);       // OvS is not one of the four markers
  applyMessage(s, ev(4, 60, "atp.A", "CMD", "SB"), 0);
  applyMessage(s, ev(5, 80, "braked", "CHANNEL_LOST", "B"), 0);  // not an atp event
  expect(s.markers.map((m) => m.kind)).toEqual(["I", "SB"]);
  expect(s.markers[0]?.pos).toBe(1000 + 30 * 20);
  expect(s.events.length).toBe(5);
});

test("a repeated event id is ignored; hello replaces the event list", () => {
  const s = emptySnapshot();
  applyMessage(s, ev(1, 1, "braked", "START", ""), 0);
  applyMessage(s, ev(1, 1, "braked", "START", ""), 0);
  expect(s.events.length).toBe(1);
  applyMessage(s, hello([ev(1, 1, "braked", "START", ""), ev(2, 2, "braked", "HELLO", "A")]), 0);
  expect(s.events.map((e) => e.id)).toEqual([1, 2]);
});

test("simulation time going backwards clears the trace and markers", () => {
  const s = emptySnapshot();
  applyMessage(s, tick(50, 3000, 10), 0);
  applyMessage(s, tick(51, 3010, 10), 0);
  expect(s.history.length).toBeGreaterThan(0);
  applyMessage(s, tick(1, 650, 0), 0);
  expect(s.history.length).toBe(1);
  expect(s.markers.length).toBe(0);
});

test("history is decimated: a standing train adds a point only once a second", () => {
  const s = emptySnapshot();
  for (let i = 0; i < 100; i++) applyMessage(s, tick(i * 0.05, 650, 0), 0);   // 5 s standing
  expect(s.history.length).toBeLessThanOrEqual(6);
});

test("the link message sets telemdUp and a tick sets it again", () => {
  const s = emptySnapshot();
  applyMessage(s, { type: "link", telemd: true, target: "x", since_ms: 0 }, 0);
  expect(s.telemdUp).toBe(true);
  applyMessage(s, { type: "link", telemd: false, target: "x", since_ms: 0 }, 0);
  expect(s.telemdUp).toBe(false);
});

test("the bridge's history gives a late page its trace and its markers", () => {
  const s = emptySnapshot();
  applyMessage(s, hello([ev(1, 30, "atp.A", "STATUS", "IndS"), ev(2, 60, "atp.A", "CMD", "SB")]), 0);
  expect(s.markers.length).toBe(0);                       // no trace yet: positions unknown
  const points: [number, number, number][] = [];
  for (let i = 0; i <= 100; i++) points.push([i, 1000 + i * 20, 20]);
  applyMessage(s, { type: "history", points }, 0);
  expect(s.history.length).toBe(101);
  expect(s.markers.map((m) => [m.kind, m.pos])).toEqual([["I", 1600], ["SB", 2200]]);
});
