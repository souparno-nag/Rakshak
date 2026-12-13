/* Shared-memory and vote message formats (brief sections 8.1, 8.2, 10). Portable C11, no OS headers.
 * Rules: memset every struct to 0 before filling it, never hash padding, assert every size. */
#pragma once
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include "rk_crc32.h"
#include "rk_seqlock.h"

#define RK_MAGIC_FRAME 0x524B4652u   /* "RKFR" */
#define RK_MAGIC_VOTE  0x524B564Fu   /* "RKVO" */
#define RK_VERSION     1u
#define RK_RING        64
#define RK_MAX_SIG     8
#define RK_MAX_TSR     4
#define RK_MAX_PEER    2

enum { RK_ASPECT_UNKNOWN = 0, RK_ASPECT_RED, RK_ASPECT_YELLOW, RK_ASPECT_DYELLOW, RK_ASPECT_GREEN };
enum { RK_CMD_NONE = 0, RK_CMD_SB = 1, RK_CMD_EB = 2 };
enum { RK_ST_NOS = 0, RK_ST_INDS, RK_ST_OVS, RK_ST_WAS, RK_ST_INTS };
enum { RK_MODE_STANDBY = 0, RK_MODE_FS, RK_MODE_TRIP, RK_MODE_POST_TRIP, RK_MODE_ON_SIGHT };
enum { RK_BRK_EB_LATCHED = 0, RK_BRK_RUN = 1 };
enum { RK_BR_NONE = 0, RK_BR_INIT, RK_BR_MISMATCH, RK_BR_TIMEOUT, RK_BR_CHANNEL_LOST,
       RK_BR_INPUT_LOST, RK_BR_BAD_VOTE };

/* reason bits in rk_vote_t.reasons */
#define RK_R_STANDBY       (1u << 0)
#define RK_R_OVERSPEED     (1u << 1)
#define RK_R_TARGET_EOA    (1u << 2)
#define RK_R_TARGET_SPEED  (1u << 3)
#define RK_R_TARGET_PEER   (1u << 4)
#define RK_R_TRIP          (1u << 5)
#define RK_R_RADIO_TIMEOUT (1u << 6)
#define RK_R_TAG_MISSED    (1u << 7)
#define RK_R_TACHO_FAULT   (1u << 8)
#define RK_R_INPUT_INVALID (1u << 9)
#define RK_R_SOS           (1u << 10)

/* Shared-memory object names (appear under /dev/shmem). */
#define RK_SHM_WORLD     "/rakshak_world"
#define RK_SHM_RADIO     "/rakshak_radio"
#define RK_SHM_FRAMES    "/rakshak_frames"
#define RK_SHM_STATUS_A  "/rakshak_status_a"
#define RK_SHM_STATUS_B  "/rakshak_status_b"
#define RK_SHM_BRAKE_OUT "/rakshak_brake_out"
#define RK_SHM_DMI_CMD   "/rakshak_dmi_cmd"
#define RK_SHM_FAULT     "/rakshak_fault"
#define RK_SHM_ADVICE    "/rakshak_advice"

typedef struct { int32_t id; int32_t aspect; } rk_sig_t;   /* position comes from the onboard DB */
typedef struct { int32_t active; int32_t _pad; double start_m, end_m, v_mps; } rk_tsr_t;
typedef struct { int32_t id, valid, dir, sos; double front_m, rear_m, v_mps; } rk_peer_t; /* dir +1 = A->B */

typedef struct {
    uint32_t magic, version;
    uint64_t k;                         /* frame index, starts at 1 */
    int64_t  t_ns;                      /* logic time = k * 50 ms: the ONLY clock the ATP may use */
    int64_t  mono_ns;                   /* CLOCK_MONOTONIC at snapshot: logs only, ATP must not read it */
    double   v_a_mps, v_b_mps;          /* tacho speeds */
    double   odo_a_m, odo_b_m;          /* tacho odometers */
    uint32_t tag_seq;                   /* +1 per tag read, 0 = none yet */
    int32_t  tag_id;
    double   tag_odo_a_m, tag_odo_b_m;  /* odometer values at that tag read */
    uint32_t radio_seq;                 /* 0 = never received */
    int32_t  n_sig;
    int64_t  radio_rx_t_ns;             /* logic time when this radio_seq was first seen */
    rk_sig_t  sig[RK_MAX_SIG];
    rk_tsr_t  tsr[RK_MAX_TSR];
    rk_peer_t peer[RK_MAX_PEER];
    uint32_t ack_seq, sos_seq, override_seq;   /* cab button counters */
    uint32_t brake_state, brake_reason;        /* braked's state, for the resync rule (section 9.8) */
    uint32_t _pad0;
    double   k_safe_advice;             /* 0 = no advice */
    int64_t  advice_t_ns;               /* logic time when this advice was first seen */
    uint32_t crc32;                     /* CRC-32/IEEE over all bytes before this field */
    uint32_t _pad1;
} rk_frame_t;                           /* 424 bytes */
_Static_assert(sizeof(rk_frame_t) == 424, "rk_frame_t must be 424 bytes");

typedef struct {
    uint32_t magic, version;
    uint64_t k;
    uint32_t channel;                   /* 0 = A, 1 = B; NOT part of the digest */
    uint32_t cmd;                       /* RK_CMD_* */
    uint32_t status;                    /* RK_ST_* */
    uint32_t mode;                      /* RK_MODE_* */
    uint32_t reasons;                   /* RK_R_* bits */
    uint32_t release_req;               /* section 9.8 */
    double   v_est_mps, pos_est_m, pos_max_m, pos_min_m;
    double   v_perm_mps, v_target_mps, d_target_m, k_safe_used;
    uint64_t digest;                    /* FNV-1a 64, section 9.9 */
    uint32_t crc32;                     /* over all bytes before this field */
    uint32_t _pad;
} rk_vote_t;                            /* 120 bytes */
_Static_assert(sizeof(rk_vote_t) == 120, "rk_vote_t must be 120 bytes");

typedef struct {                        /* /rakshak_status_a|b (inside a seqlock) */
    int32_t   pid, chid;                /* inputd ConnectAttach()es here for frame pulses */
    rk_vote_t vote;                     /* last vote sent */
    double    mrsp_here_mps;
    int32_t   tgt_kind, tgt_id;         /* 0 none, 1 EOA (signal), 2 SPEED, 3 PEER, 4 END */
    double    tgt_pos_m, tgt_svl_m, tgt_v_mps;
    double    lim_i_m, lim_p_m, lim_w_m, lim_sbi_m, lim_ebi_m;  /* for the current speed */
    uint32_t  frames_done, votes_failed;
} rk_status_t;
_Static_assert(sizeof(rk_status_t) == 216, "rk_status_t size");

typedef struct {                        /* /rakshak_frames (no seqlock, see section 8.1) */
    _Atomic uint64_t latest_k;
    uint64_t _pad;
    rk_frame_t slot[RK_RING];
} rk_frames_shm_t;
_Static_assert(sizeof(rk_frames_shm_t) == 16 + 64 * 424, "rk_frames_shm_t size");

/* ---- internal objects (each is wrapped in a seqlock; see rk_*_shm_t below) ---- */

typedef struct {                        /* /rakshak_world, writer simd, 100 Hz */
    uint64_t sim_tick;                  /* 10 ms ticks since the run started */
    int64_t  sim_t_ns;
    int64_t  mono_ns;
    double   a_front_m, a_v_mps, a_acc_mps2;       /* truth for train A (display and logs; vital code never reads it) */
    double   a_sb_effort, a_eb_effort;             /* 0..1 */
    int32_t  a_notch, a_lockout, a_rak_cmd, a_eb_failsafe;
    int32_t  b_valid, b_dir;                       /* truth for train B (display) */
    double   b_front_m, b_rear_m, b_v_mps;
    double   v_a_mps, v_b_mps, odo_a_m, odo_b_m;   /* train A's tachos and odometers */
    uint32_t tag_seq;                              /* last tag event */
    int32_t  tag_id;
    double   tag_odo_a_m, tag_odo_b_m;
    uint32_t ack_seq, sos_seq, override_seq;       /* cab buttons */
    int32_t  scenario;
    int32_t  rain, slide, sb_fail, _pad;           /* rain flag; cumulative wheel-slide events (N2, from the plant); SB failure injected */
} rk_world_t;
_Static_assert(sizeof(rk_world_t) == 200, "rk_world_t size");

typedef struct {                        /* /rakshak_radio, writer trackd, 1 Hz */
    uint32_t seq;
    int32_t  n_sig;
    int64_t  t_ns;                      /* trackd's time of this message (logs) */
    rk_sig_t  sig[RK_MAX_SIG];
    rk_tsr_t  tsr[RK_MAX_TSR];
    rk_peer_t peer[RK_MAX_PEER];
    int32_t  sos, _pad;
} rk_radio_t;
_Static_assert(sizeof(rk_radio_t) == 296, "rk_radio_t size");

typedef struct {                        /* /rakshak_advice, writer advisord, 1 Hz */
    uint32_t seq, _pad;
    double   k_safe;                    /* what the channels get: 0.9 - 0.2 p (they clamp it to [0.5, 0.9] whatever it says) */
    int64_t  t_ns;                      /* the world's simulated time of this message */
    double   p_low_adh;                 /* the model's probability of low adhesion (display) */
} rk_advice_t;
_Static_assert(sizeof(rk_advice_t) == 32, "rk_advice_t size");

typedef struct {                        /* /rakshak_dmi_cmd, writer telemd, on change */
    uint32_t seq;
    int32_t  manual;                    /* 1: the DMI drives (MANUAL pilot) */
    int32_t  notch;                     /* 0..8 */
    int32_t  _pad;
    double   handle;                    /* service brake handle 0..1 */
    uint32_t ack_cnt, sos_cnt, override_cnt, _pad2;   /* button press counters */
} rk_dmi_cmd_t;
_Static_assert(sizeof(rk_dmi_cmd_t) == 40, "rk_dmi_cmd_t size");

typedef struct {                        /* /rakshak_fault, writer faultctl, on demand */
    uint32_t seq;
    int32_t  sb_fail;                   /* plant: SB effort is zero */
    int32_t  radio_off;                 /* trackd: stop radio messages */
    uint32_t tag_skip_mask;             /* simd: bit n set = tag id n is not read */
    double   tacho_a_scale;             /* simd: multiplies tacho A (0 or 1 = normal) */
    uint32_t corrupt_seq, corrupt_mask; /* atp hook: bit 0 = channel A, bit 1 = channel B */
    uint32_t ack_cnt;                   /* simd: ACK presses from scripts (faultctl ack), added to the cab counter like the DMI's */
    int32_t  _pad;
} rk_fault_t;
_Static_assert(sizeof(rk_fault_t) == 40, "rk_fault_t size");

typedef struct { uint64_t k; int64_t mono_ns; uint32_t reason, channel; } rk_brake_ev_t;
#define RK_BRAKE_EVENTS 16

typedef struct {                        /* /rakshak_brake_out, writer braked, 100 Hz */
    uint64_t heartbeat;                 /* +1 every braked tick (10 ms) */
    uint32_t state;                     /* RK_BRK_* */
    uint32_t reason;                    /* RK_BR_* of the last latch */
    uint32_t applied;                   /* RK_CMD_* */
    uint32_t agree_count;
    uint64_t last_eval_k;
    uint32_t cnt[8];                    /* latches by reason */
    rk_brake_ev_t ev[RK_BRAKE_EVENTS];
    uint32_t ev_head, _pad;
} rk_brake_out_t;
_Static_assert(sizeof(rk_brake_out_t) == 456, "rk_brake_out_t size");

/* Seqlock-wrapped objects as they sit in shared memory. */
typedef struct { rk_seqlock_t sl; rk_world_t d; }     rk_world_shm_t;
typedef struct { rk_seqlock_t sl; rk_radio_t d; }     rk_radio_shm_t;
typedef struct { rk_seqlock_t sl; rk_advice_t d; }    rk_advice_shm_t;
typedef struct { rk_seqlock_t sl; rk_dmi_cmd_t d; }   rk_dmi_cmd_shm_t;
typedef struct { rk_seqlock_t sl; rk_fault_t d; }     rk_fault_shm_t;
typedef struct { rk_seqlock_t sl; rk_brake_out_t d; } rk_brake_out_shm_t;
typedef struct { rk_seqlock_t sl; rk_status_t d; }    rk_status_shm_t;

/* CRC helpers: the CRC covers every byte before the crc32 field. */
static inline uint32_t rk_frame_crc(const rk_frame_t *f) { return rk_crc32(f, offsetof(rk_frame_t, crc32)); }
static inline uint32_t rk_vote_crc(const rk_vote_t *v)   { return rk_crc32(v, offsetof(rk_vote_t, crc32)); }
