"""Rakshak reference model (Python): the independent check for the C library libcurves.

What it is
    A deliberately simple, readable model of Rakshak's braking curves and supervision limits,
    simplified from ETCS SUBSET-026 section 3.13 (see docs/PROJECT_BRIEF.md, section 9).
    The C code (libcurves) must reproduce these numbers; tests compare against golden vectors
    written by this script. Parameters are ILLUSTRATIVE, not real Indian Railways data.

Run
    python3 tools/curves_ref.py                    # print the reference numbers quoted in the brief
    python3 tools/curves_ref.py --golden out.csv   # write golden vectors for the C tests

Conventions
    Positions are metres along the line, increasing from Station A to Station B (train runs A->B).
    Speeds are m/s internally and km/h at the edges. Gradient: rise/run, + = rising, - = falling.
    Curves are built by backward integration from the target with a 0.5 m step:
        v_next = sqrt(v^2 + 2*a*STEP), a evaluated at the current point (v, x) before stepping,
        a = decel(v) + min(0, G*grad(x)), floored at 0.05 m/s^2.
    The C code must use the same algorithm, step and span so results match within 0.5 m.
"""
import argparse
import csv
import math

G = 9.81
KMH = 1 / 3.6
STEP = 0.5          # m, integration step (C must match)
SPAN = 6000.0       # m, how far back from the target the curves are built (C must match)

# ---- illustrative passenger trainset, NOT real Indian Railways data ----
A_EB_BANDS = [(0.0, 0.95), (60.0, 0.85), (100.0, 0.75)]  # (from km/h, m/s^2) emergency brake
A_SB = 0.60          # expected full service brake deceleration, m/s^2
K_SAFE = 0.90        # safety factor on emergency brake (dry rail); advisor may lower it, never raise it
K_SAFE_FLOOR = 0.50  # lowest value the ATP accepts from the advisor
T_BE = 3.5           # emergency brake equivalent build-up time, s
T_BS = 4.0           # service brake equivalent build-up time, s
T_TRACTION_CUT = 2.0 # traction cut-off time used in the model (conservative), s
SVL_OFFSET = 50.0    # SvL = EOA + 50 m (overlap)

# ---- fixed values (ETCS SUBSET-026 A.3.1 as reported by ERA / Strathclyde dissertation) ----
T_WARNING = 2.0
T_DRIVER = 4.0


def t_indication(t_bs=T_BS):
    return max(0.8 * t_bs, 5.0) + T_DRIVER  # 9 s for passenger trains (ERA)


def a_eb(v_ms):
    v_kmh = v_ms / KMH
    a = A_EB_BANDS[0][1]
    for v0, ai in A_EB_BANDS:
        if v_kmh >= v0:
            a = ai
    return a


def v_ura_kmh(v_kmh):
    """Speed measurement accuracy (SUBSET-041 5.3.1.2): 2 km/h below 30, rising linearly to 12 km/h at 500."""
    if v_kmh <= 30:
        return 2.0
    return 2.0 + (v_kmh - 30.0) * 10.0 / 470.0


def dv(v_mrsp, dv_min, dv_max, v_min, v_max):
    if v_mrsp <= v_min:
        return dv_min
    c = (dv_max - dv_min) / (v_max - v_min)
    return min(dv_min + c * (v_mrsp - v_min), dv_max)


def dv_ebi(v):
    return dv(v, 7.5, 15.0, 110.0, 210.0)


def dv_sbi(v):
    return dv(v, 5.5, 10.0, 110.0, 210.0)


def dv_warning(v):
    return dv(v, 4.0, 5.0, 110.0, 140.0)


def flat(x):
    return 0.0


def line1_grad(x):
    """Gradient profile of the demo line: falling 1 in 150 from 8,000 m to 10,000 m, flat elsewhere."""
    return -1.0 / 150.0 if 8000.0 <= x < 10000.0 else 0.0


def build_curve(target_pos, v_target_ms, decel_fn, grad_fn, start_pos, step=STEP):
    """Integrate backwards from the target. Returns list of (pos, v) with pos ascending."""
    pts = [(target_pos, v_target_ms)]
    x, v = target_pos, v_target_ms
    while x > start_pos:
        a = decel_fn(v) + min(0.0, G * grad_fn(x))
        a = max(a, 0.05)
        v = math.sqrt(v * v + 2 * a * step)
        x -= step
        pts.append((x, v))
    pts.reverse()
    return pts


def pos_for_speed(curve, v):
    """Last position (closest to target) where curve speed >= v."""
    lo, hi = 0, len(curve) - 1
    if curve[0][1] < v:
        return curve[0][0]
    while lo < hi:
        mid = (lo + hi + 1) // 2
        if curve[mid][1] >= v:
            lo = mid
        else:
            hi = mid - 1
    return curve[lo][0]


def build_target_curves(kind, target_pos, v_target_kmh, grad_fn=flat, k_safe=K_SAFE):
    """kind 'EOA': EBD to the SvL at 0, SBD to the EOA at 0. kind 'SPEED': EBD to the target at v_target."""
    if kind == "EOA":
        svl = target_pos + SVL_OFFSET
        ebd = build_curve(svl, 0.0, lambda s: k_safe * a_eb(s), grad_fn, svl - SPAN)
        sbd = build_curve(target_pos, 0.0, lambda s: A_SB, grad_fn, target_pos - SPAN)
    else:
        ebd = build_curve(target_pos, v_target_kmh * KMH, lambda s: k_safe * a_eb(s), grad_fn, target_pos - SPAN)
        sbd = None
    return ebd, sbd


def limits_from_curves(kind, ebd, sbd, v_target_kmh, v_est_kmh, a_est=0.0):
    """Supervision limit positions (train FRONT, absolute) for the current speed.
    EBI and SBI2 apply to the max safe front end, SBI1 to the estimated front end
    (here both front ends are the same point; libatp applies the odometry uncertainty).
    Returns None when a SPEED target is not relevant (v_est <= v_target)."""
    if kind == "SPEED" and v_est_kmh <= v_target_kmh:
        return None
    v = v_est_kmh * KMH
    vt = v_target_kmh * KMH if kind == "SPEED" else 0.0
    vd0 = v_ura_kmh(v_est_kmh) * KMH
    t_tr = T_TRACTION_CUT
    t_berem = max(T_BE - t_tr, 0.0)
    a = max(0.0, a_est)
    vd1 = a * t_tr
    vd2 = a * t_berem
    v_bec = max(v + vd0 + vd1, vt) + vd2
    d_bec = max(v + vd0 + vd1 / 2, vt) * t_tr + (max(v + vd0 + vd1, vt) + vd2 / 2) * t_berem
    ebi = pos_for_speed(ebd, v_bec) - d_bec
    sbi2 = ebi - v * T_BS
    if kind == "EOA":
        sbi1 = pos_for_speed(sbd, v) - v * T_BS
        sbi = min(sbi1, sbi2)
    else:
        sbi1 = None
        sbi = sbi2
    w = sbi - v * T_WARNING
    p = sbi - v * T_DRIVER
    i = p - v * t_indication()
    return {"EBI": ebi, "SBI1": sbi1, "SBI2": sbi2, "SBI": sbi, "W": w, "P": p, "I": i,
            "V_bec_kmh": v_bec / KMH, "D_bec_m": d_bec}


def limits(kind, target_pos, v_target_kmh, v_est_kmh, a_est=0.0, grad_fn=flat, k_safe=K_SAFE):
    ebd, sbd = build_target_curves(kind, target_pos, v_target_kmh, grad_fn, k_safe)
    return limits_from_curves(kind, ebd, sbd, v_target_kmh, v_est_kmh, a_est)


def limits_for_eoa(eoa, svl, v_est_kmh, a_est=0.0, grad_fn=flat, k_safe=K_SAFE):
    """Backwards-compatible helper used by the printed table (svl must be eoa + 50)."""
    assert abs(svl - eoa - SVL_OFFSET) < 1e-9
    return limits("EOA", eoa, 0.0, v_est_kmh, a_est, grad_fn, k_safe)


def permitted_speed(kind, target_pos, v_target_kmh, pos_est, v_mrsp_kmh, a_est=0.0, grad_fn=flat,
                    k_safe=K_SAFE, iters=30):
    """Highest speed in [v_target, v_mrsp] whose P limit is not yet passed at pos_est (bisection, 30 steps)."""
    if kind == "SPEED" and pos_est >= target_pos:
        return v_mrsp_kmh
    ebd, sbd = build_target_curves(kind, target_pos, v_target_kmh, grad_fn, k_safe)
    v_lo = v_target_kmh if kind == "SPEED" else 0.0

    def ok(vk):
        lim = limits_from_curves(kind, ebd, sbd, v_target_kmh, vk, a_est)
        return lim is None or pos_est <= lim["P"]

    lo, hi = v_lo, v_mrsp_kmh
    if ok(hi):
        return hi
    if not ok(lo):
        return lo
    for _ in range(iters):
        mid = (lo + hi) / 2
        if ok(mid):
            lo = mid
        else:
            hi = mid
    return lo


def guaranteed_eb_distance(v_kmh, k_safe=K_SAFE):
    c = build_curve(0.0, 0.0, lambda s: k_safe * a_eb(s), flat, -3000)
    return -pos_for_speed(c, v_kmh * KMH)


def simulate_stop(v0_kmh, brake, start_gap_m, dt=0.01, nominal_factor=1.0):
    """True train: brake command at t=0 from v0; returns distance to stop (flat, no resistance).
    EB: nominal A_brake_emergency x nominal_factor, linear build-up over T_BE.
    SB: A_SB x nominal_factor, linear build-up over T_BS."""
    v = v0_kmh * KMH
    x = 0.0
    t = 0.0
    while v > 0:
        if brake == "EB":
            a = min(t / T_BE, 1.0) * a_eb(v) * nominal_factor
        else:
            a = min(t / T_BS, 1.0) * A_SB * nominal_factor
        v = max(0.0, v - a * dt)
        x += v * dt
        t += dt
    return x


def closed_loop(v0_kmh, eoa, k_safe=K_SAFE, f_adh=1.0, sb_works=True, grad_fn=flat, start_gap=3000.0,
                dt=0.01, cycle=0.05):
    """Inattentive driver holds v0 toward a red signal at `eoa`. Every 50 ms the ATP evaluates the EOA limits
    (no odometry error): SB at SBI (held to standstill), EB at EBI (held). Traction is cut at the first command.
    True brakes: SB ramps to f_adh*A_SB over T_BS (zero if failed), EB ramps to f_adh*a_eb(v) over T_BE.
    True gravity: dv/dt -= G*grad (falling gradient accelerates). No running resistance (conservative).
    Returns positions relative to the EOA (negative = before the signal)."""
    ebd, sbd = build_target_curves("EOA", eoa, 0.0, grad_fn, k_safe)
    x = eoa - start_gap
    v = v0_kmh * KMH
    t = 0.0
    t_sb = t_eb = None
    x_sb = x_eb = None
    next_cycle = 0.0
    while True:
        if t >= next_cycle - 1e-9:
            next_cycle += cycle
            lim = limits_from_curves("EOA", ebd, sbd, 0.0, v / KMH, 0.0)
            if t_eb is None and x >= lim["EBI"]:
                t_eb, x_eb = t, x
            if t_sb is None and x >= lim["SBI"]:
                t_sb, x_sb = t, x
        commanded = t_sb is not None or t_eb is not None
        a_brake = 0.0
        if t_sb is not None and sb_works:
            a_brake = max(a_brake, min((t - t_sb) / T_BS, 1.0) * A_SB * f_adh)
        if t_eb is not None:
            a_brake = max(a_brake, min((t - t_eb) / T_BE, 1.0) * a_eb(v) * f_adh)
        dvdt = -a_brake - G * grad_fn(x) if commanded else 0.0  # before intervention: speed held
        v = max(0.0, v + dvdt * dt)
        x += v * dt
        t += dt
        if commanded and v <= 0.0:
            break
        if t > 600:
            break
    return {"SB_at": None if x_sb is None else x_sb - eoa, "EB_at": None if x_eb is None else x_eb - eoa,
            "stop": x - eoa}


def write_golden(path):
    """Golden vectors for the C tests: limit positions for targets on the demo line and a generic flat EOA."""
    targets = [
        ("EOA_S2_flat", "EOA", 3000.0, 0.0, flat, "flat"),
        ("EOA_S4_falling", "EOA", 9000.0, 0.0, line1_grad, "line1"),
        ("EOA_generic_flat", "EOA", 10000.0, 0.0, flat, "flat"),
        ("SPEED75_curve", "SPEED", 4200.0, 75.0, flat, "flat"),
        ("SPEED30_tsr", "SPEED", 7400.0, 30.0, flat, "flat"),
    ]
    speeds = [20, 40, 60, 80, 100, 110, 120]
    rows = []
    for name, kind, pos, vt, gfn, gname in targets:
        for k in (0.9, 0.7):
            ebd, sbd = build_target_curves(kind, pos, vt, gfn, k)
            for a_est in (0.0, 0.4):
                for v in speeds:
                    lim = limits_from_curves(kind, ebd, sbd, vt, v, a_est)
                    if lim is None:
                        continue
                    rows.append({
                        "case": name, "kind": kind, "target_pos": pos, "v_target_kmh": vt, "grad": gname,
                        "k_safe": k, "a_est": a_est, "v_est_kmh": v,
                        "EBI": round(lim["EBI"], 3), "SBI1": "" if lim["SBI1"] is None else round(lim["SBI1"], 3),
                        "SBI2": round(lim["SBI2"], 3), "SBI": round(lim["SBI"], 3), "W": round(lim["W"], 3),
                        "P": round(lim["P"], 3), "I": round(lim["I"], 3),
                        "V_bec_kmh": round(lim["V_bec_kmh"], 4), "D_bec_m": round(lim["D_bec_m"], 3),
                    })
    with open(path, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
        w.writeheader()
        w.writerows(rows)
    # permitted speed vectors (EOA at 3,000 flat, MRSP 110, K 0.9, a_est 0)
    perm_path = path.replace(".csv", "_vperm.csv")
    with open(perm_path, "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["case", "pos_est", "v_mrsp_kmh", "v_perm_kmh"])
        for pe in (500.0, 1000.0, 1500.0, 1800.0, 2000.0, 2200.0, 2500.0, 2800.0, 2950.0, 3000.0):
            w.writerow(["EOA_S2_flat", pe, 110.0, round(permitted_speed("EOA", 3000.0, 0.0, pe, 110.0), 4)])
        for pe in (3000.0, 3500.0, 3800.0, 4000.0, 4100.0, 4190.0):
            w.writerow(["SPEED75_curve", pe, 110.0, round(permitted_speed("SPEED", 4200.0, 75.0, pe, 110.0), 4)])
    # dV and V_ura vectors
    dv_path = path.replace(".csv", "_dv.csv")
    with open(dv_path, "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["v_kmh", "dv_warning", "dv_sbi", "dv_ebi", "v_ura"])
        for vm in (15, 30, 60, 75, 110, 120, 130):
            w.writerow([vm, round(dv_warning(vm), 4), round(dv_sbi(vm), 4), round(dv_ebi(vm), 4), round(v_ura_kmh(vm), 4)])
    return len(rows), perm_path, dv_path


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--golden", help="write golden CSV vectors to this path")
    args = ap.parse_args()
    if args.golden:
        n, p2, p3 = write_golden(args.golden)
        print(f"wrote {n} limit vectors to {args.golden}, plus {p2} and {p3}")
        return

    print("dV thresholds (km/h) at V_MRSP = 75 / 110 / 130:")
    for vm in (75, 110, 130):
        print(f"  {vm}: dV_warning={dv_warning(vm):.2f} dV_sbi={dv_sbi(vm):.2f} dV_ebi={dv_ebi(vm):.2f}")
    print("V_ura at 30/60/110/130 km/h:", [round(v_ura_kmh(v), 2) for v in (30, 60, 110, 130)])
    print("T_indication:", t_indication())
    for v in (110, 80, 40):
        print(f"Guaranteed EB distance from {v} km/h (flat): {guaranteed_eb_distance(v):.1f} m")
    print()
    print("Supervision limits, flat track, EOA=10000 m, SvL=EOA+50 m (metres BEFORE the EOA):")
    for v in (110, 80, 40):
        lim = limits_for_eoa(10000.0, 10050.0, v)
        print(f"  V_est={v:>3} km/h: " + ", ".join(f"{k}={10000.0 - lim[k]:.0f}" for k in ("I", "P", "W", "SBI1", "SBI2", "EBI"))
              + f" | V_bec={lim['V_bec_kmh']:.1f} km/h D_bec={lim['D_bec_m']:.1f} m")
    print()
    print("Same with a falling gradient of 1 in 150 over the whole approach:")
    lim = limits_for_eoa(10000.0, 10050.0, 110, grad_fn=lambda x: -1 / 150)
    print("  V_est=110: " + ", ".join(f"{k}={10000.0 - lim[k]:.0f}" for k in ("I", "P", "W", "SBI1", "SBI2", "EBI")))
    print()
    print("Same, flat, low adhesion K_safe=0.7:")
    lim = limits_for_eoa(10000.0, 10050.0, 110, k_safe=0.7)
    print("  V_est=110: " + ", ".join(f"{k}={10000.0 - lim[k]:.0f}" for k in ("I", "P", "W", "SBI1", "SBI2", "EBI")))
    print()
    print("Speed-decrease target: 75 km/h curve starting at 4,200 m (metres BEFORE the curve):")
    for v in (110, 90):
        lim = limits("SPEED", 4200.0, 75.0, v)
        print(f"  V_est={v}: " + ", ".join(f"{k}={4200.0 - lim[k]:.0f}" for k in ("I", "P", "W", "SBI2", "EBI")))
    print()
    print("Permitted speed approaching a red signal at 3,000 m (MRSP 110):")
    print("  " + ", ".join(f"@{int(pe)} m: {permitted_speed('EOA', 3000.0, 0.0, pe, 110.0):.1f}"
                         for pe in (1500.0, 2000.0, 2500.0, 2800.0, 2950.0)))
    print()
    print("True stopping distances (sim model, flat, no resistance):")
    for v in (110, 80):
        print(f"  SB from {v} km/h: {simulate_stop(v, 'SB', 0):.0f} m ; EB from {v} km/h: {simulate_stop(v, 'EB', 0):.0f} m")
    print()
    print("Closed loop, inattentive driver at 110 km/h toward a red signal (stop position vs EOA; SvL is +50 m):")
    cases = [
        ("flat, dry, SB ok            ", dict()),
        ("flat, dry, SB failed        ", dict(sb_works=False)),
        ("falling 1:150, dry, SB ok   ", dict(grad_fn=lambda x: -1 / 150)),
        ("falling 1:150, SB failed    ", dict(grad_fn=lambda x: -1 / 150, sb_works=False)),
        ("low adhesion x0.75, K 0.9, SB ok      ", dict(f_adh=0.75)),
        ("low adhesion x0.75, K 0.9, SB failed  ", dict(f_adh=0.75, sb_works=False)),
        ("low adhesion x0.75, K 0.7 (advisor), SB ok     ", dict(f_adh=0.75, k_safe=0.7)),
        ("low adhesion x0.75, K 0.7 (advisor), SB failed ", dict(f_adh=0.75, k_safe=0.7, sb_works=False)),
    ]
    for label, kw in cases:
        r = closed_loop(110, 10000.0, **kw)
        sb = "-" if r["SB_at"] is None else f"{r['SB_at']:.0f}"
        eb = "-" if r["EB_at"] is None else f"{r['EB_at']:.0f}"
        print(f"  {label}: SB at {sb} m, EB at {eb} m, stops at {r['stop']:+.0f} m")


if __name__ == "__main__":
    main()
