#include "plant.h"
#include <math.h>
#include <string.h>
#include "rk_msgs.h"

void rk_plant_init(rk_plant_t *p, double front_m)
{
    memset(p, 0, sizeof *p);
    p->front_m = front_m;
}

static double clamp(double x, double lo, double hi)
{
    return x < lo ? lo : (x > hi ? hi : x);
}

/* Move an effort linearly toward its level: up over t_up seconds for a full step of 1, down over RK_BRAKE_RELEASE_S. */
static double ramp(double eff, double level, double t_up, double dt)
{
    if (eff < level) {
        eff += dt / t_up;
        return eff > level ? level : eff;
    }
    eff -= dt / RK_BRAKE_RELEASE_S;
    return eff < level ? level : eff;
}

void rk_plant_step(rk_plant_t *p, const rk_plant_in_t *in, double dt, rk_grad_fn grad, const void *grad_ctx)
{
    /* Traction cut 0.5 s after a Rakshak command; lockout lasts until the throttle is back at notch 0. */
    int notch = (int)clamp((double)in->notch, 0.0, (double)RK_TRAC_NOTCHES);
    if (in->rak_cmd != RK_CMD_NONE) {
        p->cmd_time_s += dt;
    } else {
        p->cmd_time_s = 0.0;
    }
    if (notch == 0) {
        p->lockout = 0;
    } else if (p->cmd_time_s >= RK_TRACTION_CUT_S) {
        p->lockout = 1;
    }
    p->notch = p->lockout ? 0 : notch;

    double v = p->v_mps;
    double force = 0.0;
    if (p->notch > 0 && v < RK_TRAIN_VMAX) {
        double f_lim = RK_TRAC_P_MAX_W / (v > 1.0 ? v : 1.0);
        force = (double)p->notch / RK_TRAC_NOTCHES * (f_lim < RK_TRAC_F_MAX_N ? f_lim : RK_TRAC_F_MAX_N);
    }

    /* Brake efforts. Rakshak SB is the full service brake; EB follows the A_EB bands (section 9.2, no K). */
    double sb_level = clamp(in->handle, 0.0, 1.0);
    if (in->rak_cmd == RK_CMD_SB) {
        sb_level = 1.0;
    }
    p->sb_eff = ramp(p->sb_eff, sb_level, RK_T_BS, dt);
    p->eb_eff = ramp(p->eb_eff, in->rak_cmd == RK_CMD_EB ? 1.0 : 0.0, RK_T_BE, dt);
    double a_sb = in->sb_fail ? 0.0 : p->sb_eff * RK_A_SB;
    double a_eb = p->eb_eff * rk_a_eb(v);
    double a_demand = a_sb > a_eb ? a_sb : a_eb;
    double a_brake = a_demand * in->f_adh;
    /* wheel slide (N2): the demand is more than the rail gives. One event when it starts, one more per RK_SLIDE_PERIOD_S while it lasts. */
    if (a_demand > RK_ADH_LIMIT_MPS2 * in->f_adh && v > 0.0) {
        if (!p->sliding) {
            p->sliding = 1;
            p->slide_t_s = 0.0;
            p->slide_events++;
        } else {
            double t0 = p->slide_t_s;
            p->slide_t_s += dt;
            if ((long)(p->slide_t_s / RK_SLIDE_PERIOD_S) > (long)(t0 / RK_SLIDE_PERIOD_S)) {
                p->slide_events++;
            }
        }
    } else {
        p->sliding = 0;
    }

    double res = in->no_resistance ? 0.0 : RK_RES_C0 + RK_RES_C1 * v + RK_RES_C2 * v * v;
    double g = (grad != NULL) ? grad(grad_ctx, p->front_m) : 0.0;
    double a_drive = force / RK_TRAIN_MASS_KG - RK_G * g - res;   /* falling grade: g < 0 accelerates */

    double a = a_drive - a_brake;
    double v_new = v + a * dt;
    if (v_new < 0.0) {
        v_new = 0.0;                  /* brakes and resistance cannot reverse the train */
    }
    if (v == 0.0 && a <= 0.0) {
        v_new = 0.0;
        a = 0.0;
    }
    p->front_m += 0.5 * (v + v_new) * dt;
    p->v_mps = v_new;
    p->acc_mps2 = (v_new - v) / dt;
}
