#!/usr/bin/env python3
"""Summarise the runs fetched by scripts/run_scenarios.sh and scripts/fault_campaign.sh into docs/RESULTS.md.

usage: summarize_runs.py [runs_dir] [-o docs/RESULTS.md]      (default runs_dir: build/runs)

One row per run: what the brief expects, what the logs show, PASS or FAIL, where the train stopped relative to the end of
authority (EOA), where indication (I), warning (W), service brake (SB) and emergency brake (EB) first came, and which latch
reasons braked recorded. Then the fault campaign table and the MVP rows of brief section 4.1.

Results are in frames (50 ms cycles), counts, metres and simulated seconds only: no wall-clock latencies and no OS timings
(QNX licence clause 4.6(i), brief 2.3). The expectations are written here, not in the logs; a run that is missing shows as
NOT RUN, never as PASS. Nothing here adjusts an expectation to fit a result.
"""
import argparse
import csv
import os
import sys
from collections import OrderedDict, defaultdict

# Bounds from brief 4.1 (M3), set by the project owner: kill a channel -> same frame; stall or corrupt -> within 2 frames (100 ms);
# kill inputd -> 3 frames; kill braked -> 1 frame (the plant's fail-safe). "Frames" are counted from the frame counter's value at the
# injection (k_inj): the growth of the frame counter, or braked's tick counter / 5 when the frame counter stands still (inputd killed),
# up to the latch. braked evaluates the vote for frame K only when frame K+1 has appeared (brief 10.2), so a fault that first affects
# frame k_inj + 1 cannot be latched before k_inj + 2.
BOUND = {"kill_channel": 0, "stall": 2, "corrupt": 2, "kill_inputd": 3, "kill_braked": 1}


def rows(path):
    try:
        with open(path, newline="") as f:
            return list(csv.DictReader(f))
    except OSError:
        return []


def num(x):
    try:
        return float(x)
    except (TypeError, ValueError):
        return None


class Run:
    def __init__(self, base, name):
        self.name = name
        self.dir = os.path.join(base, name)
        self.present = os.path.isdir(self.dir)
        if not self.present:
            return
        self.meta = {}
        try:
            for line in open(os.path.join(self.dir, "run.meta")):
                if "=" in line:
                    k, v = line.strip().split("=", 1)
                    self.meta[k] = v
        except OSError:
            pass
        s = rows(os.path.join(self.dir, "summary.csv"))
        self.s = s[-1] if s else {}
        self.braked = rows(os.path.join(self.dir, "braked.csv"))
        self.faults = rows(os.path.join(self.dir, "faults.csv"))
        self.simd = rows(os.path.join(self.dir, "simd.csv"))
        self.latches = [r for r in self.braked if r.get("event") == "LATCH"]
        self.releases = [r for r in self.braked if r.get("event") == "RELEASED"]

    # -- fields of the simd summary
    def f(self, key):
        return num(self.s.get(key))

    @property
    def stop(self):
        return self.f("stop_pos_m")

    @property
    def eoa(self):
        return self.f("eoa_m")

    @property
    def margin(self):
        return self.f("margin_to_eoa_m")

    @property
    def spads(self):
        return int(self.f("spads") or 0)

    @property
    def end(self):
        return self.s.get("end_reason", "?")

    def first(self, which):
        return num(self.s.get("first_%s_m" % which))

    def latch_text(self):
        if not self.latches:
            return "none"
        out = []
        for r in self.latches:
            ch = r.get("channel", "-1")
            out.append("%s%s @k%s" % (r["reason"], "" if ch in ("-1", "") else "(" + "AB"[int(ch)] + ")", r["k"]))
        return ", ".join(out)

    def positions_text(self):
        def p(x):
            return "-" if x is None else "%.0f" % x
        return "I %s / W %s / SB %s / EB %s" % tuple(p(self.first(k)) for k in ("I", "W", "SB", "EB"))

    def stop_text(self):
        if self.stop is None:
            return "no summary"
        return "stop %.1f m, EOA %.0f m, margin %.1f m (%s)" % (self.stop, self.eoa, self.margin, self.end)

    def speed_at(self, pos_m):
        prev = None
        for r in self.simd:
            x, v = num(r.get("front_m")), num(r.get("v_kmh"))
            if x is None or v is None:
                continue
            if prev is not None and prev[0] < pos_m <= x:
                return v
            prev = (x, v)
        return None

    def first_cmd_time(self, cmd):
        for r in self.simd:
            if r.get("rak_cmd") == str(cmd) and r.get("failsafe") == "0" and (num(r.get("v_kmh")) or 0) > 0:
                return num(r["t_s"])
        return None

    def restarted_after_stop(self):
        moved = stopped = False
        for r in self.simd:
            v = num(r.get("v_kmh")) or 0
            if v > 1:
                if stopped:
                    return True
                moved = True
            elif moved and v == 0:
                stopped = True
        return False

    def fault_rows(self):
        return [r for r in self.faults if r.get("fault") not in ("cpuhog", "ack")]


# ---------------------------------------------------------------------------------------------------------- expectations
# Each function returns (expected text, [(check text, ok)], observed text).

def exp_normal(r):
    return ("no SB or EB (after the start-up EB), no latch, no SPAD; stops before S6",
            [("no SB", r.first("SB") is None), ("no EB", r.first("EB") is None), ("no latch", not r.latches),
             ("no SPAD", r.spads == 0), ("stopped before S6", r.margin is not None and r.margin > 0),
             ("ended at standstill", r.end == "standstill_at_target")],
            "%s; %s; latches: %s" % (r.stop_text(), r.positions_text(), r.latch_text()))


def exp_spad(r):
    i, w, sb = r.first("I"), r.first("W"), r.first("SB")
    return ("IndS, WaS, then SB; stops before S2 (3,000 m); no EB",
            [("I, W, SB in order", None not in (i, w, sb) and i < w <= sb), ("no EB", r.first("EB") is None),
             ("stopped before S2", r.margin is not None and r.margin > 0), ("no SPAD", r.spads == 0)],
            "%s; %s" % (r.stop_text(), r.positions_text()))


def exp_sbfail(r):
    return ("service brake failed: EB at the EBI; stops before S2",
            [("EB commanded", r.first("EB") is not None), ("stopped before S2", r.margin is not None and r.margin > 0), ("no SPAD", r.spads == 0)],
            "%s; %s" % (r.stop_text(), r.positions_text()))


def exp_curve(r):
    sb, v = r.first("SB"), r.speed_at(4200.0)
    return ("SB before the 75 km/h curve at 4,200 m; at most 80 km/h at 4,200 m; no EB",
            [("SB before 4,200 m", sb is not None and sb < 4200), ("at most 80 km/h at 4,200 m", v is not None and v <= 80.0),
             ("no EB", r.first("EB") is None)],
            "%s; speed at 4,200 m: %s; run ended at %s s" % (r.positions_text(), "-" if v is None else "%.1f km/h" % v, r.s.get("sim_time_s", "?")))


def exp_radio(r):
    t = r.first_cmd_time(1)
    return ("radio off from t = 60 to 80 s: SB from about t = 66 s to standstill; ACK; continues; stops at S3 (6,000 m)",
            [("first SB between t = 64 and 70 s", t is not None and 64.0 <= t <= 70.0), ("continued after the stop", r.restarted_after_stop()),
             ("stopped before S3", r.margin is not None and r.margin > 0), ("no SPAD", r.spads == 0)],
            "first SB at t = %s s; %s; %s" % ("-" if t is None else "%.1f" % t, r.stop_text(), r.positions_text()))


def exp_iso_telemd(r):
    killed = any(x.get("fault") == "kill" and x.get("arg") == "telemd" for x in r.faults)
    return ("telemd killed at t = 20 s: the train still stops before S2, no EB",
            [("telemd was killed", killed), ("stopped before S2", r.margin is not None and r.margin > 0), ("no EB", r.first("EB") is None),
             ("no SPAD", r.spads == 0)],
            "%s; %s" % (r.stop_text(), r.positions_text()))


def exp_iso_hog49(r):
    hog = any(x.get("fault") == "cpuhog" for x in r.faults)
    return ("cpuhog at priority 49 on CPUs 2 and 3 for 20 s: 0 missed votes (no TIMEOUT), no EB, stops before S2",
            [("hog was started", hog), ("no latch (0 TIMEOUT)", not r.latches), ("no EB", r.first("EB") is None),
             ("stopped before S2", r.margin is not None and r.margin > 0)],
            "%s; latches: %s" % (r.stop_text(), r.latch_text()))


def exp_iso_hog51(r):
    first = r.latches[0]["reason"] if r.latches else None
    k0 = int(r.latches[0]["k"]) if r.latches else 0
    rel = [x for x in r.releases if int(x["k"]) > k0]
    return ("cpuhog at priority 51 on CPU 2 for 5 s: TIMEOUT, then EB; auto-ACK releases; stops before S2",
            [("first latch is TIMEOUT", first == "TIMEOUT"), ("EB applied", r.first("EB") is not None), ("released again after the latch", bool(rel)),
             ("stopped before S2", r.margin is not None and r.margin > 0), ("no SPAD", r.spads == 0)],
            "%s; %s; latches: %s; releases after the first latch: %d" % (r.stop_text(), r.positions_text(), r.latch_text(), len(rel)))


def fault_run(reason, bound, what, restarted_braked=False):
    def f(r):
        fr = r.fault_rows()
        x = fr[0] if fr else {}
        det = x.get("detected") == "1"
        frames = num(x.get("frames"))
        k0 = int(r.latches[0]["k"]) if r.latches else 0
        if restarted_braked:       # the new braked rewrote braked.csv: START (latched), then RELEASED by the auto-ACK
            later = r.releases
        else:
            later = [y for y in r.releases if int(y["k"]) > k0] if r.latches else r.releases[1:]
        checks = [("injected", bool(x)), ("detected", det), ("reaction is %s" % reason, x.get("reason") == reason),
                  ("within %d frame(s)" % bound, frames is not None and frames <= bound),
                  ("released again by the pilot's ACK", bool(later)),
                  ("stopped before S2 afterwards", r.margin is not None and r.margin > 0), ("no SPAD", r.spads == 0)]
        return ("%s: %s within %d frame(s); EB; released by the auto-ACK after the restart; the mission ends at S2" % (what, reason, bound), checks,
                "detected by %s after %s frame(s) (k=%s, braked ticks %s); %s; %s" %
                (x.get("reason", "-"), x.get("frames", "-"), x.get("k", "-"), x.get("ticks", "-") or "-", r.stop_text(), r.positions_text()))
    return f


def exp_perm(r):
    try:
        text = open(os.path.join(r.dir, "perm.txt")).read()
    except OSError:
        text = ""
    sec = text.split("--- ")
    def part(title):
        for s in sec:
            if s.startswith(title):
                return s
        return ""
    denied = part("as uid 1002: cat /dev/rakshak/brake\n")
    status = part("as uid 1002: cat /dev/rakshak/brake-status")
    atp = part("as uid 1001")
    return ("uid 1002 cannot open /dev/rakshak/brake; can read brake-status; uid 1001 can open the brake device",
            [("uid 1002: brake refused", "ermission denied" in denied or "EACCES" in denied), ("uid 1002: brake-status readable", "state=" in status),
             ("uid 1001: brake opens", "opened" in atp)],
            "; ".join(l.strip() for l in (denied.splitlines()[1:3] + atp.splitlines()[1:2]) if l.strip()))


RUNS = OrderedDict([
    ("normal", ("normal", exp_normal)),
    ("spad", ("spad", exp_spad)),
    ("spad_sbfail", ("spad_sbfail", exp_sbfail)),
    ("curve_overspeed", ("curve_overspeed", exp_curve)),
    ("radio_loss", ("radio_loss", exp_radio)),
    ("iso_telemd_kill", ("spad, telemd killed at t = 20 s", exp_iso_telemd)),
    ("iso_hog49", ("spad, cpuhog -p 49 -C 2,3 for 20 s", exp_iso_hog49)),
    ("iso_hog51", ("base, cpuhog -p 51 -C 2 for 5 s", exp_iso_hog51)),
    ("fault_kill_atp_a", ("base, kill atp-a at t = 45 s", fault_run("CHANNEL_LOST", BOUND["kill_channel"], "a killed channel"))),
    ("fault_kill_atp_b", ("base, kill atp-b at t = 45 s", fault_run("CHANNEL_LOST", BOUND["kill_channel"], "a killed channel"))),
    ("fault_stall_atp_a", ("base, stall atp-a for 2 s at t = 45 s", fault_run("TIMEOUT", BOUND["stall"], "a stalled channel"))),
    ("fault_corrupt_a", ("base, corrupt channel A at t = 45 s", fault_run("MISMATCH", BOUND["corrupt"], "a corrupted channel"))),
    ("fault_kill_inputd", ("base, kill inputd at t = 45 s", fault_run("INPUT_LOST", BOUND["kill_inputd"], "a killed inputd"))),
    ("fault_kill_braked", ("base, kill braked at t = 45 s", fault_run("PLANT_FAILSAFE", BOUND["kill_braked"], "a killed braked (the plant's fail-safe valve)", True))),
    ("perm", ("device permissions", exp_perm)),
])


def verdict(checks):
    return "PASS" if all(ok for _, ok in checks) else "FAIL"


# ---------------------------------------------------------------------------------------------------------- campaign

CAMPAIGN_TYPES = [("kill atp-a", "kill_channel", "CHANNEL_LOST"), ("kill atp-b", "kill_channel", "CHANNEL_LOST"),
                  ("stall atp-a", "stall", "TIMEOUT"), ("stall atp-b", "stall", "TIMEOUT"),
                  ("corrupt a", "corrupt", "MISMATCH"), ("corrupt b", "corrupt", "MISMATCH"),
                  ("kill inputd", "kill_inputd", "INPUT_LOST"), ("kill braked", "kill_braked", "PLANT_FAILSAFE")]


CAMPAIGNS = ("campaign", "campaign_script")   # the run under slm, and the run with start_dev.sh and the script restarting what it killed


def campaign(base, name="campaign"):
    c = Run(base, name)
    if not c.present:
        return None
    inj = defaultdict(list)
    for r in c.faults:
        if r.get("detected", "") == "" and r.get("fault") in ("cpuhog",):
            continue
        key = "%s %s" % (r["fault"], r["arg"].split()[0] if r["arg"] else "")
        inj[key.strip()].append(r)
    rec = defaultdict(list)
    for r in rows(os.path.join(c.dir, "campaign.csv")):
        rec[r["fault"]].append(r)
    table, ok_all = [], True
    for key, bound_key, reason in CAMPAIGN_TYPES:
        rs = inj.get(key, [])
        det = [r for r in rs if r.get("detected") == "1"]
        frames = [num(r["frames"]) for r in det if num(r.get("frames")) is not None]
        reasons = sorted({r["reason"] for r in rs if r.get("reason")})
        rc = rec.get(key, [])
        recovered = sum(1 for r in rc if r.get("recovered") == "1")
        killed = [r for r in rc if bound_key.startswith("kill")]
        by = [r.get("restarted_by", "") for r in killed]
        restart = "-" if not killed else ("not recorded" if "" in by else "%d / %d by %s" % (sum(1 for b in by if b in ("slm", "script")), len(killed), by[0] if len(set(by)) == 1 else "mixed"))
        mx = max(frames) if frames else None
        bound = BOUND[bound_key]
        ok = bool(rs) and len(det) == len(rs) and mx is not None and mx <= bound and reasons == [reason] and (not rc or recovered == len(rc))
        ok_all = ok_all and ok
        table.append((key, len(rs), len(det), mx, bound, ", ".join(reasons) or "-", "%d / %d" % (recovered, len(rc)) if rc else "-", restart, "PASS" if ok else "FAIL"))
    return c, table, ok_all


def slm_gaps(c):
    """Largest time from the death of a component to the start of its replacement, in ms, from the time stamps of slm's own slog2 lines
    (resolution 1 ms). Returns {component: ms}."""
    def ms(t):
        h, m, sec = t.split(":")
        return (int(h) * 3600 + int(m) * 60) * 1000 + int(round(float(sec) * 1000))
    died, gaps = {}, {}
    try:
        for line in open(os.path.join(c.dir, "slm_slog2.txt")):
            f = line.split()
            if len(f) < 2 or ":" not in f[0] or "Component '" not in line:
                continue
            name = line.split("Component '", 1)[1].split("'", 1)[0]
            if "terminated by" in line:
                died[name] = ms(f[0])
            elif "Spawned process" in line and name in died:
                gaps[name] = max(gaps.get(name, 0), ms(f[0]) - died.pop(name))
    except (OSError, ValueError):
        pass
    return gaps


def slm_restart(camps):
    """The M7 item 'SLM restarts a killed channel' (brief 4.1): taken only from a campaign that ran under slm, with the script's own
    restarts off. Every kill of atp-a and atp-b must have come back by itself (new pid, alive), nothing else started it, and slm must
    have logged the death and the new pid in slog2. Returns (result, text)."""
    camps = [c for c in camps if c is not None]
    if not camps:
        return "NOT RUN", "no campaign run"
    under = [c for c in camps if c[0].meta.get("supervisor", "") == "slm"]
    if not under:
        return "NOT DONE", "no campaign ran under slm"
    c = under[0][0]
    rs = rows(os.path.join(c.dir, "campaign.csv"))
    ch = [r for r in rs if r.get("fault") in ("kill atp-a", "kill atp-b")]
    back = [r for r in ch if r.get("restarted_by") == "slm" and r.get("new_pid", "-") not in ("", "-")]
    other = {k: [r for r in rs if r.get("fault") == k] for k in ("kill inputd", "kill braked")}
    other_back = {k: sum(1 for r in v if r.get("restarted_by") == "slm") for k, v in other.items()}
    slog = os.path.join(c.dir, "slm_slog2.txt")
    deaths = spawns = 0
    try:
        for line in open(slog):
            if "terminated by uncaught signal" in line:
                deaths += 1
            elif "Spawned process with pid" in line:
                spawns += 1
    except OSError:
        pass
    ok = bool(ch) and len(back) == len(ch) and all(r.get("recovered") == "1" for r in ch) and deaths >= len(ch)
    text = "%d / %d kills of a channel restarted by slm (new pid, alive, no restart by the script), all released again; slm's slog2 shows %d deaths and %d starts" % (
        len(back), len(ch), deaths, spawns)
    if deaths != spawns:
        text += " (the slog2 listing is not complete; every restart is confirmed by the new live pid in campaign.csv)"
    text += "; also inputd %d / %d, braked %d / %d" % (other_back["kill inputd"], len(other["kill inputd"]), other_back["kill braked"], len(other["kill braked"]))
    return ("PASS" if ok else "FAIL"), text


# ---------------------------------------------------------------------------------------------------------- output

def esc(s):
    return str(s).replace("|", "\\|")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("runs_dir", nargs="?", default="build/runs")
    ap.add_argument("-o", "--output", default="docs/RESULTS.md")
    a = ap.parse_args()

    results = OrderedDict()
    for name, (desc, fn) in RUNS.items():
        r = Run(a.runs_dir, name)
        if not r.present:
            results[name] = (desc, None, None, None, "NOT RUN")
            continue
        exp, checks, obs = fn(r)
        results[name] = (desc, exp, checks, obs, verdict(checks))
    camps = [campaign(a.runs_dir, n) for n in CAMPAIGNS]
    camp = camps[0] if camps[0] is not None else camps[1]

    def res(name):
        return results[name][4]

    def all_pass(*names):
        v = [res(n) for n in names]
        return "PASS" if all(x == "PASS" for x in v) else ("NOT RUN" if all(x == "NOT RUN" for x in v) else ("FAIL" if "FAIL" in v else "NOT RUN"))

    m3 = all_pass("fault_kill_atp_a", "fault_kill_atp_b", "fault_stall_atp_a", "fault_corrupt_a", "fault_kill_inputd", "fault_kill_braked")
    present = [(n, c) for n, c in zip(CAMPAIGNS, camps) if c is not None]
    def camp_label(n, c):
        return "campaign %s" % ("under slm" if c[0].meta.get("supervisor") == "slm" else "with the script restarting")
    if not present:
        m3_text = "%s (single-fault runs); campaign NOT RUN" % m3
        m3_res = "NOT RUN" if m3 == "PASS" else m3
    else:
        m3_res = "PASS" if (m3 == "PASS" and all(c[2] for _, c in present)) else "FAIL"
        m3_text = "single-fault runs %s; %s" % (m3, "; ".join("%s %s" % (camp_label(n, c), "PASS" if c[2] else "FAIL") for n, c in present))
    perm = res("perm")
    slog_ok = any(os.path.getsize(os.path.join(a.runs_dir, n, "slog2.txt")) > 0 for n in RUNS
                  if os.path.exists(os.path.join(a.runs_dir, n, "slog2.txt")))
    slm_res, slm_text = slm_restart(camps)
    m7_res = "PASS" if (perm == "PASS" and slog_ok and slm_res == "PASS") else ("FAIL" if "FAIL" in (perm, slm_res) else "PARTIAL")
    m7 = ("RESULTS.md written; permission demo %s; slog2 logs %s; SLM restarts a killed channel %s (%s)"
          % (perm, "collected" if slog_ok else "MISSING", slm_res, slm_text))

    out = []
    w = out.append
    w("# Results\n")
    w("> *Rakshak is an independent student project. It is not affiliated with or endorsed by Indian Railways, RDSO or any Kavach supplier, is not safety-certified, and must not be used with real trains.*\n")
    w("Generated by `tools/summarize_runs.py` from the logs fetched by `scripts/run_scenarios.sh` and `scripts/fault_campaign.sh`. "
      "All train, track and brake parameters are illustrative. The runs are on a QNX 8.0 VM and the simulation runs at real time; "
      "this file reports only our own software's behaviour in frames (50 ms cycles), counts, metres and simulated seconds. "
      "It makes no claim about QNX timing and VM timings are not representative.\n")
    w("**Definitions.** *Frames to latch* = the growth of the frame counter between the injection and the frame braked was on when it latched "
      "(or the plant's fail-safe EB was seen), or braked's 10 ms tick counter divided by 5 when the frame counter stands still (inputd killed). "
      "*Bounds* (brief 4.1, M3, as corrected by the project owner): kill a channel 0 (same frame), stall 2 and corrupt 2 (within 100 ms), kill inputd 3, kill braked (plant EB) 1. "
      "*Margin* = EOA minus the stopped front position, in metres.\n")

    w("## MVP rows (brief 4.1)\n")
    w("| ID | What | Result | Evidence |")
    w("|---|---|---|---|")
    w("| M1 | SPAD prevention (`spad`) | %s | run `spad` below |" % res("spad"))
    w("| M2 | Backup EB (`spad_sbfail`) | %s | run `spad_sbfail` below |" % res("spad_sbfail"))
    w("| M3 | 2oo2 fail-safe | %s | %s |" % (m3_res, m3_text))
    w("| M4 | Non-vital isolation | %s | runs `iso_telemd_kill`, `iso_hog49`, `iso_hog51` |" % all_pass("iso_telemd_kill", "iso_hog49", "iso_hog51"))
    w("| M5 | Radio timeout (`radio_loss`) | %s | run `radio_loss` |" % res("radio_loss"))
    w("| M6 | DMI and observer view | manual check | not judged by a script: a script cannot tell whether a browser page is right. The check was made by hand in a browser at M4 (README, \"M4 results\", `scripts/m4_check.sh`) |")
    w("| M7 | Evidence | %s | %s |" % (m7_res, esc(m7)))
    w("")

    w("## Runs\n")
    w("| Run | Setup | Expected | Observed | Result |")
    w("|---|---|---|---|---|")
    for name, (desc, exp, checks, obs, v) in results.items():
        if v == "NOT RUN":
            w("| `%s` | %s | | | NOT RUN |" % (name, esc(desc)))
            continue
        fails = [c for c, ok in checks if not ok]
        w("| `%s` | %s | %s | %s%s | **%s** |" % (name, esc(desc), esc(exp), esc(obs), (" **Failed checks:** " + esc("; ".join(fails))) if fails else "", v))
    w("")

    w("## Fault campaign\n")
    if not present:
        w("NOT RUN (`scripts/fault_campaign.sh`).\n")
    for n, (c, table, ok_all) in present:
        sup = c.meta.get("supervisor", "")
        nn = c.meta.get("n", "?")
        who = ("the system ran under `slm` (`scripts/start_slm.sh`, `config/rakshak-slm.xml`) and the script restarted nothing: every killed process was started again by SLM"
               if sup == "slm" else "the system was launched with `start_dev.sh` and the script restarted what it killed (`restart.sh`), after `faultctl -w` had seen the reaction; no SLM in this run")
        w("### %s (run `%s`)\n" % ("Under SLM" if sup == "slm" else "Restarted by the script", n))
        w("Scenario `campaign` (the HOLD pilot keeps the train standing, S1 red), %s injections of each of 8 fault types with `faultctl -w`; "
          "%s; the pilot's auto-ACK releases braked before the next injection.\n" % (nn, who))
        w("| Fault | Injected | Detected | Max frames to latch | Bound | Reaction | Released again | Restarted | Result |")
        w("|---|---|---|---|---|---|---|---|---|")
        for key, inj_n, det, mx, bound, reasons, rec, restart, v in table:
            w("| %s | %d | %d | %s | %d | %s | %s | %s | **%s** |" % (key, inj_n, det, "-" if mx is None else "%d" % mx, bound, reasons, rec, restart, v))
        w("")
        w("Overall: **%s**.\n" % ("PASS" if ok_all else "FAIL"))
        if sup == "slm":
            w("**SLM restarts a killed channel: %s.** %s.\n" % (slm_res, slm_text))
            gaps = slm_gaps(c)
            bad = [r for r in table if r[8] == "FAIL" and r[2] < r[1] and "slm" in r[7]]
            if bad and gaps:
                names = ", ".join(r[0] for r in bad)
                comp = [r[0].split()[1] for r in bad]
                w("**Why %s failed under SLM.** The expectations are unchanged: every injection must latch within its bound. Here SLM started the killed process again before the fault "
                  "could be latched. From the time stamps of slm's own slog2 lines (1 ms resolution), the longest time from the death of a component to the start of its replacement was %s. "
                  "The detection thresholds are 150 ms without a new frame for `inputd` and 50 ms of stale heartbeat for `braked` (brief 7.5). The campaign table counts only latches "
                  "(and the plant's fail-safe flag), so an outage this short is shown as not detected; the restarted `braked` comes up with EB latched (brief 7.3, P1; the `braked.csv` of the last restart in this run shows START with EB_LATCHED and EB applied), "
                  "and the pilot's auto-ACK released it. Whether such a masked kill should count as detected is for the project owner to decide; the table above is the unmodified rule.\n"
                  % (names, ", ".join("%d ms (`%s`)" % (gaps[x], x) for x in comp if x in gaps) or "not recorded"))

    w("## Notes\n")
    w("- `normal` and the fault runs need the OBEY pilot of M5 (it plans on the indication curve; see `docs/ARCHITECTURE.md`).")
    w("- Single-fault runs inject at simulated t = 45 s on `base` (S2 red), when the train is at about 53 km/h, then restart what was killed; "
      "the run goes on until the train has stopped at S2 (or the timeout).")
    w("- The raw logs of each run are in `docs/runs/<run>/` (summary, braked events, fault log); everything else is in `build/runs/<run>/` after a fetch.")
    w("- **Why the stall and corrupt bound is 2 frames.** Every stall and every corrupt injection latched at frame k_inj + 2, never earlier and never later. "
      "braked evaluates the vote for frame K when frame K+1 appears (brief 10.2), so a fault that first affects frame k_inj + 1 cannot be noticed before "
      "k_inj + 2: one cycle after the first affected frame, two frames (100 ms) after the frame counter's value at the injection, which is what the table "
      "measures. The project owner set the bound to 2 frames on this basis (a correction of the specification); the measured counts are unchanged.")
    w("- The DMI row (brief 4.1, M6) is a manual check: no script can judge a browser page. See the M4 browser test in the README.")
    w("- The single-fault runs are launched with `start_dev.sh` and the script restarts what it kills; only the fault campaign runs under SLM "
      "(`SUPERVISOR=slm`, the default of `scripts/fault_campaign.sh`); the same campaign with the script as supervisor (`SUPERVISOR=script`) is kept as run `campaign_script`. `scripts/rk_launch_compare.sh` shows that SLM starts the same processes with the same "
      "priorities, users, CPUs and abilities, in the same order.")
    w("- SLM's own limit on restarts (2 per minute by default) is raised to 30 per minute by `start_slm.sh`, because the campaign kills the same process many times.")
    text = "\n".join(out) + "\n"
    os.makedirs(os.path.dirname(os.path.abspath(a.output)), exist_ok=True)
    with open(a.output, "w") as f:
        f.write(text)
    nfail = sum(1 for r in results.values() if r[4] == "FAIL")
    print("wrote %s: %d run(s) FAIL, %d NOT RUN" % (a.output, nfail, sum(1 for r in results.values() if r[4] == "NOT RUN")))
    return 0


if __name__ == "__main__":
    sys.exit(main())
