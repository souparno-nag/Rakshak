#!/usr/bin/env python3
"""Burn factual captions into a recorded take.   usage: captions.py <take>_events.json [--dry]
Reads the take's events.json (written by record_take.mjs), builds the captions from the events and the measured numbers of that run (never from
RESULTS.md), writes <take>_captions.json (what is shown when) and <take>_captioned.mp4: H.264, 1920x1080, 30 fps, CRF 18, captions bottom-centre,
white on a semi-transparent dark box, each shown for 3 s from its event time (overlapping captions are stacked, not delayed).
The video is not cut or sped up: 25 fps -> 30 fps repeats frames, the timeline is unchanged.
"""
import csv, json, os, subprocess, sys

FONT_CANDIDATES = ["/usr/share/fonts/opentype/inter/Inter-SemiBold.otf",     # asked for; not installed on this machine
                   "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
                   "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf"]
SHOW_S = 3.0


def metres(x):
    x = float(x)
    return f"{x:.1f} m" if x < 10 else f"{x:,.0f} m"


def main():
    path = sys.argv[1]
    dry = "--dry" in sys.argv
    d = json.load(open(path))
    base = path[: -len("_events.json")]
    here = os.path.dirname(os.path.abspath(path))
    ev = d["events"]
    summ = d["measured"]["summary"] or {}
    scen = d["scenario"]
    caps = []   # (t, text)

    def add(t, text):
        caps.append((round(t, 3), text))

    a_events = [e for e in ev if e.get("src") in (None, "braked", "atp.A") or e["type"] in ("fault", "standstill", "moving_again", "run_end")]
    seen = set()
    first_released = True
    stops = [e for e in ev if e["type"] == "standstill"]
    last_stop = stops[-1] if stops else None
    faults = [e for e in ev if e["type"] == "fault"]
    ndist = lambda e: f" · {metres(e['d_target_m'])}" if e.get("d_target_m") not in (None, "") and e["d_target_m"] > 0 else ""

    for e in a_events:
        t, ty = e["t"], e["type"]
        if ty == "IndS":
            if scen != "rear_end" and "IndS" in seen:
                continue                      # the ATP drops to IndS again when the train creeps on after a stop; the first one is the story
            seen.add("IndS")
            if e.get("target_kind") == "PEER":
                add(t, f"Indication: train ahead, stop target in {metres(e['d_target_m'])}")
            elif scen == "rear_end" and e.get("target_kind") == "EOA" and e.get("target_id") == 3:
                add(t, f"Indication: signal S3 unknown, treated as stop{ndist(e)}")
            else:
                add(t, f"Indication: red signal ahead{ndist(e)}")
        elif ty == "OvS":
            add(t, f"Overspeed status · {e['v_kmh']:.0f} km/h")
        elif ty == "WaS":
            add(t, f"Warning · {e['v_kmh']:.0f} km/h, permitted {e['v_perm_kmh']:.0f}")
        elif ty == "SB" and e.get("src") == "atp.A":
            kk = f" · K {e['k_safe']:.2f}" if scen == "adhesion_ai_sbfail" and e.get("k_safe") else ""
            add(t, f"Service brake applied by Rakshak · {e['v_kmh']:.0f} km/h{kk}")
        elif ty == "EB" and e.get("src") == "atp.A":
            add(t, f"Emergency brake applied by Rakshak · {e['v_kmh']:.0f} km/h")
        elif ty == "MODE" and e.get("detail", "").endswith(">ON_SIGHT"):
            lim = next((x["v_perm_kmh"] for x in ev if x["type"] == "OvS" and x["t"] > t), None)
            add(t, "Pilot OVERRIDE after 5 s at standstill → on-sight mode" + (f", limit {lim:.0f} km/h" if lim else ""))
        elif ty == "RELEASED":
            if first_released:
                add(t, "Start-up: both channels agree · brakes released")
                first_released = False
            else:
                # which fault does this release belong to?
                prev = [f for f in faults if f["t"] < t]
                f = prev[-1] if prev else None
                if f and "kill atp" in f["command"]:
                    ch = f["command"].split()[-1].replace("atp-", "").upper()
                    add(t, f"SLM restarted channel {ch} · pilot ACK · brakes released")
                else:
                    add(t, "Pilot ACK · brakes released")
        elif ty == "fault":
            c = f"$ {e['command']}"
            fr = e.get("frames_to_latch")
            when = "same frame" if fr == 0 else (f"{fr} frame{'s' if fr != 1 else ''}" if fr is not None else "")
            if e.get("detected_by") == "CHANNEL_LOST":
                add(t, f"{c} → channel lost → emergency brake ({when})")
            elif e.get("detected_by") == "MISMATCH":
                add(t, f"{c} → channels disagree → emergency brake ({when})")
            elif e.get("detected_by") == "TIMEOUT":
                add(t, f"{c} → channel A silent → emergency brake ({when})")
            else:
                add(t, c)
        elif ty == "link_lost":
            add(t, "Display link lost — protection unaffected")
        elif ty == "link_restored":
            add(t, "Display link restored · SLM restarted telemd")
        elif ty == "moving_again" and d.get("creep_after_first_standstill") and ty not in seen:
            seen.add(ty)
            add(t, f"Train moving again after standstill, {metres(e['front_m'])} · {metres(3000 - e['front_m'])} before the signal" if e["front_m"] < 3000 else "Train moving again after standstill")
        elif ty == "standstill":
            if e is last_stop and scen in ("spad", "base", "adhesion_ai_sbfail"):
                # the simulator's final margin when the run ended by itself; else (a take cut short) the position at standstill from the tick stream (S2 at 3,000 m)
                m = summ["margin_to_eoa_m"] if summ.get("end_reason") == "standstill_at_target" else 3000 - e["front_m"]
                add(t, f"Stopped {metres(m)} before the red signal")
            elif e is last_stop and scen == "rear_end":
                logs = os.path.join(here, "logs", d["file"], "trackd.csv")
                rows = list(csv.DictReader(open(logs)))
                gap = float(rows[-1]["B_rear_m"]) - float(summ["stop_pos_m"])
                add(t, f"Stopped {metres(gap)} behind the train ahead")
            elif scen == "rear_end":
                add(t, f"Stopped {metres(6000 - e['front_m'])} before signal S3 (unknown)")
            else:
                add(t, "Stopped")

    # the advisor state at the start of the take (the dev launcher starts advisord unless NO_ADVISOR=1)
    if scen == "adhesion_ai_sbfail":
        link_up = next((e["t"] for e in ev if e["type"] == "link_up"), None)
        if link_up is not None:
            add(link_up + 1.0, "Adhesion advisor OFF (advisord not started)" if "off" in d["file"] else "Adhesion advisor ON (advisord running)")

    caps.sort()
    # stack overlapping captions: slot 0 is the lowest line
    active, out = [], []
    for t, text in caps:
        active = [(end, s) for end, s in active if end > t]
        used = {s for _, s in active}
        slot = next(i for i in range(10) if i not in used)
        active.append((t + SHOW_S, slot))
        out.append({"t": t, "until": round(t + SHOW_S, 3), "slot": slot, "text": text})
    json.dump({"take": d["take"], "file": d["file"], "captions": out}, open(base + "_captions.json", "w"), indent=2, ensure_ascii=False)
    for c in out:
        print(f"{c['t']:8.3f}  slot {c['slot']}  {c['text']}")
    if dry:
        return

    font = next((f for f in FONT_CANDIDATES if os.path.exists(f)), None)
    tdir = base + "_caption_text"
    os.makedirs(tdir, exist_ok=True)
    filters = ["fps=30"]
    for i, c in enumerate(out):
        tf = os.path.join(tdir, f"{i:03d}.txt")
        open(tf, "w", encoding="utf-8").write(c["text"])
        size = 30 if len(c["text"]) <= 60 else (27 if len(c["text"]) <= 78 else 24)
        filters.append(
            f"drawtext=fontfile='{font}':textfile='{tf}':expansion=none:fontsize={size}:fontcolor=white:box=1:boxcolor=black@0.62:boxborderw=12"
            f":x=(w-text_w)/2:y=h-text_h-56-{c['slot']}*58:enable='between(t,{c['t']},{c['until']})'")
    video = os.path.join(here, d["video"]["file"])
    outp = base + "_captioned.mp4"
    cmd = ["ffmpeg", "-v", "error", "-y", "-i", video, "-vf", ",".join(filters), "-c:v", "libx264", "-crf", "18", "-preset", "medium", "-pix_fmt", "yuv420p", "-r", "30", "-an", outp]
    print("font:", font)
    subprocess.run(cmd, check=True)
    for f in os.listdir(tdir):
        os.remove(os.path.join(tdir, f))
    os.rmdir(tdir)
    print("wrote", outp)


main()
