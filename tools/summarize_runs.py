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

# Bounds from brief 4.1 (M3), set by the project owner: kill a channel -> at most 1 frame (N5, owner decision; was 0, see the note in RESULTS.md); stall or corrupt -> within 2 frames (100 ms);
# kill inputd -> 3 frames; kill braked -> 1 frame (the plant's fail-safe). "Frames" are counted from the frame counter's value at the
# injection (k_inj): the growth of the frame counter, or braked's tick counter / 5 when the frame counter stands still (inputd killed),
# up to the latch. braked evaluates the vote for frame K only when frame K+1 has appeared (brief 10.2), so a fault that first affects
# frame k_inj + 1 cannot be latched before k_inj + 2.
BOUND = {"kill_channel": 1, "stall": 2, "corrupt": 2, "kill_inputd": 3, "kill_braked": 1}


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
        self.simd = rows(os.path.join(self.dir, "simd.csv")) or rows(os.path.join(self.dir, "simd-1hz.csv"))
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

    def atp(self):
        """Channel A's per-frame log (atp-a.csv): mode, command, reason bits and v_est in km/h."""
        out = []
        for x in rows(os.path.join(self.dir, "atp-a.csv")) or rows(os.path.join(self.dir, "atp-a-changes.csv")):   # N2 runs keep only the rows where something changes
            try:
                out.append({"k": int(x["k"]), "mode": int(x["mode"]), "cmd": int(x["cmd"]), "reasons": int(x["reasons"], 16),
                            "v": float(x["v_est_kmh"]), "pos": float(x["pos_est_m"]), "ksafe": num(x.get("k_safe"))})
            except (KeyError, ValueError, TypeError):
                continue
        return out

    def first_standstill_m(self):
        """Front position where the train first stood still after having moved (simd.csv)."""
        moved = False
        for r in self.simd:
            v = num(r.get("v_kmh"))
            if v is None:
                continue
            if v > 0:
                moved = True
            elif moved:
                return num(r.get("front_m"))
        return None

    def peer_rear_m(self):
        """Train B's rear, as trackd put it into the radio (last row of trackd.csv; -1 = no train B)."""
        t = rows(os.path.join(self.dir, "trackd.csv"))
        v = num(t[-1].get("B_rear_m")) if t else None
        return v if v is not None and v >= 0 else None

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


def exp_rear_end(r):
    """N1 (brief 4.2, 9.6, 9.8, 11.5). Bits of the reasons: OVERSPEED 0x2, TARGET_PEER 0x10. Modes: ON_SIGHT 4. Commands: SB 1, EB 2."""
    a = r.atp()
    stop1 = r.first_standstill_m()
    os_rows = [x for x in a if x["mode"] == 4]
    first_os = os_rows[0] if os_rows else None
    ov_sb = [x for x in os_rows if x["cmd"] == 1 and x["reasons"] & 0x2]
    v_sb = ov_sb[0]["v"] if ov_sb else None
    rel = [(p, c) for p, c in zip(os_rows, os_rows[1:]) if p["cmd"] == 1 and p["reasons"] & 0x2 and c["cmd"] == 0]
    rel_v = [c["v"] for _, c in rel]
    peer_sb = [i for i, x in enumerate(a) if x["mode"] == 4 and x["cmd"] == 1 and x["reasons"] & 0x10]
    held = bool(peer_sb)
    still = None
    if peer_sb:
        for i in range(peer_sb[0], len(a)):
            if a[i]["v"] == 0.0:
                still = i
                break
            if a[i]["cmd"] == 0:
                held = False
        held = held and still is not None
    b_rear = r.peer_rear_m()
    gap = None if b_rear is None or r.stop is None else b_rear - r.stop
    checks = [
        ("stopped before S3 (6,000 m) first", stop1 is not None and stop1 < 6000.0),
        ("OVERRIDE gave ON_SIGHT, entered at standstill", first_os is not None and first_os["v"] < 1.0),
        ("overspeed SB above 20.5 km/h in ON_SIGHT, no EB band reached", v_sb is not None and 20.49 <= v_sb < 22.5),
        ("overspeed SB released at 15 km/h or less", bool(rel_v) and all(v <= 15.005 for v in rel_v)),
        ("TARGET_PEER SB, held until standstill", held),
        ("no EB", r.first("EB") is None and not r.latches),
        ("stopped before the peer EOA (6,230 m)", r.margin is not None and r.margin > 0),
        ("gap to B's rear above 20 m", gap is not None and gap > 20.0),
        ("no SPAD", r.spads == 0),
        ("ended at standstill behind B", r.end == "standstill_at_target"),
    ]
    return ("stops at S3 (UNKNOWN); OVERRIDE after 5 s gives ON_SIGHT; overspeed SB above 20.5 km/h; stops before 6,230 m behind train B (rear 6,300 m): no SPAD, no collision, gap above 20 m",
            checks,
            "first stop %s m; first overspeed SB at %s km/h, released at %s km/h; %s; gap to B's rear %s m; %s" %
            ("-" if stop1 is None else "%.1f" % stop1, "-" if v_sb is None else "%.2f" % v_sb, "-" if not rel_v else "%.2f" % rel_v[0], r.stop_text(),
             "-" if gap is None else "%.1f" % gap, r.positions_text()))


# ---- N2: the adhesion advisor, run with advisord stopped and running (brief 4.2 N2, 11.5 adhesion_ai) ----
# The model (tools/curves_ref.py, 110 km/h, f_adh 0.75): K 0.9 stops 24 m past the signal, K 0.7 stops 46 m short; with the service brake
# failed 67 m past against 120 m short. The brief expects the "off" run to stop past S2 and the "on" run before it. The "off" runs are only
# recorded here: whatever they do is reported, none of their checks depends on an overrun happening. Only the "on" runs have to stop before S2.
MODEL_REF = {"adhesion_ai": ("+24", "-46"), "adhesion_ai_sbfail": ("+67", "-120")}


def adh_facts(r):
    a = r.atp()
    ks = [x["ksafe"] for x in a if x.get("ksafe") is not None]
    sb = next((x for x in a if x["cmd"] == 1), None)
    adv = rows(os.path.join(r.dir, "advisord.csv"))
    slides = None
    if r.simd:
        slides = num(r.simd[-1].get("slides"))
    return {"kmin": min(ks) if ks else None, "kmax": max(ks) if ks else None, "k_at_sb": sb["ksafe"] if sb else None,
            "n_adv": len(adv), "p_last": num(adv[-1]["p"]) if adv else None, "slides": slides}


def over_eoa(r):
    return None if r.margin is None else -r.margin   # positive: past the EOA


def exp_adhesion(variant, sibling):
    on = variant.endswith("_on")
    def f(r):
        b = adh_facts(r)
        o = over_eoa(r)
        sib = Run(os.path.dirname(r.dir), sibling)
        sbf = adh_facts(sib) if sib.present else None
        checks = [("ended at standstill", r.end == "standstill_at_target"), ("wheel slides happened whenever the EB was used (at f_adh 0.75 only the EB slides: its demand is above the limit, the SB's is not)", r.first("EB") is None or (b["slides"] or 0) > 0), ("no SPAD", r.spads == 0)]
        sbfail = "sbfail" in variant
        if on:
            checks += [("advisord published advice", b["n_adv"] > 5),
                       ("the advisor lowered K_safe, within [0.5, 0.9]", b["kmin"] is not None and 0.5 <= b["kmin"] < 0.9 and b["kmax"] <= 0.9),
                       ("stopped before S2 (3,000 m)", r.margin is not None and r.margin > 0)]
            if sib.present and sbf:
                checks += [("stop not later than without the advisor", o is not None and over_eoa(sib) is not None and o <= over_eoa(sib) + 0.5),
                           ("first SB not later than without the advisor", r.first("SB") is not None and sib.first("SB") is not None and r.first("SB") <= sib.first("SB") + 0.5)]
            exp = "advisor running: K_safe %s 0.9 on rain; stops before S2%s" % ("below", " (service brake failed)" if sbfail else "")
        else:
            checks += [("advisord not running: no advice", b["n_adv"] == 0), ("K_safe stayed 0.9", b["kmin"] == 0.9 and b["kmax"] == 0.9)]
            exp = "advisor stopped: K_safe 0.9; the model expects a stop %s m past S2 (recorded, not asserted)" % MODEL_REF["adhesion_ai_sbfail" if sbfail else "adhesion_ai"][0]
        txt = "%s; K used %s to %s (at the first SB %s); slides %s%s; %s" % (
            r.stop_text(), "-" if b["kmin"] is None else "%.2f" % b["kmin"], "-" if b["kmax"] is None else "%.2f" % b["kmax"],
            "-" if b["k_at_sb"] is None else "%.2f" % b["k_at_sb"], "-" if b["slides"] is None else "%d" % b["slides"],
            "" if b["p_last"] is None else ", last p %.2f" % b["p_last"], r.positions_text())
        if not on and o is not None:
            txt += "; **the brief's expected overrun %s**" % ("did NOT happen: the stop is %.1f m short of S2" % -o if o < 0 else "happened: %.1f m past S2" % o)
        return exp, checks, txt
    return f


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


def exp_secpol(r):
    """N5: the same uid 1001 opens /dev/rakshak/brake as different security types (scripts/rk_secpol_demo.sh)."""
    try:
        text = open(os.path.join(r.dir, "secpol.txt")).read()
    except OSError:
        text = ""
    sec = text.split("--- ")
    def part(title):
        for s in sec:
            if s.startswith(title):
                return s
        return ""
    def refused(title):
        return "REFUSED errno=1 (" in part(title)
    def opened(title):
        return ": ok" in part(title)
    atp = "uid 1001 as atp_t"
    others = ["uid 1001 as sim_t", "uid 1001 as input_t", "uid 1001 as advisor_t", "uid 1001 without a type", "uid 0 without a type"]
    after = part("braked afterwards")
    n_atp = [l for l in after.splitlines() if l.startswith("atp processes running:")]
    types = part("types of the running processes")
    checks = [("uid 1001 as atp_t: the brake opens", opened(atp)),
              ("uid 1001 as sim_t, input_t, advisor_t, untyped, and uid 0 untyped: connect refused by the policy (EPERM)", all(refused(t) for t in others)),
              ("control: the same sim_t uid 1001 opens /dev/null", opened("uid 1001 as sim_t, control")),
              ("no connection for telem_t or sim_t: uid 1002 reading brake-status and uid 1001 opening the brake are refused as telem_t, brake-status as sim_t (telemd uses the shared memory)",
               refused("uid 1002 as telem_t") and refused("uid 1002 as sim_t") and refused("uid 1001 as telem_t")),
              ("file modes still apply as atp_t: uid 1002 is refused the brake (EACCES, 13) and can read brake-status",
               "REFUSED errno=13" in part("uid 1002 as atp_t") and "brake-status (read): ok" in part("uid 1002 as atp_t")),
              ("the real channels are typed atp_t (2), braked is braked_t, and braked is still RUN with nothing latched or failed safe (from its shared memory)",
               types.count("atp_t") == 2 and "braked_t" in types and "state=RUN" in after and "CHANNEL_LOST=0" in after and "BAD_VOTE=0" in after and bool(n_atp) and n_atp[0].endswith(" 2"))]
    got = [("%s: %s" % (t.replace("uid ", "uid "), "refused" if refused(t) else ("opens" if opened(t) else "?"))) for t in [atp] + others]
    lim = "telem_t uid 1001 brake: %s; telem_t uid 1002 brake-status: %s" % ("opens" if opened("uid 1001 as telem_t") else "refused", "reads" if opened("uid 1002 as telem_t") else "refused")
    return ("only atp_t may connect to braked_t's channel for votes: the same uid 1001 is refused as any other type (and as root), the real channels run as atp_t and keep voting",
            checks, "; ".join(got) + "; " + lim)


RUNS = OrderedDict([
    ("normal", ("normal", exp_normal)),
    ("spad", ("spad", exp_spad)),
    ("spad_sbfail", ("spad_sbfail", exp_sbfail)),
    ("curve_overspeed", ("curve_overspeed", exp_curve)),
    ("radio_loss", ("radio_loss", exp_radio)),
    ("rear_end", ("rear_end (N1)", exp_rear_end)),
    ("adhesion_ai_off", ("adhesion_ai (f_adh 0.75, rain), advisord stopped", exp_adhesion("ai_off", "adhesion_ai_on"))),
    ("adhesion_ai_on", ("adhesion_ai (f_adh 0.75, rain), advisord running", exp_adhesion("ai_on", "adhesion_ai_off"))),
    ("adhesion_ai_sbfail_off", ("adhesion_ai_sbfail (service brake failed), advisord stopped", exp_adhesion("sbfail_off", "adhesion_ai_sbfail_on"))),
    ("adhesion_ai_sbfail_on", ("adhesion_ai_sbfail (service brake failed), advisord running", exp_adhesion("sbfail_on", "adhesion_ai_sbfail_off"))),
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
    ("secpol", ("security policy (N5): who may connect to braked_t", exp_secpol)),
])


def verdict(checks):
    return "PASS" if all(ok for _, ok in checks) else "FAIL"


# ---------------------------------------------------------------------------------------------------------- campaign

CAMPAIGN_TYPES = [("kill atp-a", "kill_channel", "CHANNEL_LOST"), ("kill atp-b", "kill_channel", "CHANNEL_LOST"),
                  ("stall atp-a", "stall", "TIMEOUT"), ("stall atp-b", "stall", "TIMEOUT"),
                  ("corrupt a", "corrupt", "MISMATCH"), ("corrupt b", "corrupt", "MISMATCH"),
                  ("kill inputd", "kill_inputd", "INPUT_LOST"), ("kill braked", "kill_braked", "PLANT_FAILSAFE")]



# ------------------------------------------------------------------------------------------ masked kills (owner's rules)
# A kill of inputd or braked that SLM undoes within about 2 ms never reaches the thresholds of braked (150 ms without a new frame; 50 ms of stale heartbeat),
# so nothing is latched. The project owner's rule (spec correction, 12 Dec 2026) is then judged per injection from trace.csv (`faultctl trace`: braked's output
# and the frame ring, one line per frame):
#   kill inputd: PASS if braked latched INPUT_LOST within the bound, OR the frame sequence has no gap in k after the restart AND braked never evaluated a frame
#                without both votes (braked stayed in RUN, no latch counter moved: in RUN every evaluated frame either has two agreeing votes or latches).
#   kill braked: PASS if every new braked instance starts in EB_LATCHED (INIT) with EB applied, stays latched with EB applied, and goes to RUN only after a pilot
#                ACK (the cab ACK counter in the frames has gone up since before the kill). An instance that comes up in RUN is a BUG.
ST_RUN, CMD_EB = 1, 2
REASON_NAMES = {0: "-", 1: "INIT", 2: "MISMATCH", 3: "TIMEOUT", 4: "CHANNEL_LOST", 5: "INPUT_LOST", 6: "BAD_VOTE"}


def _i(r, k):
    v = num(r.get(k))
    return None if v is None else int(v)


def prove_inputd(tr, t_inj):
    """tr: the trace rows of one injection. Returns (ok, evidence dict)."""
    ev = {"frames": 0, "max_dk": 0, "crc_bad": 0, "non_run": 0, "cnt": "", "max_interval_ms": None, "resets": 0}
    if not tr:
        return False, dict(ev, why="no trace")
    ev["non_run"] = sum(1 for r in tr if _i(r, "state") != ST_RUN)
    ev["resets"] = sum(1 for r in tr if _i(r, "hb_reset") == 1)
    cnts = [_i(r, "cnt_total") for r in tr]
    ev["cnt"] = "%d, unchanged" % cnts[0] if len(set(cnts)) == 1 else "%d to %d (changed)" % (min(cnts), max(cnts))
    ev["crc_bad"] = sum(1 for r in tr if _i(r, "frame_crc_ok") != 1)
    seq = []   # (t, latest_k) at every change of latest_k
    for r in tr:
        k, t = _i(r, "latest_k"), num(r["mono_s"])
        if k and (not seq or k != seq[-1][1]):
            seq.append((t, k))
    steps = [b[1] - a[1] for a, b in zip(seq, seq[1:])]
    ev["frames"] = len(seq)
    ev["max_dk"] = max(steps) if steps else 0
    ev["min_dk"] = min(steps) if steps else 0
    after = [x for x in seq if x[0] > t_inj]
    ev["after"] = len(after)
    near = [(b[0] - a[0]) * 1000.0 for a, b in zip(seq, seq[1:]) if b[0] >= t_inj - 0.2 and a[0] <= t_inj + 1.0]
    ev["max_interval_ms"] = max(near) if near else None
    le = [_i(r, "last_eval_k") for r in tr]
    ev["eval_advanced"] = le[-1] > le[0]
    ok = (ev["frames"] >= 5 and ev["after"] >= 3 and ev["max_dk"] == 1 and ev["min_dk"] == 1 and ev["crc_bad"] == 0 and ev["non_run"] == 0
          and len(set(cnts)) == 1 and ev["resets"] == 0 and ev["eval_advanced"])
    return ok, ev


def prove_braked(tr, t_inj):
    """Returns (ok, evidence dict). One new braked instance per hb_reset line."""
    ev = {"instances": 0, "first": "", "bad_before_release": 0, "released": False, "ack": "", "frames": None, "bug_run": False}
    if not tr:
        return False, dict(ev, why="no trace")
    idx = [i for i, r in enumerate(tr) if _i(r, "hb_reset") == 1 and num(r["mono_s"]) >= t_inj - 0.05]
    ev["instances"] = len(idx)
    if not idx:
        return False, ev
    oks = []
    for n, i0 in enumerate(idx):
        end = idx[n + 1] if n + 1 < len(idx) else len(tr)
        r0 = tr[i0]
        base_ack = _i(tr[i0 - 1], "ack_seq") if i0 > 0 else 0
        first = "%s/%s/%s" % ("RUN" if _i(r0, "state") == ST_RUN else "EB_LATCHED", "EB" if _i(r0, "applied") == CMD_EB else "not EB", REASON_NAMES.get(_i(r0, "reason"), "?"))
        ev["first"] = first
        if _i(r0, "state") == ST_RUN:
            ev["bug_run"] = True
        rel = None
        bad = 0
        for r in tr[i0:end]:
            if _i(r, "state") == ST_RUN:
                rel = r
                break
            if _i(r, "applied") != CMD_EB:
                bad += 1
        ev["bad_before_release"] += bad
        ok = _i(r0, "state") != ST_RUN and _i(r0, "applied") == CMD_EB and _i(r0, "reason") == 1 and bad == 0 and rel is not None
        if rel is not None:
            ev["released"] = True
            ev["ack"] = "%d to %d" % (base_ack, _i(rel, "ack_seq"))
            ev["frames"] = _i(rel, "latest_k") - _i(r0, "latest_k")
            ok = ok and _i(rel, "ack_seq") > base_ack
        oks.append(ok)
    return all(oks), ev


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
    tr_rows = rows(os.path.join(c.dir, "trace.csv"))
    traces = defaultdict(list)
    for r in tr_rows:
        traces[r["label"]].append(r)
    table, ok_all, proof = [], True, {}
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
        note = ""
        if key in ("kill inputd", "kill braked") and any(k.startswith(key + ":") for k in traces):
            # the owner's rule, injection by injection: latched within the bound, or the safety property proved from the trace
            per, n_latched, n_masked = [], 0, 0
            for i, r in enumerate(rs, 1):
                tr = traces.get("%s:%d" % (key, i), [])
                t_inj = num(r.get("mono_s")) or 0.0
                latched = r.get("detected") == "1" and num(r.get("frames")) is not None and num(r["frames"]) <= bound and r.get("reason") == reason
                pok, ev = (prove_inputd if key == "kill inputd" else prove_braked)(tr, t_inj)
                per.append((i, latched, pok, ev))
                n_latched += 1 if latched else 0
                n_masked += 1 if (not latched and pok) else 0
            rec_ok = (not rc or recovered == len(rc))
            ok = bool(rs) and all(l or p for _, l, p, _ in per) and rec_ok
            if any(ev.get("bug_run") for *_, ev in per):
                ok = False
                note = "BUG: a restarted braked came up in RUN"
            elif ok and n_masked:
                note = "masked by SLM restart"
            proof[key] = (per, n_latched, n_masked)
        ok_all = ok_all and ok
        table.append((key, len(rs), len(det), mx, bound, ", ".join(reasons) or "-", "%d / %d" % (recovered, len(rc)) if rc else "-", restart, "PASS" if ok else "FAIL", note))
    return c, table, ok_all, proof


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
      "*Bounds* (brief 4.1, M3, as corrected by the project owner): kill a channel at most 1 frame (N5), stall 2 and corrupt 2 (within 100 ms), kill inputd 3, kill braked (plant EB) 1. "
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

    w("## Extension rows (brief 4.2)\n")
    w("| ID | What | Result | Evidence |")
    w("|---|---|---|---|")
    w("| N1 | Rear-end protection with a failed signal (`rear_end`) | %s | run `rear_end` below |" % res("rear_end"))
    n2 = all_pass("adhesion_ai_on", "adhesion_ai_off", "adhesion_ai_sbfail_on", "adhesion_ai_sbfail_off")
    w("| N2 | AI adhesion advisor (`adhesion_ai`): advisor stopped against running; the channels clamp its K_safe to [0.5, 0.9] | %s | runs `adhesion_ai_*` and the A/B table below; the clamp is proved by `test_atp` group 16 |" % n2)
    w("")

    ab = [(n, results[n]) for n in ("adhesion_ai_off", "adhesion_ai_on", "adhesion_ai_sbfail_off", "adhesion_ai_sbfail_on")]
    if any(v[4] != "NOT RUN" for _, v in ab):
        w("## Adhesion A/B (N2)\n")
        w("Scenario `adhesion_ai`: the `spad` approach to a red S2 (3,000 m) on slippery rail (adhesion factor 0.75 on the true brakes, rain), the inattentive pilot, run once with `advisord` "
          "not running and once with it running. The `sbfail` variant also has the service brake failed. The advisor is a logistic regression on synthetic data; the channels clamp its "
          "K_safe to [0.5, 0.9] and ignore it when it is older than 5 s. \"Stop vs EOA\": negative = short of the signal, positive = past it (the supervised location, SvL, is at +50 m). "
          "Nothing was tuned to make the \"off\" runs overrun; they are reported as they came out.\n")
        w("| Variant | Advisor | Stop vs EOA (m) | K_safe used (min to max; at the first SB) | First I / W / SB / EB (m) | Wheel-slide events | Last p | Result |")
        w("|---|---|---|---|---|---|---|---|")
        for n, (desc, exp, checks, obs, v) in ab:
            if v == "NOT RUN":
                w("| `%s` | | | | | | | NOT RUN |" % n)
                continue
            r = Run(a.runs_dir, n)
            fa = adh_facts(r)
            o = over_eoa(r)
            w("| %s | %s | %s | %s to %s; %s | %s | %s | %s | %s |" % ("service brake works" if "sbfail" not in n else "service brake failed", "running" if n.endswith("_on") else "stopped",
              "-" if o is None else "%+.1f" % o, "-" if fa["kmin"] is None else "%.2f" % fa["kmin"], "-" if fa["kmax"] is None else "%.2f" % fa["kmax"],
              "-" if fa["k_at_sb"] is None else "%.2f" % fa["k_at_sb"], r.positions_text().replace("I ", "").replace("/ W ", "/ ").replace("/ SB ", "/ ").replace("/ EB ", "/ "),
              "-" if fa["slides"] is None else "%d" % fa["slides"], "-" if fa["p_last"] is None else "%.2f" % fa["p_last"], "**%s**" % v))
        w("")
        w("For comparison, the reference model of `tools/curves_ref.py` (110 km/h on the flat, f_adh 0.75) gives: service brake works, K 0.9: %s m, K 0.7: %s m; service brake failed, K 0.9: %s m, K 0.7: %s m "
          "(brief 9.11). The simulated `adhesion_ai` train does not reach 110 km/h before S2 (about 97 km/h), so its numbers differ.\n" % (MODEL_REF["adhesion_ai"][0], MODEL_REF["adhesion_ai"][1], MODEL_REF["adhesion_ai_sbfail"][0], MODEL_REF["adhesion_ai_sbfail"][1]))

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
    for n, (c, table, ok_all, proof) in present:
        sup = c.meta.get("supervisor", "")
        nn = c.meta.get("n", "?")
        who = ("the system ran under `slm` (`scripts/start_slm.sh`, `config/rakshak-slm.xml`) and the script restarted nothing: every killed process was started again by SLM"
               if sup == "slm" else "the system was launched with `start_dev.sh` and the script restarted what it killed (`restart.sh`), after `faultctl -w` had seen the reaction; no SLM in this run")
        w("### %s (run `%s`)\n" % ("Under SLM" if sup == "slm" else "Restarted by the script", n))
        w("Scenario `campaign` (the HOLD pilot keeps the train standing, S1 red), %s injections of each of 8 fault types with `faultctl -w`; "
          "%s; the pilot's auto-ACK releases braked before the next injection.\n" % (nn, who))
        gaps = slm_gaps(c) if sup == "slm" else {}
        w("| Fault | Injected | Latched | Max frames to latch | Bound | Reaction | Released again | Restarted | Result |")
        w("|---|---|---|---|---|---|---|---|---|")
        for key, inj_n, det, mx, bound, reasons, rec, restart, v, note in table:
            res = "**%s**" % v
            if note.startswith("masked"):
                comp = key.split()[1]
                res += " masked by SLM restart (~%s) — safety property verified" % ("%d ms" % gaps[comp] if comp in gaps else "restart")
            elif note:
                res += " " + note
            w("| %s | %d | %d | %s | %d | %s | %s | %s | %s |" % (key, inj_n, det, "-" if mx is None else "%d" % mx, bound, reasons, rec, restart, res))
        w("")
        w("Overall: **%s**.\n" % ("PASS" if ok_all else "FAIL"))
        if sup == "slm":
            w("**SLM restarts a killed channel: %s.** %s.\n" % (slm_res, slm_text))
        if proof:
            w("**The pass rule for the two kills that SLM masks** (set by the project owner as a correction of the specification; the other six rows are unchanged). "
              "`kill inputd` passes if braked latched INPUT_LOST within 3 frames, or the frame sequence after the restart has no gap in k and braked never evaluated a frame "
              "without both votes. `kill braked` passes if every new braked instance starts in EB_LATCHED (INIT) with EB applied, and goes to RUN only after a pilot ACK; an "
              "instance that comes up in RUN is a bug and is reported as one. Each injection is judged from `trace.csv` (`faultctl trace`: braked's output and the frame ring, one line per "
              "frame), not from a latch event. In RUN every frame braked evaluates either has two agreeing votes or bumps a latch counter, so \"state RUN, counters unchanged\" means no frame "
              "was evaluated without both votes. The longest time from a component's death to its replacement's start, from slm's own slog2 time stamps (1 ms resolution; VM times, not representative): %s.\n"
              % (", ".join("%d ms (`%s`)" % (v, k) for k, v in sorted(gaps.items()) if k in ("inputd", "braked")) or "not recorded"))
            if "kill inputd" in proof:
                iv = [ev["max_interval_ms"] for _, _, _, ev in proof["kill inputd"][0] if ev.get("max_interval_ms") is not None]
                if iv:
                    w("SLM starts `inputd` again within that time, but the new process still has to start and wait for its first timer tick: the longest interval between two frames around a kill was %.0f ms "
                      "(nominal 50 ms; braked's INPUT_LOST threshold is 150 ms). The frame count never skipped.\n" % max(iv))
        if "kill inputd" in proof:
            per, nl, nm = proof["kill inputd"]
            w("`kill inputd`: %d latched, %d masked and verified, %d failed.\n" % (nl, nm, len(per) - nl - nm))
            w("| i | Latched INPUT_LOST | Frames traced | Smallest and largest step in k | Bad CRC | Samples with braked not in RUN | Latch counters before to after | New braked | Longest frame interval around the kill (ms) | Verdict |")
            w("|---|---|---|---|---|---|---|---|---|---|")
            for i, l, ok, ev in per:
                w("| %d | %s | %s | %s to %s | %s | %s | %s | %s | %s | %s |" % (i, "yes" if l else "no", ev.get("frames", "-"), ev.get("min_dk", "-"), ev.get("max_dk", "-"), ev.get("crc_bad", "-"),
                  ev.get("non_run", "-"), ev.get("cnt", "-"), "none" if not ev.get("resets") else "%d" % ev["resets"],
                  "-" if ev.get("max_interval_ms") is None else "%.0f" % ev["max_interval_ms"], "latched" if l else ("**PASS**, masked" if ok else "**FAIL**")))
            w("")
        if "kill braked" in proof:
            per, nl, nm = proof["kill braked"]
            w("`kill braked`: %d latched within the bound, %d masked and verified, %d failed.\n" % (nl, nm, len(per) - nl - nm))
            w("| i | New braked instances | First state of the new instance | Samples with EB not applied before the release | Released | Pilot ACK counter (before the kill to the release) | Frames from the restart to the release | Verdict |")
            w("|---|---|---|---|---|---|---|---|")
            for i, l, ok, ev in per:
                w("| %d | %s | %s | %s | %s | %s | %s | %s |" % (i, ev.get("instances", "-"), ev.get("first", "-") or "-", ev.get("bad_before_release", "-"), "yes" if ev.get("released") else "no",
                  ev.get("ack", "-") or "-", "-" if ev.get("frames") is None else ev["frames"], "**BUG: came up in RUN**" if ev.get("bug_run") else ("**PASS**" if ok else "**FAIL**")))
            w("")

    w("## Notes\n")
    w("- `normal` and the fault runs need the OBEY pilot of M5 (it plans on the indication curve; see `docs/ARCHITECTURE.md`).")
    w("- Single-fault runs inject at simulated t = 45 s on `base` (S2 red), when the train is at about 53 km/h, then restart what was killed; "
      "the run goes on until the train has stopped at S2 (or the timeout).")
    w("- The raw logs of each run are in `docs/runs/<run>/` (summary, braked events, fault log); everything else is in `build/runs/<run>/` after a fetch.")
    w("- **Why the stall and corrupt bound is 2 frames.** Every stall and every corrupt injection latched at frame k_inj + 2, never earlier and never later. "
      "braked evaluates the vote for frame K when frame K+1 appears (brief 10.2), so a fault that first affects frame k_inj + 1 cannot be noticed before "
      "k_inj + 2: one cycle after the first affected frame, two frames (100 ms) after the frame counter's value at the injection, which is what the table "
      "measures. The project owner set the bound to 2 frames on this basis (a correction of the specification); the measured counts are unchanged.")
    w("- **Why the channel-kill bound is 1 frame (N5, owner decision; it was 0, \"same frame\").** `braked` notices a killed channel at once, in `io_close_ocb` "
      "(CHANNEL_LOST), but the latch is logged against the frame counter, which changes every 50 ms, while `braked` ticks every 10 ms: a kill that lands in the last tick before a frame boundary is "
      "latched in the next frame, and the table then shows 1. The reaction itself (a latch within one `braked` tick, `ticks` 0 or 1 in `faults.csv`) is not changed by the bound. "
      "It was first seen on the secure image (one of 5 `kill atp-a`, `ticks` 1); the N=10 runs before the policy (M6) had `ticks` 1 as well (3 of 10 for `kill atp-a`) but all in the same frame. "
      "The two images have not been measured identically (different N, different runs), so this is not a claim that the policy adds no latency or that it adds some.")
    w("- Since N2, `advisord` runs in every run except the two `adhesion_ai_*_off` ones. On dry rail with no braking its model gives p about 0.06, so the channels use K_safe 0.888 instead of 0.9 "
      "(`atp-a.csv`, column `k_safe`); the supervision limits are a little earlier than in the runs before N2, for example the EB of `spad_sbfail` came at 2,388 m instead of 2,414 m. All runs were repeated with it.")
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
