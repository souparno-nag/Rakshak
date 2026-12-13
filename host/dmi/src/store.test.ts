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

test("after a telemd restart in the same run the earlier events come back; after a new run they do not", () => {
  const mk = () => {
    const s = emptySnapshot();
    applyMessage(s, hello([ev(1, 0, "braked", "START", ""), ev(2, 0, "braked", "HELLO", "A")]), 0);
    applyMessage(s, ev(3, 30, "atp.A", "STATUS", "IndS"), 0);
    applyMessage(s, tick(45, 1000, 20), 0);
    return s;
  };
  const same = mk();
  applyMessage(same, hello([ev(1, 0.01, "braked", "START", ""), ev(2, 0.01, "braked", "HELLO", "A")]), 0);   // telemd restarted: ids from 1 again
  applyMessage(same, tick(60, 1200, 20), 0);
  expect(same.events.map((e) => `${e.src}:${e.code}`)).toEqual(["braked:START", "braked:HELLO", "atp.A:STATUS"]);
  expect(new Set(same.events.map((e) => e.uid)).size).toBe(3);
  applyMessage(same, ev(3, 61, "braked", "RELEASED", ""), 0);        // a live event after the restart is not mistaken for an old id
  expect(same.events.length).toBe(4);

  const fresh = mk();
  applyMessage(fresh, hello([ev(1, 0.0, "braked", "START", "")]), 0);   // everything restarted
  applyMessage(fresh, tick(0.2, 650, 0), 0);                           // simulation time went backwards
  expect(fresh.events.map((e) => e.code)).toEqual(["START"]);
  expect(fresh.history.length).toBe(1);
});

test("markers survive a telemd restart in the same run", () => {
  const s = emptySnapshot();
  for (let i = 0; i < 60; i++) applyMessage(s, tick(i, 1000 + i * 20, 20), 0);
  applyMessage(s, ev(1, 30, "atp.A", "STATUS", "IndS"), 0);
  expect(s.markers.length).toBe(1);
  applyMessage(s, hello([]), 0);
  applyMessage(s, { type: "history", points: s.history.map((h) => [h.t, h.pos, h.v] as [number, number, number]) }, 0);
  applyMessage(s, tick(61, 2220, 20), 0);
  expect(s.markers.length).toBe(1);
});

test("curve samples of one target accumulate; a new target starts afresh", () => {
  const s = emptySnapshot();
  const curve = (x0: number, pos = 3000) => ({ seq: 1, from: "A", tgt_kind: 1, tgt_pos: pos, tgt_v: 0, k_safe: 0.9, x: [x0, x0 + 50, x0 + 100], vperm: [30, 20, 10], vebi: [35, 25, 15] });
  applyMessage(s, { ...tick(1, 1000, 10), curve: curve(1000) }, 0);
  applyMessage(s, { ...tick(2, 1100, 10), curve: curve(1050) }, 0);
  expect(s.curveAll?.x).toEqual([1000, 1050, 1100, 1150]);
  applyMessage(s, { ...tick(3, 1200, 10), curve: curve(1100, 4000) }, 0);   // another target
  expect(s.curveAll?.x).toEqual([1100, 1150, 1200]);
});

test("the reference EBI curve (K 0.9) that telemd sends when K is lowered accumulates with the samples of the same target and K", () => {
  const s = emptySnapshot();
  const curve = (seq: number, k: number, x: number[], vebi: number[], ref?: number[]) =>
    ({ seq, from: "A", tgt_kind: 1, tgt_pos: 3000, tgt_v: 0, k_safe: k, x, vperm: x.map(() => 20), vebi, ...(ref ? { vebi_ref: ref } : {}) });
  const t1 = { ...tick(1, 1000, 20), curve: curve(1, 0.9, [1000, 1050], [30, 31]) } as Tick;
  applyMessage(s, t1, 0);
  expect(s.curveAll?.vebi_ref).toBeUndefined();
  const t2 = { ...tick(2, 1040, 20), curve: curve(2, 0.73, [1050, 1100], [27, 28], [31, 32]) } as Tick;
  applyMessage(s, t2, 0);
  expect(s.curveAll?.vebi_ref).toEqual([31, 32]);                    // telemd sent the K 0.9 curve itself
  expect(s.curveAll?.x).toEqual([1050, 1100]);
  const t3 = { ...tick(3, 1080, 20), curve: curve(3, 0.73, [1100, 1150], [28, 29], [32, 33]) } as Tick;
  applyMessage(s, t3, 0);
  expect(s.curveAll?.x).toEqual([1050, 1100, 1150]);                 // same target and K: samples accumulate
  expect(s.curveAll?.vebi_ref).toEqual([31, 32, 33]);
});
