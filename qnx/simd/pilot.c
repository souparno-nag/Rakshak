#include "pilot.h"
#include <math.h>
#include "rk_params.h"
#include "rk_track_line1.h"

#define MARGIN      (3.0 * RK_KMH)        /* under the speed limit */
#define PERM_MARGIN (5.0 * RK_KMH)        /* under the permitted speed (the P curve) that OBEY follows */
#define IND_BRAKE   1.2                   /* m/s below the current speed that OBEY asks for once the indication has come */
#define LOOKAHEAD_M 6000.0
#define STOP_SHORT_M 25.0                 /* OBEY aims to stop this far before a red signal */
/* OBEY plans like the indication curve: to lose speed it needs distance for the braking (A_PLAN) and for the time the
 * curve allows the pilot to react: T_BS + T_DRIVER + T_INDICATION (about 17 s), here a little more. */
#define A_PLAN      0.5
#define T_LEAD_S    17.5
/* Comfortable decel of the other models (INATTENTIVE and OVERSPEED obey only the limits and brake for speed drops). */
#define COMFORT_DEC 0.4
/* AGGRESSIVE (N1): waits this long at the defective signal, then presses OVERRIDE and aims for this speed. */
#define AGGRESSIVE_WAIT_S 5.0
#define AGGRESSIVE_KMH    60.0

static double fmin2(double a, double b) { return a < b ? a : b; }

/* Highest speed at distance d (m) before a point where the speed must be vt (m/s): v = -a*T + sqrt((a*T)^2 + vt^2 + 2*a*d). */
static double plan_speed(double vt, double d)
{
    double at = A_PLAN * T_LEAD_S;
    if (d < 0.0) {
        d = 0.0;
    }
    return -at + sqrt(at * at + vt * vt + 2.0 * A_PLAN * d);
}

int rk_pilot_obeys(const rk_pilot_in_t *in)
{
    return in->model == RK_PILOT_OBEY || (in->model == RK_PILOT_AGGRESSIVE && !in->overridden);
}

int rk_pilot_wants_override(const rk_pilot_in_t *in)
{
    return in->model == RK_PILOT_AGGRESSIVE && !in->overridden && in->v_mps == 0.0 && in->standstill_s >= AGGRESSIVE_WAIT_S
           && in->eoa_m > in->front_m && in->eoa_m - in->front_m <= 200.0;
}

double rk_pilot_target(const rk_pilot_in_t *in)
{
    if (in->model == RK_PILOT_OVERSPEED) {
        return 110.0 * RK_KMH;
    }
    if (in->model == RK_PILOT_AGGRESSIVE && in->overridden) {
        return AGGRESSIVE_KMH * RK_KMH;   /* after OVERRIDE: whatever the ceiling */
    }
    const int obeys = rk_pilot_obeys(in);
    /* Rear-clearing rule: a limit applies while any part of the train is inside it. */
    double tgt = fmin2(rk_l1_mrsp_over(in->front_m - RK_TRAIN_LENGTH_M, in->front_m), RK_TRAIN_VMAX) - MARGIN;
    /* Look-ahead: be at the lower limit when the front reaches the drop. */
    for (int i = 1; i < RK_L1_N_SEG; i++) {
        double b = rk_l1_seg[i].from_m;
        if (b > in->front_m && b - in->front_m < LOOKAHEAD_M && rk_l1_seg[i].v_mps < rk_l1_seg[i - 1].v_mps) {
            double vt = rk_l1_seg[i].v_mps - MARGIN;
            double d = b - in->front_m;
            tgt = fmin2(tgt, obeys ? plan_speed(vt, d) : sqrt(vt * vt + 2.0 * COMFORT_DEC * d));
        }
    }
    if (obeys && in->eoa_m > in->front_m - STOP_SHORT_M) {
        tgt = fmin2(tgt, plan_speed(0.0, in->eoa_m - STOP_SHORT_M - in->front_m));
    }
    if (obeys && in->vperm_valid) {
        tgt = fmin2(tgt, in->v_perm_mps - PERM_MARGIN);
    }
    return tgt < 0.0 ? 0.0 : tgt;
}

void rk_pilot_step(const rk_pilot_in_t *in, rk_pilot_out_t *out)
{
    out->notch = 0;
    out->handle = 0.0;
    out->v_target_mps = 0.0;
    switch (in->model) {
    case RK_PILOT_HOLD:
        out->handle = 1.0;
        return;
    case RK_PILOT_MANUAL:
        out->notch = in->manual_notch;
        out->handle = in->manual_handle;
        return;
    case RK_PILOT_AGGRESSIVE:   /* N1: OBEY until OVERRIDE, then 60 km/h whatever the ceiling (see rk_pilot_target) */
    case RK_PILOT_OBEY:
    case RK_PILOT_INATTENTIVE:
    case RK_PILOT_OVERSPEED:
    default:
        break;
    }
    double tgt = rk_pilot_target(in);
    /* OBEY heeds the indication: when channel A says IndS or worse the pilot starts braking at once, before the permitted
     * speed (the P curve, which lies later) is reached. */
    if (rk_pilot_obeys(in) && in->vperm_valid && in->atp_status >= RK_ST_INDS) {
        tgt = fmin2(tgt, in->v_mps - IND_BRAKE);
        if (tgt < 0.0) {
            tgt = 0.0;
        }
    }
    double e = in->v_mps - tgt;
    out->v_target_mps = tgt;
    if (tgt <= 0.0 && in->v_mps < 0.5) {   /* asked to stand still: hold the brake */
        out->handle = 0.5;
    } else if (e > 0.5) {
        double h = e / 3.0;
        out->handle = h < 0.15 ? 0.15 : (h > 1.0 ? 1.0 : h);
    } else if (e < -0.3) {
        int n = 1 + (int)(-e * 1.5);
        out->notch = n > RK_TRAC_NOTCHES ? RK_TRAC_NOTCHES : n;
    }
}
