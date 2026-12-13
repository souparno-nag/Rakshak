#include "rk_scenarios.h"
#include <stdio.h>
#include <string.h>

#define NA (-1.0)
#define S(n) ((n) - 1)   /* signal number to forced_aspect index */
#define NO_B 0, 0, 0.0, 0.0, 0.0   /* no train B */

static const rk_scenario_t scenarios[] = {
    /* normal: all automatic, OBEY; no SB or EB; stops before S6 (about 7 min) */
    { "normal", 0, RK_PILOT_OBEY, { 0 }, NA, NA, NA, 1.0, 0, 900.0, 1u, NO_B },
    /* spad: S2 forced RED, INATTENTIVE pilot */
    { "spad", 0, RK_PILOT_INATTENTIVE, { [S(2)] = RK_ASPECT_RED }, NA, NA, NA, 1.0, 0, 600.0, 1u, NO_B },
    /* spad_sbfail: as spad, service brake fails from t = 0 */
    { "spad_sbfail", 0, RK_PILOT_INATTENTIVE, { [S(2)] = RK_ASPECT_RED }, 0.0, NA, NA, 1.0, 0, 600.0, 1u, NO_B },
    /* base: S2 forced RED, OBEY; faults come from the fault scripts (M3, M4) */
    { "base", 0, RK_PILOT_OBEY, { [S(2)] = RK_ASPECT_RED }, NA, NA, NA, 1.0, 0, 600.0, 1u, NO_B },
    /* campaign: S1 forced RED, HOLD: the train stays still while faults are injected */
    { "campaign", 0, RK_PILOT_HOLD, { [S(1)] = RK_ASPECT_RED }, NA, NA, NA, 1.0, 0, 3600.0, 1u, NO_B },
    /* curve_overspeed: start on the 2,000 m tag (index 2), OVERSPEED holds 110 km/h; SB before the 75 km/h curve at 4,200 m.
     * The run ends at 150 s, well after the curve (it would otherwise go on to S6). */
    { "curve_overspeed", 2, RK_PILOT_OVERSPEED, { 0 }, NA, NA, NA, 1.0, 0, 150.0, 1u, NO_B },
    /* radio_loss: S3 forced RED, OBEY, radio off from t = 60 to 80 s */
    { "radio_loss", 0, RK_PILOT_OBEY, { [S(3)] = RK_ASPECT_RED }, NA, 60.0, 80.0, 1.0, 0, 900.0, 1u, NO_B },
    /* rear_end (N1): start on the 5,000 m tag (index 6); S3 is defective (UNKNOWN); train B stands at 6,300 to 6,700, same direction;
     * AGGRESSIVE stops at S3, presses OVERRIDE after 5 s, then aims for 60 km/h. */
    /* adhesion_ai (N2): spad on slippery rail: f_adh 0.75 and rain, the service brake works. Run twice: advisord not running, then running. */
    { "adhesion_ai", 0, RK_PILOT_INATTENTIVE, { [S(2)] = RK_ASPECT_RED }, NA, NA, NA, 0.75, 1, 600.0, 1u, NO_B },
    /* adhesion_ai_sbfail: the harder variant: the service brake is out as well */
    { "adhesion_ai_sbfail", 0, RK_PILOT_INATTENTIVE, { [S(2)] = RK_ASPECT_RED }, 0.0, NA, NA, 0.75, 1, 600.0, 1u, NO_B },
    { "rear_end", 6, RK_PILOT_AGGRESSIVE, { [S(3)] = RK_FORCE_UNKNOWN }, NA, NA, NA, 1.0, 0, 600.0, 1u, 1, +1, 6700.0, 400.0, 0.0 },
};

int rk_scenario_count(void)
{
    return (int)(sizeof scenarios / sizeof scenarios[0]);
}

const rk_scenario_t *rk_scenario_get(int i)
{
    return (i >= 0 && i < rk_scenario_count()) ? &scenarios[i] : NULL;
}

const rk_scenario_t *rk_scenario_find(const char *name)
{
    for (int i = 0; i < rk_scenario_count(); i++) {
        if (strcmp(scenarios[i].name, name) == 0) {
            return &scenarios[i];
        }
    }
    return NULL;
}

int rk_scenario_index(const rk_scenario_t *s)
{
    return (int)(s - scenarios);
}

const rk_scenario_t *rk_scenario_load(const char *path)
{
    char line[64];
    FILE *f = fopen(path, "r");
    if (f == NULL) {
        return NULL;
    }
    const char *got = fgets(line, sizeof line, f);
    fclose(f);
    if (got == NULL) {
        return NULL;
    }
    line[strcspn(line, " \t\r\n")] = '\0';
    return rk_scenario_find(line);
}
