/* Scenarios (brief section 11.5), selected with -s name in simd and trackd.
 * M2 defines normal, spad, spad_sbfail, base, campaign and radio_loss; M5 adds curve_overspeed; the others come with their features. */
#pragma once
#include "rk_msgs.h"
#include "rk_track_line1.h"

typedef enum {
    RK_PILOT_OBEY = 0, RK_PILOT_INATTENTIVE, RK_PILOT_OVERSPEED, RK_PILOT_AGGRESSIVE, RK_PILOT_HOLD, RK_PILOT_MANUAL
} rk_pilot_model_t;

typedef struct {
    const char       *name;
    int               start_tag;                       /* train A's front starts standing on this tag */
    rk_pilot_model_t  pilot;
    int               forced_aspect[RK_L1_N_SIG];      /* 0 = automatic, else RK_ASPECT_* forced by the scenario */
    double            sb_fail_from_s;                  /* < 0: never */
    double            radio_off_from_s, radio_off_to_s;/* < 0: never (trackd) */
    double            f_adh;                           /* adhesion factor on the true brakes */
    int               rain;
    double            timeout_s;                       /* a run ends after this long at the latest */
    uint32_t          seed;                            /* tacho noise PRNG */
} rk_scenario_t;

const rk_scenario_t *rk_scenario_find(const char *name);   /* NULL if unknown */
int                  rk_scenario_count(void);
const rk_scenario_t *rk_scenario_get(int i);
int                  rk_scenario_index(const rk_scenario_t *s);

/* Scenario name from the first line of a file (the SLM config stays fixed and the file selects the scenario). NULL on error. */
const rk_scenario_t *rk_scenario_load(const char *path);
