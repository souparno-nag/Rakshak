/* libcurves implementation. Keep operation order identical to tools/curves_ref.py. */
#include "curves.h"
#include <math.h>

static double dv_kmh(double v_mrsp_kmh, double dmin, double dmax, double vmin, double vmax)
{
    if (v_mrsp_kmh <= vmin) {
        return dmin;
    }
    double c = (dmax - dmin) / (vmax - vmin);
    double d = dmin + c * (v_mrsp_kmh - vmin);
    return d < dmax ? d : dmax;
}

double rk_a_eb(double v)
{
    double v_kmh = v / RK_KMH;
    double a = RK_A_EB_LOW;
    if (v_kmh >= RK_A_EB_MID_FROM) {
        a = RK_A_EB_MID;
    }
    if (v_kmh >= RK_A_EB_HIGH_FROM) {
        a = RK_A_EB_HIGH;
    }
    return a;
}

double rk_dv_ebi(double v)     { return dv_kmh(v / RK_KMH, 7.5, 15.0, 110.0, 210.0) * RK_KMH; }
double rk_dv_sbi(double v)     { return dv_kmh(v / RK_KMH, 5.5, 10.0, 110.0, 210.0) * RK_KMH; }
double rk_dv_warning(double v) { return dv_kmh(v / RK_KMH, 4.0, 5.0, 110.0, 140.0) * RK_KMH; }

double rk_v_ura(double v)
{
    double v_kmh = v / RK_KMH;
    if (v_kmh <= 30.0) {
        return 2.0 * RK_KMH;
    }
    return (2.0 + (v_kmh - 30.0) * 10.0 / 470.0) * RK_KMH;
}

double rk_t_indication(void)
{
    double a = 0.8 * RK_T_BS;
    return (a > 5.0 ? a : 5.0) + RK_T_DRIVER;
}

static double grad_at(rk_grad_fn grad, const void *ctx, double x)
{
    return grad != NULL ? grad(ctx, x) : 0.0;
}

int rk_curve_build(rk_curve_t *c, double target, double v_target, rk_decel_t kind, double k_safe,
                   rk_grad_fn grad, const void *grad_ctx)
{
    if (c == NULL || !isfinite(target) || !isfinite(v_target) || v_target < 0.0) {
        return -1;
    }
    if (kind != RK_DECEL_EB && kind != RK_DECEL_SB) {
        return -1;
    }
    if (kind == RK_DECEL_EB && !(k_safe > 0.0 && k_safe <= 1.0)) {
        return -1;
    }
    c->target = target;
    c->v[0] = v_target;
    for (int i = 1; i < RK_CURVE_N; i++) {
        double x_prev = target - (double)(i - 1) * RK_CURVE_STEP;
        double v_prev = c->v[i - 1];
        double decel = (kind == RK_DECEL_EB) ? k_safe * rk_a_eb(v_prev) : RK_A_SB;
        double g = RK_G * grad_at(grad, grad_ctx, x_prev);
        double a = decel + (g < 0.0 ? g : 0.0);   /* a falling grade reduces a; a rise is never credited */
        if (a < RK_A_FLOOR) {
            a = RK_A_FLOOR;
        }
        c->v[i] = sqrt(v_prev * v_prev + 2 * a * RK_CURVE_STEP);
    }
    return 0;
}

double rk_pos_for_speed(const rk_curve_t *c, double v)
{
    const int last = RK_CURVE_N - 1;
    double far_pos = c->target - (double)last * RK_CURVE_STEP;
    if (!(c->v[last] >= v)) {   /* also true for NaN: fail to the most restrictive (farthest) point */
        return far_pos;
    }
    int lo = 0, hi = last;      /* smallest i with v[i] >= v; v[i] is strictly increasing */
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (c->v[mid] >= v) {
            hi = mid;
        } else {
            lo = mid + 1;
        }
    }
    return c->target - (double)lo * RK_CURVE_STEP;
}

int rk_target_build(rk_target_t *t, rk_target_kind_t kind, double pos, double v_target, double k_safe,
                    rk_grad_fn grad, const void *grad_ctx)
{
    if (t == NULL || !isfinite(pos) || !isfinite(v_target) || v_target < 0.0) {
        return -1;
    }
    t->kind = kind;
    t->pos = pos;
    if (kind == RK_TARGET_EOA) {
        t->v_target = 0.0;
        if (rk_curve_build(&t->ebd, pos + RK_SVL_OFFSET, 0.0, RK_DECEL_EB, k_safe, grad, grad_ctx) != 0) {
            return -1;
        }
        return rk_curve_build(&t->sbd, pos, 0.0, RK_DECEL_SB, k_safe, grad, grad_ctx);
    }
    if (kind == RK_TARGET_SPEED) {
        t->v_target = v_target;
        return rk_curve_build(&t->ebd, pos, v_target, RK_DECEL_EB, k_safe, grad, grad_ctx);
    }
    return -1;
}

static double dmax2(double a, double b) { return a > b ? a : b; }

int rk_limits(const rk_target_t *t, double v_est, double a_est, rk_limits_t *out)
{
    return rk_limits_m(t, v_est, a_est, 0.0, out);
}

int rk_limits_m(const rk_target_t *t, double v_est, double a_est, double odo_margin, rk_limits_t *out)
{
    if (t == NULL || out == NULL || !(odo_margin >= 0.0) || !isfinite(odo_margin) || !(v_est >= 0.0) || !isfinite(v_est) || !isfinite(a_est)) {
        return -1;
    }
    if (t->kind == RK_TARGET_SPEED && v_est <= t->v_target) {
        return 0;
    }
    double v = v_est;
    double vt = t->kind == RK_TARGET_SPEED ? t->v_target : 0.0;
    double vd0 = rk_v_ura(v);
    double t_tr = RK_T_TRACTION_CUT;
    double t_berem = dmax2(RK_T_BE - t_tr, 0.0);
    double a = dmax2(0.0, a_est);
    double vd1 = a * t_tr;
    double vd2 = a * t_berem;
    double v_bec = dmax2(v + vd0 + vd1, vt) + vd2;
    double d_bec = dmax2(v + vd0 + vd1 / 2, vt) * t_tr + (dmax2(v + vd0 + vd1, vt) + vd2 / 2) * t_berem;
    double ebi = rk_pos_for_speed(&t->ebd, v_bec) - d_bec;
    double sbi2 = ebi - v * RK_T_BS;
    double sbi1 = 0.0, sbi;
    if (t->kind == RK_TARGET_EOA) {
        sbi1 = rk_pos_for_speed(&t->sbd, v) - v * RK_T_BS;
        double sbi2_m = sbi2 - odo_margin;   /* both limits referred to pos_est */
        sbi = sbi1 < sbi2_m ? sbi1 : sbi2_m;
        out->has_sbi1 = 1;
    } else {
        sbi = sbi2 - odo_margin;
        out->has_sbi1 = 0;
    }
    out->ebi = ebi;
    out->sbi1 = sbi1;
    out->sbi2 = sbi2;
    out->sbi = sbi;
    out->w = sbi - v * RK_T_WARNING;
    out->p = sbi - v * RK_T_DRIVER;
    out->i = out->p - v * rk_t_indication();
    out->v_bec = v_bec;
    out->d_bec = d_bec;
    return 1;
}

/* True if speed vk is permitted at pos_est (limits not relevant counts as permitted). */
static int speed_ok(const rk_target_t *t, double vk, double pos_est, double margin, double a_est)
{
    rk_limits_t lim;
    int r = rk_limits_m(t, vk, a_est, margin, &lim);
    return r == 0 || (r == 1 && pos_est <= lim.p);
}

double rk_permitted_speed(const rk_target_t *t, double pos_est, double v_mrsp, double a_est)
{
    return rk_permitted_speed_m(t, pos_est, 0.0, v_mrsp, a_est);
}

double rk_permitted_speed_m(const rk_target_t *t, double pos_est, double odo_margin, double v_mrsp, double a_est)
{
    if (t == NULL || !(odo_margin >= 0.0) || !isfinite(odo_margin) || !isfinite(pos_est) || !isfinite(v_mrsp) || v_mrsp < 0.0 || !isfinite(a_est)) {
        return 0.0;
    }
    if (t->kind == RK_TARGET_SPEED && pos_est >= t->pos) {
        return v_mrsp;
    }
    double lo = t->kind == RK_TARGET_SPEED ? t->v_target : 0.0;
    double hi = v_mrsp;
    if (speed_ok(t, hi, pos_est, odo_margin, a_est)) {
        return hi;
    }
    if (!speed_ok(t, lo, pos_est, odo_margin, a_est)) {
        return lo;
    }
    for (int n = 0; n < RK_BISECT_ITERS; n++) {
        double mid = (lo + hi) / 2;
        if (speed_ok(t, mid, pos_est, odo_margin, a_est)) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    return lo;
}
