/* Pilot models (brief section 11.4). Pure and portable. The cab auto-ACK logic lives in simd's main loop. */
#pragma once
#include "rk_scenarios.h"

typedef struct {
    rk_pilot_model_t model;
    double v_mps, front_m;
    int    vperm_valid;       /* channel A's status is present and fresh */
    double v_perm_mps;
    int    manual_notch;      /* MANUAL pilot: from the DMI */
    double manual_handle;
    int    atp_status;        /* channel A's supervision status (RK_ST_*): OBEY brakes when it is IndS or worse */
    double eoa_m;             /* position of the next red signal the pilot knows of (the end of authority), < 0: none */
} rk_pilot_in_t;

typedef struct { int notch; double handle; double v_target_mps; } rk_pilot_out_t;

/* Speed the pilot aims for: ceiling, look-ahead braking for speed drops, 3 km/h margin. OBEY also plans the stop at eoa_m and
 * stays 5 km/h under channel A's permitted speed. The planning (pilot.c: plan_speed) keeps OBEY inside the indication curve. */
double rk_pilot_target(const rk_pilot_in_t *in);
void   rk_pilot_step(const rk_pilot_in_t *in, rk_pilot_out_t *out);
