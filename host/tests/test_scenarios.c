/* Closed-loop scenario tests on the host: the pilot models (qnx/simd/pilot.c), the plant (plant.c), one libatp channel and a
 * mini braked, stepped at 50 ms per cycle much faster than real time. They check the behaviour brief section 11.5 expects of
 * `normal`, `base`, `spad`, `spad_sbfail`, `curve_overspeed` and `radio_loss` before the same runs are made on the VM
 * (scripts/run_scenarios.sh). TRACE=<scenario> [TRACE_FROM=<m>] prints a line per second of that run. Differences from the VM: one channel (the other is identical by P3), tacho noise from a different
 * generator, the pilot decides every 50 ms rather than every 10 ms, braked starts in RUN. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "atp_world.h"
#include "pilot.h"
#include "advisor.h"
#include "rk_scenarios.h"

#define KMH RK_KMH
static const rk_trackdb_t *DB;
static rk_atp_state_t S;   /* ~1.6 MB: static */
static tw_t W;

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

typedef struct {
    double first_stop_m;              /* where the train first came to a standstill (rear_end: before S3) */
    double v_first_os_sb_kmh;         /* speed at the first SB command in ON_SIGHT, -1 = none */
    double max_os_kmh;                /* highest speed in ON_SIGHT */
    int    on_sight_cycles;
    double gap_m;                     /* B's rear minus A's front at the end (N1), 0 without B */
    double stop_m, eoa_m, max_kmh, v_at_4200_kmh;
    double first_i, first_w, first_sb, first_eb;      /* positions, -1 = never */
    double first_sb_t, last_sb_t;
    int    sb_cycles, eb_cycles, spads, restarted_after_stop;
    double k_min, k_max, p_last;      /* N2: K_safe the channel used (min and max over the run), the advisor's last p */
    unsigned slides;                  /* N2: wheel-slide events */
    double end_t;
} result_t;

static uint64_t rng = 88172645463325252ull;
static double rnd(void)
{
    rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
    return (double)(rng >> 11) / 9007199254740992.0;
}
static double gauss(void) { double s = 0; for (int i = 0; i < 12; i++) { s += rnd(); } return s - 6.0; }

/* trackd's aspects (brief 11.1): S6 back to S1, forced aspects win. */
static void aspects(const rk_scenario_t *sc, int asp[RK_L1_N_SIG])
{
    asp[RK_L1_N_SIG - 1] = RK_ASPECT_RED;
    for (int i = RK_L1_N_SIG - 2; i >= 0; i--) {
        if (sc->forced_aspect[i] != 0) { asp[i] = rk_forced_aspect(sc->forced_aspect[i]); }
        else if (asp[i + 1] == RK_ASPECT_RED || asp[i + 1] == RK_ASPECT_UNKNOWN) { asp[i] = RK_ASPECT_YELLOW; }
        else if (asp[i + 1] == RK_ASPECT_YELLOW) { asp[i] = RK_ASPECT_DYELLOW; }
        else { asp[i] = RK_ASPECT_GREEN; }
    }
}

/* advisor: 0 = advisord not running (no advice), 1 = advisord running (advisor.h once a second, as qnx/advisord does it) */
static result_t run_scenario(const char *name, int advisor)
{
    const rk_scenario_t *sc = rk_scenario_find(name);
    result_t r;
    memset(&r, 0, sizeof r);
    r.first_i = r.first_w = r.first_sb = r.first_eb = -1;
    r.first_sb_t = r.last_sb_t = -1;
    r.first_stop_m = r.v_first_os_sb_kmh = -1;
    r.k_min = 2.0;
    r.k_max = 0.0;
    if (sc == NULL) { CHECK(0, "unknown scenario %s", name); return r; }
    rng = 88172645463325252ull + sc->seed;
    tw_init(&W, sc->start_tag, rk_l1_tag_pos[sc->start_tag], 0.0);
    W.closed_loop = 1;
    W.with_resistance = 1;
    W.sb_fail = sc->sb_fail_from_s == 0.0;
    W.f_adh = sc->f_adh;
    rk_adv_t adv;
    rk_adv_init(&adv);
    int asp[RK_L1_N_SIG];
    aspects(sc, asp);
    memcpy(W.aspect, asp, sizeof asp);
    r.eoa_m = rk_l1_sig_pos[RK_L1_N_SIG - 1];
    double pilot_eoa_m = r.eoa_m;   /* what the pilot knows: the first forced danger signal ahead, else S6 */
    for (int i = 0; i < RK_L1_N_SIG; i++) {
        if (rk_l1_sig_pos[i] > W.x && rk_forced_is_danger(sc->forced_aspect[i])) { pilot_eoa_m = r.eoa_m = rk_l1_sig_pos[i]; break; }
    }
    double b_rear = sc->b_front_m - sc->b_len_m;
    if (sc->b_present) {   /* train B stands ahead: it is in every radio message (trackd, 1 Hz) and the run's final target is the peer EOA */
        rk_peer_t *p = &W.peer[0];
        memset(p, 0, sizeof *p);
        p->id = 2; p->valid = 1; p->dir = sc->b_dir; p->front_m = sc->b_front_m; p->rear_m = b_rear; p->v_mps = sc->b_v_mps;
        r.eoa_m = b_rear - RK_PEER_MARGIN_M - RK_SVL_OFFSET;
    }
    rk_frame_t f0;
    tw_next_frame(&W, &f0);
    rk_atp_init(&S);
    rk_atp_state_from_frame(&S, &f0, DB);

    rk_pilot_out_t po;
    memset(&po, 0, sizeof po);
    rk_pilot_in_t pin = { sc->pilot, 0, W.x, 1, 0, 0, 0.0, 0, pilot_eoa_m, 0.0, 0 };
    double standstill_s = 0, last_ack_s = -100;
    int ever_moved = 0, stopped_once = 0;
    uint32_t sig_passed = 0;
    double prev_x = W.x;
    for (int cyc = 0; cyc < (int)(sc->timeout_s / RK_T_CYCLE_S); cyc++) {
        double t = (double)(W.k) * RK_T_CYCLE_S;
        if (sc->radio_off_from_s >= 0 && t >= sc->radio_off_from_s && t < sc->radio_off_to_s) { W.radio_on = 0; } else { W.radio_on = 1; }
        W.sb_fail = sc->sb_fail_from_s >= 0 && t >= sc->sb_fail_from_s;
        rk_frame_t f;
        tw_next_frame(&W, &f);
        if (W.v > 0.0) {                            /* tacho noise, as simd (the frame is sealed again) */
            f.v_a_mps *= 1.0 + RK_TACHO_NOISE_SIGMA * gauss();
            f.v_b_mps *= 1.0 + RK_TACHO_NOISE_SIGMA * gauss();
        }
        f.crc32 = rk_frame_crc(&f);
        rk_vote_t v;
        rk_atp_dbg_t d;
        rk_atp_step(&S, &f, DB, &v, &d);
        if (v.k_safe_used < r.k_min) { r.k_min = v.k_safe_used; }
        if (v.k_safe_used > r.k_max) { r.k_max = v.k_safe_used; }
        if (advisor && (W.k % 20) == 0) {   /* advisord: once a second it reads the world and publishes k (inputd stamps it with the frame's logic time) */
            rk_adv_out_t ao;
            rk_adv_in_t ai = { sc->rain, W.x, W.plant.slide_events, W.plant.sb_eff, W.plant.eb_eff, W.v };
            rk_adv_step(&adv, &ai, &ao);
            W.k_advice = ao.k;
            W.advice_t_ns = tw_t_ns(&W);
            r.p_last = ao.p;
        }
        rk_atp_seal_vote(&v, 0, rk_atp_digest(&S, &v));
        tw_apply_vote(&W, &v);

        if (W.v > r.max_kmh * KMH) { r.max_kmh = W.v / KMH; }
        if (W.v > 0) { ever_moved = 1; }
        standstill_s = W.v == 0.0 ? standstill_s + RK_T_CYCLE_S : 0.0;
        /* the pilot's auto-ACK (brief 11.4) */
        int need_ack = W.brake_state == RK_BRK_EB_LATCHED || v.mode == RK_MODE_STANDBY || v.mode == RK_MODE_TRIP || v.cmd != RK_CMD_NONE;
        if (sc->pilot != RK_PILOT_MANUAL && need_ack && standstill_s >= 2.0 && t - last_ack_s >= 3.0) { W.ack_seq++; last_ack_s = t; }
        if (stopped_once && W.v > 1.0) { r.restarted_after_stop = 1; }
        if (ever_moved && W.v == 0.0) { stopped_once = 1; if (r.first_stop_m < 0) { r.first_stop_m = W.x; } }
        if (v.mode == RK_MODE_ON_SIGHT) {
            r.on_sight_cycles++;
            if (W.v / KMH > r.max_os_kmh) { r.max_os_kmh = W.v / KMH; }
            if (r.v_first_os_sb_kmh < 0 && v.cmd == RK_CMD_SB) { r.v_first_os_sb_kmh = W.v / KMH; }
        }

        pin.model = sc->pilot;
        pin.standstill_s = standstill_s;
        if (rk_pilot_wants_override(&pin)) { W.override_seq++; pin.overridden = 1; }   /* AGGRESSIVE (N1), as simd */
        pin.v_mps = W.v;
        pin.front_m = W.x;
        pin.vperm_valid = 1;
        pin.v_perm_mps = v.v_perm_mps;
        pin.atp_status = (int)v.status;
        rk_pilot_step(&pin, &po);
        if (sc->pilot != RK_PILOT_MANUAL && W.v == 0.0 && W.brake_state == RK_BRK_EB_LATCHED) { po.notch = 0; }
        if (rk_pilot_obeys(&pin) && W.applied != RK_CMD_NONE) { po.notch = 0; }   /* as simd */
        W.pilot_notch = po.notch;
        W.pilot_handle = po.handle;

        if (r.first_i < 0 && v.status == RK_ST_INDS) { r.first_i = W.x; }
        if (r.first_w < 0 && v.status == RK_ST_WAS) { r.first_w = W.x; }
        if (W.applied == RK_CMD_SB) {
            r.sb_cycles++;
            if (r.first_sb < 0) { r.first_sb = W.x; r.first_sb_t = t; }
            r.last_sb_t = t;
        }
        if (W.applied == RK_CMD_EB && ever_moved) {
            r.eb_cycles++;
            if (r.first_eb < 0) { r.first_eb = W.x; }
        }
        for (int i = 0; i < RK_L1_N_SIG; i++) {
            if (!(sig_passed & (1u << i)) && rk_l1_sig_pos[i] > prev_x && rk_l1_sig_pos[i] <= W.x) {
                sig_passed |= 1u << i;
                /* a SPAD is passing a danger signal without authority: OVERRIDE (ON_SIGHT) is the authority */
                if ((asp[i] == RK_ASPECT_RED || asp[i] == RK_ASPECT_UNKNOWN) && v.mode != RK_MODE_ON_SIGHT) { r.spads++; }
            }
        }
        if (getenv("TRACE") && strcmp(name, getenv("TRACE")) == 0 && (W.k % 20) == 0 && W.x > atof(getenv("TRACE_FROM") ? getenv("TRACE_FROM") : "0"))
            printf("    t=%.0f x=%.0f v=%.1f vperm=%.1f st=%u cmd=%u notch=%d handle=%.2f tgt=%.1f\n", t, W.x, W.v / KMH, v.v_perm_mps / KMH, v.status, v.cmd, po.notch, po.handle, po.v_target_mps / KMH);
        if (prev_x < 4200.0 && W.x >= 4200.0) { r.v_at_4200_kmh = W.v / KMH; }
        prev_x = W.x;
        r.end_t = t;
        if (W.x >= RK_L1_LENGTH_M || (ever_moved && standstill_s > 10.0 && W.x >= r.eoa_m - 300.0)) { break; }
    }
    r.stop_m = W.x;
    r.slides = W.plant.slide_events;
    r.gap_m = sc->b_present ? b_rear - W.x : 0.0;
    printf("  %-16s end t=%.0fs stop %.1f m (EOA %.0f, margin %.1f) max %.1f km/h | I %.0f W %.0f SB %.0f EB %.0f | SB %d EB %d cycles, spads %d\n", name,
           r.end_t, r.stop_m, r.eoa_m, r.eoa_m - r.stop_m, r.max_kmh, r.first_i, r.first_w, r.first_sb, r.first_eb, r.sb_cycles, r.eb_cycles, r.spads);
    if (sc->f_adh < 1.0) {
        printf("    adhesion: f_adh %.2f, advisor %s, K used %.3f to %.3f, p %.3f, %u wheel-slide events\n", sc->f_adh, advisor ? "on" : "off", r.k_min, r.k_max, r.p_last, r.slides);
    }
    return r;
}

int main(void)
{
    DB = rk_l1_trackdb();
    printf("closed-loop scenarios (host, one channel, tacho noise)\n");

    result_t n = run_scenario("normal", 0);
    CHECK(n.sb_cycles == 0 && n.eb_cycles == 0, "normal: no SB or EB (SB %d, EB %d cycles)", n.sb_cycles, n.eb_cycles);
    CHECK(n.stop_m < n.eoa_m && n.stop_m > n.eoa_m - 400.0 && n.spads == 0, "normal: stops before S6 and close to it (%.1f m)", n.stop_m);
    CHECK(n.end_t < 900.0, "normal: finishes within the scenario timeout (%.0f s)", n.end_t);

    result_t b = run_scenario("base", 0);
    CHECK(b.sb_cycles == 0 && b.eb_cycles == 0 && b.stop_m < b.eoa_m && b.spads == 0, "base: OBEY stops before S2 with no SB or EB");

    result_t s = run_scenario("spad", 0);
    CHECK(s.first_i > 0 && s.first_w > 0 && s.first_sb > 0 && s.first_i < s.first_w && s.first_w <= s.first_sb, "spad: I, W, SB in order");
    CHECK(s.first_eb < 0 && s.stop_m < s.eoa_m && s.spads == 0, "spad: no EB, stops before S2 (%.1f m)", s.stop_m);

    result_t sf = run_scenario("spad_sbfail", 0);
    CHECK(sf.first_eb > 0 && sf.stop_m < sf.eoa_m && sf.spads == 0, "spad_sbfail: EB at the EBI, stops before S2 (%.1f m)", sf.stop_m);

    result_t c = run_scenario("curve_overspeed", 0);
    CHECK(c.first_sb > 0 && c.first_sb < 4200.0, "curve_overspeed: SB before 4,200 m (%.0f)", c.first_sb);
    CHECK(c.v_at_4200_kmh > 0 && c.v_at_4200_kmh <= 80.0, "curve_overspeed: at most 80 km/h at 4,200 m (%.1f)", c.v_at_4200_kmh);
    CHECK(c.first_eb < 0, "curve_overspeed: no EB");

    result_t rl = run_scenario("radio_loss", 0);
    CHECK(rl.first_sb_t >= 64.0 && rl.first_sb_t <= 70.0, "radio_loss: SB from about t=66 s (%.1f)", rl.first_sb_t);
    CHECK(rl.restarted_after_stop && rl.stop_m < rl.eoa_m && rl.spads == 0, "radio_loss: stops, continues after the ACK, stops before S3 (%.1f m)", rl.stop_m);

    result_t re = run_scenario("rear_end", 0);
    printf("    rear_end: first stop %.1f m (S3 at 6,000), ON_SIGHT for %.0f s, max %.1f km/h in ON_SIGHT, first SB there at %.1f km/h, final stop %.1f m, gap to B's rear %.1f m\n",
           re.first_stop_m, re.on_sight_cycles * RK_T_CYCLE_S, re.max_os_kmh, re.v_first_os_sb_kmh, re.stop_m, re.gap_m);
    CHECK(re.first_stop_m > 5900.0 && re.first_stop_m < 6000.0, "rear_end: the train first stops before S3 (%.1f m)", re.first_stop_m);
    CHECK(re.on_sight_cycles > 0, "rear_end: OVERRIDE gives ON_SIGHT");
    CHECK(re.v_first_os_sb_kmh >= 20.0 && re.v_first_os_sb_kmh <= 22.0, "rear_end: the first overspeed SB comes at about 20.5 km/h (%.1f)", re.v_first_os_sb_kmh);
    CHECK(re.max_os_kmh < 22.5, "rear_end: no EB band reached in ON_SIGHT (max %.1f km/h)", re.max_os_kmh);
    CHECK(re.first_eb < 0 && re.eb_cycles == 0, "rear_end: no EB");
    CHECK(re.stop_m > 6000.0 && re.stop_m < re.eoa_m, "rear_end: passes S3 under OVERRIDE and stops before 6,230 m (%.1f)", re.stop_m);
    CHECK(re.gap_m > RK_PEER_MARGIN_M, "rear_end: gap to B's rear above 20 m (%.1f)", re.gap_m);
    CHECK(re.spads == 0, "rear_end: no SPAD (%d)", re.spads);

    /* N2: the same slippery-rail SPAD without and with the advisor. The model (tools/curves_ref.py) gives +24 m past the signal without it and 46 m
     * short with K 0.7. The host run records whatever it gives; only the "on" run has to stop before S2 (brief 11.5). */
    printf("  N2 adhesion_ai, advisor off and on (stop relative to the EOA at 3,000 m: positive = past it; SvL is at +50)\n");
    result_t ao = run_scenario("adhesion_ai", 0);
    result_t an = run_scenario("adhesion_ai", 1);
    printf("    off: stop %+.1f m, first SB %.0f, first EB %.0f | on: stop %+.1f m, first SB %.0f, first EB %.0f\n", ao.stop_m - ao.eoa_m, ao.first_sb, ao.first_eb,
           an.stop_m - an.eoa_m, an.first_sb, an.first_eb);
    CHECK(ao.k_min == 0.9 && ao.k_max == 0.9, "adhesion_ai without the advisor: K stays 0.9 (%.3f to %.3f)", ao.k_min, ao.k_max);
    CHECK(an.k_max <= 0.9 && an.k_min >= 0.7 && an.k_min < 0.8, "with the advisor K is between 0.7 and 0.9 and well below 0.9 on rain (%.3f to %.3f)", an.k_min, an.k_max);
    CHECK(an.stop_m < an.eoa_m && an.spads == 0, "adhesion_ai with the advisor: stops before S2 (%+.1f m)", an.stop_m - an.eoa_m);
    CHECK(an.stop_m <= ao.stop_m + 0.5, "the advisor never makes the stop later (%+.1f against %+.1f m)", an.stop_m - an.eoa_m, ao.stop_m - ao.eoa_m);
    CHECK(an.first_sb > 0 && an.first_sb <= ao.first_sb, "the advisor brings the first SB earlier, never later (%.0f against %.0f m)", an.first_sb, ao.first_sb);
    result_t fo = run_scenario("adhesion_ai_sbfail", 0);
    result_t fn = run_scenario("adhesion_ai_sbfail", 1);
    printf("    sb_fail variant, off: stop %+.1f m, first EB %.0f | on: stop %+.1f m, first EB %.0f\n", fo.stop_m - fo.eoa_m, fo.first_eb, fn.stop_m - fn.eoa_m, fn.first_eb);
    CHECK(fn.stop_m <= fo.stop_m + 0.5, "sb_fail: the advisor never makes the stop later");
    CHECK(fn.stop_m - fn.eoa_m < 50.0, "sb_fail with the advisor: stops before the SvL (EOA + 50 m) (%+.1f m)", fn.stop_m - fn.eoa_m);

    printf("%d checks, %d failures\n%s\n", g_checks, g_fail, g_fail == 0 ? "PASS" : "FAIL");
    return g_fail == 0 ? 0 : 1;
}
