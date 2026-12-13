/* Messages on the WebSocket: the telemd protocol (docs/PROJECT_BRIEF.md 8.4, qnx/telemd/main.c) plus the bridge's own "link".
 * SI units on the wire (m, m/s, s); units.ts converts for display. Fields that may be absent while a process is down are null. */

export interface Names {
  mode: string[]; status: string[]; cmd: string[]; aspect: string[];
  braked_state: string[]; braked_reason: string[]; reason_bits: string[]; target_kind: string[];
}

export interface Hello {
  type: "hello";
  version: number;
  scenario: string;
  track: {
    length: number;
    signals: { id: number; name: string; pos: number }[];
    tags: { id: number; pos: number }[];
    segments: { from: number; to: number; v: number }[];
    gradient: { from: number; to: number; g: number }[];
    features: ({ kind: "level_crossing"; pos: number; whistle_from: number } | { kind: "speed_board"; pos: number } | { kind: "station"; name: string; pos: number })[];
  };
  train: { length: number; mass: number; vmax: number; notches: number };
  params: Record<string, number>;
  enums: Names;
  events: EventMsg[];
}

export interface Channel {
  k: number; age_s: number;
  cmd: string; status: string; mode: string; cmd_i: number; status_i: number; mode_i: number;
  reasons: number; release_req: number;
  v_est: number; pos_est: number; pos_max: number; pos_min: number;
  v_perm: number; v_target: number; d_target: number; k_safe: number;
  digest: string; mrsp: number;
  tgt: { kind: string; id: number; pos: number; svl: number; v: number };
  lim: { i: number; w: number; p: number; sbi: number; ebi: number };
  frames: number; failed: number;
}

export interface Curve {
  seq: number; from: string; tgt_kind: number; tgt_pos: number; tgt_v: number; k_safe: number;
  x: number[]; vperm: number[]; vebi: number[];
  vebi_ref?: number[];          // N2: the EBI curve at K_safe 0.9, sent only while the channel uses a lower K
}

export interface Tick {
  type: "tick";
  t: number; k: number; tick: number;
  age: { world: number; brake: number; frames: number; a: number; b: number };   // seconds since the source last changed, -1 = never seen
  trainA: null | {
    front: number; rear: number; v: number; a: number; dir: number; sb: number; eb: number; notch: number; lockout: boolean;
    rak_cmd: string; eb_failsafe: boolean; v_tacho_a: number; v_tacho_b: number; odo_a: number; odo_b: number;
  };
  trainB: null | { valid: boolean; front: number; rear: number; v: number; dir: number };
  cab: null | { ack: number; sos: number; override: number; tag_seq: number; tag_id: number; sb_fail: boolean; rain: boolean; slide: number };
  dmi: { manual: boolean; notch: number; handle: number; ack: number; sos: number; override: number };
  atp: { A: Channel | null; B: Channel | null };
  braked: null | {
    state: string; reason: string; applied: string; state_i: number; reason_i: number; applied_i: number;
    agree: number; last_eval_k: number; heartbeat: number; cnt: number[];
  };
  radio: null | {
    seq: number; age_s: number; sos: boolean;
    sig: { id: number; aspect: string; aspect_i: number }[];
    tsr: { start: number; end: number; v: number }[];
    peers: { id: number; dir: number; front: number; rear: number; v: number; sos: number }[];
  };
  advisor: null | { k_safe: number; p: number; age_s: number };   // N2: what advisord publishes; the channels clamp it
  curve?: Curve;
}

export interface EventMsg { type: "event"; id: number; k: number; t: number; src: string; code: string; detail: string; uid?: number }   // uid: the DMI's own key, ids restart when telemd does
export interface LinkMsg { type: "link"; telemd: boolean; target: string; since_ms: number }

/* The speed trace of the run so far, sent by the bridge to a client that connects mid-run: [t, position m, speed m/s]. */
export interface HistoryMsg { type: "history"; points: [number, number, number][] }

export type Incoming = Hello | Tick | EventMsg | LinkMsg | HistoryMsg;

export type Command =
  | { type: "pilot"; mode: "auto" | "manual"; throttle: number; brake: number }
  | { type: "ack" }
  | { type: "sos" }
  | { type: "override" };
