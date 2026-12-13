/* Test world for libatp: builds sealed frames from a simple train model, with a mini braked, so test_atp can drive the
 * channel with synthetic frame sequences. Header only, host and VM. The train is either open loop (the test sets v)
 * or closed loop (the plant model from qnx/simd/plant.c reacts to the channel's commands). */
#pragma once
#include <math.h>
#include <string.h>
#include "atp.h"
#include "plant.h"
#include "rk_msgs.h"
#include "rk_params.h"
#include "rk_track_line1.h"

typedef struct {
    /* train truth */
    double x;                    /* front position, m */
    double v;                    /* speed, m/s (open loop: set by the test) */
    double odo_a, odo_b;         /* odometers, m */
    double bias_a, bias_b;       /* tacho scale factors (default as simd: +0.5% and -0.5%) */
    double va_override, vb_override;   /* >= 0: force a tacho reading (km/h-free, m/s) */
    int    closed_loop;          /* use the plant: commands slow the train */
    rk_plant_t plant;
    int    sb_fail;
    double f_adh;                /* closed loop: adhesion factor on the true brakes (init: 1, dry) */
    int    pilot_notch;          /* closed loop: the pilot's controls (default 0: coasting without resistance) */
    double pilot_handle;
    int    with_resistance;      /* closed loop: running resistance on (default off, as the brief's tables) */
    /* RFID */
    uint32_t tag_seq;
    int    tag_id;
    double tag_odo_a, tag_odo_b;
    uint32_t tag_skip_mask;
    /* radio */
    int    radio_on;
    uint32_t radio_seq;
    int64_t radio_rx_t_ns;
    int    aspect[RK_L1_N_SIG];  /* RK_ASPECT_* as the radio reports them */
    rk_tsr_t tsr[RK_MAX_TSR];
    rk_peer_t peer[RK_MAX_PEER]; /* as trackd's radio message carries them (N1, N3) */
    /* cab */
    uint32_t ack_seq, override_seq;
    /* braked (mini model of brake section 10.2 for one channel) */
    uint32_t brake_state, brake_reason;
    int    agree_count;
    int    braked_present;       /* 0: brake_state stays RUN whatever the votes say */
    int    applied;              /* command the plant sees */
    /* advice */
    double k_advice;
    int64_t advice_t_ns;
    /* counters */
    uint64_t k;
} tw_t;

static inline int64_t tw_t_ns(const tw_t *w) { return (int64_t)w->k * RK_T_CYCLE_NS; }

/* The train stands (or runs) at x, with the last tag read being tag_id some distance behind it. */
static inline void tw_init(tw_t *w, int tag_id, double x, double v_mps)
{
    memset(w, 0, sizeof *w);
    w->x = x;
    w->v = v_mps;
    w->bias_a = RK_TACHO_A_BIAS;
    w->bias_b = RK_TACHO_B_BIAS;
    w->va_override = w->vb_override = -1.0;
    double d = x - rk_l1_tag_pos[tag_id];
    w->tag_seq = 1;
    w->tag_id = tag_id;
    w->odo_a = d * w->bias_a;       /* what the odometers show now */
    w->odo_b = d * w->bias_b;
    w->tag_odo_a = 0.0;
    w->tag_odo_b = 0.0;
    w->radio_on = 1;
    w->radio_seq = 1;
    w->radio_rx_t_ns = 0;
    for (int i = 0; i < RK_L1_N_SIG; i++) {
        w->aspect[i] = RK_ASPECT_GREEN;
    }
    w->f_adh = 1.0;
    w->brake_state = RK_BRK_RUN;
    w->braked_present = 1;
    w->applied = RK_CMD_NONE;
    rk_plant_init(&w->plant, x);
    w->plant.v_mps = v_mps;
}

/* Build the next frame (k+1): advance the train by one 50 ms cycle first, then snapshot. */
static inline void tw_next_frame(tw_t *w, rk_frame_t *f)
{
    w->k++;
    if (w->k > 1) {   /* frame 1 is the state at init */
        double dt = RK_T_CYCLE_S;
        double x0 = w->x;
        if (w->closed_loop) {
            rk_plant_in_t in = { w->pilot_notch, w->pilot_handle, w->applied, w->f_adh, w->sb_fail, !w->with_resistance };
            for (int i = 0; i < 5; i++) {
                rk_plant_step(&w->plant, &in, RK_SIM_DT_S, rk_l1_grad, NULL);
            }
            w->x = w->plant.front_m;
            w->v = w->plant.v_mps;
        } else {
            w->x += w->v * dt;
        }
        double dx = w->x - x0;
        double vm = dt > 0 ? dx / dt : 0.0;
        w->odo_a += dx * w->bias_a;
        w->odo_b += dx * w->bias_b;
        (void)vm;
        for (int i = 0; i < RK_L1_N_TAG; i++) {
            if (rk_l1_tag_pos[i] > x0 && rk_l1_tag_pos[i] <= w->x && !(w->tag_skip_mask & (1u << i))) {
                w->tag_seq++;
                w->tag_id = i;
                w->tag_odo_a = w->odo_a;
                w->tag_odo_b = w->odo_b;
            }
        }
    }
    if (w->radio_on && (w->k % 20) == 1) {   /* trackd: 1 Hz */
        w->radio_seq++;
        w->radio_rx_t_ns = tw_t_ns(w);
    }
    memset(f, 0, sizeof *f);
    f->magic = RK_MAGIC_FRAME;
    f->version = RK_VERSION;
    f->k = w->k;
    f->t_ns = tw_t_ns(w);
    f->mono_ns = f->t_ns;
    f->v_a_mps = w->va_override >= 0.0 ? w->va_override : (w->v > 0.0 ? w->v * w->bias_a : 0.0);
    f->v_b_mps = w->vb_override >= 0.0 ? w->vb_override : (w->v > 0.0 ? w->v * w->bias_b : 0.0);
    f->odo_a_m = w->odo_a;
    f->odo_b_m = w->odo_b;
    f->tag_seq = w->tag_seq;
    f->tag_id = w->tag_id;
    f->tag_odo_a_m = w->tag_odo_a;
    f->tag_odo_b_m = w->tag_odo_b;
    f->radio_seq = w->radio_seq;
    f->radio_rx_t_ns = w->radio_rx_t_ns;
    f->n_sig = RK_L1_N_SIG;
    for (int i = 0; i < RK_L1_N_SIG; i++) {
        f->sig[i].id = i + 1;
        f->sig[i].aspect = w->aspect[i];
    }
    memcpy(f->tsr, w->tsr, sizeof f->tsr);
    memcpy(f->peer, w->peer, sizeof f->peer);
    f->ack_seq = w->ack_seq;
    f->override_seq = w->override_seq;
    f->brake_state = w->brake_state;
    f->brake_reason = w->brake_reason;
    f->k_safe_advice = w->k_advice;
    f->advice_t_ns = w->advice_t_ns;
    f->crc32 = rk_frame_crc(f);
}

/* After the channel voted: the mini braked decides what the plant applies next cycle. */
static inline void tw_apply_vote(tw_t *w, const rk_vote_t *v)
{
    if (!w->braked_present) {
        w->applied = (int)v->cmd;
        return;
    }
    if (w->brake_state == RK_BRK_EB_LATCHED) {
        w->applied = RK_CMD_EB;
        if (v->cmd == RK_CMD_NONE && v->release_req) {
            if (++w->agree_count >= 10) {
                w->brake_state = RK_BRK_RUN;
                w->brake_reason = RK_BR_NONE;
                w->agree_count = 0;
                w->applied = RK_CMD_NONE;
            }
        } else {
            w->agree_count = 0;
        }
    } else {
        w->applied = (int)v->cmd;
    }
}

/* One full cycle for one channel state. Returns the sealed vote. */
static inline void tw_cycle(tw_t *w, rk_atp_state_t *st, const rk_trackdb_t *db, rk_frame_t *f, rk_vote_t *v, rk_atp_dbg_t *dbg)
{
    tw_next_frame(w, f);
    rk_atp_step(st, f, db, v, dbg);
    rk_atp_seal_vote(v, 0, rk_atp_digest(st, v));
    tw_apply_vote(w, v);
}
