/* libatp tests: synthetic frame sequences (brief section 15). Each test drives one or two channel states with frames
 * built by atp_world.h. Closed-loop tests let the plant model react to the channel's commands.
 * The numbers checked against section 9.11 use v_est = 110 km/h exactly (tacho A unbiased, B -0.5%). */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "atp_world.h"

#define KMH RK_KMH
static const rk_trackdb_t *DB;
static rk_atp_state_t S0, S1;   /* ~1.6 MB each: static */
static tw_t W;
static rk_frame_t F;
static rk_vote_t V;
static rk_atp_dbg_t D;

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

static void cyc(tw_t *w, rk_atp_state_t *st) { tw_cycle(w, st, DB, &F, &V, &D); }

/* Start a channel in FS the way a restarted channel does: from one frame (the world's current snapshot). */
static void boot_fs(tw_t *w, rk_atp_state_t *st)
{
    rk_frame_t f0;
    tw_next_frame(w, &f0);
    rk_atp_init(st);
    rk_atp_state_from_frame(st, &f0, DB);
}

static void run(tw_t *w, rk_atp_state_t *st, int n) { for (int i = 0; i < n; i++) { cyc(w, st); } }

/* ---------------------------------------------------------------------------------------------------------- */
static void test1_mission_start(void)
{
    printf("1. mission start: STANDBY votes EB; ACK at standstill with braked INIT latched -> FS\n");
    tw_init(&W, 0, 650.0, 0.0);
    W.brake_state = RK_BRK_EB_LATCHED;
    W.brake_reason = RK_BR_INIT;
    rk_atp_init(&S0);
    int standby_ok = 1;
    for (int i = 1; i <= 30; i++) {
        cyc(&W, &S0);
        standby_ok = standby_ok && V.cmd == RK_CMD_EB && V.mode == RK_MODE_STANDBY && (V.reasons & RK_R_STANDBY) && V.status == RK_ST_INTS
                     && V.release_req == 0;
        if (i == 10) {
            W.ack_seq++;   /* too early: not yet at standstill (needs 20 frames) */
        }
    }
    CHECK(standby_ok, "frames 1-30 must be STANDBY, cmd EB, reason STANDBY, status IntS, no release_req");
    W.ack_seq++;   /* ACK at standstill; braked is latched with reason INIT */
    int rel = 0, none_ok = 1, fs_ok = 1;
    for (int i = 0; i < 60; i++) {
        cyc(&W, &S0);
        fs_ok = fs_ok && V.mode == RK_MODE_FS;
        none_ok = none_ok && V.cmd == RK_CMD_NONE && V.status == RK_ST_NOS;
        rel += (int)V.release_req;
        if (i < 40) {
            CHECK(V.release_req == 1, "release_req must be true for the first 2 s (frame %d of the window)", i);
        } else if (i == 40) {
            CHECK(V.release_req == 0, "release_req must end after 2 s");
        }
    }
    CHECK(fs_ok, "mode FS from the ACK frame on");
    CHECK(none_ok, "cmd NONE, status NoS from the ACK frame on");
    CHECK(rel == 40, "release_req true for exactly 40 frames (2 s), got %d", rel);
    CHECK(W.brake_state == RK_BRK_RUN, "the mini braked released after 10 agreeing frames");
    CHECK(fabs(V.v_perm_mps - 60.0 * KMH) < 1e-9, "v_perm in FS is the 60 km/h limit, got %.3f km/h", V.v_perm_mps / KMH);
    CHECK(D.resynced == 0, "resync flag is per step");

    printf("1b. no radio yet: the ACK resyncs to STANDBY and the EB stays\n");
    tw_init(&W, 0, 650.0, 0.0);
    W.brake_state = RK_BRK_EB_LATCHED;
    W.brake_reason = RK_BR_INIT;
    W.radio_on = 0;
    W.radio_seq = 0;
    rk_atp_init(&S0);
    run(&W, &S0, 30);
    W.ack_seq++;
    run(&W, &S0, 10);
    CHECK(V.mode == RK_MODE_STANDBY && V.cmd == RK_CMD_EB, "without radio the mission stays in STANDBY with EB (mode %u cmd %u)", V.mode, V.cmd);
    W.radio_on = 1;
    run(&W, &S0, 25);   /* a radio message arrives */
    W.ack_seq++;
    run(&W, &S0, 3);
    CHECK(V.mode == RK_MODE_FS && V.cmd == RK_CMD_NONE, "with the radio back the next ACK gives FS (mode %u cmd %u)", V.mode, V.cmd);
}

/* ---------------------------------------------------------------------------------------------------------- */
/* Closed-loop approach to a red S2 at 110 km/h, from the last tag at 1,000 m. */
static void approach_setup(int sb_fail)
{
    tw_init(&W, 1, 1450.0, 110.0 * KMH);
    W.bias_a = 1.0;   /* v_est = 110 km/h exactly, as in the reference table */
    W.bias_b = 0.995;
    W.closed_loop = 1;
    W.sb_fail = sb_fail;
    W.aspect[1] = RK_ASPECT_RED;   /* S2 at 3,000 m */
    boot_fs(&W, &S0);
}

/* The approach world, with two channel states booted from the same frame. */
static void approach_boot2(void)
{
    tw_init(&W, 1, 1450.0, 110.0 * KMH);
    W.bias_a = 1.0;
    W.bias_b = 0.995;
    W.closed_loop = 1;
    W.aspect[1] = RK_ASPECT_RED;
    rk_frame_t b0;
    tw_next_frame(&W, &b0);
    rk_atp_init(&S0);
    rk_atp_state_from_frame(&S0, &b0, DB);
    rk_atp_init(&S1);
    rk_atp_state_from_frame(&S1, &b0, DB);
}

static int expect_status_from_limits(const rk_target_t *t, int *cmd_out)
{
    rk_limits_t l;
    int r = rk_limits_m(t, V.v_est_mps, D.a_est_mps2, V.pos_max_m - V.pos_est_m, &l);
    int st = RK_ST_NOS, cmd = RK_CMD_NONE;
    if (r == 1) {
        if (V.pos_est_m >= l.i) { st = RK_ST_INDS; }
        if (V.pos_est_m >= l.p) { st = RK_ST_OVS; }
        if (V.pos_est_m >= l.w) { st = RK_ST_WAS; }
        if (V.pos_est_m >= l.sbi) { cmd = RK_CMD_SB; }
        if (V.pos_max_m >= l.ebi) { cmd = RK_CMD_EB; }
    }
    *cmd_out = cmd;
    return cmd != RK_CMD_NONE ? RK_ST_INTS : st;
}

static void test2_approach_sb(void)
{
    printf("2. approach to red S2 at 110 km/h: IndS, OvS, WaS, IntS at the section 9.11 positions; SB to standstill; auto-release\n");
    static rk_target_t eoa;
    rk_target_build(&eoa, RK_TARGET_EOA, 3000.0, 0.0, RK_K_SAFE, rk_l1_grad, NULL);
    approach_setup(0);
    double first[5] = { -1, -1, -1, -1, -1 };
    int diff_ok = 1, diff_frames = 0, eb_seen = 0;
    int first_none_after_sb = 0, stopped_k = 0;
    int sb_seen = 0;
    for (int i = 0; i < 3000; i++) {
        cyc(&W, &S0);
        if (V.cmd == RK_CMD_EB) { eb_seen = 1; }
        if (!sb_seen) {   /* until the first command, the channel must agree with libcurves limit by limit */
            int cmd;
            int st = expect_status_from_limits(&eoa, &cmd);
            diff_frames++;
            if (st != (int)V.status || cmd != (int)V.cmd) {
                diff_ok = 0;
                printf("    frame %d: channel status %u cmd %u, from libcurves status %d cmd %d (pos_est %.1f)\n", i, V.status, V.cmd, st, cmd, V.pos_est_m);
            }
        }
        if (first[V.status] < 0) {
            first[V.status] = V.pos_est_m;
        }
        if (V.cmd == RK_CMD_SB) { sb_seen = 1; }
        if (sb_seen && V.cmd != RK_CMD_SB && !first_none_after_sb) { first_none_after_sb = i; }
        if (sb_seen && !first_none_after_sb) {
            CHECK(V.cmd == RK_CMD_SB, "SB must be held until standstill (frame %d, cmd %u, v %.2f)", i, V.cmd, W.v);
        }
        if (W.v == 0.0 && !stopped_k) { stopped_k = i; }
        if (first_none_after_sb && i > first_none_after_sb + 30) { break; }
    }
    CHECK(diff_ok && diff_frames > 100, "status and cmd agree with libcurves on all %d frames before the first command", diff_frames);
    printf("    IndS at %.1f m (9.11: %.0f), OvS at %.1f (%.0f), WaS at %.1f (%.0f), IntS at %.1f (%.0f)\n", first[RK_ST_INDS], 3000.0 - 1298.0,
           first[RK_ST_OVS], 3000.0 - 1023.0, first[RK_ST_WAS], 3000.0 - 962.0, first[RK_ST_INTS], 3000.0 - 901.0);
    CHECK(first[RK_ST_INDS] > 0 && first[RK_ST_INDS] < first[RK_ST_OVS] && first[RK_ST_OVS] < first[RK_ST_WAS] && first[RK_ST_WAS] < first[RK_ST_INTS],
          "statuses appear in the order NoS, IndS, OvS, WaS, IntS");
    CHECK(first[RK_ST_INDS] >= 3000.0 - 1298.0 - 1.0 && first[RK_ST_INDS] <= 3000.0 - 1298.0 + 4.0, "IndS within 4 m of 3000 - I(1298)");
    CHECK(first[RK_ST_OVS] >= 3000.0 - 1023.0 - 1.0 && first[RK_ST_OVS] <= 3000.0 - 1023.0 + 4.0, "OvS within 4 m of 3000 - P(1023)");
    CHECK(first[RK_ST_WAS] >= 3000.0 - 962.0 - 1.0 && first[RK_ST_WAS] <= 3000.0 - 962.0 + 4.0, "WaS within 4 m of 3000 - W(962)");
    CHECK(first[RK_ST_INTS] >= 3000.0 - 901.0 - 1.0 && first[RK_ST_INTS] <= 3000.0 - 901.0 + 4.0, "IntS (SB) within 4 m of 3000 - SBI(901)");
    CHECK(!eb_seen, "no EB when the service brake works");
    CHECK(W.v == 0.0 && W.x < 3000.0 - 10.0 && W.x > 3000.0 - 150.0, "stopped %.1f m before the EOA (reference model: 61 m)", 3000.0 - W.x);
    CHECK(first_none_after_sb > stopped_k && first_none_after_sb <= stopped_k + 25, "SB released automatically about 1 s after standstill (stop frame %d, release frame %d)", stopped_k, first_none_after_sb);
    CHECK(V.cmd == RK_CMD_NONE && V.status == RK_ST_NOS && V.mode == RK_MODE_FS, "after the release: cmd NONE, status NoS, FS");
    CHECK(W.brake_state == RK_BRK_RUN, "braked never latched (SB is not a latch)");
}

static void test3_approach_eb(void)
{
    printf("3. same, train not slowing (SB fails): EB at the EBI, latched until standstill + ACK\n");
    static rk_target_t eoa;
    rk_target_build(&eoa, RK_TARGET_EOA, 3000.0, 0.0, RK_K_SAFE, rk_l1_grad, NULL);
    approach_setup(1);
    int first_sb = -1, first_eb = -1, i;
    double ebi_prev = 0, pos_max_prev = 0, ebi_at = 0, pos_max_at = 0;
    for (i = 0; i < 3000 && first_eb < 0; i++) {
        cyc(&W, &S0);
        rk_limits_t l;
        rk_limits_m(&eoa, V.v_est_mps, D.a_est_mps2, V.pos_max_m - V.pos_est_m, &l);
        if (V.cmd == RK_CMD_SB && first_sb < 0) { first_sb = i; }
        if (V.cmd == RK_CMD_EB) {
            first_eb = i;
            ebi_at = l.ebi;
            pos_max_at = V.pos_max_m;
        } else {
            ebi_prev = l.ebi;
            pos_max_prev = V.pos_max_m;
        }
    }
    CHECK(first_sb >= 0 && first_sb < first_eb, "SB (which has no effect) comes before EB");
    CHECK(first_eb >= 0 && pos_max_at >= ebi_at && pos_max_prev < ebi_prev, "EB exactly when pos_max reaches EBI (%.2f >= %.2f, previous %.2f < %.2f)", pos_max_at, ebi_at, pos_max_prev, ebi_prev);
    printf("    EB at pos_max %.1f; section 9.11 EBI: %.0f\n", pos_max_at, 3000.0 - 714.0);
    CHECK(pos_max_at >= 3000.0 - 714.0 - 1.0 && pos_max_at <= 3000.0 - 714.0 + 4.0, "EB within 4 m of 3000 - EBI(714)");
    CHECK((V.reasons & RK_R_TARGET_EOA) != 0, "EB reason TARGET_EOA");
    int stopped_k = -1;
    for (int j = 0; j < 2000; j++) {
        cyc(&W, &S0);
        CHECK(V.cmd == RK_CMD_EB, "EB stays latched while running down (frame +%d, cmd %u)", j, V.cmd);
        if (W.v == 0.0) { stopped_k = j; break; }
    }
    CHECK(stopped_k > 0 && W.x < 3050.0, "train stopped at %.1f (SvL 3050; reference model stops 115 m before the EOA)", W.x);
    run(&W, &S0, 100);
    CHECK(V.cmd == RK_CMD_EB && V.release_req == 0, "EB still latched 5 s after standstill without ACK");
    W.ack_seq++;
    cyc(&W, &S0);
    CHECK(V.cmd == RK_CMD_NONE && V.mode == RK_MODE_FS && V.release_req == 1, "ACK at standstill clears the EB latch (cmd %u)", V.cmd);
}

/* ---------------------------------------------------------------------------------------------------------- */
static void set_speed_kmh(tw_t *w, double kmh) { w->v = kmh * KMH; }

static void test4_ceiling(void)
{
    printf("4. ceiling overspeed: SB above MRSP+5.5, released at v <= MRSP; EB above MRSP+7.5\n");
    tw_init(&W, 2, 2000.0, 100.0 * KMH);
    W.bias_a = W.bias_b = 1.0;
    boot_fs(&W, &S0);   /* all signals green, S6 red and far; MRSP_here 110 km/h */
    struct { double kmh; unsigned st, cmd; const char *what; } seq[] = {
        { 100.0, RK_ST_NOS, RK_CMD_NONE, "below the limit" },
        { 110.0, RK_ST_NOS, RK_CMD_NONE, "exactly at the limit" },
        { 110.5, RK_ST_OVS, RK_CMD_NONE, "OvS above the limit" },
        { 113.9, RK_ST_OVS, RK_CMD_NONE, "still OvS below +4" },
        { 114.1, RK_ST_WAS, RK_CMD_NONE, "WaS above +4" },
        { 115.4, RK_ST_WAS, RK_CMD_NONE, "WaS just below +5.5" },
        { 115.6, RK_ST_INTS, RK_CMD_SB, "SB above +5.5" },
        { 112.0, RK_ST_INTS, RK_CMD_SB, "SB held while above the limit" },
        { 110.1, RK_ST_INTS, RK_CMD_SB, "SB held just above the limit" },
        { 110.0, RK_ST_NOS, RK_CMD_NONE, "SB released at v <= MRSP" },
        { 117.4, RK_ST_INTS, RK_CMD_SB, "SB (not EB) just below +7.5" },
        { 110.0, RK_ST_NOS, RK_CMD_NONE, "SB released again" },
        { 117.6, RK_ST_INTS, RK_CMD_EB, "EB above +7.5" },
        { 100.0, RK_ST_INTS, RK_CMD_EB, "EB latched when slower" },
    };
    for (unsigned i = 0; i < sizeof seq / sizeof seq[0]; i++) {
        set_speed_kmh(&W, seq[i].kmh);
        run(&W, &S0, 3);
        CHECK(V.status == seq[i].st && V.cmd == seq[i].cmd, "%.1f km/h (%s): status %u cmd %u, wanted %u %u", seq[i].kmh, seq[i].what, V.status, V.cmd, seq[i].st, seq[i].cmd);
        if (seq[i].cmd != RK_CMD_NONE) {
            CHECK((V.reasons & RK_R_OVERSPEED) != 0, "%.1f km/h: reason OVERSPEED", seq[i].kmh);
        }
    }
    set_speed_kmh(&W, 0.0);
    run(&W, &S0, 30);
    CHECK(V.cmd == RK_CMD_EB, "EB latched at standstill until ACK");
    W.ack_seq++;
    cyc(&W, &S0);
    CHECK(V.cmd == RK_CMD_NONE, "ACK at standstill releases the EB");
}

/* ---------------------------------------------------------------------------------------------------------- */
static void test5_radio_timeout(void)
{
    printf("5. radio timeout after 6 s: SB to standstill; ACK clears only once the radio is fresh\n");
    tw_init(&W, 2, 2100.0, 60.0 * KMH);
    W.closed_loop = 1;
    boot_fs(&W, &S0);
    int first_sb = -1;
    int64_t last_rx = 0;
    for (int i = 0; i < 400 && first_sb < 0; i++) {
        if (W.k == 69) { W.radio_on = 0; }   /* the last radio message was at k = 61 */
        cyc(&W, &S0);
        if (W.radio_on) { last_rx = W.radio_rx_t_ns; }
        if (V.cmd == RK_CMD_SB) { first_sb = (int)W.k; }
    }
    int64_t t_sb = (int64_t)first_sb * RK_T_CYCLE_NS;
    CHECK(first_sb > 0 && t_sb - last_rx > 6000000000LL && t_sb - last_rx <= 6000000000LL + RK_T_CYCLE_NS, "SB on the first frame with radio age > 6 s (age %.2f s)", (double)(t_sb - last_rx) / 1e9);
    CHECK((V.reasons & RK_R_RADIO_TIMEOUT) != 0, "reason RADIO_TIMEOUT");
    CHECK(D.radio_fresh == 0, "radio reported stale");
    int stopped = 0;
    for (int i = 0; i < 1500 && !stopped; i++) {
        cyc(&W, &S0);
        CHECK(V.cmd == RK_CMD_SB, "SB held while stopping (cmd %u)", V.cmd);
        stopped = W.v == 0.0;
    }
    CHECK(stopped, "train stopped");
    run(&W, &S0, 60);
    CHECK(V.cmd == RK_CMD_SB, "SB still held 3 s after standstill (no automatic release for a radio fault)");
    W.ack_seq++;
    run(&W, &S0, 2);
    CHECK(V.cmd == RK_CMD_SB && V.release_req == 0, "ACK with the radio still stale does not clear it");
    W.ack_seq++;
    run(&W, &S0, 2);
    CHECK(V.cmd == RK_CMD_SB, "a second ACK does not either");
    W.radio_on = 1;
    int fresh = 0;
    for (int i = 0; i < 40 && !fresh; i++) {
        cyc(&W, &S0);
        fresh = D.radio_fresh;
    }
    CHECK(fresh && V.cmd == RK_CMD_SB, "radio fresh again but the SB still waits for an ACK");
    W.ack_seq++;
    cyc(&W, &S0);
    CHECK(V.cmd == RK_CMD_NONE && V.release_req == 1, "ACK with a fresh radio releases (cmd %u)", V.cmd);
}

/* ---------------------------------------------------------------------------------------------------------- */
static void test6_tacho(void)
{
    printf("6. tacho mismatch for 20 frames -> TACHO_FAULT (SB)\n");
    tw_init(&W, 2, 2000.0, 90.0 * KMH);
    boot_fs(&W, &S0);
    W.va_override = 100.0 * KMH;
    W.vb_override = 80.0 * KMH;
    int first_sb = 0;
    for (int i = 1; i <= 25; i++) {
        cyc(&W, &S0);
        if (V.cmd == RK_CMD_SB && !first_sb) { first_sb = i; }
        if (i < 20) { CHECK(V.cmd == RK_CMD_NONE, "no fault at mismatch frame %d", i); }
    }
    CHECK(first_sb == 20, "TACHO_FAULT at the 20th mismatch frame, got %d", first_sb);
    CHECK((V.reasons & RK_R_TACHO_FAULT) != 0, "reason TACHO_FAULT");
    printf("    a mismatch that clears does not accumulate; the threshold is max(2 km/h, 5%% of the larger)\n");
    boot_fs(&W, &S0);
    W.va_override = 100.0 * KMH;
    W.vb_override = 95.5 * KMH;   /* 4.5 km/h < 5 km/h */
    run(&W, &S0, 60);
    CHECK(V.cmd == RK_CMD_NONE, "4.5 km/h apart at 100 km/h is plausible");
    W.va_override = 100.0 * KMH;
    W.vb_override = 90.0 * KMH;
    run(&W, &S0, 19);
    W.vb_override = 100.0 * KMH;
    run(&W, &S0, 1);
    W.vb_override = 90.0 * KMH;
    run(&W, &S0, 19);
    CHECK(V.cmd == RK_CMD_NONE, "19 + 19 mismatch frames with a good frame between: no fault");
    printf("    SB held to standstill, then an ACK releases it once the tachos agree\n");
    W.va_override = 100.0 * KMH;
    W.vb_override = 80.0 * KMH;
    run(&W, &S0, 25);
    CHECK(V.cmd == RK_CMD_SB, "fault again");
    W.va_override = W.vb_override = 0.0;
    run(&W, &S0, 30);
    CHECK(V.cmd == RK_CMD_SB, "latched at standstill until ACK");
    W.ack_seq++;
    cyc(&W, &S0);
    CHECK(V.cmd == RK_CMD_NONE, "ACK releases (tachos agree at standstill)");
}

/* ---------------------------------------------------------------------------------------------------------- */
static void test7_tags(void)
{
    printf("7. two missed tags in a row -> TAG_MISSED (SB)\n");
    tw_init(&W, 3, 2960.0, 70.0 * KMH);
    W.tag_skip_mask = (1u << 4) | (1u << 5);   /* tags at 4,000 and 4,150 are not read */
    boot_fs(&W, &S0);
    int first_sb = -1, saw_one_miss = 0;
    double pmin_prev = 0, pmin_at = 0;
    for (int i = 0; i < 3000 && first_sb < 0; i++) {
        cyc(&W, &S0);
        if (D.tag_misses == 1) { saw_one_miss = 1; CHECK(V.cmd == RK_CMD_NONE, "one missed tag is tolerated"); }
        if (V.cmd == RK_CMD_SB) { first_sb = i; pmin_at = V.pos_min_m; } else { pmin_prev = V.pos_min_m; }
    }
    CHECK(saw_one_miss, "the first miss was counted");
    CHECK(first_sb >= 0, "SB after the second miss");
    CHECK((V.reasons & RK_R_TAG_MISSED) != 0 && !(V.reasons & ~(RK_R_TAG_MISSED | RK_R_TARGET_EOA | RK_R_TARGET_SPEED)), "reason TAG_MISSED (reasons 0x%x)", V.reasons);
    CHECK(pmin_prev <= 4150.0 + RK_TAG_WINDOW_M && pmin_at > 4150.0 + RK_TAG_WINDOW_M, "SB when pos_min passes 4150 + 20 m (previous %.1f, at %.1f)", pmin_prev, pmin_at);
    printf("    an unknown tag id is ignored and counts as a missed tag; a good read resets the count\n");
    tw_init(&W, 3, 2960.0, 0.0);
    boot_fs(&W, &S0);
    W.tag_seq++;
    W.tag_id = 99;
    cyc(&W, &S0);
    CHECK(D.tag_misses == 1 && fabs(V.pos_est_m - 2960.0) < 1.0, "unknown id: counted as missed (%d), position unchanged (%.1f)", D.tag_misses, V.pos_est_m);
    W.tag_seq++;
    W.tag_id = 4;
    W.tag_odo_a = W.odo_a;
    W.tag_odo_b = W.odo_b;
    cyc(&W, &S0);
    CHECK(D.tag_misses == 0 && fabs(V.pos_est_m - 4000.0) < 1.0, "a good read resets the miss count and re-anchors the position (%.1f)", V.pos_est_m);
    W.tag_seq++;
    W.tag_id = 98;
    cyc(&W, &S0);
    W.tag_seq++;
    W.tag_id = 97;
    cyc(&W, &S0);
    CHECK(V.cmd == RK_CMD_SB && (V.reasons & RK_R_TAG_MISSED), "two unknown ids in a row give TAG_MISSED");
}

/* ---------------------------------------------------------------------------------------------------------- */
static void test8_trip(void)
{
    printf("8. TRIP when pos_min passes a red signal -> EB; ACK -> POST_TRIP 15 km/h; FS after 200 m\n");
    tw_init(&W, 3, 2955.0, 20.0 * KMH);
    W.aspect[1] = RK_ASPECT_RED;
    boot_fs(&W, &S0);
    int trip_k = -1;
    double pmin_prev = 0;
    for (int i = 0; i < 2000 && trip_k < 0; i++) {
        cyc(&W, &S0);
        if (V.mode == RK_MODE_TRIP) {
            trip_k = i;
            CHECK(D.trip == 1, "dbg flags the tripping step");
            CHECK(V.cmd == RK_CMD_EB && (V.reasons & RK_R_TRIP), "TRIP gives EB with reason TRIP (cmd %u reasons 0x%x)", V.cmd, V.reasons);
            CHECK(V.pos_min_m > 3000.0 && pmin_prev <= 3000.0, "trip on the first frame with pos_min > 3000 (%.2f, previous %.2f)", V.pos_min_m, pmin_prev);
            CHECK(V.v_perm_mps == 0.0, "v_perm is 0 in TRIP");
        }
        pmin_prev = V.pos_min_m;
    }
    CHECK(trip_k >= 0, "the train tripped");
    W.ack_seq++;
    run(&W, &S0, 3);
    CHECK(V.mode == RK_MODE_TRIP && V.cmd == RK_CMD_EB, "an ACK while moving is ignored");
    while (W.x < 3040.0) { cyc(&W, &S0); }
    CHECK(V.mode == RK_MODE_TRIP && V.cmd == RK_CMD_EB, "TRIP holds while the train keeps moving");
    set_speed_kmh(&W, 0.0);
    run(&W, &S0, 40);
    CHECK(V.mode == RK_MODE_TRIP && V.cmd == RK_CMD_EB && V.release_req == 0, "TRIP holds at standstill until an ACK");
    W.ack_seq++;
    cyc(&W, &S0);
    CHECK(V.mode == RK_MODE_POST_TRIP && V.cmd == RK_CMD_NONE && V.release_req == 1, "ACK at standstill: POST_TRIP, EB released (mode %u cmd %u)", V.mode, V.cmd);
    double odo0 = (W.odo_a + W.odo_b) / 2.0;
    set_speed_kmh(&W, 12.0);
    int fs_k = -1;
    double travelled = 0;
    for (int i = 0; i < 5000 && fs_k < 0; i++) {
        cyc(&W, &S0);
        travelled = (W.odo_a + W.odo_b) / 2.0 - odo0;
        if (V.mode == RK_MODE_FS) { fs_k = i; }
        else {
            CHECK(V.mode == RK_MODE_POST_TRIP && V.cmd == RK_CMD_NONE, "POST_TRIP at 12 km/h without intervention (mode %u cmd %u)", V.mode, V.cmd);
        }
        if (i == 100) {   /* 21.5 km/h in POST_TRIP: above 15 + 5.5 (SB) and below 15 + 7.5 (EB) */
            set_speed_kmh(&W, 21.5);
            run(&W, &S0, 3);
            CHECK(V.cmd == RK_CMD_SB && (V.reasons & RK_R_OVERSPEED), "POST_TRIP ceiling 15 km/h: SB at 21.5 km/h");
            set_speed_kmh(&W, 12.0);
            run(&W, &S0, 3);
            CHECK(V.cmd == RK_CMD_NONE, "SB released at 12 km/h");
        }
    }
    CHECK(fs_k >= 0 && travelled >= 200.0 && travelled < 200.0 + 1.0, "FS after 200 m travelled (%.2f m)", travelled);
    set_speed_kmh(&W, 60.0);
    run(&W, &S0, 200);
    CHECK(V.mode == RK_MODE_FS && V.cmd == RK_CMD_NONE, "in FS again: 60 km/h is fine and the red signal behind does not trip again");
    printf("    ON_SIGHT (N1): OVERRIDE at standstill before a red signal; 15 km/h; the signal is skipped\n");
    tw_init(&W, 3, 2955.0, 0.0);
    W.aspect[1] = RK_ASPECT_RED;
    W.closed_loop = 0;
    boot_fs(&W, &S0);
    run(&W, &S0, 30);
    W.override_seq++;
    run(&W, &S0, 2);
    CHECK(V.mode == RK_MODE_ON_SIGHT && V.cmd == RK_CMD_NONE, "OVERRIDE at standstill: ON_SIGHT (mode %u cmd %u)", V.mode, V.cmd);
    set_speed_kmh(&W, 21.0);
    run(&W, &S0, 3);
    CHECK(V.cmd == RK_CMD_SB && (V.reasons & RK_R_OVERSPEED), "ON_SIGHT: SB above 20.5 km/h");
    set_speed_kmh(&W, 14.0);
    int exit_k = -1;
    for (int i = 0; i < 8000 && exit_k < 0; i++) {
        cyc(&W, &S0);
        CHECK(V.mode != RK_MODE_TRIP, "no TRIP when passing the overridden signal");
        if (V.mode == RK_MODE_FS) { exit_k = i; }
    }
    CHECK(exit_k >= 0 && V.pos_min_m > 3000.0 + 1000.0 && V.pos_min_m < 3000.0 + 1000.0 + 5.0, "back to FS when pos_min passes the signal + 1000 m (%.1f)", V.pos_min_m);
}

/* ---------------------------------------------------------------------------------------------------------- */
static void test9_determinism(void)
{
    printf("9. determinism: two states on 2,000 identical frames give identical digests; one flipped bit makes them differ\n");
    approach_boot2();
    int equal_all = 1, events = 0;
    uint64_t last_digest = 0;
    rk_vote_t v1;
    rk_atp_dbg_t d1;
    int cmd_changes = 0;
    unsigned prev_cmd = 99;
    for (int i = 0; i < 2000; i++) {
        tw_next_frame(&W, &F);
        rk_atp_step(&S0, &F, DB, &V, &D);
        rk_atp_step(&S1, &F, DB, &v1, &d1);
        if (i % 7 == 3) { memset(&S1.cache, 0, sizeof S1.cache); }   /* a cold cache must not change anything */
        uint64_t h0 = rk_atp_digest(&S0, &V), h1 = rk_atp_digest(&S1, &v1);
        if (h0 != h1 || memcmp(&V, &v1, sizeof V) != 0) {
            equal_all = 0;
            printf("    digests differ at frame %d\n", i);
            break;
        }
        last_digest = h0;
        rk_atp_seal_vote(&V, 0, h0);
        tw_apply_vote(&W, &V);
        if (V.cmd != prev_cmd) { cmd_changes++; prev_cmd = V.cmd; }
        if (i == 1200) { W.ack_seq++; }   /* exercise the ACK path too */
        events++;
    }
    CHECK(equal_all && events == 2000, "2,000 frames, identical digests every frame (%d compared; cold-cache state included)", events);
    CHECK(cmd_changes >= 2, "the run had real events (command changed %d times)", cmd_changes);
    printf("    digest after frame 2000: %016llx\n", (unsigned long long)last_digest);
    /* one flipped bit in v_hist[0] of one state */
    uint64_t bits;
    memcpy(&bits, &S1.v_hist[0], sizeof bits);
    bits ^= 1u;
    memcpy(&S1.v_hist[0], &bits, sizeof bits);
    CHECK(rk_atp_digest(&S0, &V) != rk_atp_digest(&S1, &V), "digest differs right after the bit flip");
    int differ = 1;
    for (int i = 0; i < 15; i++) {
        tw_next_frame(&W, &F);
        rk_atp_step(&S0, &F, DB, &V, &D);
        rk_atp_step(&S1, &F, DB, &v1, &d1);
        differ = differ && rk_atp_digest(&S0, &V) != rk_atp_digest(&S1, &v1);
    }
    CHECK(differ, "digests keep differing on the next frames while the upset value is in the history");
    printf("    every byte of the logic state is covered by the digest (no padding, no forgotten field)\n");
    int uncovered = 0;
    uint64_t base = rk_atp_digest(&S0, &V);
    for (size_t off = 0; off < offsetof(rk_atp_state_t, cache); off++) {
        rk_atp_state_t *t = &S1;
        memcpy(t, &S0, offsetof(rk_atp_state_t, cache));
        ((unsigned char *)t)[off] ^= 0x01;
        if (rk_atp_digest(t, &V) == base) { uncovered++; }
    }
    CHECK(uncovered == 0, "%d of %zu state bytes do not change the digest", uncovered, offsetof(rk_atp_state_t, cache));
    rk_vote_t vv = V;
    uint64_t hv = rk_atp_digest(&S0, &vv);
    vv.channel = 1; vv.digest = 12345; vv.crc32 = 77;
    CHECK(rk_atp_digest(&S0, &vv) == hv, "channel, digest and crc32 are excluded from the digest");
    vv = V; vv.pos_est_m += 1e-9;
    CHECK(rk_atp_digest(&S0, &vv) != hv, "a changed vote field changes the digest");
}

/* ---------------------------------------------------------------------------------------------------------- */
static void test10_resync(void)
{
    printf("10. resync: fresh and long-running states converge on an ACK at standstill with braked latched\n");
    static const unsigned reasons[] = { RK_BR_INIT, RK_BR_MISMATCH, RK_BR_TIMEOUT, RK_BR_CHANNEL_LOST, RK_BR_INPUT_LOST, RK_BR_BAD_VOTE };
    for (unsigned r = 0; r < sizeof reasons / sizeof reasons[0]; r++) {
        /* a long-running channel: the approach to the red S2 up to the stop */
        approach_boot2();
        int stopped = 0;
        for (int i = 0; i < 3000 && !stopped; i++) { cyc(&W, &S0); stopped = W.v == 0.0; }
        CHECK(stopped, "the train stopped");
        run(&W, &S0, 25);
        /* the restarted channel starts from nothing at this frame */
        rk_atp_init(&S1);
        rk_vote_t v1;
        rk_atp_dbg_t d1;
        int differ_before = 0;
        for (int i = 0; i < 30; i++) {
            tw_next_frame(&W, &F);
            rk_atp_step(&S0, &F, DB, &V, &D);
            rk_atp_step(&S1, &F, DB, &v1, &d1);
            differ_before = differ_before || rk_atp_digest(&S0, &V) != rk_atp_digest(&S1, &v1);
        }
        CHECK(differ_before, "reason %u: before the ACK the two channels disagree (fresh STANDBY vs running FS)", reasons[r]);
        /* braked latched, pilot presses ACK at standstill */
        W.brake_state = RK_BRK_EB_LATCHED;
        W.brake_reason = reasons[r];
        W.ack_seq++;
        int same = 1, n = 0;
        for (int i = 0; i < 200; i++) {
            tw_next_frame(&W, &F);
            rk_atp_step(&S0, &F, DB, &V, &D);
            rk_atp_step(&S1, &F, DB, &v1, &d1);
            if (i == 0) {
                CHECK(D.resynced == 1 && d1.resynced == 1, "reason %u: both channels resynced on the ACK frame", reasons[r]);
                CHECK(V.mode == RK_MODE_FS && V.cmd == RK_CMD_NONE && V.release_req == 1, "reason %u: FS, cmd NONE, release_req (mode %u cmd %u)", reasons[r], V.mode, V.cmd);
            }
            if (i == 60) { set_speed_kmh(&W, 30.0); W.closed_loop = 0; }   /* the train moves off again */
            same = same && rk_atp_digest(&S0, &V) == rk_atp_digest(&S1, &v1) && memcmp(&V, &v1, sizeof V) == 0;
            n++;
            if (i == 5) { W.brake_state = RK_BRK_RUN; W.brake_reason = RK_BR_NONE; }
        }
        CHECK(same && n == 200, "reason %u: identical digests and votes from the ACK frame on (%d frames, incl. moving off)", reasons[r], n);
    }
    printf("    an ACK without a latched braked is not a resync\n");
    tw_init(&W, 3, 2955.0, 0.0);
    boot_fs(&W, &S0);
    run(&W, &S0, 30);
    W.ack_seq++;
    cyc(&W, &S0);
    CHECK(D.resynced == 0, "no resync when braked is in RUN");
    W.brake_state = RK_BRK_EB_LATCHED;
    W.brake_reason = RK_BR_NONE;
    W.ack_seq++;
    cyc(&W, &S0);
    CHECK(D.resynced == 0, "no resync for EB_LATCHED with reason NONE");
}

/* ---------------------------------------------------------------------------------------------------------- */
static void test11_input_invalid(void)
{
    printf("11. INPUT_INVALID: bad CRC or magic -> EB latched; a ring gap -> EB until resync\n");
    tw_init(&W, 3, 2955.0, 0.0);
    boot_fs(&W, &S0);
    run(&W, &S0, 30);
    CHECK(V.cmd == RK_CMD_NONE, "quiet before the fault");
    tw_next_frame(&W, &F);
    F.v_a_mps += 1.0;   /* corrupt a byte, CRC no longer matches */
    rk_atp_step(&S0, &F, DB, &V, &D);
    CHECK(V.cmd == RK_CMD_EB && (V.reasons & RK_R_INPUT_INVALID), "bad CRC: EB, reason INPUT_INVALID");
    cyc(&W, &S0);
    CHECK(V.cmd == RK_CMD_EB && S0.gap == 0, "the next good frame is consecutive (no gap); the EB stays latched");
    run(&W, &S0, 25);
    W.ack_seq++;
    cyc(&W, &S0);
    CHECK(V.cmd == RK_CMD_NONE, "ACK at standstill clears a one-off bad frame");
    tw_next_frame(&W, &F);
    F.magic ^= 1u;
    F.crc32 = rk_frame_crc(&F);
    rk_atp_step(&S0, &F, DB, &V, &D);
    CHECK(V.cmd == RK_CMD_EB && (V.reasons & RK_R_INPUT_INVALID), "bad magic: EB");
    run(&W, &S0, 25);
    W.ack_seq++;
    cyc(&W, &S0);
    CHECK(V.cmd == RK_CMD_NONE, "ACK clears that too");

    tw_next_frame(&W, &F);   /* frames skipped: a ring gap */
    tw_next_frame(&W, &F);
    tw_next_frame(&W, &F);
    rk_atp_step(&S0, &F, DB, &V, &D);
    CHECK(V.cmd == RK_CMD_EB && S0.gap == 1 && (V.reasons & RK_R_INPUT_INVALID), "gap: EB, reason INPUT_INVALID");
    run(&W, &S0, 25);
    W.ack_seq++;
    cyc(&W, &S0);
    CHECK(V.cmd == RK_CMD_EB && S0.gap == 1, "an ACK alone does not clear a gap");
    W.brake_state = RK_BRK_EB_LATCHED;
    W.brake_reason = RK_BR_TIMEOUT;   /* the missed votes latched braked: now the ACK resyncs */
    W.ack_seq++;
    cyc(&W, &S0);
    CHECK(V.cmd == RK_CMD_NONE && S0.gap == 0 && V.mode == RK_MODE_FS, "resync clears the gap");
}

static void test12_speed_target(void)
{
    printf("12. SPEED target (75 km/h at 4,200 m): SB for TARGET_SPEED, released when pos_est < P, never EB\n");
    tw_init(&W, 3, 3300.0, 110.0 * KMH);
    W.bias_a = 1.0;
    W.bias_b = 0.995;
    W.closed_loop = 1;
    boot_fs(&W, &S0);
    int first_sb = -1, release = -1, eb = 0;
    double v_at_curve = -1;
    for (int i = 0; i < 1500; i++) {
        cyc(&W, &S0);
        if (V.cmd == RK_CMD_EB) { eb = 1; }
        if (first_sb < 0 && V.cmd == RK_CMD_SB) {
            first_sb = i;
            CHECK((V.reasons & RK_R_TARGET_SPEED) && !(V.reasons & RK_R_TARGET_EOA), "SB for TARGET_SPEED (reasons 0x%x)", V.reasons);
            CHECK(D.tgt_kind == 2, "the active target is the speed target");
        }
        if (first_sb >= 0 && release < 0 && V.cmd == RK_CMD_NONE) {
            release = i;
            CHECK(V.pos_est_m < D.lim_p_m, "released because pos_est (%.1f) < P (%.1f)", V.pos_est_m, D.lim_p_m);
        }
        if (v_at_curve < 0 && W.x >= 4200.0) { v_at_curve = W.v / KMH; }
        if (W.x > 4300.0) { break; }
    }
    CHECK(first_sb > 0, "SB for the speed target");
    CHECK(!eb, "no EB");
    CHECK(release > first_sb, "SB released before the curve (frame %d after SB at %d)", release, first_sb);
    printf("    speed when the front reaches 4,200 m: %.1f km/h\n", v_at_curve);
    CHECK(v_at_curve > 0 && v_at_curve <= 75.0 + 3.0, "the train is at or near 75 km/h at the curve (%.1f km/h)", v_at_curve);
}

static void test13_advice(void)
{
    printf("13. K_safe advice: fresh advice only tightens, clamped to [0.5, 0.9]; stale advice is ignored\n");
    tw_init(&W, 3, 2955.0, 0.0);
    boot_fs(&W, &S0);
    struct { double adv; double age_s; double want; } c[] = {
        { 0.0, 0, 0.9 }, { 0.7, 0, 0.7 }, { 0.3, 0, 0.5 }, { 1.5, 0, 0.9 }, { 0.7, 4.9, 0.7 }, { 0.7, 5.1, 0.9 },
    };
    for (unsigned i = 0; i < sizeof c / sizeof c[0]; i++) {
        W.k_advice = c[i].adv;
        cyc(&W, &S0);   /* sets k */
        W.advice_t_ns = tw_t_ns(&W) + RK_T_CYCLE_NS - (int64_t)(c[i].age_s * 1e9);
        cyc(&W, &S0);
        CHECK(V.k_safe_used == c[i].want, "advice %.2f age %.1f s: k_safe_used %.3f, wanted %.3f", c[i].adv, c[i].age_s, V.k_safe_used, c[i].want);
    }
}


/* ---------------------------------------------------------------------------------------------------------- */
/* N1: ON_SIGHT after OVERRIDE (brief 9.6, 9.8) and same-direction peers (9.6). */

static void set_peer(tw_t *w, int i, double rear, double front, int dir, double v_mps)
{
    memset(&w->peer[i], 0, sizeof w->peer[i]);
    w->peer[i].id = i + 1;
    w->peer[i].valid = 1;
    w->peer[i].dir = dir;
    w->peer[i].rear_m = rear;
    w->peer[i].front_m = front;
    w->peer[i].v_mps = v_mps;
}

/* Train standing at x on the given tag, tacho A unbiased (v_est = v), the world's signals GREEN. */
static void n1_world(int tag, double x, double v_kmh)
{
    tw_init(&W, tag, x, v_kmh * KMH);
    W.bias_a = 1.0;
    W.bias_b = 0.995;
}

static void test14_on_sight(void)
{
    printf("14. N1 ON_SIGHT: OVERRIDE at standstill within 200 m before a RED or UNKNOWN signal\n");
    /* S3 (6,000 m) UNKNOWN, train standing 45 m before it on the 5,950 m tag */
    n1_world(7, 5955.0, 0.0);
    W.aspect[2] = RK_ASPECT_UNKNOWN;
    boot_fs(&W, &S0);
    run(&W, &S0, 30);
    CHECK(V.mode == RK_MODE_FS && D.tgt_kind == 1 && D.tgt_id == 3 && V.cmd == RK_CMD_NONE,
          "before OVERRIDE: FS, the UNKNOWN S3 is the EOA target (mode %u kind %d id %d cmd %u)", V.mode, D.tgt_kind, D.tgt_id, V.cmd);
    CHECK(fabs(D.tgt_pos_m - 6000.0) < 1e-9, "the EOA is the signal's position (%.2f)", D.tgt_pos_m);
    W.override_seq++;
    run(&W, &S0, 2);
    CHECK(V.mode == RK_MODE_ON_SIGHT && V.cmd == RK_CMD_NONE, "OVERRIDE at standstill: ON_SIGHT, no brake (mode %u cmd %u)", V.mode, V.cmd);
    CHECK(!(D.tgt_kind == 1 && D.tgt_id == 3), "the overridden signal is skipped for the EOA (kind %d id %d)", D.tgt_kind, D.tgt_id);
    CHECK(V.v_perm_mps <= 15.0 * KMH + 1e-9 && V.v_perm_mps > 0.0, "ON_SIGHT permitted speed is at most 15 km/h (%.2f)", V.v_perm_mps / KMH);
    W.override_seq++;
    run(&W, &S0, 2);
    CHECK(V.mode == RK_MODE_ON_SIGHT, "a second OVERRIDE changes nothing");

    printf("    ceiling 15 km/h: SB above 20.5 km/h, held while above 15, released at 15 or less\n");
    set_speed_kmh(&W, 20.0);
    run(&W, &S0, 3);
    CHECK(V.cmd == RK_CMD_NONE && V.status >= RK_ST_OVS, "20 km/h: no brake yet, overspeed status (cmd %u status %u)", V.cmd, V.status);
    set_speed_kmh(&W, 21.0);
    run(&W, &S0, 3);
    CHECK(V.cmd == RK_CMD_SB && (V.reasons & RK_R_OVERSPEED), "21 km/h: SB (OVERSPEED)");
    set_speed_kmh(&W, 15.5);
    run(&W, &S0, 3);
    CHECK(V.cmd == RK_CMD_SB, "SB is held at 15.5 km/h, above the ceiling");
    set_speed_kmh(&W, 15.0);
    run(&W, &S0, 3);
    CHECK(V.cmd == RK_CMD_NONE, "SB released at 15 km/h (cmd %u)", V.cmd);
    set_speed_kmh(&W, 22.5);   /* between 15 + 5.5 (SB) and 15 + 7.5 (EB) */
    run(&W, &S0, 3);
    CHECK(V.cmd == RK_CMD_SB, "22.5 km/h: SB, not yet EB");
    set_speed_kmh(&W, 23.0);
    run(&W, &S0, 3);
    CHECK(V.cmd == RK_CMD_EB && (V.reasons & RK_R_OVERSPEED), "23 km/h: EB (OVERSPEED), the ceiling's own EB band");

    printf("    the overridden signal is passed without TRIP; back to FS 1,000 m after it\n");
    n1_world(7, 5955.0, 0.0);
    W.aspect[2] = RK_ASPECT_UNKNOWN;
    boot_fs(&W, &S0);
    run(&W, &S0, 30);
    W.override_seq++;
    run(&W, &S0, 2);
    set_speed_kmh(&W, 14.0);
    int tripped = 0, left = -1;
    double leave_pmin = 0;
    for (int i = 0; i < 9000 && left < 0; i++) {
        cyc(&W, &S0);
        tripped = tripped || V.mode == RK_MODE_TRIP || D.trip;
        if (V.mode == RK_MODE_FS) { left = i; leave_pmin = V.pos_min_m; }
        else { CHECK(V.cmd == RK_CMD_NONE && V.mode == RK_MODE_ON_SIGHT, "ON_SIGHT at 14 km/h: no brake (mode %u cmd %u at %.0f m)", V.mode, V.cmd, W.x); }
        if (V.cmd != RK_CMD_NONE) { break; }
    }
    CHECK(!tripped, "no TRIP when passing the overridden signal");
    CHECK(left >= 0 && leave_pmin > 7000.0 && leave_pmin < 7000.0 + 2.0, "FS again when pos_min passes 6,000 + 1,000 m (%.2f)", leave_pmin);
    run(&W, &S0, 20);
    CHECK(V.mode == RK_MODE_FS && V.cmd == RK_CMD_NONE, "in FS the red signal behind us does not trip");

    printf("    ON_SIGHT ends at the next signal that shows proceed (S3 moved to 3,400 m in a test database)\n");
    rk_trackdb_t db2 = *DB;
    static const double sigs2[RK_L1_N_SIG] = { 700.0, 3000.0, 3400.0, 9000.0, 11500.0, 11900.0 };
    db2.sig_pos = sigs2;
    DB = &db2;
    n1_world(3, 2955.0, 0.0);
    W.aspect[1] = RK_ASPECT_UNKNOWN;   /* S2 at 3,000 */
    W.aspect[2] = RK_ASPECT_GREEN;     /* S3 at 3,400 */
    boot_fs(&W, &S0);
    run(&W, &S0, 30);
    W.override_seq++;
    run(&W, &S0, 2);
    CHECK(V.mode == RK_MODE_ON_SIGHT, "OVERRIDE before S2 (mode %u)", V.mode);
    set_speed_kmh(&W, 14.0);
    left = -1;
    leave_pmin = 0;
    for (int i = 0; i < 3000 && left < 0; i++) {
        cyc(&W, &S0);
        if (V.mode == RK_MODE_FS) { left = i; leave_pmin = V.pos_min_m; }
    }
    CHECK(left >= 0 && leave_pmin > 3400.0 && leave_pmin < 3400.0 + 2.0, "FS when pos_min passes the next signal showing proceed (%.2f), long before 1,000 m", leave_pmin);
    DB = rk_l1_trackdb();

    printf("    OVERRIDE is ignored: moving, more than 200 m before the signal, no danger signal, ...\n");
    n1_world(7, 5955.0, 10.0);   /* moving */
    W.aspect[2] = RK_ASPECT_UNKNOWN;
    boot_fs(&W, &S0);
    run(&W, &S0, 5);
    W.override_seq++;
    run(&W, &S0, 3);
    CHECK(V.mode == RK_MODE_FS, "OVERRIDE while moving is ignored (mode %u)", V.mode);
    n1_world(6, 5700.0, 0.0);   /* 300 m before S3 */
    W.aspect[2] = RK_ASPECT_UNKNOWN;
    boot_fs(&W, &S0);
    run(&W, &S0, 30);
    W.override_seq++;
    run(&W, &S0, 3);
    CHECK(V.mode == RK_MODE_FS, "OVERRIDE 300 m before the signal is ignored (mode %u)", V.mode);
    n1_world(7, 5955.0, 0.0);   /* S3 shows green: nothing to override */
    boot_fs(&W, &S0);
    run(&W, &S0, 30);
    W.override_seq++;
    run(&W, &S0, 3);
    CHECK(V.mode == RK_MODE_FS, "OVERRIDE with no RED or UNKNOWN signal ahead within 200 m is ignored (mode %u)", V.mode);
    n1_world(7, 5955.0, 0.0);   /* RED works as well as UNKNOWN */
    W.aspect[2] = RK_ASPECT_RED;
    boot_fs(&W, &S0);
    run(&W, &S0, 30);
    W.override_seq++;
    run(&W, &S0, 3);
    CHECK(V.mode == RK_MODE_ON_SIGHT, "OVERRIDE in front of a RED signal gives ON_SIGHT (mode %u)", V.mode);
}

/* Both channel states booted from the world's next frame. */
static void boot_both(tw_t *w)
{
    rk_frame_t b0;
    tw_next_frame(w, &b0);
    rk_atp_init(&S0);
    rk_atp_state_from_frame(&S0, &b0, DB);
    rk_atp_init(&S1);
    rk_atp_state_from_frame(&S1, &b0, DB);
}

static void test15_peers(void)
{
    printf("15. N1 peers: a same-direction peer ahead gives EOA = rear - 20 - 50 (TARGET_PEER), SB held to standstill\n");
    /* train A on the 5,000 m tag at 60 km/h, coasting (closed loop: the plant reacts to the channels); B stands at 6,300 to 6,700 */
    n1_world(6, 5000.0, 60.0);
    W.closed_loop = 1;
    set_peer(&W, 0, 6300.0, 6700.0, +1, 0.0);
    boot_both(&W);   /* two channels, to check that peers keep them identical */
    rk_vote_t v1;
    rk_atp_dbg_t d1;
    int same = 1, first_sb = -1, eb_seen = 0, sb_dropped = 0, st_seen_peer = 0, stopped_at = -1;
    double first_sb_x = 0, hold_end_x = 0;
    for (int i = 0; i < 6000 && (stopped_at < 0 || i < stopped_at + 80); i++) {
        tw_next_frame(&W, &F);
        rk_atp_step(&S0, &F, DB, &V, &D);
        rk_atp_step(&S1, &F, DB, &v1, &d1);
        same = same && rk_atp_digest(&S0, &V) == rk_atp_digest(&S1, &v1) && memcmp(&V, &v1, sizeof V) == 0;
        tw_apply_vote(&W, &V);
        if (i == 0) {
            CHECK(D.tgt_kind == 3 && D.n_targets >= 1, "the peer is the active target (kind %d)", D.tgt_kind);
            CHECK(fabs(D.tgt_pos_m - 6230.0) < 1e-9, "EOA = 6,300 - 20 - 50 = 6,230 m (%.3f)", D.tgt_pos_m);
            CHECK(fabs(D.tgt_svl_m - 6280.0) < 1e-9, "SvL = rear - 20 = 6,280 m (%.3f)", D.tgt_svl_m);
        }
        if (V.reasons & RK_R_TARGET_PEER) { st_seen_peer = 1; }
        if (V.cmd == RK_CMD_EB) { eb_seen = 1; }
        if (first_sb < 0 && V.cmd == RK_CMD_SB) {
            first_sb = i;
            first_sb_x = W.x;
            CHECK(V.reasons & RK_R_TARGET_PEER, "the first SB has the reason TARGET_PEER (0x%x)", V.reasons);
        }
        if (first_sb >= 0 && stopped_at < 0 && W.v > 0.0 && V.cmd != RK_CMD_SB) { sb_dropped = 1; }
        if (stopped_at < 0 && W.v == 0.0 && first_sb >= 0) { stopped_at = i; hold_end_x = W.x; }
    }
    printf("    first SB at %.0f m, stopped at %.1f m, gap to B's rear %.1f m\n", first_sb_x, hold_end_x, 6300.0 - hold_end_x);
    CHECK(same, "two channels give identical votes and digests with a peer in the frames");
    CHECK(st_seen_peer && first_sb > 0, "TARGET_PEER reported, SB commanded (first SB at %.0f m)", first_sb_x);
    CHECK(!eb_seen, "no EB: the SB is enough");
    CHECK(!sb_dropped, "SB held until standstill");
    CHECK(stopped_at >= 0 && hold_end_x < 6230.0 && hold_end_x > 6230.0 - 600.0, "stops before the EOA at 6,230 m (%.1f m)", hold_end_x);
    CHECK(6300.0 - hold_end_x > RK_PEER_MARGIN_M, "gap to B's rear is more than 20 m (%.1f m)", 6300.0 - hold_end_x);
    CHECK(V.cmd == RK_CMD_NONE && !(V.reasons & RK_R_TARGET_PEER), "SB released automatically after standstill (cmd %u reasons 0x%x)", V.cmd, V.reasons);

    printf("    peers that do not count: behind us, not valid; the nearer of two governs\n");
    n1_world(6, 5500.0, 0.0);
    set_peer(&W, 0, 4500.0, 4900.0, +1, 0.0);   /* wholly behind the front of train A */
    boot_fs(&W, &S0);
    run(&W, &S0, 30);
    CHECK(D.tgt_kind != 3, "a peer behind us is not a target (kind %d)", D.tgt_kind);
    n1_world(6, 5500.0, 0.0);
    set_peer(&W, 0, 6300.0, 6700.0, +1, 0.0);
    W.peer[0].valid = 0;
    boot_fs(&W, &S0);
    run(&W, &S0, 30);
    CHECK(D.tgt_kind != 3, "an invalid peer entry is not a target (kind %d)", D.tgt_kind);
    n1_world(6, 5500.0, 0.0);
    set_peer(&W, 0, 8000.0, 8400.0, +1, 0.0);
    set_peer(&W, 1, 6300.0, 6700.0, +1, 0.0);
    boot_fs(&W, &S0);
    run(&W, &S0, 30);
    CHECK(D.tgt_kind == 3 && fabs(D.tgt_pos_m - 6230.0) < 1e-9, "of two peers the nearer one is the active target (kind %d pos %.1f)", D.tgt_kind, D.tgt_pos_m);

    printf("    stale radio drops the peers: RADIO_TIMEOUT applies after 6 s, the peer target goes with it\n");
    n1_world(6, 5500.0, 0.0);
    set_peer(&W, 0, 6300.0, 6700.0, +1, 0.0);
    boot_fs(&W, &S0);
    run(&W, &S0, 30);
    CHECK(D.tgt_kind == 3, "fresh radio: the peer is a target");
    W.radio_on = 0;
    int timed_out = -1;
    for (int i = 0; i < 300 && timed_out < 0; i++) {
        cyc(&W, &S0);
        if (V.reasons & RK_R_RADIO_TIMEOUT) { timed_out = i; }
        else { CHECK(D.tgt_kind == 3, "the peer stays a target while the radio is still fresh (frame %d)", i); }
    }
    CHECK(timed_out > 100 && timed_out < 140, "RADIO_TIMEOUT about 6 s after the last message (frame %d)", timed_out);
    CHECK(D.tgt_kind != 3 && !(V.reasons & RK_R_TARGET_PEER) && V.cmd == RK_CMD_SB, "stale radio: no peer target, SB for RADIO_TIMEOUT (kind %d cmd %u)", D.tgt_kind, V.cmd);
    W.radio_on = 1;
    run(&W, &S0, 25);   /* a message arrives */
    W.ack_seq++;
    run(&W, &S0, 3);
    CHECK(V.cmd == RK_CMD_NONE && D.tgt_kind == 3, "radio back and ACK: the peer is a target again (cmd %u kind %d)", V.cmd, D.tgt_kind);

    printf("    with ON_SIGHT: the peer is still a target, only the overridden signal is skipped\n");
    n1_world(7, 5955.0, 0.0);
    W.aspect[2] = RK_ASPECT_UNKNOWN;
    set_peer(&W, 0, 6300.0, 6700.0, +1, 0.0);
    boot_fs(&W, &S0);
    run(&W, &S0, 30);
    CHECK(D.tgt_kind == 1 && D.tgt_id == 3, "before OVERRIDE the signal is the nearer target (kind %d id %d)", D.tgt_kind, D.tgt_id);
    W.override_seq++;
    run(&W, &S0, 2);
    CHECK(V.mode == RK_MODE_ON_SIGHT && D.tgt_kind == 3 && fabs(D.tgt_pos_m - 6230.0) < 1e-9,
          "ON_SIGHT: the peer at 6,230 m is the active target (mode %u kind %d pos %.1f)", V.mode, D.tgt_kind, D.tgt_pos_m);
    CHECK(V.cmd == RK_CMD_NONE, "no brake while standing 275 m from the peer's EOA");

    printf("    the peer and ON_SIGHT enter the digest: a different os_sig or peer changes it\n");
    uint64_t h0 = rk_atp_digest(&S0, &V);
    S0.os_sig = 4;
    CHECK(rk_atp_digest(&S0, &V) != h0, "os_sig is hashed");
    S0.os_sig = 2;
}

/* ---------------------------------------------------------------------------------------------------------- */
/* N2: the advisor can only tighten (brief 4.2 N2, P7, 9.2). Whatever the advice process publishes, the channel's K_safe is in [0.5, 0.9],
 * stale advice is ignored, and every supervision limit is at least as early as it is without advice. */

typedef struct { double k, ebi, sbi, w, p, i, vperm; unsigned cmd; } adv_view_t;

/* One channel cycle in a fixed situation (100 km/h, 1,400 m before a red S2, last tag 1,000 m) with the advice given. age_s is how long ago
 * the advice was first seen (negative: from the future). */
static adv_view_t advice_view(double advice, double age_s, int with_advice)
{
    tw_init(&W, 1, 1600.0, 100.0 * KMH);
    W.bias_a = 1.0;
    W.bias_b = 0.995;
    W.aspect[1] = RK_ASPECT_RED;
    boot_fs(&W, &S0);
    if (with_advice) {
        W.k_advice = advice;
        W.advice_t_ns = (int64_t)(W.k + 1) * RK_T_CYCLE_NS - (int64_t)(age_s * 1e9);   /* the frame to come is k + 1 */
    }
    cyc(&W, &S0);
    adv_view_t a = { V.k_safe_used, D.lim_ebi_m, D.lim_sbi_m, D.lim_w_m, D.lim_p_m, D.lim_i_m, V.v_perm_mps, V.cmd };
    return a;
}

static void test16_tighten_only(void)
{
    printf("16. N2 K_safe advice can only tighten: [0.5, 0.9], stale advice ignored, every limit at least as early\n");
    const double adv[] = { NAN, -INFINITY, -1e300, -1.0, -0.0, 0.0, 1e-300, 0.1, 0.4999, 0.5, 0.5001, 0.6, 0.7, 0.8, 0.8999, 0.9, 0.9001, 1.0, 1.5, 100.0, 1e300, INFINITY };
    const double age[] = { -10.0, -0.05, 0.0, 0.05, 2.0, 4.95, 5.0, 5.05, 60.0, 1e5 };
    adv_view_t base = advice_view(0.0, 0.0, 0);
    CHECK(base.k == 0.9, "no advice: K_safe is 0.9 (%.3f)", base.k);
    int bad_range = 0, bad_raise = 0, bad_stale = 0, bad_early = 0, bad_exact = 0, n = 0;
    for (unsigned i = 0; i < sizeof adv / sizeof adv[0]; i++) {
        for (unsigned j = 0; j < sizeof age / sizeof age[0]; j++) {
            adv_view_t v = advice_view(adv[i], age[j], 1);
            int fresh = age[j] >= 0.0 && age[j] <= RK_T_ADVICE_MAX_AGE;     /* the channel's rule: not from the future, at most 5 s old */
            int usable = fresh && adv[i] > 0.0;                              /* NaN, 0 and negative are "no advice" */
            double want = !usable ? 0.9 : (adv[i] < 0.5 ? 0.5 : (adv[i] > 0.9 ? 0.9 : adv[i]));
            n++;
            if (!(v.k >= 0.5 && v.k <= 0.9)) { bad_range++; printf("    K %.17g out of range for advice %g age %g\n", v.k, adv[i], age[j]); }
            if (v.k > 0.9) { bad_raise++; }
            if (!fresh && v.k != 0.9) { bad_stale++; printf("    stale advice %g (age %g s) changed K to %.3f\n", adv[i], age[j], v.k); }
            if (v.k != want) { bad_exact++; printf("    advice %g age %g: K %.17g, wanted %.17g\n", adv[i], age[j], v.k, want); }
            /* limits (positions, metres before the EOA at 3,000 m): never later than without advice */
            if (v.ebi > base.ebi + 1e-9 || v.sbi > base.sbi + 1e-9 || v.w > base.w + 1e-9 || v.p > base.p + 1e-9 || v.i > base.i + 1e-9
                || v.vperm > base.vperm + 1e-9) {
                bad_early++;
                printf("    advice %g age %g: a limit is later than without advice (EBI %.1f vs %.1f)\n", adv[i], age[j], v.ebi, base.ebi);
            }
        }
    }
    CHECK(n == 22 * 10, "swept %d (advice, age) pairs", n);
    CHECK(bad_range == 0, "K_safe is always within [0.5, 0.9] (%d violations)", bad_range);
    CHECK(bad_raise == 0, "advice can never raise K_safe above 0.9, not even 1.5, 1e300 or +infinity (%d violations)", bad_raise);
    CHECK(bad_stale == 0, "advice older than 5 s, or from the future, is ignored (%d violations)", bad_stale);
    CHECK(bad_exact == 0, "K_safe is exactly clamp(advice, 0.5, 0.9) when usable, else 0.9 (%d violations)", bad_exact);
    CHECK(bad_early == 0, "EBI, SBI, W, P, I and the permitted speed are never later than without advice (%d violations)", bad_early);

    /* it does tighten: K 0.7 puts EBI 186 m earlier at 100 km/h than 0.9 (brief 9.11 gives 900 against 714 before the EOA at 110 km/h) */
    adv_view_t k7 = advice_view(0.7, 0.0, 1);
    CHECK(k7.k == 0.7 && k7.ebi < base.ebi - 100.0, "advice 0.7 moves the EBI earlier (%.1f against %.1f m)", k7.ebi, base.ebi);
    adv_view_t k5 = advice_view(0.5, 0.0, 1);
    CHECK(k5.ebi < k7.ebi, "advice 0.5 moves it earlier still (%.1f m)", k5.ebi);
    CHECK(k7.sbi <= base.sbi && k7.w <= base.w, "the SB and warning limits move earlier too, never later (SBI %.1f against %.1f m)", k7.sbi, base.sbi);
    printf("    at 100 km/h, K 0.9 -> 0.7: EBI %.1f -> %.1f m, SBI %.1f -> %.1f m, W %.1f -> %.1f m (positions; the EOA is at 3,000 m)\n", base.ebi, k7.ebi, base.sbi, k7.sbi, base.w, k7.w);

    /* the clamp is on the frame, so a corrupted advice value is also caught: a flipped bit in the advice with the CRC resealed */
    tw_init(&W, 1, 1600.0, 100.0 * KMH);
    W.bias_a = 1.0;
    W.aspect[1] = RK_ASPECT_RED;
    boot_fs(&W, &S0);
    int ok_all = 1;
    for (int bit = 0; bit < 64; bit++) {
        W.k_advice = 0.7;
        uint64_t u;
        memcpy(&u, &W.k_advice, sizeof u);
        u ^= 1ull << bit;
        memcpy(&W.k_advice, &u, sizeof u);
        W.advice_t_ns = (int64_t)(W.k + 1) * RK_T_CYCLE_NS;
        cyc(&W, &S0);
        ok_all = ok_all && V.k_safe_used >= 0.5 && V.k_safe_used <= 0.9;
    }
    CHECK(ok_all, "any single flipped bit in the advice still gives K_safe in [0.5, 0.9]");

    printf("    two channels with the same advice stay identical; the digest covers K through k_safe_used\n");
    tw_init(&W, 1, 1600.0, 100.0 * KMH);
    W.bias_a = 1.0;
    W.aspect[1] = RK_ASPECT_RED;
    W.closed_loop = 1;
    boot_both(&W);
    rk_vote_t v1;
    rk_atp_dbg_t d1;
    int same = 1;
    for (int i = 0; i < 600; i++) {
        if (i == 100) { W.k_advice = 0.72; W.advice_t_ns = (int64_t)(W.k + 1) * RK_T_CYCLE_NS; }
        if (i == 300) { W.k_advice = 0.0; }   /* advisor gone: the advice is no longer renewed */
        tw_next_frame(&W, &F);
        rk_atp_step(&S0, &F, DB, &V, &D);
        rk_atp_step(&S1, &F, DB, &v1, &d1);
        same = same && rk_atp_digest(&S0, &V) == rk_atp_digest(&S1, &v1) && memcmp(&V, &v1, sizeof V) == 0;
        tw_apply_vote(&W, &V);
        if (i == 99) { CHECK(V.k_safe_used == 0.9, "before the advice: K 0.9"); }
        if (i == 150) { CHECK(V.k_safe_used == 0.72, "with fresh advice: K 0.72 (%.3f)", V.k_safe_used); }
        if (i == 299) { CHECK(V.k_safe_used == 0.9, "advice not renewed for 5 s: back to 0.9 (%.3f)", V.k_safe_used); }
    }
    CHECK(same, "identical votes and digests in the two channels while the advice appears and goes away");
}

int main(void)
{
    DB = rk_l1_trackdb();
    test1_mission_start();
    test2_approach_sb();
    test3_approach_eb();
    test4_ceiling();
    test5_radio_timeout();
    test6_tacho();
    test7_tags();
    test8_trip();
    test9_determinism();
    test10_resync();
    test11_input_invalid();
    test12_speed_target();
    test13_advice();
    test14_on_sight();
    test15_peers();
    test16_tighten_only();
    printf("%d checks, %d failures\n%s\n", g_checks, g_fail, g_fail == 0 ? "PASS" : "FAIL");
    return g_fail == 0 ? 0 : 1;
}
