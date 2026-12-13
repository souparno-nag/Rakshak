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
    double standstill_s;      /* how long the train has stood still */
    int    overridden;        /* AGGRESSIVE: has pressed OVERRIDE */
} rk_pilot_in_t;

typedef struct { int notch; double handle; double v_target_mps; } rk_pilot_out_t;

/* Speed the pilot aims for: ceiling, look-ahead braking for speed drops, 3 km/h margin. OBEY also plans the stop at eoa_m and
 * stays 5 km/h under channel A's permitted speed. The planning (pilot.c: plan_speed) keeps OBEY inside the indication curve. */
double rk_pilot_target(const rk_pilot_in_t *in);

/* N1. A pilot who obeys: OBEY, and AGGRESSIVE until it has pressed OVERRIDE. It brakes for indications and closes the throttle
 * while Rakshak's command is applied; an AGGRESSIVE pilot after OVERRIDE does neither. */
int rk_pilot_obeys(const rk_pilot_in_t *in);

/* N1. The AGGRESSIVE pilot presses OVERRIDE once: at standstill, 5 s after stopping within 200 m before the defective signal
 * (eoa_m). After that it aims for 60 km/h whatever the ceiling. */
int rk_pilot_wants_override(const rk_pilot_in_t *in);
void   rk_pilot_step(const rk_pilot_in_t *in, rk_pilot_out_t *out);
