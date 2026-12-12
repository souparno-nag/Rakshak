#include "pilot.h"
#include <math.h>
#include "rk_params.h"
#include "rk_track_line1.h"

#define MARGIN      (3.0 * RK_KMH)
#define COMFORT_DEC 0.4
#define LOOKAHEAD_M 6000.0

static double fmin2(double a, double b) { return a < b ? a : b; }

double rk_pilot_target(const rk_pilot_in_t *in)
{
    if (in->model == RK_PILOT_OVERSPEED) {
        return 110.0 * RK_KMH;
    }
    /* Rear-clearing rule: a limit applies while any part of the train is inside it. */
    double tgt = fmin2(rk_l1_mrsp_over(in->front_m - RK_TRAIN_LENGTH_M, in->front_m), RK_TRAIN_VMAX) - MARGIN;
    /* Look-ahead: be at the lower limit when the front reaches the drop. */
    for (int i = 1; i < RK_L1_N_SEG; i++) {
        double b = rk_l1_seg[i].from_m;
        if (b > in->front_m && b - in->front_m < LOOKAHEAD_M && rk_l1_seg[i].v_mps < rk_l1_seg[i - 1].v_mps) {
            double vt = rk_l1_seg[i].v_mps - MARGIN;
            tgt = fmin2(tgt, sqrt(vt * vt + 2.0 * COMFORT_DEC * (b - in->front_m)));
        }
    }
    if (in->model == RK_PILOT_OBEY && in->vperm_valid) {
        tgt = fmin2(tgt, in->v_perm_mps - MARGIN);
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
    case RK_PILOT_AGGRESSIVE:   /* N1, not implemented yet: behaves like OBEY */
    case RK_PILOT_OBEY:
    case RK_PILOT_INATTENTIVE:
    case RK_PILOT_OVERSPEED:
    default:
        break;
    }
    double tgt = rk_pilot_target(in);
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
