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
