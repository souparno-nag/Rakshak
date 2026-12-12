/* libcurves: braking curves and supervision limits (brief sections 9.3 steps 1-5, 9.4).
 * Portable C11: no OS calls, no I/O, no malloc, no mutable globals. All speeds m/s, positions and
 * distances m, accelerations m/s^2. Mirrors tools/curves_ref.py exactly (STEP 0.5 m, SPAN 6000 m).
 *
 * Stack note: an rk_curve_t is ~96 kB and an rk_target_t ~192 kB. Keep them static or in caller-owned
 * storage, never on a small stack. */
#pragma once
#include <stddef.h>
#include "rk_params.h"

/* Gradient at position x, rise over run (+ rising, - falling). A NULL grad function means flat. */
typedef double (*rk_grad_fn)(const void *ctx, double x);

typedef enum { RK_DECEL_EB = 0, RK_DECEL_SB = 1 } rk_decel_t;
typedef enum { RK_TARGET_EOA = 0, RK_TARGET_SPEED = 1 } rk_target_kind_t;

/* v[i] is the speed at x = target - i*STEP, growing with i. */
typedef struct {
    double target;
    double v[RK_CURVE_N];
} rk_curve_t;

typedef struct {
    rk_target_kind_t kind;
    double pos;       /* EOA position, or the position where the speed drops */
    double v_target;  /* 0 for EOA */
    rk_curve_t ebd;   /* EOA: ends at the SvL (pos + 50) with speed 0; SPEED: ends at pos with v_target */
    rk_curve_t sbd;   /* EOA only: ends at pos with speed 0 */
} rk_target_t;

typedef struct {
    double ebi, sbi1, sbi2, sbi, w, p, i;  /* limit positions of the train front, m */
    int has_sbi1;                          /* 0 for SPEED targets (sbi1 is then 0 and unused) */
    double v_bec;                          /* m/s */
    double d_bec;                          /* m */
} rk_limits_t;

/* Step 1: A_EB bands, dV thresholds, V_ura. */
double rk_a_eb(double v);                 /* m/s^2 at speed v (m/s) */
double rk_dv_ebi(double v_mrsp);          /* all take and return m/s */
double rk_dv_sbi(double v_mrsp);
double rk_dv_warning(double v_mrsp);
double rk_v_ura(double v);
double rk_t_indication(void);

/* Step 2: curves. Return 0 on success, -1 on invalid arguments (NULL pointer, NaN, v_target < 0, k_safe
 * outside (0, 1]). K applies to RK_DECEL_EB only. */
int    rk_curve_build(rk_curve_t *c, double target, double v_target, rk_decel_t kind, double k_safe,
                      rk_grad_fn grad, const void *grad_ctx);
/* Position where the curve speed equals v: farthest point if v is above the whole curve (or NaN). */
double rk_pos_for_speed(const rk_curve_t *c, double v);

/* Step 3 and 4: build both curves of a target, then evaluate limits. */
int    rk_target_build(rk_target_t *t, rk_target_kind_t kind, double pos, double v_target, double k_safe,
                       rk_grad_fn grad, const void *grad_ctx);
/* Returns 1 with *out filled, 0 if the target is not relevant (SPEED target with v_est <= v_target),
 * -1 on invalid arguments. a_est is clamped below at 0 as in the reference. */
int    rk_limits(const rk_target_t *t, double v_est, double a_est, rk_limits_t *out);

/* As rk_limits, with the odometry margin odo_margin = pos_max - pos_est (>= 0) applied as in brief 9.4:
 * SBI = min(SBI1, SBI2 - margin) for EOA targets, SBI2 - margin for SPEED targets; W, P and I follow from that SBI.
 * rk_limits(t, v, a, out) is rk_limits_m with a margin of 0 (the golden vectors have pos_max = pos_est). */
int    rk_limits_m(const rk_target_t *t, double v_est, double a_est, double odo_margin, rk_limits_t *out);
double rk_permitted_speed_m(const rk_target_t *t, double pos_est, double odo_margin, double v_mrsp, double a_est);

/* Step 5: highest speed in [v_target, v_mrsp] with pos_est <= P(v), by 30 bisection steps.
 * Fail-safe: returns 0 on invalid arguments. */
double rk_permitted_speed(const rk_target_t *t, double pos_est, double v_mrsp, double a_est);
