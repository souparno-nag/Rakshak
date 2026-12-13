/* Plant model against the true stopping distances of brief section 9.11 (reference simulate_stop: flat, no resistance):
 * SB from 110 km/h 839 m, EB from 110 598 m, SB from 80 456 m, EB from 80 312 m. Plus behavioural checks.
 * Tolerance 2 m: the reference integrates v then x with dt = 10 ms, the plant uses the trapezoid rule. */
#include <math.h>
#include <stdio.h>
#include "plant.h"
#include "pilot.h"
#include "rk_msgs.h"

static int g_fail, g_checks;

static void expect(int cond, const char *what)
{
    g_checks++;
    if (!cond) {
        printf("FAIL %s\n", what);
        g_fail++;
    }
}

static double stop_distance(double v0_kmh, int cmd, int no_res, double f_adh)
{
    rk_plant_t p;
    rk_plant_init(&p, 0.0);
    p.v_mps = v0_kmh * RK_KMH;
    rk_plant_in_t in = { 0, 0.0, cmd, f_adh, 0, no_res };
    for (int i = 0; i < 100000 && p.v_mps > 0.0; i++) {
        rk_plant_step(&p, &in, RK_SIM_DT_S, NULL, NULL);
    }
    return p.front_m;
}

static void check_dist(const char *what, double got, double want)
{
    char msg[128];
    snprintf(msg, sizeof msg, "%s: %.2f m (want %.0f +-2)", what, got, want);
    printf("  %s\n", msg);
    expect(fabs(got - want) <= 2.0, msg);
}

int main(void)
{
    printf("true stopping distances (flat, no resistance)\n");
    check_dist("SB from 110", stop_distance(110, RK_CMD_SB, 1, 1.0), 839.0);
    check_dist("EB from 110", stop_distance(110, RK_CMD_EB, 1, 1.0), 598.0);
    check_dist("SB from 80", stop_distance(80, RK_CMD_SB, 1, 1.0), 456.0);
    check_dist("EB from 80", stop_distance(80, RK_CMD_EB, 1, 1.0), 312.0);
    expect(stop_distance(110, RK_CMD_EB, 0, 1.0) < stop_distance(110, RK_CMD_EB, 1, 1.0), "resistance shortens the stop");
    expect(stop_distance(110, RK_CMD_EB, 1, 0.75) > stop_distance(110, RK_CMD_EB, 1, 1.0), "low adhesion lengthens the stop");

    /* SB failure: service brake has no effect. */
    {
        rk_plant_t p;
        rk_plant_init(&p, 0.0);
        p.v_mps = 30.0;
        rk_plant_in_t in = { 0, 0.0, RK_CMD_SB, 1.0, 1, 1 };
        for (int i = 0; i < 1000; i++) {
            rk_plant_step(&p, &in, RK_SIM_DT_S, NULL, NULL);
        }
        expect(p.v_mps == 30.0, "sb_fail: speed unchanged under SB");
    }

    /* Traction: starts from rest, 0.45 m/s^2 at notch 8 less resistance; cut 0.5 s after a Rakshak command;
     * lockout persists until the throttle is back at notch 0. */
    {
        rk_plant_t p;
        rk_plant_init(&p, 0.0);
        rk_plant_in_t in = { 8, 0.0, RK_CMD_NONE, 1.0, 0, 0 };
        for (int i = 0; i < 100; i++) {
            rk_plant_step(&p, &in, RK_SIM_DT_S, NULL, NULL);
        }
        expect(p.v_mps > 0.40 && p.v_mps < 0.46, "notch 8 gives about 0.45 m/s^2 from rest");
        in.rak_cmd = RK_CMD_SB;
        for (int i = 0; i < 49; i++) {
            rk_plant_step(&p, &in, RK_SIM_DT_S, NULL, NULL);
        }
        expect(p.notch == 8 && !p.lockout, "traction still on before 0.5 s");
        for (int i = 0; i < 3; i++) {
            rk_plant_step(&p, &in, RK_SIM_DT_S, NULL, NULL);
        }
        expect(p.notch == 0 && p.lockout, "traction cut after 0.5 s");
        in.rak_cmd = RK_CMD_NONE;
        rk_plant_step(&p, &in, RK_SIM_DT_S, NULL, NULL);
        expect(p.notch == 0 && p.lockout, "lockout persists with the throttle up");
        in.notch = 0;
        rk_plant_step(&p, &in, RK_SIM_DT_S, NULL, NULL);
        in.notch = 8;
        rk_plant_step(&p, &in, RK_SIM_DT_S, NULL, NULL);
        expect(p.notch == 8 && !p.lockout, "lockout cleared after the throttle returned to 0");
    }

    /* Standstill on the flat: tachos need exactly 0; a held train stays at 0. */
    {
        rk_plant_t p;
        rk_plant_init(&p, 0.0);
        rk_plant_in_t in = { 0, 1.0, RK_CMD_NONE, 1.0, 0, 0 };
        for (int i = 0; i < 100; i++) {
            rk_plant_step(&p, &in, RK_SIM_DT_S, NULL, NULL);
        }
        expect(p.v_mps == 0.0 && p.front_m == 0.0, "stays at standstill");
    }

    /* Pilot: at the start INATTENTIVE aims for 57 km/h (60 limit), and slows for the 75 km/h curve ahead. */
    {
        rk_pilot_in_t pi = { RK_PILOT_INATTENTIVE, 0.0, 650.0, 0, 0.0, 0, 0.0, 0, -1.0, 0.0, 0 };
        expect(fabs(rk_pilot_target(&pi) - 57.0 * RK_KMH) < 1e-9, "target 57 km/h at the start");
        pi.front_m = 2000.0;
        expect(fabs(rk_pilot_target(&pi) - 107.0 * RK_KMH) < 1e-9, "target 107 km/h on the 110 stretch");
        pi.front_m = 4100.0;
        expect(rk_pilot_target(&pi) < 100.0 * RK_KMH, "look-ahead brakes for the 75 km/h curve at 4100 m");
        pi.front_m = 4400.0;
        expect(fabs(rk_pilot_target(&pi) - 72.0 * RK_KMH) < 1e-9, "target 72 km/h in the curve");
        pi.front_m = 4900.0;
        expect(fabs(rk_pilot_target(&pi) - 72.0 * RK_KMH) < 1e-9, "rear still in the curve at 4900 m (400 m train)");
        pi.front_m = 5250.0;
        expect(fabs(rk_pilot_target(&pi) - 107.0 * RK_KMH) < 1e-9, "limit rises once the rear has cleared");
    }

    /* N2: wheel-slide events. The adhesion limit is RK_ADH_LIMIT_MPS2 (the strongest EB band, 0.95) times f_adh. Braking demand above it
     * is a slide: one event when it starts and one more for every second it lasts (wheel-slide protection cycles). The actual
     * deceleration is still scaled by f_adh (brief 11.2). Dry rail never slides. */
    printf("wheel-slide events (N2)\n");
    {
        struct { const char *what; double v0; int cmd; double f; int want_events; } c[] = {
            { "dry, EB from 110", 110, RK_CMD_EB, 1.0, 0 },
            { "dry, SB from 110", 110, RK_CMD_SB, 1.0, 0 },
            { "f_adh 0.75, SB from 110 (0.60 is below 0.71)", 110, RK_CMD_SB, 0.75, 0 },
            { "f_adh 0.75, EB from 110 (0.75 and more is above 0.71)", 110, RK_CMD_EB, 0.75, 1 },
            { "f_adh 0.50, SB from 110 (0.60 is above 0.475)", 110, RK_CMD_SB, 0.50, 1 },
        };
        for (unsigned i = 0; i < sizeof c / sizeof c[0]; i++) {
            rk_plant_t p;
            rk_plant_init(&p, 0.0);
            p.v_mps = c[i].v0 * RK_KMH;
            rk_plant_in_t in = { 0, 0.0, c[i].cmd, c[i].f, 0, 1 };
            for (int n = 0; n < 100000 && p.v_mps > 0.0; n++) {
                rk_plant_step(&p, &in, RK_SIM_DT_S, NULL, NULL);
            }
            char msg[160];
            snprintf(msg, sizeof msg, "%s: %u slide events", c[i].what, (unsigned)p.slide_events);
            printf("  %s\n", msg);
            expect(c[i].want_events == 0 ? p.slide_events == 0 : p.slide_events >= (unsigned)c[i].want_events, msg);
        }
        /* several events in a long slide, and none again once the demand is gone */
        rk_plant_t p;
        rk_plant_init(&p, 0.0);
        p.v_mps = 110.0 * RK_KMH;
        rk_plant_in_t in = { 0, 0.0, RK_CMD_EB, 0.75, 0, 1 };
        for (int n = 0; n < 100000 && p.v_mps > 0.0; n++) {
            rk_plant_step(&p, &in, RK_SIM_DT_S, NULL, NULL);
        }
        expect(p.slide_events >= 8, "an EB stop on f_adh 0.75 slides for many seconds: several events (one per second)");
        unsigned before = p.slide_events;
        in.rak_cmd = RK_CMD_NONE;
        for (int n = 0; n < 500; n++) {
            rk_plant_step(&p, &in, RK_SIM_DT_S, NULL, NULL);
        }
        expect(p.slide_events == before && !p.sliding, "no events once braking has stopped");
        /* an event does not change the physics: the same train, the same stop */
        expect(stop_distance(110, RK_CMD_EB, 1, 0.75) > 598.0 / 0.80, "the stop is still longer on low adhesion");
    }

    printf("%d checks, %d failures\n%s\n", g_checks, g_fail, g_fail == 0 ? "PASS" : "FAIL");
    return g_fail == 0 ? 0 : 1;
}
