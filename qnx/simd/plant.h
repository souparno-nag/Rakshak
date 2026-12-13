/* Train A physics (brief section 11.2). Pure and portable: no OS calls, no I/O, no globals. SI units. */
#pragma once
#include <stdint.h>
#include "curves.h"   /* rk_grad_fn */
#include "rk_params.h"

typedef struct {
    double front_m;      /* position of the front end */
    double v_mps;
    double acc_mps2;     /* last step's acceleration */
    double sb_eff;       /* service brake effort, 0..1 of the handle level */
    double eb_eff;       /* emergency brake effort, 0..1 */
    int    notch;        /* notch actually applied this step (after lockout) */
    int    lockout;      /* traction lockout: stays on until the throttle returns to notch 0 */
    double cmd_time_s;   /* how long a Rakshak SB/EB has been active */
    int    sliding;      /* N2: the braking demand is above what the adhesion allows (RK_ADH_LIMIT_MPS2 * f_adh) */
    uint32_t slide_events; /* N2: wheel-slide events so far: one when a slide starts, one more for every second it lasts */
    double slide_t_s;    /* how long the current slide has lasted */
} rk_plant_t;

typedef struct {
    int    notch;        /* pilot's throttle 0..8 */
    double handle;       /* pilot's service brake handle 0..1 */
    int    rak_cmd;      /* RK_CMD_*: what braked applies (EB when its heartbeat is stale) */
    double f_adh;        /* adhesion factor on the true brakes (1 = dry) */
    int    sb_fail;      /* service brake effort is zero */
    int    no_resistance;/* test only: disable running resistance */
} rk_plant_in_t;

void rk_plant_init(rk_plant_t *p, double front_m);
void rk_plant_step(rk_plant_t *p, const rk_plant_in_t *in, double dt, rk_grad_fn grad, const void *grad_ctx);
