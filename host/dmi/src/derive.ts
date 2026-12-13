/* Pure functions from telemetry to what the screen shows. No React, no timers: tested in derive.test.ts. */
import type { Channel, EventMsg, Hello, Tick } from "./protocol";

export type ChannelName = "A" | "B";
export interface Primary { name: ChannelName; ch: Channel }

export const STALE_S = 0.5;          // a channel status older than this is not trusted for the display

/* The channel the cab display follows: A, or B when A has gone quiet (a killed channel must not blank the DMI). */
export function primaryChannel(tick: Tick | null): Primary | null {
  if (!tick) return null;
  const { A, B } = tick.atp;
  if (A && tick.age.a >= 0 && tick.age.a < STALE_S) return { name: "A", ch: A };
  if (B && tick.age.b >= 0 && tick.age.b < STALE_S) return { name: "B", ch: B };
  if (A) return { name: "A", ch: A };
  if (B) return { name: "B", ch: B };
  return null;
}

export interface NextSignal { id: number; name: string; pos: number; dist: number; aspect: string; aspect_i: number }

/* First signal ahead of the front, with its aspect from the radio message (UNKNOWN when there is none). */
export function nextSignal(hello: Hello | null, tick: Tick | null, pos: number): NextSignal | null {
  if (!hello) return null;
  const sig = hello.track.signals.find((s) => s.pos > pos);
  if (!sig) return null;
  const a = tick?.radio?.sig.find((r) => r.id === sig.id);
  return { id: sig.id, name: sig.name, pos: sig.pos, dist: sig.pos - pos, aspect: a?.aspect ?? "UNKNOWN", aspect_i: a?.aspect_i ?? 0 };
}

/* What the target bar says: the thing the train has to stop or slow down for. The peer target (N1) is the EOA behind a train ahead. */
export function targetLabel(hello: Hello | null, ch: Channel | null): string {
  if (!ch || ch.tgt.kind === "NONE") return "NONE";
  switch (ch.tgt.kind) {
    case "EOA": return `STOP at ${hello?.track.signals.find((s) => s.id === ch.tgt.id)?.name ?? "signal"}`;
    case "SPEED": return `${(ch.tgt.v * 3.6).toFixed(0)} km/h`;
    case "END": return "END OF LINE";
    case "PEER": return "STOP: TRAIN AHEAD";
    default: return "TRAIN AHEAD";
  }
}

/* The end of authority behind a train ahead (rear - 20 m - 50 m) and its SvL, when the peer is the active target; else null. */
export function peerTarget(tick: Tick | null): { eoa: number; svl: number } | null {
  const p = primaryChannel(tick);
  return p && p.ch.tgt.kind === "PEER" ? { eoa: p.ch.tgt.pos, svl: p.ch.tgt.svl } : null;
}

export interface Step { from: number; to: number; v: number }

/* Speed-restriction steps over [from, to]: the static profile with the active TSRs of the radio message laid over it. */
export function mrspSteps(hello: Hello | null, tick: Tick | null, from: number, to: number): Step[] {
  if (!hello) return [];
  const cuts = new Set<number>([from, to]);
  for (const s of hello.track.segments) { cuts.add(s.from); cuts.add(s.to); }
  const tsr = tick?.radio?.tsr ?? [];
  for (const t of tsr) { cuts.add(t.start); cuts.add(t.end); }
  const xs = [...cuts].filter((x) => x >= from && x <= to).sort((a, b) => a - b);
  const out: Step[] = [];
  for (let i = 0; i + 1 < xs.length; i++) {
    const a = xs[i]!, b = xs[i + 1]!, mid = (a + b) / 2;
    let v = Infinity;
    const seg = hello.track.segments.find((s) => mid >= s.from && mid < s.to) ?? hello.track.segments[hello.track.segments.length - 1];
    if (seg) v = seg.v;
    for (const t of tsr) if (mid >= t.start && mid < t.end && t.v < v) v = t.v;
    const last = out[out.length - 1];
    if (last && last.v === v) last.to = b; else out.push({ from: a, to: b, v });
  }
  return out;
}

export const ADVICE_MAX_AGE_S = 5;   // the channels ignore advice older than this (t_advice_max_age)

export interface AdvisorShown { kInUse: number; kAdvice: number; p: number; ageS: number; stale: boolean; tightening: boolean }

/* The adhesion advisor for the badge (N2). kInUse is what the channel really uses (it clamps the advice to [0.5, 0.9] and ignores
 * advice older than 5 s); kAdvice and p are what advisord publishes. Null when no advisord is running. */
export function advisorShown(tick: Tick | null): AdvisorShown | null {
  const a = tick?.advisor;
  if (!tick || !a) return null;
  const kInUse = primaryChannel(tick)?.ch.k_safe ?? 0.9;
  return { kInUse, kAdvice: a.k_safe, p: a.p, ageS: a.age_s, stale: a.age_s > ADVICE_MAX_AGE_S, tightening: kInUse < 0.9 - 1e-9 };
}

export type Level = "danger" | "warn" | "info";
export interface Banner { level: Level; text: string }

function reasonText(ch: Channel, names: string[]): string {
  const out: string[] = [];
  for (let i = 0; i < names.length; i++) if (ch.reasons & (1 << i)) out.push(names[i]!.toLowerCase().replace(/_/g, " "));
  return out.join(", ");
}

function lastBrakedEvent(events: EventMsg[], code: string): EventMsg | undefined {
  for (let i = events.length - 1; i >= 0; i--) if (events[i]!.src === "braked" && events[i]!.code === code) return events[i];
  return undefined;
}

/* Fault and caution banners, most severe first. The text says what happened and what the loco pilot has to do. */
export function banners(hello: Hello | null, tick: Tick | null, events: EventMsg[]): Banner[] {
  const out: Banner[] = [];
  if (!tick) return out;
  const moving = (tick.trainA?.v ?? 0) > 0.1;
  const act = moving ? "Stop, then press ACK." : "Press ACK to release.";
  const b = tick.braked;
  if (!b || tick.age.brake > 0.3) {
    out.push({ level: "danger", text: "BRAKE INTERFACE NOT RESPONDING: EMERGENCY BRAKE (fail-safe)" });
  } else if (b.state === "EB_LATCHED") {
    const d = lastBrakedEvent(events, b.reason)?.detail ?? "";
    switch (b.reason) {
      case "CHANNEL_LOST": out.push({ level: "danger", text: `CHANNEL ${d || "?"} LOST: EMERGENCY BRAKE. ${act}` }); break;
      case "MISMATCH": out.push({ level: "danger", text: `CHANNELS DISAGREE: EMERGENCY BRAKE. ${act}` }); break;
      case "TIMEOUT": out.push({ level: "danger", text: `CHANNEL ${d || "?"} MISSED ITS VOTE: EMERGENCY BRAKE. ${act}` }); break;
      case "INPUT_LOST": out.push({ level: "danger", text: `INPUT FRAMES LOST: EMERGENCY BRAKE. ${act}` }); break;
      case "BAD_VOTE": out.push({ level: "danger", text: `BAD VOTE FROM A CHANNEL: EMERGENCY BRAKE. ${act}` }); break;
      default: out.push({ level: "warn", text: `START-UP: EMERGENCY BRAKE HELD. ${moving ? "Stop, then press ACK." : "Press ACK."}` });
    }
  }
  const p = primaryChannel(tick);
  if (p && hello) {
    const names = hello.enums.reason_bits;
    if (p.ch.cmd === "EB") out.push({ level: "danger", text: `RAKSHAK EMERGENCY BRAKE: ${reasonText(p.ch, names) || "supervision"}` });
    else if (p.ch.cmd === "SB") out.push({ level: "warn", text: `RAKSHAK SERVICE BRAKE: ${reasonText(p.ch, names) || "supervision"}` });
    if (p.ch.release_req && p.ch.cmd !== "NONE") out.push({ level: "info", text: "Stopped: press ACK to release" });
    if (p.ch.mode === "ON_SIGHT") out.push({ level: "info", text: "ON SIGHT: 15 km/h at most. Be ready to stop short of anything on the line." });
  }
  if (tick.atp.A && tick.age.a > STALE_S) out.push({ level: "danger", text: `CHANNEL A NOT UPDATING (${tick.age.a.toFixed(1)} s)` });
  if (tick.atp.B && tick.age.b > STALE_S) out.push({ level: "danger", text: `CHANNEL B NOT UPDATING (${tick.age.b.toFixed(1)} s)` });
  if (tick.age.frames > 0.15) out.push({ level: "danger", text: `INPUT FRAMES STALLED (${tick.age.frames.toFixed(1)} s)` });
  if (tick.age.world > 0.5) out.push({ level: "warn", text: `SIMULATION NOT UPDATING (${tick.age.world.toFixed(1)} s)` });
  if (tick.radio && hello) {
    const lim = hello.params["t_radio_timeout"] ?? 6;
    if (tick.radio.age_s > 2.5 && tick.radio.age_s <= lim) out.push({ level: "warn", text: `RADIO LATE: ${tick.radio.age_s.toFixed(1)} s (service brake at ${lim.toFixed(0)} s)` });
    else if (tick.radio.age_s > lim) out.push({ level: "warn", text: `NO RADIO FOR ${tick.radio.age_s.toFixed(0)} s` });
  } else if (!tick.radio && tick.age.world >= 0 && tick.t > 3) {
    out.push({ level: "warn", text: "NO RADIO MESSAGE YET" });
  }
  return out;
}

export interface BrakeShown { text: string; level: "none" | "sb" | "eb"; source: string }

/* What is braking the train, for the brake badge. */
export function brakeShown(tick: Tick | null): BrakeShown {
  if (!tick) return { text: "NO BRAKE DATA", level: "none", source: "" };
  const b = tick.braked;
  const eb = !b || tick.age.brake > 0.3 || b.applied === "EB" || b.state === "EB_LATCHED" || tick.trainA?.eb_failsafe;
  if (eb) return { text: "RAKSHAK EB", level: "eb", source: "emergency brake applied by Rakshak" };
  if (b.applied === "SB") return { text: "RAKSHAK SB", level: "sb", source: "service brake applied by Rakshak" };
  const h = tick.dmi.handle;
  if (tick.dmi.manual && h > 0) return { text: `PILOT BRAKE ${(h * 100).toFixed(0)}%`, level: "none", source: "" };
  return { text: "BRAKES FREE", level: "none", source: "" };
}
