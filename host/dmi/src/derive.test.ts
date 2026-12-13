import { expect, test } from "vitest";
import { advisorShown, banners, brakeShown, mrspSteps, nextSignal, peerTarget, primaryChannel, targetLabel } from "./derive";
import type { Channel, EventMsg, Hello, Tick } from "./protocol";

const hello = {
  type: "hello", version: 1, scenario: "spad",
  track: { length: 12000, signals: [{ id: 1, name: "S1", pos: 700 }, { id: 2, name: "S2", pos: 3000 }], tags: [], gradient: [], features: [],
           segments: [{ from: 0, to: 1000, v: 16.7 }, { from: 1000, to: 4200, v: 30.6 }, { from: 4200, to: 12000, v: 20.8 }] },
  enums: { reason_bits: ["STANDBY", "OVERSPEED", "TARGET_EOA"] }, params: { t_radio_timeout: 6 }, events: [],
} as unknown as Hello;
const ch = (o: Partial<Channel> = {}): Channel => ({ k: 1, age_s: 0, cmd: "NONE", status: "NoS", mode: "FS", cmd_i: 0, status_i: 0, mode_i: 1, reasons: 0, release_req: 0,
  v_est: 10, pos_est: 800, pos_max: 805, pos_min: 795, v_perm: 16, v_target: 0, d_target: 2200, k_safe: 0.9, digest: "00112233445566aa",
  mrsp: 16, tgt: { kind: "EOA", id: 2, pos: 3000, svl: 3050, v: 0 }, lim: { i: 0, w: 0, p: 0, sbi: 0, ebi: 0 }, frames: 1, failed: 0, ...o });
const tick = (o: Partial<Tick> = {}): Tick => ({
  type: "tick", t: 10, k: 200, tick: 1000, age: { world: 0, brake: 0, frames: 0, a: 0, b: 0 },
  trainA: { front: 800, rear: 400, v: 10, a: 0, dir: 1, sb: 0, eb: 0, notch: 0, lockout: false, rak_cmd: "NONE", eb_failsafe: false, v_tacho_a: 10, v_tacho_b: 10, odo_a: 0, odo_b: 0 },
  trainB: null, cab: null, dmi: { manual: false, notch: 0, handle: 0, ack: 0, sos: 0, override: 0 }, atp: { A: ch(), B: ch() },
  braked: { state: "RUN", reason: "-", applied: "NONE", state_i: 1, reason_i: 0, applied_i: 0, agree: 0, last_eval_k: 199, heartbeat: 1, cnt: [0, 0, 0, 0, 0, 0, 0, 0] },
  radio: { seq: 3, age_s: 0.4, sos: false, sig: [{ id: 1, aspect: "GREEN", aspect_i: 4 }, { id: 2, aspect: "RED", aspect_i: 1 }], tsr: [], peers: [] }, advisor: null, ...o });
const ev = (src: string, code: string, detail: string): EventMsg => ({ type: "event", id: 1, k: 1, t: 1, src, code, detail });

test("the display follows channel A, or B when A has gone quiet", () => {
  expect(primaryChannel(tick())?.name).toBe("A");
  expect(primaryChannel(tick({ age: { world: 0, brake: 0, frames: 0, a: 2, b: 0 } }))?.name).toBe("B");
  expect(primaryChannel(tick({ age: { world: 0, brake: 0, frames: 0, a: 2, b: 3 } }))?.name).toBe("A");
  expect(primaryChannel(null)).toBeNull();
});

test("next signal is the first one ahead of the front, with its aspect", () => {
  expect(nextSignal(hello, tick(), 800)).toMatchObject({ name: "S2", dist: 2200, aspect: "RED" });
  expect(nextSignal(hello, tick(), 100)).toMatchObject({ name: "S1", aspect: "GREEN" });
  expect(nextSignal(hello, tick(), 3100)).toBeNull();
});

test("MRSP steps follow the profile and TSRs lower them", () => {
  expect(mrspSteps(hello, tick(), 800, 4400).map((s) => [s.from, s.to, s.v])).toEqual([[800, 1000, 16.7], [1000, 4200, 30.6], [4200, 4400, 20.8]]);
  const t = tick({ radio: { ...tick().radio!, tsr: [{ start: 2000, end: 2500, v: 8 }] } });
  expect(mrspSteps(hello, t, 1500, 3000).map((s) => [s.from, s.to, s.v])).toEqual([[1500, 2000, 30.6], [2000, 2500, 8], [2500, 3000, 30.6]]);
});

test("a latched braked becomes a banner that names the channel and the action", () => {
  const t = tick({ braked: { ...tick().braked!, state: "EB_LATCHED", reason: "CHANNEL_LOST" }, trainA: { ...tick().trainA!, v: 20 } });
  const b = banners(hello, t, [ev("braked", "CHANNEL_LOST", "B")]);
  expect(b[0]).toEqual({ level: "danger", text: "CHANNEL B LOST: EMERGENCY BRAKE. Stop, then press ACK." });
  const still = tick({ braked: { ...tick().braked!, state: "EB_LATCHED", reason: "CHANNEL_LOST" }, trainA: { ...tick().trainA!, v: 0 } });
  expect(banners(hello, still, [ev("braked", "CHANNEL_LOST", "A")])[0]?.text).toBe("CHANNEL A LOST: EMERGENCY BRAKE. Press ACK to release.");
});

test("no banner on a healthy run; a silent braked is an emergency brake", () => {
  expect(banners(hello, tick(), [])).toEqual([]);
  expect(banners(hello, tick({ age: { world: 0, brake: 1, frames: 0, a: 0, b: 0 } }), [])[0]?.level).toBe("danger");
});

test("channel brake commands name their reasons", () => {
  const t = tick({ atp: { A: ch({ cmd: "SB", reasons: 0b100 }), B: ch() } });
  expect(banners(hello, t, [])[0]).toEqual({ level: "warn", text: "RAKSHAK SERVICE BRAKE: target eoa" });
});

test("brake badge", () => {
  expect(brakeShown(tick()).level).toBe("none");
  expect(brakeShown(tick({ braked: { ...tick().braked!, applied: "SB" } })).text).toBe("RAKSHAK SB");
  expect(brakeShown(tick({ braked: { ...tick().braked!, state: "EB_LATCHED" } })).level).toBe("eb");
});

test("the target label says what the train has to stop for: a signal, a speed drop, the end of the line or a train ahead (N1)", () => {
  expect(targetLabel(hello, ch())).toBe("STOP at S2");
  expect(targetLabel(hello, ch({ tgt: { kind: "SPEED", id: 0, pos: 4200, svl: 4200, v: 20.8 } }))).toBe("75 km/h");
  expect(targetLabel(hello, ch({ tgt: { kind: "END", id: 6, pos: 11900, svl: 11950, v: 0 } }))).toBe("END OF LINE");
  expect(targetLabel(hello, ch({ tgt: { kind: "PEER", id: 2, pos: 6230, svl: 6280, v: 0 } }))).toBe("STOP: TRAIN AHEAD");
  expect(targetLabel(hello, ch({ tgt: { kind: "NONE", id: 0, pos: 0, svl: 0, v: 0 } }))).toBe("NONE");
  expect(targetLabel(hello, null)).toBe("NONE");
});

test("the peer target is the active target only when channel A reports kind PEER", () => {
  const peer = ch({ tgt: { kind: "PEER", id: 2, pos: 6230, svl: 6280, v: 0 } });
  expect(peerTarget(tick({ atp: { A: peer, B: ch() } }))).toEqual({ eoa: 6230, svl: 6280 });
  expect(peerTarget(tick())).toBeNull();
  expect(peerTarget(null)).toBeNull();
});

test("ON SIGHT shows a caution banner with the 15 km/h limit", () => {
  const t = tick({ atp: { A: ch({ mode: "ON_SIGHT", mode_i: 4 }), B: ch({ mode: "ON_SIGHT", mode_i: 4 }) } });
  expect(banners(hello, t, [])).toEqual([{ level: "info", text: "ON SIGHT: 15 km/h at most. Be ready to stop short of anything on the line." }]);
  expect(banners(hello, tick(), [])).toEqual([]);
});

test("the advisor badge: K in use, the advisor's p and age, and what happens when it goes quiet (N2)", () => {
  expect(advisorShown(tick())).toBeNull();                                         // no advisord: nothing to show
  const on = tick({ advisor: { k_safe: 0.73, p: 0.85, age_s: 0.4 }, atp: { A: ch({ k_safe: 0.73 }), B: ch({ k_safe: 0.73 }) } });
  expect(advisorShown(on)).toEqual({ kInUse: 0.73, kAdvice: 0.73, p: 0.85, ageS: 0.4, stale: false, tightening: true });
  const stale = tick({ advisor: { k_safe: 0.73, p: 0.85, age_s: 6.2 }, atp: { A: ch({ k_safe: 0.9 }), B: ch({ k_safe: 0.9 }) } });
  expect(advisorShown(stale)).toMatchObject({ kInUse: 0.9, stale: true, tightening: false });   // the channels ignore advice older than 5 s
  const odd = tick({ advisor: { k_safe: 1.4, p: -2, age_s: 1 }, atp: { A: ch({ k_safe: 0.9 }), B: ch({ k_safe: 0.9 }) } });
  expect(advisorShown(odd)).toMatchObject({ kInUse: 0.9, tightening: false });                 // the DMI shows what the channel uses, not what is asked
});
