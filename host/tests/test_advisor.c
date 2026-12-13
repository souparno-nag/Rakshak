/* advisord's maths (brief 4.2 N2, 19 N2 extra): the features from the world, the logistic model of tools/train_advisor.py and
 * k = 0.9 - 0.2 p. The model's coefficients come from qnx/advisord/coeffs.h, written by the trainer; the reference vectors in that file are
 * computed by the trainer in Python, so this test also shows that the C code evaluates the model that was trained. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "advisor.h"
#include "rk_params.h"

static int g_fail, g_checks;
#define CHECK(cond, ...)                              \
    do {                                              \
        g_checks++;                                   \
        if (!(cond)) {                                \
            g_fail++;                                 \
            printf("  FAIL (line %d): ", __LINE__);   \
            printf(__VA_ARGS__);                      \
            printf("\n");                             \
        }                                             \
    } while (0)

int main(void)
{
    printf("sigmoid and k = 0.9 - 0.2 p\n");
    CHECK(rk_adv_sigmoid(0.0) == 0.5, "sigmoid(0) = 0.5");
    CHECK(rk_adv_sigmoid(40.0) > 0.999999 && rk_adv_sigmoid(-40.0) < 1e-6, "sigmoid saturates");
    CHECK(rk_adv_sigmoid(1.0) > rk_adv_sigmoid(0.5), "sigmoid rises");
    CHECK(fabs(rk_adv_k_of(0.0) - 0.9) < 1e-12 && fabs(rk_adv_k_of(1.0) - 0.7) < 1e-12 && fabs(rk_adv_k_of(0.5) - 0.8) < 1e-12, "k(0) 0.9, k(1) 0.7, k(0.5) 0.8");
    int ok = 1;
    const double ps[] = { NAN, -INFINITY, -5.0, -0.0, 1.0000001, 7.0, INFINITY };
    for (unsigned i = 0; i < sizeof ps / sizeof ps[0]; i++) {
        double k = rk_adv_k_of(ps[i]);
        ok = ok && k >= 0.7 && k <= 0.9;   /* whatever p is, k is in [0.7, 0.9]: the model alone can never leave the clamp of the channels */
    }
    CHECK(ok, "k is within [0.7, 0.9] for any p, NaN and infinities included");
    CHECK(rk_adv_k_of(NAN) == 0.9, "k for a NaN p is 0.9 (no advice)");

    printf("features\n");
    rk_adv_t a;
    rk_adv_out_t out;
    rk_adv_init(&a);
    rk_adv_step(&a, &(rk_adv_in_t){ 0 }, &out);
    CHECK(out.x[0] == 0.0 && out.x[1] == 0.0 && out.x[2] == 0.0, "a standing train, dry, not braking: all features 0");
    CHECK(out.p < 0.2 && out.k > 0.86, "dry and quiet: p %.3f (small), k %.3f (about 0.9)", out.p, out.k);
    rk_adv_init(&a);
    rk_adv_step(&a, &(rk_adv_in_t){ .rain = 1 }, &out);
    CHECK(out.x[0] == 1.0 && out.p > 0.75 && out.k < 0.76 && out.k >= 0.7, "rain alone: p %.3f (high), k %.3f", out.p, out.k);

    /* slide events per km over the last 2 km of travel; at 20 m/s a sample is 20 m */
    rk_adv_init(&a);
    double pos = 0.0;
    uint32_t ev = 0;
    for (int t = 0; t <= 10; t++) {
        rk_adv_step(&a, &(rk_adv_in_t){ .pos_m = pos, .slide_events = ev, .v_mps = 20.0 }, &out);
        pos += 20.0;
        ev += 1;
    }
    CHECK(out.x[1] == (double)RK_ADV_SLIDE_CAP, "10 events in 200 m: capped at %.0f per km (got %.2f)", (double)RK_ADV_SLIDE_CAP, out.x[1]);
    rk_adv_init(&a);
    pos = 0.0;
    ev = 0;
    double x1_100 = -1, x1_125 = -1, x1_151 = -1;
    for (int t = 0; t <= 151; t++) {
        if (t == 50) { ev = 1; }
        rk_adv_step(&a, &(rk_adv_in_t){ .pos_m = pos, .slide_events = ev, .v_mps = 20.0 }, &out);
        if (t == 100) { x1_100 = out.x[1]; }
        if (t == 125) { x1_125 = out.x[1]; }
        if (t == 151) { x1_151 = out.x[1]; }
        pos += 20.0;
    }
    CHECK(fabs(x1_100 - 0.5) < 1e-9, "one event in the last 2 km: 0.5 per km (%.3f)", x1_100);
    CHECK(fabs(x1_125 - 0.5) < 1e-9, "still in the window 25 s later (%.3f)", x1_125);
    CHECK(x1_151 == 0.0, "more than 2 km after the event: 0 (%.3f)", x1_151);
    rk_adv_init(&a);
    rk_adv_step(&a, &(rk_adv_in_t){ .pos_m = 100.0, .slide_events = 5 }, &out);
    rk_adv_step(&a, &(rk_adv_in_t){ .pos_m = 100.0, .slide_events = 5 }, &out);
    CHECK(isfinite(out.x[1]) && out.x[1] == 0.0, "a standing train gives no division by zero (%.3f)", out.x[1]);

    /* recent brake demand: mean over the last 60 samples of the demand as a fraction of the dry adhesion limit */
    rk_adv_init(&a);
    for (int t = 0; t < 30; t++) {
        rk_adv_step(&a, &(rk_adv_in_t){ .eb_effort = 1.0, .v_mps = 0.0 }, &out);   /* a_eb(0) = 0.95 = the limit: fraction 1 */
    }
    CHECK(fabs(out.x[2] - 1.0) < 1e-9, "full EB: demand fraction 1 (%.3f)", out.x[2]);
    for (int t = 0; t < 30; t++) {
        rk_adv_step(&a, &(rk_adv_in_t){ 0 }, &out);
    }
    CHECK(fabs(out.x[2] - 0.5) < 1e-9, "30 s of EB and 30 s of none: mean 0.5 (%.3f)", out.x[2]);
    for (int t = 0; t < 60; t++) {
        rk_adv_step(&a, &(rk_adv_in_t){ 0 }, &out);
    }
    CHECK(out.x[2] == 0.0, "the window is 60 s: all forgotten after 60 quiet samples (%.3f)", out.x[2]);
    rk_adv_init(&a);
    rk_adv_step(&a, &(rk_adv_in_t){ .sb_effort = 1.0, .v_mps = 30.0 }, &out);
    CHECK(fabs(out.x[2] - RK_A_SB / RK_ADH_LIMIT_MPS2) < 1e-9, "full SB: %.3f of the limit (0.6 / 0.95)", out.x[2]);

    /* bad input never gives a NaN to the output: it gives no advice (K 0.9) */
    rk_adv_init(&a);
    rk_adv_step(&a, &(rk_adv_in_t){ .pos_m = NAN, .slide_events = 1, .sb_effort = NAN, .v_mps = INFINITY }, &out);
    CHECK(isfinite(out.p) && isfinite(out.k) && out.k >= 0.7 && out.k <= 0.9, "NaN in the world: p %.3f k %.3f finite and in range", out.p, out.k);

    printf("the trained model\n");
    CHECK(RK_ADV_NF == 3, "three features: rain, slide events per km, recent brake demand");
    CHECK(rk_adv_p_of((double[]){ 1.0, 0.0, 0.0 }) > rk_adv_p_of((double[]){ 0.0, 0.0, 0.0 }) + 0.5, "rain raises p a lot");
    CHECK(rk_adv_p_of((double[]){ 0.0, 3.0, 0.5 }) > rk_adv_p_of((double[]){ 0.0, 0.0, 0.5 }), "slide events per km raise p");
    CHECK(rk_adv_p_of((double[]){ 0.0, 0.0, 0.0 }) < 0.2, "dry and quiet: p below 0.2");
    for (int i = 0; i < RK_ADV_REF_N; i++) {
        double p = rk_adv_p_of(RK_ADV_REF_X[i]);
        CHECK(fabs(p - RK_ADV_REF_P[i]) < 1e-9, "reference vector %d: C gives %.12f, the trainer gave %.12f", i, p, RK_ADV_REF_P[i]);
    }
    printf("%d checks, %d failures\n%s\n", g_checks, g_fail, g_fail == 0 ? "PASS" : "FAIL");
    return g_fail == 0 ? 0 : 1;
}
