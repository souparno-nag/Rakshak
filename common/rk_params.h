/* Rakshak parameters (brief section 9.2). ILLUSTRATIVE values, not real railway data.
 * SI units throughout (m, m/s, s). Only the constants libcurves needs so far; more arrive with libatp.
 * STEP and SPAN must match tools/curves_ref.py. */
#pragma once

#define RK_G              9.81          /* m/s^2 */
#define RK_KMH            (1.0 / 3.6)   /* m/s per km/h; speeds are divided by this to get km/h, as in the reference */

/* Emergency brake deceleration bands (m/s^2): 0.95 below 60 km/h, 0.85 from 60, 0.75 from 100. */
#define RK_A_EB_LOW       0.95
#define RK_A_EB_MID       0.85
#define RK_A_EB_HIGH      0.75
#define RK_A_EB_MID_FROM  60.0          /* km/h */
#define RK_A_EB_HIGH_FROM 100.0         /* km/h */

#define RK_A_SB           0.60          /* m/s^2, expected full service brake */
#define RK_K_SAFE         0.90
#define RK_K_SAFE_FLOOR   0.50          /* the advisor may lower K, never raise it */

#define RK_T_BE           3.5           /* s, EB equivalent build-up */
#define RK_T_BS           4.0           /* s, SB equivalent build-up (T_bs1 and T_bs2) */
#define RK_T_TRACTION_CUT 2.0           /* s */
#define RK_T_WARNING      2.0           /* s */
#define RK_T_DRIVER       4.0           /* s */
/* T_INDICATION = max(0.8 * T_BS, 5) + T_DRIVER: see rk_t_indication(). */

#define RK_SVL_OFFSET     50.0          /* m, SvL = EOA + 50 */
#define RK_CURVE_STEP     0.5           /* m, integration step; must match the reference */
#define RK_CURVE_SPAN     6000.0        /* m, how far back from the target curves are built */
#define RK_CURVE_N        12001         /* SPAN / STEP + 1 points */
#define RK_A_FLOOR        0.05          /* m/s^2, deceleration floor on steep falling grades */
#define RK_BISECT_ITERS   30

/* ---- rest of section 9.2 (used by libatp, simd, inputd, braked from later milestones on) ---- */
#define RK_T_CYCLE_NS        50000000LL  /* 50 ms ATP cycle */
#define RK_T_CYCLE_S         0.05
#define RK_T_RADIO_TIMEOUT   6.0         /* s */
#define RK_T_ADVICE_MAX_AGE  5.0         /* s */
#define RK_STANDSTILL_V      (0.1 * RK_KMH)   /* both tachos below this ... */
#define RK_STANDSTILL_FRAMES 20               /* ... for this many frames (1 s) */
#define RK_TACHO_DELTA_MIN   (2.0 * RK_KMH)   /* plausibility: |v_a - v_b| > max(2 km/h, 5% of larger) */
#define RK_TACHO_DELTA_FRAC  0.05
#define RK_TACHO_FRAMES      20
#define RK_TAG_WINDOW_M      20.0
#define RK_V_ONSIGHT         (15.0 * RK_KMH)
#define RK_V_POSTTRIP        (15.0 * RK_KMH)
#define RK_POSTTRIP_DIST_M   200.0
#define RK_PEER_MARGIN_M     20.0
#define RK_A_EST_MAX         0.6          /* m/s^2 */
#define RK_A_EST_FRAMES      20
#define RK_RELEASE_WINDOW_S  2.0
#define RK_L_DOUBT_BASE_M    5.0
#define RK_L_DOUBT_FRAC      0.05

/* ---- train A and plant (section 11.2, 11.3) ---- */
#define RK_TRAIN_LENGTH_M    400.0
#define RK_TRAIN_MASS_KG     1.0e6
#define RK_TRAIN_VMAX        (130.0 * RK_KMH)
#define RK_TRAC_F_MAX_N      450.0e3
#define RK_TRAC_P_MAX_W      7.5e6
#define RK_TRAC_NOTCHES      8
#define RK_RES_C0            0.006        /* running resistance per unit mass: c0 + c1 v + c2 v^2 (m/s^2, v in m/s) */
#define RK_RES_C1            0.0002
#define RK_RES_C2            0.000045
/* Adhesion (N2). The dry rail supports the strongest emergency brake band; a braking demand above RK_ADH_LIMIT_MPS2 * f_adh is a wheel slide.
 * The actual deceleration is still scaled by f_adh (brief 11.2); the slide events are what the advisor can observe. Illustrative values. */
#define RK_ADH_LIMIT_MPS2    0.95         /* m/s^2: the dry-rail limit, equal to the 0.95 band of A_EB */
#define RK_SLIDE_PERIOD_S    1.0          /* a slide that lasts counts one more event per second (wheel-slide protection cycles) */
#define RK_TRACTION_CUT_S    0.5          /* traction cut this long after a Rakshak SB or EB */
#define RK_BRAKE_RELEASE_S   2.0
#define RK_TACHO_A_BIAS      1.005        /* tacho A reads +0.5% high */
#define RK_TACHO_B_BIAS      0.995        /* tacho B reads -0.5% low */
#define RK_TACHO_NOISE_SIGMA 0.002        /* multiplicative, 0.2% */
#define RK_SIM_DT_NS         10000000LL   /* simd tick: 10 ms */
#define RK_SIM_DT_S          0.01
#define RK_BRAKED_HB_STALE_TICKS 5        /* simd: heartbeat unchanged this long means EB (section 10.3) */

/* Priority of the frame pulses inputd sends: a pulse lifts the receiving thread to its priority while it handles it, so this is
 * the priority the atp channels run at (brief 7.2: 50 FIFO). With -1 (inherit) they would run at inputd's 52. */
#define RK_FRAME_PULSE_PRIO  50
