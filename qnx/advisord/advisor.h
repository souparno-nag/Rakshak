/* The adhesion advisor's maths (brief 4.2 N2, 19 N2 extra). Pure and portable: no OS calls, no I/O, no clocks; the caller calls
 * rk_adv_step() once a second with what /rakshak_world says. Non-vital: the channels clamp whatever it publishes (libatp: K_safe stays
 * in [0.5, 0.9], so the advisor can only tighten), and when it is silent they use 0.9.
 *
 * Features (tools/train_advisor.py trains the model on synthetic data and writes coeffs.h):
 *   x0 rain, 0 or 1;
 *   x1 wheel-slide events per km over the last 2 km travelled (at least a 0.5 km denominator, capped);
 *   x2 mean braking demand over the last 60 samples, as a fraction of the dry adhesion limit.
 * p = sigmoid(w . x + b) is the probability of low adhesion; the advisor publishes k = 0.9 - 0.2 p (so k is in [0.7, 0.9]). */
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>
#include "curves.h"      /* rk_a_eb */
#include "rk_params.h"
#include "coeffs.h"

#define RK_ADV_WINDOW_M   2000.0     /* distance the slide events are counted over */
#define RK_ADV_MIN_KM     0.5        /* the shortest distance used as the denominator: a few metres must not give a huge rate */
#define RK_ADV_HIST       512        /* samples kept (at 1 Hz: more than 2 km at any speed above 4 m/s, and at a standstill the oldest are overwritten) */
#define RK_ADV_DEMAND_N   60         /* samples averaged for the demand */

typedef struct {
    int      rain;
    double   pos_m;                   /* train A's front (the world's truth: the advisor is non-vital and may use it) */
    uint32_t slide_events;            /* cumulative */
    double   sb_effort, eb_effort;    /* 0..1 of the true brakes */
    double   v_mps;
} rk_adv_in_t;

typedef struct {
    double x[RK_ADV_NF];
    double p, k;
} rk_adv_out_t;

typedef struct {
    double   pos[RK_ADV_HIST];
    uint32_t ev[RK_ADV_HIST];
    int      head, n;                 /* head: index of the next write; n: samples stored */
    double   dem[RK_ADV_DEMAND_N];
    int      dhead, dn;
} rk_adv_t;

static inline double rk_adv_sigmoid(double z)
{
    if (z >= 0.0) {
        return 1.0 / (1.0 + exp(-z));
    }
    double e = exp(z);
    return e / (1.0 + e);
}

static inline double rk_adv_p_of(const double x[RK_ADV_NF])
{
    double z = RK_ADV_B;
    for (int i = 0; i < RK_ADV_NF; i++) {
        z += RK_ADV_W[i] * x[i];
    }
    return rk_adv_sigmoid(z);
}

/* k = 0.9 - 0.2 p, with p clamped to [0, 1] and a NaN meaning "no advice" (0.9): k is always in [0.7, 0.9]. */
static inline double rk_adv_k_of(double p)
{
    if (!(p > 0.0)) {
        return RK_K_SAFE;
    }
    if (p > 1.0) {
        p = 1.0;
    }
    return RK_K_SAFE - 0.2 * p;
}

static inline void rk_adv_init(rk_adv_t *a)
{
    memset(a, 0, sizeof *a);
}

/* One sample (1 Hz). Non-finite inputs are treated as "nothing observed" so the output is always finite. */
static inline void rk_adv_step(rk_adv_t *a, const rk_adv_in_t *in, rk_adv_out_t *out)
{
    double pos = isfinite(in->pos_m) ? in->pos_m : 0.0;
    double sb = isfinite(in->sb_effort) ? in->sb_effort : 0.0;
    double eb = isfinite(in->eb_effort) ? in->eb_effort : 0.0;
    double v = isfinite(in->v_mps) && in->v_mps > 0.0 ? in->v_mps : 0.0;

    /* demand: the stronger of the two brakes, as a fraction of the dry limit */
    double d_sb = sb * RK_A_SB, d_eb = eb * rk_a_eb(v);
    double demand = (d_sb > d_eb ? d_sb : d_eb) / RK_ADH_LIMIT_MPS2;
    demand = demand < 0.0 ? 0.0 : (demand > 1.0 ? 1.0 : demand);
    a->dem[a->dhead] = demand;
    a->dhead = (a->dhead + 1) % RK_ADV_DEMAND_N;
    if (a->dn < RK_ADV_DEMAND_N) {
        a->dn++;
    }
    double sum = 0.0;
    for (int i = 0; i < a->dn; i++) {
        sum += a->dem[i];
    }

    /* slide events per km over the last RK_ADV_WINDOW_M of travel: the newest stored sample at least that far behind, else the oldest */
    a->pos[a->head] = pos;
    a->ev[a->head] = in->slide_events;
    a->head = (a->head + 1) % RK_ADV_HIST;
    if (a->n < RK_ADV_HIST) {
        a->n++;
    }
    int newest = (a->head + RK_ADV_HIST - 1) % RK_ADV_HIST;
    int anchor = (a->head + RK_ADV_HIST - a->n) % RK_ADV_HIST;   /* the oldest stored */
    for (int i = 1; i < a->n; i++) {                              /* walk back from the sample before the newest */
        int idx = (newest + RK_ADV_HIST - i) % RK_ADV_HIST;
        if (a->pos[idx] <= pos - RK_ADV_WINDOW_M) {
            anchor = idx;
            break;
        }
    }
    double km = (pos - a->pos[anchor]) / 1000.0;
    km = km < RK_ADV_MIN_KM ? RK_ADV_MIN_KM : km;
    uint32_t de = in->slide_events - a->ev[anchor];
    double per_km = (a->n > 1 ? (double)de : 0.0) / km;
    per_km = per_km > RK_ADV_SLIDE_CAP ? RK_ADV_SLIDE_CAP : per_km;

    out->x[0] = in->rain ? 1.0 : 0.0;
    out->x[1] = per_km;
    out->x[2] = sum / (double)a->dn;
    out->p = rk_adv_p_of(out->x);
    out->k = rk_adv_k_of(out->p);
}
