/* libatp: one supervision channel's pure state machine (brief sections 9.5 to 9.9).
 * Portable C11: no OS calls, no I/O, no clocks (all time comes from frame->t_ns), no mutable globals.
 * rk_atp_step() is a pure function of (state, frame, trackdb): both channels run the same code on the same
 * frame and must produce bit-identical votes and digests.
 *
 * Memory: rk_atp_state_t is ~1.6 MB because it owns the braking-curve cache (up to 8 targets x 2 curves of
 * 12,001 doubles). Keep it static or heap-allocated at start-up, never on a stack. */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "curves.h"
#include "rk_msgs.h"
#include "rk_params.h"
#include "rk_trackdb.h"

#define RK_ATP_MAX_SPEED_TGT 5     /* nearest speed-decrease targets supervised */
#define RK_ATP_MAX_TGT       8     /* 1 EOA + 2 peers (stubbed for now) + 5 speed */
#define RK_ATP_CACHE         8

/* Derived data only: a cache of curves keyed by (kind, position, v_target, k_safe). Excluded from the digest because
 * it is a pure function of the hashed state and the frame; a cold or warm cache gives identical results. */
typedef struct {
    int              valid;
    rk_target_kind_t kind;
    double           pos, v_target, k_safe;
    uint64_t         stamp;      /* frame k of last use, for eviction */
    rk_target_t      t;
} rk_atp_cache_entry_t;

typedef struct { rk_atp_cache_entry_t e[RK_ATP_CACHE]; } rk_atp_cache_t;

/* Everything before `cache` is the channel's logic state and is hashed field by field (rk_atp_digest). There is no
 * padding: 8-byte fields first, then an even number of 4-byte fields. */
typedef struct {
    double   tag_pos_m, tag_odo_a_m, tag_odo_b_m;   /* last tag read: DB position and odometers then */
    double   post_trip_odo_m;                       /* mean odometer when POST_TRIP began */
    double   v_hist[RK_A_EST_FRAMES];               /* v_hist[0] = previous frame's v_est, [19] = 20 frames ago */
    int64_t  last_t_ns, release_until_ns;
    uint64_t last_k;
    int32_t  mode;                                  /* RK_MODE_* */
    int32_t  gap;                                   /* frames were lost: EB (INPUT_INVALID) until resync */
    int32_t  tag_valid;
    uint32_t tag_seq_seen;
    int32_t  tag_misses;                            /* consecutive missed tags */
    int32_t  exp_tag;                               /* index of the next tag expected ahead */
    int32_t  still_frames;                          /* consecutive standstill frames (capped) */
    int32_t  tacho_frames;                          /* consecutive tacho-mismatch frames (capped) */
    uint32_t last_ack_seq, last_override_seq;
    int32_t  sig_cleared;                           /* highest signal index already passed and dealt with */
    int32_t  os_sig;                                /* overridden signal while ON_SIGHT, else -1 */
    uint32_t eb_reasons;                            /* EB latch (non-zero = latched), RK_R_* bits */
    uint32_t sb_tgt_reasons;                        /* SB latch for EOA/PEER targets: held to standstill */
    int32_t  sb_spd;                                /* SB latch for SPEED targets */
    int32_t  sb_ovs;                                /* SB latch for ceiling overspeed */
    int32_t  sb_radio, sb_tag, sb_tacho;            /* fault SB latches: held to standstill, then released by ACK */
    uint32_t reserved;
    rk_atp_cache_t cache;                           /* NOT hashed */
} rk_atp_state_t;
_Static_assert(offsetof(rk_atp_state_t, cache) == 296, "rk_atp_state_t hashed part must be 296 bytes, no padding");

/* Everything a status display needs about the current cycle (fills rk_status_t in qnx/atp; also used by tests). */
typedef struct {
    double   mrsp_here_mps, a_est_mps2, l_m;
    int32_t  tgt_kind, tgt_id;              /* 0 none, 1 EOA (signal), 2 SPEED, 3 PEER, 4 END (S6) */
    double   tgt_pos_m, tgt_svl_m, tgt_v_mps;
    double   lim_i_m, lim_p_m, lim_w_m, lim_sbi_m, lim_ebi_m;   /* active target, for the current speed */
    int32_t  n_targets, standstill, radio_fresh, tag_misses;
    int32_t  ceiling_cmd, ceiling_status;
    int32_t  tgt_cmd, tgt_status;           /* worst over targets */
    int32_t  trip;                          /* set on the step that trips */
    int32_t  resynced;                      /* set on the step that resynced */
} rk_atp_dbg_t;

void rk_atp_init(rk_atp_state_t *s);

/* Rebuild the logic state from one frame (brief 9.8, resync): mode FS (STANDBY without tag or radio), all latches and
 * counters cleared, history filled with the current speed, tag bookkeeping from the frame. Keeps the curve cache. */
void rk_atp_state_from_frame(rk_atp_state_t *s, const rk_frame_t *f, const rk_trackdb_t *db);

/* One cycle. vote_out gets everything except channel, digest and crc32 (the caller sets those after any fault hook;
 * see rk_atp_seal_vote). dbg_out may be NULL. */
void rk_atp_step(rk_atp_state_t *s, const rk_frame_t *f, const rk_trackdb_t *db, rk_vote_t *vote_out, rk_atp_dbg_t *dbg_out);

/* FNV-1a 64 over the vote fields and then every field of the state, in a fixed order (brief 9.9). */
uint64_t rk_atp_digest(const rk_atp_state_t *s, const rk_vote_t *v);

/* vote.channel, vote.digest and vote.crc32. */
void rk_atp_seal_vote(rk_vote_t *v, uint32_t channel, uint64_t digest);
