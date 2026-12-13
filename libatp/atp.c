/* libatp implementation. Every decision here is a pure function of (state, frame, trackdb). */
#include "atp.h"
#include <math.h>
#include <string.h>
#include "rk_fnv.h"

#define NS_PER_S 1000000000LL
#define LOOKAHEAD_M 6000.0
#define COUNTER_CAP 100000

enum { TK_NONE = 0, TK_EOA = 1, TK_SPEED = 2, TK_PEER = 3, TK_END = 4 };

static double dmax(double a, double b) { return a > b ? a : b; }
static double dmin(double a, double b) { return a < b ? a : b; }
static int is_red(int aspect) { return aspect == RK_ASPECT_RED || aspect == RK_ASPECT_UNKNOWN; }

/* ---- onboard database and radio helpers ---- */

/* Aspect of signal index i from the frame's radio data: absent means UNKNOWN (danger); the end-of-line signal is always RED. */
static int aspect_of(const rk_trackdb_t *db, const rk_frame_t *f, int i)
{
    if (i == db->n_sig - 1) {
        return RK_ASPECT_RED;
    }
    int n = f->n_sig < 0 ? 0 : (f->n_sig > RK_MAX_SIG ? RK_MAX_SIG : f->n_sig);
    for (int j = 0; j < n; j++) {
        if (f->sig[j].id == i + 1) {
            return f->sig[j].aspect;
        }
    }
    return RK_ASPECT_UNKNOWN;
}

static double seg_speed(const rk_trackdb_t *db, double x)
{
    for (int i = 0; i < db->n_seg; i++) {
        if (x < db->seg[i].to_m) {
            return db->seg[i].v_mps;
        }
    }
    return db->n_seg > 0 ? db->seg[db->n_seg - 1].v_mps : db->v_max_mps;
}

/* MRSP at a point: static profile, active TSRs, train maximum and the mode ceiling. */
static double mrsp_point(const rk_trackdb_t *db, const rk_frame_t *f, double x, double ceiling)
{
    double v = dmin(db->v_max_mps, dmin(seg_speed(db, x), ceiling));
    for (int i = 0; i < RK_MAX_TSR; i++) {
        if (f->tsr[i].active && x >= f->tsr[i].start_m && x < f->tsr[i].end_m) {
            v = dmin(v, f->tsr[i].v_mps);
        }
    }
    return v;
}

/* MRSP_here: the lowest MRSP anywhere in [lo, hi]. A limit applies while any part of the train could be inside it. */
static double mrsp_over(const rk_trackdb_t *db, const rk_frame_t *f, double lo, double hi, double ceiling)
{
    double v = mrsp_point(db, f, hi, ceiling);
    for (int i = 0; i < db->n_seg; i++) {
        if (db->seg[i].from_m <= hi && db->seg[i].to_m > lo) {
            v = dmin(v, db->seg[i].v_mps);
        }
    }
    for (int i = 0; i < RK_MAX_TSR; i++) {
        if (f->tsr[i].active && f->tsr[i].start_m <= hi && f->tsr[i].end_m > lo) {
            v = dmin(v, f->tsr[i].v_mps);
        }
    }
    return dmin(v, dmin(db->v_max_mps, ceiling));
}

typedef struct { double pos, v; } drop_t;

/* MRSP drops ahead of pos_min within 6 km of pos_max, nearest first, at most RK_ATP_MAX_SPEED_TGT. */
static int find_drops(const rk_trackdb_t *db, const rk_frame_t *f, double pos_min, double pos_max, double ceiling, drop_t *out)
{
    double cand[RK_DB_MAX_SEG + 2 * RK_MAX_TSR];
    int nc = 0;
    for (int i = 1; i < db->n_seg && i < RK_DB_MAX_SEG; i++) {
        cand[nc++] = db->seg[i].from_m;
    }
    for (int i = 0; i < RK_MAX_TSR; i++) {
        if (f->tsr[i].active) {
            cand[nc++] = f->tsr[i].start_m;
            cand[nc++] = f->tsr[i].end_m;
        }
    }
    int n = 0;
    for (int c = 0; c < nc; c++) {
        double b = cand[c];
        if (!(b > pos_min && b <= pos_max + LOOKAHEAD_M)) {
            continue;
        }
        double after = mrsp_point(db, f, b, ceiling), before = mrsp_point(db, f, b - 1e-3, ceiling);
        if (!(after < before)) {
            continue;
        }
        int dup = 0;
        for (int j = 0; j < n; j++) {
            dup = dup || (out[j].pos == b);
        }
        if (dup) {
            continue;
        }
        int at = n;   /* insertion sort by position */
        while (at > 0 && out[at - 1].pos > b) {
            if (at < RK_ATP_MAX_SPEED_TGT) {
                out[at] = out[at - 1];
            }
            at--;
        }
        if (at < RK_ATP_MAX_SPEED_TGT) {
            out[at].pos = b;
            out[at].v = after;
            if (n < RK_ATP_MAX_SPEED_TGT) {
                n++;
            }
        }
    }
    return n;
}

/* ---- curve cache ---- */

static rk_atp_cache_entry_t *cache_get(rk_atp_state_t *s, const rk_trackdb_t *db, rk_target_kind_t kind, double pos, double vt,
                                       double k_safe, uint64_t stamp)
{
    rk_atp_cache_t *c = &s->cache;
    for (int i = 0; i < RK_ATP_CACHE; i++) {
        rk_atp_cache_entry_t *e = &c->e[i];
        if (e->valid && e->kind == kind && e->pos == pos && e->v_target == vt && e->k_safe == k_safe) {
            e->stamp = stamp;
            return e;
        }
    }
    int victim = -1;   /* an unused slot, else the least recently used one that is not in use this cycle */
    for (int i = 0; i < RK_ATP_CACHE; i++) {
        if (!c->e[i].valid) {
            victim = i;
            break;
        }
        if (c->e[i].stamp != stamp && (victim < 0 || c->e[i].stamp < c->e[victim].stamp)) {
            victim = i;
        }
    }
    if (victim < 0) {
        return NULL;
    }
    rk_atp_cache_entry_t *e = &c->e[victim];
    if (rk_target_build(&e->t, kind, pos, vt, k_safe, db->grad, NULL) != 0) {
        e->valid = 0;
        return NULL;
    }
    e->valid = 1;
    e->kind = kind;
    e->pos = pos;
    e->v_target = vt;
    e->k_safe = k_safe;
    e->stamp = stamp;
    return e;
}

/* ---- init and resync ---- */

void rk_atp_init(rk_atp_state_t *s)
{
    memset(s, 0, sizeof *s);
    s->mode = RK_MODE_STANDBY;
    s->sig_cleared = -1;
    s->os_sig = -1;
}

static int next_tag_after(const rk_trackdb_t *db, double pos)
{
    int i = 0;
    while (i < db->n_tag && db->tag_pos[i] <= pos) {
        i++;
    }
    return i;
}

void rk_atp_state_from_frame(rk_atp_state_t *s, const rk_frame_t *f, const rk_trackdb_t *db)
{
    memset(s, 0, offsetof(rk_atp_state_t, cache));
    s->last_k = f->k;
    s->last_t_ns = f->t_ns;
    s->tag_seq_seen = f->tag_seq;
    if (f->tag_seq != 0 && f->tag_id >= 0 && f->tag_id < db->n_tag) {
        s->tag_valid = 1;
        s->tag_pos_m = db->tag_pos[f->tag_id];
        s->tag_odo_a_m = f->tag_odo_a_m;
        s->tag_odo_b_m = f->tag_odo_b_m;
        s->exp_tag = next_tag_after(db, s->tag_pos_m);
    }
    double v = dmax(f->v_a_mps, f->v_b_mps);
    for (int i = 0; i < RK_A_EST_FRAMES; i++) {
        s->v_hist[i] = v;
    }
    s->still_frames = (f->v_a_mps < RK_STANDSTILL_V && f->v_b_mps < RK_STANDSTILL_V) ? RK_STANDSTILL_FRAMES : 0;
    s->last_ack_seq = f->ack_seq;
    s->last_override_seq = f->override_seq;
    s->sig_cleared = -1;
    s->os_sig = -1;
    s->mode = (s->tag_valid && f->radio_seq != 0) ? RK_MODE_FS : RK_MODE_STANDBY;
}

static int resync_reason(uint32_t r)
{
    return r == RK_BR_INIT || r == RK_BR_MISMATCH || r == RK_BR_TIMEOUT || r == RK_BR_CHANNEL_LOST || r == RK_BR_INPUT_LOST
           || r == RK_BR_BAD_VOTE;
}

/* ---- the step ---- */

typedef struct {
    int              tk;            /* TK_* */
    rk_target_kind_t ck;
    int              sig_idx;
    int              peer_id;       /* TK_PEER: the peer's id */
    double           pos, v_target;
    rk_atp_cache_entry_t *ce;
    int              relevant;
    rk_limits_t      lim;
    int              status, cmd;
    double           permitted;
} tgt_t;

static void finish_vote_common(rk_vote_t *v, uint32_t cmd, uint32_t status, uint32_t mode, uint32_t reasons)
{
    v->cmd = cmd;
    v->status = status;
    v->mode = mode;
    v->reasons = reasons;
}

static void shift_hist(rk_atp_state_t *s, double v)
{
    for (int i = RK_A_EST_FRAMES - 1; i > 0; i--) {
        s->v_hist[i] = s->v_hist[i - 1];
    }
    s->v_hist[0] = v;
}

void rk_atp_step(rk_atp_state_t *s, const rk_frame_t *f, const rk_trackdb_t *db, rk_vote_t *vote, rk_atp_dbg_t *dbg_out)
{
    rk_atp_dbg_t dbg_local;
    rk_atp_dbg_t *dbg = dbg_out != NULL ? dbg_out : &dbg_local;
    memset(vote, 0, sizeof *vote);
    memset(dbg, 0, sizeof *dbg);
    vote->magic = RK_MAGIC_VOTE;
    vote->version = RK_VERSION;
    vote->k = f->k;

    /* ---- 1. the frame itself: magic, version, CRC, sane numbers ---- */
    int ok = f->magic == RK_MAGIC_FRAME && f->version == RK_VERSION && f->crc32 == rk_frame_crc(f)
             && isfinite(f->v_a_mps) && isfinite(f->v_b_mps) && isfinite(f->odo_a_m) && isfinite(f->odo_b_m)
             && isfinite(f->tag_odo_a_m) && isfinite(f->tag_odo_b_m) && f->v_a_mps >= 0.0 && f->v_b_mps >= 0.0;
    for (int p = 0; p < RK_MAX_PEER; p++) {
        if (f->peer[p].valid && !(isfinite(f->peer[p].front_m) && isfinite(f->peer[p].rear_m) && isfinite(f->peer[p].v_mps))) {
            ok = 0;   /* a peer report that cannot be used is a bad input, not a peer to ignore */
        }
    }
    if (!ok) {
        s->eb_reasons |= RK_R_INPUT_INVALID;
        if (s->last_k != 0) {
            s->last_k += 1;   /* the slot was consumed; its k cannot be trusted */
        }
        finish_vote_common(vote, RK_CMD_EB, RK_ST_INTS, (uint32_t)s->mode, s->eb_reasons);
        return;
    }
    if (s->last_k != 0 && f->k != s->last_k + 1) {
        s->gap = 1;   /* frames were skipped: EB until the next resync */
    }
    s->last_k = f->k;
    s->last_t_ns = f->t_ns;

    /* ---- 2. speed, standstill, tacho plausibility ---- */
    double v_est = dmax(f->v_a_mps, f->v_b_mps);
    if (f->v_a_mps < RK_STANDSTILL_V && f->v_b_mps < RK_STANDSTILL_V) {
        if (s->still_frames < COUNTER_CAP) {
            s->still_frames++;
        }
    } else {
        s->still_frames = 0;
    }
    double tacho_thr = dmax(RK_TACHO_DELTA_MIN, RK_TACHO_DELTA_FRAC * v_est);
    if (fabs(f->v_a_mps - f->v_b_mps) > tacho_thr) {
        if (s->tacho_frames < COUNTER_CAP) {
            s->tacho_frames++;
        }
    } else {
        s->tacho_frames = 0;
    }
    int standstill = s->still_frames >= RK_STANDSTILL_FRAMES;

    /* ---- 3. buttons: an ACK edge counts only at standstill; the counter is always updated ---- */
    int ack_edge = f->ack_seq != s->last_ack_seq;
    s->last_ack_seq = f->ack_seq;
    int ovr_edge = f->override_seq != s->last_override_seq;
    s->last_override_seq = f->override_seq;
    int ack_sb = ack_edge && standstill;   /* an ACK at standstill */
    int resynced = 0, acked = 0;
    if (ack_sb) {
        if (f->brake_state == RK_BRK_EB_LATCHED && resync_reason(f->brake_reason)) {
            rk_atp_state_from_frame(s, f, db);   /* both channels rebuild the same state from this frame */
            resynced = 1;
        } else {
            acked = 1;
        }
    }

    /* ---- 4. tag read ---- */
    if (f->tag_seq != s->tag_seq_seen) {
        s->tag_seq_seen = f->tag_seq;
        if (f->tag_id >= 0 && f->tag_id < db->n_tag) {
            s->tag_valid = 1;
            s->tag_pos_m = db->tag_pos[f->tag_id];
            s->tag_odo_a_m = f->tag_odo_a_m;
            s->tag_odo_b_m = f->tag_odo_b_m;
            s->tag_misses = 0;
            s->exp_tag = next_tag_after(db, s->tag_pos_m);
        } else if (s->tag_misses < COUNTER_CAP) {
            s->tag_misses++;   /* unknown id: ignored, and counts as a missed tag */
        }
    }

    /* ---- 5. radio and advice ---- */
    int radio_fresh = f->radio_seq != 0 && (f->t_ns - f->radio_rx_t_ns) <= (int64_t)(RK_T_RADIO_TIMEOUT * (double)NS_PER_S);
    double k_used = RK_K_SAFE;
    if (f->k_safe_advice > 0.0 && f->advice_t_ns <= f->t_ns && (f->t_ns - f->advice_t_ns) <= (int64_t)(RK_T_ADVICE_MAX_AGE * (double)NS_PER_S)) {
        k_used = f->k_safe_advice < RK_K_SAFE_FLOOR ? RK_K_SAFE_FLOOR : (f->k_safe_advice > RK_K_SAFE ? RK_K_SAFE : f->k_safe_advice);
    }
    double odo_mean = (f->odo_a_m + f->odo_b_m) / 2.0;

    /* ---- 6. ACK handling that needs the tag and the radio (section 9.8, step 2) ---- */
    if (acked) {
        if (s->mode == RK_MODE_TRIP) {
            s->mode = RK_MODE_POST_TRIP;
            s->post_trip_odo_m = odo_mean;
        } else if (s->mode == RK_MODE_STANDBY && s->tag_valid && radio_fresh) {
            s->mode = RK_MODE_FS;
        }
        s->eb_reasons = 0;   /* in all cases: clear the EB latch */
        if (s->sb_radio && radio_fresh) {
            s->sb_radio = 0;
        }
        if (s->sb_tacho && s->tacho_frames < RK_TACHO_FRAMES) {
            s->sb_tacho = 0;
        }
        if (s->sb_tag) {   /* the pilot acknowledges the missed tags; the next tag read re-anchors the position */
            s->sb_tag = 0;
            s->tag_misses = 0;
        }
    }
    if (ack_sb) {
        s->release_until_ns = f->t_ns + (int64_t)(RK_RELEASE_WINDOW_S * (double)NS_PER_S);
    }
    standstill = s->still_frames >= RK_STANDSTILL_FRAMES;   /* a resync rebuilt the counters from this frame */
    dbg->resynced = resynced;
    dbg->standstill = standstill;
    dbg->radio_fresh = radio_fresh;

    /* ---- 7. position (section 9.5) ---- */
    double pos_est = 0.0, pos_max = 0.0, pos_min = 0.0, l_m = 0.0;
    if (s->tag_valid) {
        double da = f->odo_a_m - s->tag_odo_a_m, db_ = f->odo_b_m - s->tag_odo_b_m;
        double dhi = dmax(da, db_), dlo = dmin(da, db_);
        l_m = RK_L_DOUBT_BASE_M + RK_L_DOUBT_FRAC * dmax(dhi, 0.0);
        pos_est = s->tag_pos_m + (da + db_) / 2.0;
        pos_max = s->tag_pos_m + dhi + l_m;
        pos_min = s->tag_pos_m + dlo - l_m;
        while (s->exp_tag < db->n_tag && pos_min > db->tag_pos[s->exp_tag] + RK_TAG_WINDOW_M) {
            if (s->tag_misses < COUNTER_CAP) {
                s->tag_misses++;
            }
            s->exp_tag++;
        }
    }
    dbg->l_m = l_m;
    dbg->tag_misses = s->tag_misses;
    double a_est = (v_est - s->v_hist[RK_A_EST_FRAMES - 1]) / ((double)RK_A_EST_FRAMES * RK_T_CYCLE_S);
    a_est = a_est < 0.0 ? 0.0 : (a_est > RK_A_EST_MAX ? RK_A_EST_MAX : a_est);
    dbg->a_est_mps2 = a_est;

    vote->v_est_mps = v_est;
    vote->pos_est_m = pos_est;
    vote->pos_max_m = pos_max;
    vote->pos_min_m = pos_min;
    vote->k_safe_used = k_used;

    /* ---- 8. STANDBY (or no position yet): EB ---- */
    if (s->mode == RK_MODE_STANDBY || !s->tag_valid) {
        uint32_t reasons = RK_R_STANDBY | s->eb_reasons | (s->gap ? RK_R_INPUT_INVALID : 0u);
        finish_vote_common(vote, RK_CMD_EB, RK_ST_INTS, (uint32_t)s->mode, reasons);
        shift_hist(s, v_est);
        return;
    }

    /* ---- 9. mode transitions that depend on position ---- */
    if (s->mode == RK_MODE_POST_TRIP && odo_mean - s->post_trip_odo_m >= RK_POSTTRIP_DIST_M) {
        s->mode = RK_MODE_FS;
    }
    if (s->mode == RK_MODE_ON_SIGHT) {
        int leave = 1;
        if (s->os_sig >= 0 && s->os_sig < db->n_sig) {
            leave = pos_min > db->sig_pos[s->os_sig] + 1000.0;
            int nx = s->os_sig + 1;
            if (nx < db->n_sig && pos_min > db->sig_pos[nx] && !is_red(aspect_of(db, f, nx))) {
                leave = 1;
            }
        }
        if (leave) {
            s->mode = RK_MODE_FS;
            s->os_sig = -1;
        }
    }
    int mode = s->mode;
    double ceiling = (mode == RK_MODE_POST_TRIP) ? RK_V_POSTTRIP : (mode == RK_MODE_ON_SIGHT ? RK_V_ONSIGHT : db->v_max_mps);

    /* ---- 10. first red or unknown signal ahead (the EOA), and OVERRIDE (N1) ---- */
    int eoa_sig = -1;
    for (int i = 0; i < db->n_sig; i++) {
        if (db->sig_pos[i] > pos_min && !(mode == RK_MODE_ON_SIGHT && i == s->os_sig) && is_red(aspect_of(db, f, i))) {
            eoa_sig = i;
            break;
        }
    }
    if (ovr_edge && standstill && mode == RK_MODE_FS && eoa_sig >= 0 && db->sig_pos[eoa_sig] - pos_est <= 200.0
        && db->sig_pos[eoa_sig] > pos_est) {
        s->mode = RK_MODE_ON_SIGHT;   /* skip that signal, 15 km/h ceiling */
        s->os_sig = eoa_sig;
        mode = RK_MODE_ON_SIGHT;
        ceiling = RK_V_ONSIGHT;
        eoa_sig = -1;
        for (int i = 0; i < db->n_sig; i++) {
            if (db->sig_pos[i] > pos_min && i != s->os_sig && is_red(aspect_of(db, f, i))) {
                eoa_sig = i;
                break;
            }
        }
    }

    /* ---- 11. TRIP: pos_min passed a RED or UNKNOWN signal in FS (section 9.7 step 5) ---- */
    int tripped = 0;
    if (!resynced) {
        for (int i = s->sig_cleared + 1; i < db->n_sig && db->sig_pos[i] < pos_min; i++) {
            if (db->sig_pos[i] >= s->tag_pos_m && mode == RK_MODE_FS && is_red(aspect_of(db, f, i))) {
                tripped = 1;
            }
            s->sig_cleared = i;
        }
    }
    if (tripped) {
        s->mode = RK_MODE_TRIP;
        mode = RK_MODE_TRIP;
        s->eb_reasons |= RK_R_TRIP;
        dbg->trip = 1;
    }

    /* ---- 12. ceiling supervision at MRSP_here (section 9.7 step 1) ---- */
    double mrsp_here = mrsp_over(db, f, pos_min - RK_TRAIN_LENGTH_M, pos_max, ceiling);
    int c_cmd = RK_CMD_NONE, c_st = RK_ST_NOS;
    if (v_est > mrsp_here + rk_dv_ebi(mrsp_here)) {
        c_cmd = RK_CMD_EB;
    } else if (v_est > mrsp_here + rk_dv_sbi(mrsp_here)) {
        c_cmd = RK_CMD_SB;
    }
    if (v_est > mrsp_here + rk_dv_warning(mrsp_here)) {
        c_st = RK_ST_WAS;
    } else if (v_est > mrsp_here) {
        c_st = RK_ST_OVS;
    }
    dbg->mrsp_here_mps = mrsp_here;
    dbg->ceiling_cmd = c_cmd;
    dbg->ceiling_status = c_st;

    /* ---- 13. target supervision (section 9.7 step 2) ---- */
    tgt_t tg[RK_ATP_MAX_TGT];
    int nt = 0;
    double margin = pos_max - pos_est;
    int input_bad = 0;
    if (eoa_sig >= 0) {
        tg[nt].tk = (eoa_sig == db->n_sig - 1) ? TK_END : TK_EOA;
        tg[nt].ck = RK_TARGET_EOA;
        tg[nt].sig_idx = eoa_sig;
        tg[nt].peer_id = 0;
        tg[nt].pos = db->sig_pos[eoa_sig];
        tg[nt].v_target = 0.0;
        nt++;
    }
    /* Same-direction peers ahead (N1, brief 9.6): SvL = rear - 20 m, EOA = SvL - 50 m. They come in the radio message, so they
     * are only as fresh as it is: when it times out the peers are dropped and RADIO_TIMEOUT (SB to standstill) applies. A peer
     * whose front is behind our pos_min is not ahead. Opposing peers (N3) are not used yet. */
    for (int p = 0; p < RK_MAX_PEER && radio_fresh; p++) {
        const rk_peer_t *pr = &f->peer[p];
        if (!pr->valid || pr->dir != 1 || !(pr->front_m > pos_min)) {
            continue;
        }
        tg[nt].tk = TK_PEER;
        tg[nt].ck = RK_TARGET_EOA;
        tg[nt].sig_idx = -1;
        tg[nt].peer_id = pr->id;
        tg[nt].pos = pr->rear_m - RK_PEER_MARGIN_M - RK_SVL_OFFSET;
        tg[nt].v_target = 0.0;
        nt++;
    }
    drop_t drops[RK_ATP_MAX_SPEED_TGT];
    int nd = find_drops(db, f, pos_min, pos_max, ceiling, drops);
    for (int i = 0; i < nd; i++) {
        tg[nt].tk = TK_SPEED;
        tg[nt].ck = RK_TARGET_SPEED;
        tg[nt].sig_idx = -1;
        tg[nt].peer_id = 0;
        tg[nt].pos = drops[i].pos;
        tg[nt].v_target = drops[i].v;
        nt++;
    }
    int spd_over_p = 0, spd_sbi = 0;
    int best = -1;
    int t_cmd = RK_CMD_NONE, t_st = RK_ST_NOS;
    uint32_t t_reasons_cmd = 0, t_reasons_st = 0;
    uint32_t eb_new = 0, sb_tgt_new = 0;
    for (int i = 0; i < nt; i++) {
        tgt_t *t = &tg[i];
        t->relevant = 0;
        t->status = RK_ST_NOS;
        t->cmd = RK_CMD_NONE;
        t->permitted = mrsp_here;
        t->ce = cache_get(s, db, t->ck, t->pos, t->v_target, k_used, f->k);
        if (t->ce == NULL) {
            input_bad = 1;
            continue;
        }
        if (t->ck == RK_TARGET_SPEED && !(pos_max < t->pos)) {
            continue;   /* the front end may already be past the drop: the ceiling handles it */
        }
        int r = rk_limits_m(&t->ce->t, v_est, a_est, margin, &t->lim);
        if (r < 0) {
            input_bad = 1;
            continue;
        }
        if (r == 0) {
            continue;   /* SPEED target not relevant: v_est <= V_target */
        }
        t->relevant = 1;
        uint32_t reason = t->ck == RK_TARGET_SPEED ? RK_R_TARGET_SPEED : (t->tk == TK_PEER ? RK_R_TARGET_PEER : RK_R_TARGET_EOA);
        if (pos_est >= t->lim.i) { t->status = RK_ST_INDS; }
        if (pos_est >= t->lim.p) { t->status = RK_ST_OVS; }
        if (pos_est >= t->lim.w) { t->status = RK_ST_WAS; }
        if (pos_est >= t->lim.sbi) { t->cmd = RK_CMD_SB; }
        if (pos_max >= t->lim.ebi) { t->cmd = RK_CMD_EB; }
        if (t->status > t_st) { t_st = t->status; }
        if (t->status > RK_ST_NOS) { t_reasons_st |= reason; }
        if (t->cmd > t_cmd) { t_cmd = t->cmd; }
        if (t->cmd != RK_CMD_NONE) { t_reasons_cmd |= reason; }
        if (t->cmd == RK_CMD_EB) {
            eb_new |= reason;
        } else if (t->cmd == RK_CMD_SB) {
            if (t->ck == RK_TARGET_SPEED) {
                spd_sbi = 1;
            } else {
                sb_tgt_new |= reason;
            }
        }
        if (t->ck == RK_TARGET_SPEED && pos_est >= t->lim.p) {
            spd_over_p = 1;
        }
        t->permitted = rk_permitted_speed_m(&t->ce->t, pos_est, margin, mrsp_here, a_est);
        /* the active target gives the lowest permitted speed; when several give the same (all far away, at the ceiling) the nearest one */
        if (best < 0 || t->permitted < tg[best].permitted || (t->permitted == tg[best].permitted && t->pos < tg[best].pos)) {
            best = i;
        }
    }
    dbg->n_targets = nt;
    dbg->tgt_cmd = t_cmd;
    dbg->tgt_status = t_st;

    /* ---- 14. latching and release (section 9.7 step 4) ---- */
    if (standstill) {
        s->sb_tgt_reasons = 0;                       /* EOA/PEER SB: held to standstill, then released automatically */
    }
    if (s->sb_ovs && v_est <= mrsp_here) {
        s->sb_ovs = 0;                               /* overspeed SB: released when v <= MRSP_here */
    }
    if (s->sb_spd && !spd_over_p) {
        s->sb_spd = 0;                               /* SPEED SB: released when pos_est < P, or the target is gone */
    }
    if (c_cmd == RK_CMD_EB) {
        s->eb_reasons |= RK_R_OVERSPEED;
    } else if (c_cmd == RK_CMD_SB) {
        s->sb_ovs = 1;
    }
    s->eb_reasons |= eb_new;
    s->sb_tgt_reasons |= sb_tgt_new;
    if (spd_sbi) {
        s->sb_spd = 1;
    }
    if (input_bad) {
        s->eb_reasons |= RK_R_INPUT_INVALID;
    }
    if (s->gap) {
        s->eb_reasons |= RK_R_INPUT_INVALID;         /* until the next resync */
    }
    if (mode == RK_MODE_FS || mode == RK_MODE_POST_TRIP || mode == RK_MODE_ON_SIGHT) {
        if (!radio_fresh) { s->sb_radio = 1; }
        if (s->tag_misses >= 2) { s->sb_tag = 1; }
        if (s->tacho_frames >= RK_TACHO_FRAMES) { s->sb_tacho = 1; }
    }

    /* ---- 15. commands, status and reasons ---- */
    uint32_t cmd = RK_CMD_NONE, reasons = 0;
    if (s->eb_reasons != 0) {
        cmd = RK_CMD_EB;
        reasons |= s->eb_reasons;
    }
    uint32_t sb_reasons = s->sb_tgt_reasons;
    if (s->sb_spd) { sb_reasons |= RK_R_TARGET_SPEED; }
    if (s->sb_ovs) { sb_reasons |= RK_R_OVERSPEED; }
    if (s->sb_radio) { sb_reasons |= RK_R_RADIO_TIMEOUT; }
    if (s->sb_tag) { sb_reasons |= RK_R_TAG_MISSED; }
    if (s->sb_tacho) { sb_reasons |= RK_R_TACHO_FAULT; }
    if (sb_reasons != 0) {
        if (cmd == RK_CMD_NONE) {
            cmd = RK_CMD_SB;
        }
        reasons |= sb_reasons;
    }
    uint32_t status = RK_ST_NOS;
    if (cmd != RK_CMD_NONE) {
        status = RK_ST_INTS;
    } else {
        status = (uint32_t)(c_st > t_st ? c_st : t_st);
    }
    if (c_st > RK_ST_NOS) { reasons |= RK_R_OVERSPEED; }
    reasons |= t_reasons_st | t_reasons_cmd;
    int standstill_now = s->still_frames >= RK_STANDSTILL_FRAMES;
    vote->release_req = (f->t_ns < s->release_until_ns && cmd == RK_CMD_NONE && standstill_now) ? 1u : 0u;
    finish_vote_common(vote, cmd, status, (uint32_t)s->mode, reasons);

    /* ---- 16. permitted speed and the active target ---- */
    int hold = (s->mode == RK_MODE_TRIP) || s->eb_reasons != 0 || s->sb_tgt_reasons != 0 || s->sb_radio || s->sb_tag || s->sb_tacho;
    double v_perm = mrsp_here;
    if (best >= 0) {
        v_perm = dmin(v_perm, tg[best].permitted);
    }
    vote->v_perm_mps = hold ? 0.0 : v_perm;
    if (best >= 0) {
        const tgt_t *t = &tg[best];
        vote->v_target_mps = t->v_target;
        vote->d_target_m = t->pos - pos_est;
        dbg->tgt_kind = t->tk;
        dbg->tgt_id = t->sig_idx >= 0 ? t->sig_idx + 1 : (t->tk == TK_PEER ? t->peer_id : 0);
        dbg->tgt_pos_m = t->pos;
        dbg->tgt_svl_m = t->ck == RK_TARGET_EOA ? t->pos + RK_SVL_OFFSET : t->pos;
        dbg->tgt_v_mps = t->v_target;
        dbg->lim_i_m = t->lim.i;
        dbg->lim_p_m = t->lim.p;
        dbg->lim_w_m = t->lim.w;
        dbg->lim_sbi_m = t->lim.sbi;
        dbg->lim_ebi_m = t->lim.ebi;
    }
    shift_hist(s, v_est);
}

/* ---- digest (section 9.9) ---- */

uint64_t rk_atp_digest(const rk_atp_state_t *s, const rk_vote_t *v)
{
    uint64_t h = RK_FNV_OFFSET;
    /* vote fields, fixed order; channel, digest and crc32 excluded */
    h = rk_fnv_u64(h, v->k);
    h = rk_fnv_u32(h, v->cmd);
    h = rk_fnv_u32(h, v->status);
    h = rk_fnv_u32(h, v->mode);
    h = rk_fnv_u32(h, v->reasons);
    h = rk_fnv_u32(h, v->release_req);
    h = rk_fnv_f64(h, v->v_est_mps);
    h = rk_fnv_f64(h, v->pos_est_m);
    h = rk_fnv_f64(h, v->pos_max_m);
    h = rk_fnv_f64(h, v->pos_min_m);
    h = rk_fnv_f64(h, v->v_perm_mps);
    h = rk_fnv_f64(h, v->v_target_mps);
    h = rk_fnv_f64(h, v->d_target_m);
    h = rk_fnv_f64(h, v->k_safe_used);
    /* every field of the state, in declaration order; the cache is derived data and is not hashed */
    h = rk_fnv_f64(h, s->tag_pos_m);
    h = rk_fnv_f64(h, s->tag_odo_a_m);
    h = rk_fnv_f64(h, s->tag_odo_b_m);
    h = rk_fnv_f64(h, s->post_trip_odo_m);
    for (int i = 0; i < RK_A_EST_FRAMES; i++) {
        h = rk_fnv_f64(h, s->v_hist[i]);
    }
    h = rk_fnv_u64(h, (uint64_t)s->last_t_ns);
    h = rk_fnv_u64(h, (uint64_t)s->release_until_ns);
    h = rk_fnv_u64(h, s->last_k);
    h = rk_fnv_u32(h, (uint32_t)s->mode);
    h = rk_fnv_u32(h, (uint32_t)s->gap);
    h = rk_fnv_u32(h, (uint32_t)s->tag_valid);
    h = rk_fnv_u32(h, s->tag_seq_seen);
    h = rk_fnv_u32(h, (uint32_t)s->tag_misses);
    h = rk_fnv_u32(h, (uint32_t)s->exp_tag);
    h = rk_fnv_u32(h, (uint32_t)s->still_frames);
    h = rk_fnv_u32(h, (uint32_t)s->tacho_frames);
    h = rk_fnv_u32(h, s->last_ack_seq);
    h = rk_fnv_u32(h, s->last_override_seq);
    h = rk_fnv_u32(h, (uint32_t)s->sig_cleared);
    h = rk_fnv_u32(h, (uint32_t)s->os_sig);
    h = rk_fnv_u32(h, s->eb_reasons);
    h = rk_fnv_u32(h, s->sb_tgt_reasons);
    h = rk_fnv_u32(h, (uint32_t)s->sb_spd);
    h = rk_fnv_u32(h, (uint32_t)s->sb_ovs);
    h = rk_fnv_u32(h, (uint32_t)s->sb_radio);
    h = rk_fnv_u32(h, (uint32_t)s->sb_tag);
    h = rk_fnv_u32(h, (uint32_t)s->sb_tacho);
    h = rk_fnv_u32(h, s->reserved);
    return h;
}

void rk_atp_seal_vote(rk_vote_t *v, uint32_t channel, uint64_t digest)
{
    v->channel = channel;
    v->digest = digest;
    v->crc32 = rk_vote_crc(v);
}
