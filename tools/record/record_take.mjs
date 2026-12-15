// Records one demo take: the DMI in headless Chromium (recordVideo) while a scenario runs on the target, plus <take>_events.json.
// usage: node record_take.mjs <take>            takes: spad base rear_end adhesion_off adhesion_on
// Env: TARGET (default: from ../../.env), OUT (default ~/Videos/rakshak), DMI_URL (default http://localhost:5173/), BRIDGE_WS (ws://localhost:7401)
//
// Method (the owner's brief): start recording, wait 3 s, start the scenario over ssh, stop recording 5 s after the run ends, run stop.sh after the take.
// Nothing is edited or sped up. The video is the raw Playwright recording (VP9 in WebM, 25 fps).
// Where times come from (all offsets are seconds from the start of the video):
//   - events: the telemd event stream as the bridge relays it (the same data the DMI shows); the time is when it arrived here, which is when
//     the DMI received it. Replays after a telemd restart (old events sent again) are dropped and counted.
//   - fault injections: the output of `faultctl -w` (latest_k at the injection, the detection line); k -> time through the tick stream (t = k / 20).
//   - standstill, speed: the tick stream. link lost / restored: the bridge's link messages. Run end: simd's summary.csv.
//   - The target's own logs of the take (csv, slog2) are saved in <OUT>/logs/<take>/ for checking.
import { chromium } from "playwright";
import { WebSocket } from "ws";
import { spawn, spawnSync } from "node:child_process";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";

const HERE = path.dirname(new URL(import.meta.url).pathname);
const envFile = path.join(HERE, "../../.env");
const envTarget = fs.existsSync(envFile) ? (fs.readFileSync(envFile, "utf8").match(/^TARGET=(\S+)/m) ?? [])[1] : undefined;
const T = process.env.TARGET ?? envTarget;
const OUT = process.env.OUT ?? path.join(os.homedir(), "Videos/rakshak");
const DMI_URL = process.env.DMI_URL ?? "http://localhost:5173/";
const BRIDGE_WS = process.env.BRIDGE_WS ?? "ws://localhost:7401";
const BIN = "/data/rakshak/bin";
const CLOSE_LAG_MS = 850;      // Playwright keeps recording for about this long while the context closes (measured on take 1: the video was 0.875 s longer than the stop time)
const ZOOM = 0.75;           // the observer pane is taller than 1080 px at zoom 1 (content 1186 px in 1054): at 0.75 nothing is cut off
const TAKES = {
  spad: { file: "1_spad", scenario: "spad", start: `${BIN}/start_slm.sh spad`, launcher: "slm" },
  base: { file: "2_base_four_faults", scenario: "base", start: `${BIN}/start_slm.sh base`, launcher: "slm",
          faults: [["kill atp-b", "recover"], ["corrupt a", "recover"], ["stall atp-a 2", "recover"], ["kill telemd", "link"]] },
  rear_end: { file: "3_rear_end", scenario: "rear_end", start: `${BIN}/start_slm.sh rear_end`, launcher: "slm" },
  adhesion_off: { file: "4_adhesion_ai_sbfail_advisor_off", scenario: "adhesion_ai_sbfail", start: `NO_ADVISOR=1 ${BIN}/start_dev.sh adhesion_ai_sbfail`, launcher: "dev", creepRule: true },
  adhesion_on: { file: "5_adhesion_ai_sbfail_advisor_on", scenario: "adhesion_ai_sbfail", start: `${BIN}/start_dev.sh adhesion_ai_sbfail`, launcher: "dev" },
};
const take = process.argv[2];
const cfg = TAKES[take];
if (!cfg || !T) { console.error(`usage: node record_take.mjs <${Object.keys(TAKES).join("|")}>   (TARGET needed)`); process.exit(2); }

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const log = (...a) => console.log(new Date().toISOString().slice(11, 23), ...a);

function ssh(cmd) {
  return new Promise((resolve) => {
    const tStart = Date.now();
    const p = spawn("ssh", ["-o", "BatchMode=yes", "-o", "ConnectTimeout=8", `root@${T}`, cmd]);
    let stdout = "", stderr = "";
    p.stdout.on("data", (d) => (stdout += d));
    p.stderr.on("data", (d) => (stderr += d));
    p.on("close", (code) => resolve({ cmd, code, stdout, stderr, tStart, tEnd: Date.now() }));
  });
}

// ---- telemetry from the bridge -------------------------------------------------------------------------------------------------
const ticks = [];      // {w, t, k, v (m/s), front, braked, status, cmd, v_est, v_perm, k_safe}
const rawEvents = [];  // {w, ev, tickT}
const links = [];      // {w, up}
let lastTick = null, wsOpen = false, closing = false;
function startWs() {
  const ws = new WebSocket(BRIDGE_WS);
  ws.on("open", () => { wsOpen = true; });
  ws.on("message", (d) => {
    const w = Date.now();
    const m = JSON.parse(d.toString());
    if (m.type === "tick") {
      const a = m.atp?.A;
      lastTick = { w, t: m.t, k: m.k, v: m.trainA?.v ?? 0, front: m.trainA?.front ?? 0, braked: m.braked?.state, applied: m.braked?.applied,
                   status: a?.status, cmd: a?.cmd, v_est: a?.v_est, v_perm: a?.v_perm, k_safe: a?.k_safe, d_target: a?.d_target, tgt_kind: a?.tgt?.kind, tgt_id: a?.tgt?.id, tgt_pos: a?.tgt?.pos, sb: m.trainA?.sb, eb: m.trainA?.eb, slide: m.cab?.slide };
      ticks.push(lastTick);
    } else if (m.type === "link") links.push({ w, up: m.telemd === true });
    else if (m.type === "event") rawEvents.push({ w, ev: m, tickT: lastTick?.t ?? null });
  });
  ws.on("close", () => { wsOpen = false; if (!closing) setTimeout(startWs, 500); });
  ws.on("error", () => ws.close());
  return ws;
}
const waitFor = async (pred, ms, what, poll = 100) => {
  const t0 = Date.now();
  while (Date.now() - t0 < ms) { const r = pred(); if (r) return r; await sleep(poll); }
  throw new Error(`timeout waiting for ${what}`);
};
const simOffset = () => {   // wall time minus sim time, median over the ticks (the sim runs in real time)
  const d = ticks.map((x) => x.w - x.t * 1000).sort((a, b) => a - b);
  return d.length ? d[Math.floor(d.length / 2)] : null;
};

// ---- the take ------------------------------------------------------------------------------------------------------------------
fs.mkdirSync(path.join(OUT, "logs", cfg.file), { recursive: true });
const tmp = fs.mkdtempSync(path.join(os.tmpdir(), "rkvid-"));
log(`take ${take}: ${cfg.file}; target ${T}`);
const pre = await ssh(`${BIN}/stop.sh`);
log("stop.sh before the take:", pre.stdout.trim() || pre.stderr.trim());
await sleep(1500);

const browser = await chromium.launch();
const ctx = await browser.newContext({
  viewport: { width: Math.round(1920 / ZOOM), height: Math.round(1080 / ZOOM) }, deviceScaleFactor: ZOOM,
  recordVideo: { dir: tmp, size: { width: 1920, height: 1080 } },
});
const tVideo0 = Date.now();                 // the video starts when the page is created
const page = await ctx.newPage();
const tPage = Date.now();
const ws = startWs();
await page.goto(DMI_URL);
log(`recording started (page created ${tPage - tVideo0} ms after t0); waiting 3 s`);
await sleep(Math.max(0, tVideo0 + 3000 - Date.now()));

const cmds = [];   // every command run over ssh during the take
const run = async (cmd, label) => { const r = await ssh(cmd); cmds.push({ cmd: `ssh root@${T} '${cmd}'`, label, t_start: (r.tStart - tVideo0) / 1000, t_end: (r.tEnd - tVideo0) / 1000, code: r.code, stdout: r.stdout.trim() }); return r; };

const startRes = await run(cfg.start, "start");
log("scenario started:", startRes.stdout.trim().split("\n").pop());
await waitFor(() => ticks.length > 20, 30000, "telemetry");

const faults = [];
const simdAlive = async () => (await ssh(`pidin -p simd | grep -c simd`)).stdout.trim() !== "0";
const kmh = (v) => v * 3.6;
if (cfg.faults) {
  const WAIT_RUN = `until ${BIN}/faultctl status -b | head -1 | grep -q "state=RUN"; do sleep 1; done; echo recovered`;
  for (const [fcmd, after] of cfg.faults) {
    // inject while the train is moving: the first at about t=40 s (about 50 km/h), the others once it has pulled away again
    await waitFor(() => lastTick && lastTick.t >= 40 && kmh(lastTick.v) >= 25, 240000, `train at 25 km/h before ${fcmd}`);
    const full = `${BIN}/faultctl ${fcmd.startsWith("kill telemd") ? "" : "-w "}${fcmd}`;
    const r = await run(full, `fault: ${fcmd}`);
    const kM = /latest_k=(\d+)/.exec(r.stdout), dM = /detected by (\S+) after (\d+) frame/.exec(r.stdout);
    faults.push({ fcmd, command: `faultctl ${fcmd.startsWith("kill telemd") ? "" : "-w "}${fcmd}`, tStart: r.tStart, tEnd: r.tEnd, k: kM ? Number(kM[1]) : null,
                  reason: dM?.[1] ?? null, frames: dM ? Number(dM[2]) : null, out: r.stdout.trim() });
    log(`fault ${fcmd}:`, r.stdout.trim().replace(/\n/g, " | "));
    if (after === "recover") {
      const w = await run(WAIT_RUN, `wait for RUN after ${fcmd}`);
      faults.at(-1).recovered = w.tEnd; log("recovered", ((w.tEnd - r.tStart) / 1000).toFixed(1), "s after the command");
    } else {   // kill telemd: SLM starts it again; wait for the bridge to see the link come back
      const n = links.length;
      await waitFor(() => links.slice(n).some((l) => l.up), 20000, "telemd link back");
      log("telemd link back");
    }
  }
}

// ---- wait for the end of the run (or the creep rule of take 4) -------------------------------------------------------------------
let creep = null, standstill1 = null, stopAt = null, moved = false;
let ended = false, summaryLine = null, scanned = 0;
while (!ended) {
  await sleep(700);
  if (cfg.creepRule) {   // incremental scan of the new ticks
    for (; scanned < ticks.length; scanned++) {
      const x = ticks[scanned];
      if (x.v > 3) moved = true;
      if (moved && standstill1 === null && x.v === 0 && scanned > 0 && ticks[scanned - 1].v > 0) standstill1 = x;
      if (standstill1 && !creep && x.w > standstill1.w && x.v > 0.2) creep = x;
    }
    if (creep) { stopAt = Math.max(standstill1.w + 5000 - CLOSE_LAG_MS, Date.now()); log(`the train creeps after its first standstill (v=${creep.v.toFixed(2)} m/s at t=${creep.t}); recording stops 5 s after that standstill`); break; }
  }
  if (!(await simdAlive())) ended = true;
}
let endWall = null;
if (ended) {
  const s = await run(`tail -1 /tmp/rakshak/logs/summary.csv`, "summary");
  summaryLine = s.stdout.trim();
  const simEnd = Number(summaryLine.split(",")[2]);
  const off = simOffset();
  endWall = off !== null && Number.isFinite(simEnd) ? Math.round(off + simEnd * 1000) : Date.now();
  stopAt = Math.max(endWall + 5000 - CLOSE_LAG_MS, Date.now());
  log(`run ended (sim ${simEnd} s); recording stops 5 s later`);
}
await sleep(Math.max(0, stopAt - Date.now()));
const tVideoEnd = Date.now();
closing = true; ws.close();
await ctx.close();
const vpath = await page.video().path();
await browser.close();
const videoOut = path.join(OUT, `${cfg.file}.webm`);
fs.renameSync(vpath, videoOut);
const probe = spawnSync("ffprobe", ["-v", "error", "-show_entries", "format=duration", "-of", "default=nw=1:nk=1", videoOut]);
const videoDuration = Number(probe.stdout.toString().trim());
log("video:", videoOut);

// ---- stop.sh, then the target's logs --------------------------------------------------------------------------------------------
const st = await ssh(`${BIN}/stop.sh`);
log("stop.sh:", st.stdout.trim());
const ld = path.join(OUT, "logs", cfg.file);
await new Promise((res) => spawn("scp", ["-q", "-o", "BatchMode=yes", `root@${T}:/tmp/rakshak/logs/*.csv`, `root@${T}:/tmp/rakshak/logs/*.out`, ld]).on("close", res));
const sl = await ssh(`slog2info 2>/dev/null | grep -E "slm|braked|atp_|inputd|simd|trackd|telemd|faultctl"`);
{   // slog2 keeps the buffers of earlier runs: keep this run's lines (from the last "simd ... start scenario=" line)
  const lines = sl.stdout.split("\n"); let from = 0;
  lines.forEach((l, i) => { if (/simd\.\d+.* start scenario=/.test(l)) from = i; });
  fs.writeFileSync(path.join(ld, "slog2.txt"), lines.slice(from).join("\n"));
}
if (!summaryLine) summaryLine = fs.existsSync(path.join(ld, "summary.csv")) ? fs.readFileSync(path.join(ld, "summary.csv"), "utf8").trim().split("\n").pop() : null;

// ---- events.json ------------------------------------------------------------------------------------------------------------------
const off = simOffset();
const rel = (w) => Math.round(w - tVideo0) / 1000;
const simToWall = (tSim) => off + tSim * 1000;
const events = [];
const add = (e) => events.push(e);
let dropped = 0;
for (const { w, ev, tickT } of rawEvents) {
  if (tickT !== null && tickT - ev.t > 1.5) { dropped++; continue; }   // replay of an old event after telemd restarted
  const src = ev.src, code = ev.code, detail = ev.detail;
  let type = `${src} ${code}`;
  if (code === "STATUS") type = detail;                                  // NoS IndS OvS WaS IntS ...
  else if (code === "CMD") type = detail === "NONE" ? "CMD_NONE" : detail;   // SB EB
  else if (src === "braked") type = code;                                // START HELLO RELEASED LATCH...
  else if (code === "MODE") type = "MODE";
  add({ t: rel(w), type, source: `telemd event stream: ${src} ${code} ${detail}`, src, code, detail, k: ev.k, sim_t: ev.t });
}
for (const f of faults) {
  const tk = f.k !== null ? rel(simToWall(f.k / 20)) : rel(f.tStart);
  add({ t: tk, type: "fault", command: f.command, ssh_command: `ssh root@${T} '${BIN}/faultctl ${f.command.replace(/^faultctl /, "")}'`, k: f.k, detected_by: f.reason, frames_to_latch: f.frames,
        t_command_start: rel(f.tStart), t_command_end: rel(f.tEnd), source: `faultctl output: ${f.out.replace(/\n/g, " | ")}` });
  if (f.recovered) add({ t: rel(f.recovered), type: "recovered_state_RUN", source: "faultctl status polled until braked state=RUN" });
}
let everUp = false;
links.forEach((l, i) => {
  let type;
  if (i === 0) type = l.up ? "link_up_at_start" : "link_down_at_start";           // the state the bridge reports when the client connects
  else if (l.up) type = everUp ? "link_restored" : "link_up";                     // telemd (re)connected
  else type = "link_lost";
  if (l.up) everUp = true;
  add({ t: rel(l.w), type, source: "bridge link message (telemd TCP link)" });
});
// standstills and creep from the ticks
let mv = false, last = null, stopped = false;
for (const x of ticks) {
  if (x.v > 3) mv = true;
  if (mv && last && last.v > 0 && x.v === 0) add({ t: rel(x.w), type: "standstill", sim_t: x.t, front_m: x.front, source: "tick stream: train speed reached 0" });
  if (mv && stopped && x.v > 0.2) { stopped = false; add({ t: rel(x.w), type: "moving_again", sim_t: x.t, front_m: x.front, v_kmh: +kmh(x.v).toFixed(1), source: "tick stream: speed above 0.2 m/s again after a standstill" }); }
  if (mv && last && last.v > 0 && x.v === 0) stopped = true;
  last = x;
}
if (endWall) add({ t: rel(endWall), type: "run_end", source: `simd summary.csv: ${summaryLine}` });
// numbers at each event (from the nearest tick): speed, permitted speed, position
const nearest = (w) => { let lo = 0, hi = ticks.length - 1; while (lo < hi) { const m = (lo + hi) >> 1; if (ticks[m].w < w) lo = m + 1; else hi = m; } return ticks[lo]; };
for (const e of events) {
  if (["IndS", "OvS", "WaS", "IntS", "SB", "EB"].includes(e.type)) {
    const x = nearest(tVideo0 + e.t * 1000);
    if (x) Object.assign(e, { v_kmh: +kmh(x.v_est ?? x.v).toFixed(1), v_perm_kmh: x.v_perm != null ? +kmh(x.v_perm).toFixed(1) : null, front_m: +x.front.toFixed(1), d_target_m: x.d_target != null ? +x.d_target.toFixed(1) : null, k_safe: x.k_safe, target_kind: x.tgt_kind ?? null, target_id: x.tgt_id ?? null, target_pos_m: x.tgt_pos ?? null });
  }
}
events.sort((a, b) => a.t - b.t);
const sum = summaryLine ? Object.fromEntries("scenario,end_reason,sim_time_s,stop_pos_m,eoa_m,margin_to_eoa_m,max_speed_kmh,first_I_m,first_W_m,first_SB_m,first_EB_m,spads,latches".split(",").map((h, i) => [h, summaryLine.split(",")[i]])) : null;
const ksafe = ticks.map((x) => x.k_safe).filter((v) => typeof v === "number" && v > 0);
const out = {
  take, file: cfg.file, scenario: cfg.scenario, launcher: cfg.launcher, start_command: `ssh root@${T} '${cfg.start}'`, target: T,
  video: { file: path.basename(videoOut), format: "WebM VP9, 1920x1080, 25 fps, no audio (raw Playwright recording, not edited)", t0: "the page (and its video) is created at wall time video_start_wall_ms", video_start_wall_ms: tVideo0,
           duration_s: videoDuration, recording_stop_requested_at_s: (tVideoEnd - tVideo0) / 1000, seconds_after_first_standstill: standstill1 ? +(videoDuration - (standstill1.w - tVideo0) / 1000).toFixed(2) : null, seconds_after_run_end: endWall ? +(videoDuration - (endWall - tVideo0) / 1000).toFixed(2) : null, page_created_after_ms: tPage - tVideo0, scenario_started_at_s: (startRes.tStart - tVideo0) / 1000 },
  viewport: `CSS viewport ${Math.round(1920 / ZOOM)}x${Math.round(1080 / ZOOM)} at device scale ${ZOOM} (= browser zoom 75%), recorded at 1920x1080: at zoom 100% the observer pane is cut off at the bottom`,
  clock: { sim_to_wall_offset_ms: off, ticks: ticks.length, note: "event times are when the telemetry arrived here (what the DMI received); sim time t = k / 20 s" },
  measured: { summary: sum, k_safe_min: ksafe.length ? Math.min(...ksafe) : null, k_safe_max: ksafe.length ? Math.max(...ksafe) : null, replayed_events_dropped: dropped },
  notes: [],
  commands_over_ssh: cmds,
  events,
};
if (cfg.creepRule) {
  out.creep_after_first_standstill = !!creep;
  if (creep) out.notes.push(`After its first standstill (sim t ${standstill1.t} s, position ${standstill1.front.toFixed(1)} m) the train moved again (speed ${kmh(creep.v).toFixed(1)} km/h at sim t ${creep.t} s, ${creep.front.toFixed(1)} m), so the recording stops 5 s after that first standstill; the run itself was not allowed to finish.`);
  else out.notes.push("After its first standstill the train did not move again within the run; the recording stops 5 s after the end of the run as in the other takes.");
}
fs.writeFileSync(path.join(OUT, `${cfg.file}_events.json`), JSON.stringify(out, null, 2));
log("events:", path.join(OUT, `${cfg.file}_events.json`), `(${events.length} events)`);
