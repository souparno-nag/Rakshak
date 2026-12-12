/* inputd: snapshots the inputs into frame k every 50 ms (brief sections 7.4, 8.1). Class: vital.
 * Reads /rakshak_world (required), /rakshak_radio, /rakshak_advice, /rakshak_brake_out (optional, retried each second).
 * Writes /rakshak_frames: ring of 64 frames, each with a CRC-32, then publishes latest_k with a release store.
 * After publishing frame k it sends RK_PULSE_FRAME to each channel (ConnectAttach to the pid/chid in the channel's status
 * object; re-attached when the pid changes after a restart). MsgSendPulse never blocks, so inputd never waits for a channel.
 * Blocking calls: MsgReceive on its own channel only (startup waits for /rakshak_world happen before the loop). */
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/neutrino.h>
#include "rk_log.h"
#include "rk_params.h"
#include "rk_msgs.h"
#include "rk_qnx.h"
#include "rk_shm.h"

static volatile sig_atomic_t g_stop;
static void on_signal(int sig) { (void)sig; g_stop = 1; }

static void usage(void)
{
    printf("usage: inputd [-T seconds] [-v] [-h]\n"
           "  -T secs  exit after this many seconds (default: run until SIGTERM)\n"
           "  -v       also log to stderr\n"
           "Builds frame k every 50 ms from /rakshak_world, /rakshak_radio, /rakshak_advice and /rakshak_brake_out.\n"
           "A restarted inputd continues from latest_k + 1. Frame pulses go to the channels that have published\n"
           "a status object; a missing channel is skipped and logged once per second.\n");
}

typedef struct {
    rk_shm_t radio, advice, brake, st_a, st_b;
    int have_radio, have_advice, have_brake, have_a, have_b;
} opt_t;

static void try_open(rk_shm_t *s, int *have, const char *name, size_t size)
{
    if (!*have && rk_shm_open_ro(s, name, size, 0) == 0) {
        *have = 1;
    }
}

/* A channel as we know it: where its status object says it lives, and our connection to it. */
typedef struct {
    int32_t pid, chid;     /* the pair we are attached to (or failed on) */
    int     coid;          /* -1: not attached */
    long    sent, failed;
} chan_t;

static void channel_update(chan_t *c, const char *label, const rk_shm_t *shm, int have)
{
    if (!have) {
        return;
    }
    rk_status_t st;
    const rk_status_shm_t *ss = shm->p;
    if (rk_sl_read(&ss->sl, &ss->d, &st, sizeof st) != 0 || st.pid <= 0 || st.chid <= 0) {
        return;
    }
    if (st.pid != c->pid || st.chid != c->chid) {   /* first sight, or the channel restarted */
        if (c->coid >= 0) {
            ConnectDetach(c->coid);
            c->coid = -1;
        }
        c->pid = st.pid;
        c->chid = st.chid;
        c->coid = ConnectAttach(0, st.pid, st.chid, _NTO_SIDE_CHANNEL, 0);
        if (c->coid == -1) {
            rk_log(RK_LOG_WARN, "channel %s: ConnectAttach to pid %d chid %d failed: %s", label, st.pid, st.chid, strerror(errno));
        } else {
            rk_log(RK_LOG_INFO, "channel %s: attached to pid %d chid %d", label, st.pid, st.chid);
        }
    }
}

static void channel_pulse(chan_t *c, const char *label, uint64_t k)
{
    if (c->coid < 0) {
        return;
    }
    if (MsgSendPulse(c->coid, RK_FRAME_PULSE_PRIO, RK_PULSE_FRAME, (int)(uint32_t)k) == -1) {   /* the channel died: stop until its pid changes */
        rk_log(RK_LOG_WARN, "channel %s: pulse k=%llu failed: %s", label, (unsigned long long)k, strerror(errno));
        c->failed++;
        ConnectDetach(c->coid);
        c->coid = -1;
    } else {
        c->sent++;
    }
}

int main(int argc, char **argv)
{
    double duration_s = -1.0;
    int verbose = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0) {
            usage();
            return 0;
        } else if (strcmp(argv[i], "-T") == 0 && i + 1 < argc) {
            duration_s = atof(argv[++i]);
        } else if (strcmp(argv[i], "-v") == 0) {
            verbose = 1;
        } else {
            fprintf(stderr, "inputd: unknown argument '%s'\n", argv[i]);
            usage();
            return 2;
        }
    }
    rk_log_init("inputd", verbose);

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    /* The frames object: created without truncation, so a restart continues from latest_k + 1. */
    rk_shm_t fshm;
    int e = rk_shm_create(&fshm, RK_SHM_FRAMES, sizeof(rk_frames_shm_t));
    if (e != 0) {
        rk_log(RK_LOG_ERR, "cannot create %s: %s", RK_SHM_FRAMES, strerror(e));
        return 1;
    }
    rk_frames_shm_t *frames = fshm.p;
    uint64_t k = atomic_load_explicit(&frames->latest_k, memory_order_acquire);
    rk_log(RK_LOG_INFO, "start: frames ring ready, continuing from k=%llu", (unsigned long long)k + 1);

    /* The world is required: wait for simd, politely (so signals still work). */
    rk_shm_t wshm_map;
    int announced = 0;
    while (!g_stop) {
        e = rk_shm_open_ro(&wshm_map, RK_SHM_WORLD, sizeof(rk_world_shm_t), 1000);
        if (e == 0) {
            break;
        }
        if (!announced) {
            rk_log(RK_LOG_INFO, "waiting for %s (simd not running yet)", RK_SHM_WORLD);
            announced = 1;
        }
    }
    if (g_stop) {
        rk_log_cleanup();
        return 0;
    }
    const rk_world_shm_t *world = wshm_map.p;

    FILE *csv = rk_csv_open("inputd.csv", "t_s,k,rate_hz,crc_ok,crc_bad,v_a_kmh,v_b_kmh,odo_a_m,odo_b_m,tag_seq,tag_id,world_stale,brake_state", 1);

    int chid = ChannelCreate(0);
    if (chid == -1) {
        rk_log(RK_LOG_ERR, "ChannelCreate: %s", strerror(errno));
        return 1;
    }
    timer_t timer;
    e = rk_pulse_timer(chid, RK_PULSE_TICK, RK_T_CYCLE_NS, &timer);
    if (e != 0) {
        rk_log(RK_LOG_ERR, "timer: %s", strerror(e));
        return 1;
    }

    opt_t opt;
    memset(&opt, 0, sizeof opt);
    chan_t ch[2] = { { 0, 0, -1, 0, 0 }, { 0, 0, -1, 0, 0 } };
    rk_world_t w;
    memset(&w, 0, sizeof w);
    int have_world = 0;
    uint32_t last_radio_seq = 0, last_advice_seq = 0;
    int64_t radio_rx_t_ns = 0, advice_t_ns = 0;
    rk_radio_t radio;
    rk_advice_t advice;
    memset(&radio, 0, sizeof radio);
    memset(&advice, 0, sizeof advice);
    uint32_t last_tag_seq = 0;

    long crc_ok = 0, crc_bad = 0, world_stale = 0;
    long win_frames = 0;
    int64_t win_start = rk_mono_ns(), t0 = win_start;
    uint32_t brake_state = RK_BRK_EB_LATCHED;
    uint32_t brake_reason = RK_BR_INIT;
    uint64_t frame_count = 0;

    while (!g_stop) {
        struct _pulse pulse;
        int rcvid = MsgReceive(chid, &pulse, sizeof pulse, NULL);
        if (rcvid == -1) {
            if (errno == EINTR) {
                continue;
            }
            rk_log(RK_LOG_ERR, "MsgReceive: %s", strerror(errno));
            break;
        }
        if (rcvid != 0 || pulse.code != RK_PULSE_TICK) {
            continue;
        }
        int64_t now = rk_mono_ns();
        if (frame_count % 20 == 0 || !opt.have_a || !opt.have_b) {   /* optional inputs: retry once a second (status objects every cycle until they exist) */
            try_open(&opt.radio, &opt.have_radio, RK_SHM_RADIO, sizeof(rk_radio_shm_t));
            try_open(&opt.advice, &opt.have_advice, RK_SHM_ADVICE, sizeof(rk_advice_shm_t));
            try_open(&opt.brake, &opt.have_brake, RK_SHM_BRAKE_OUT, sizeof(rk_brake_out_shm_t));
            try_open(&opt.st_a, &opt.have_a, RK_SHM_STATUS_A, sizeof(rk_status_shm_t));
            try_open(&opt.st_b, &opt.have_b, RK_SHM_STATUS_B, sizeof(rk_status_shm_t));
        }

        /* ---- snapshot the inputs ---- */
        rk_world_t wnew;
        if (rk_sl_read(&world->sl, &world->d, &wnew, sizeof wnew) == 0) {
            w = wnew;
            have_world = 1;
        } else {
            world_stale++;   /* keep the previous snapshot; frames then repeat the old values */
        }
        k++;
        int64_t t_ns = (int64_t)k * RK_T_CYCLE_NS;
        if (opt.have_radio) {
            rk_radio_t rn;
            const rk_radio_shm_t *rs = opt.radio.p;
            if (rk_sl_read(&rs->sl, &rs->d, &rn, sizeof rn) == 0) {
                radio = rn;
                if (radio.seq != last_radio_seq) {
                    last_radio_seq = radio.seq;
                    radio_rx_t_ns = t_ns;   /* logic time when this message was first seen */
                }
            }
        }
        if (opt.have_advice) {
            rk_advice_t an;
            const rk_advice_shm_t *as = opt.advice.p;
            if (rk_sl_read(&as->sl, &as->d, &an, sizeof an) == 0) {
                advice = an;
                if (advice.seq != last_advice_seq) {
                    last_advice_seq = advice.seq;
                    advice_t_ns = t_ns;
                }
            }
        }
        if (opt.have_brake) {
            rk_brake_out_t bo;
            const rk_brake_out_shm_t *bs = opt.brake.p;
            if (rk_sl_read(&bs->sl, &bs->d, &bo, sizeof bo) == 0) {
                brake_state = bo.state;
                brake_reason = bo.reason;
            }
        } else {
            brake_state = RK_BRK_EB_LATCHED;   /* braked is not running */
            brake_reason = RK_BR_INIT;
        }

        /* ---- build and publish frame k ---- */
        rk_frame_t f;
        memset(&f, 0, sizeof f);
        f.magic = RK_MAGIC_FRAME;
        f.version = RK_VERSION;
        f.k = k;
        f.t_ns = t_ns;
        f.mono_ns = now;
        if (have_world) {
            f.v_a_mps = w.v_a_mps;
            f.v_b_mps = w.v_b_mps;
            f.odo_a_m = w.odo_a_m;
            f.odo_b_m = w.odo_b_m;
            f.tag_seq = w.tag_seq;
            f.tag_id = w.tag_id;
            f.tag_odo_a_m = w.tag_odo_a_m;
            f.tag_odo_b_m = w.tag_odo_b_m;
            f.ack_seq = w.ack_seq;
            f.sos_seq = w.sos_seq;
            f.override_seq = w.override_seq;
        }
        f.radio_seq = radio.seq;
        f.n_sig = radio.n_sig;
        f.radio_rx_t_ns = radio.seq != 0 ? radio_rx_t_ns : 0;
        memcpy(f.sig, radio.sig, sizeof f.sig);
        memcpy(f.tsr, radio.tsr, sizeof f.tsr);
        memcpy(f.peer, radio.peer, sizeof f.peer);
        f.brake_state = brake_state;
        f.brake_reason = brake_reason;
        f.k_safe_advice = advice.seq != 0 ? advice.k_safe : 0.0;
        f.advice_t_ns = advice.seq != 0 ? advice_t_ns : 0;
        f.crc32 = rk_frame_crc(&f);
        memcpy(&frames->slot[k % RK_RING], &f, sizeof f);
        atomic_store_explicit(&frames->latest_k, k, memory_order_release);
        channel_update(&ch[0], "A", &opt.st_a, opt.have_a);   /* re-attach first if a channel restarted */
        channel_update(&ch[1], "B", &opt.st_b, opt.have_b);
        channel_pulse(&ch[0], "A", k);
        channel_pulse(&ch[1], "B", k);
        frame_count++;
        win_frames++;

        /* ---- self-check as a reader would: latest_k (acquire), copy the slot, check k and CRC ---- */
        uint64_t lk = atomic_load_explicit(&frames->latest_k, memory_order_acquire);
        rk_frame_t chk;
        memcpy(&chk, &frames->slot[lk % RK_RING], sizeof chk);
        if (chk.k == lk && chk.magic == RK_MAGIC_FRAME && chk.crc32 == rk_frame_crc(&chk)) {
            crc_ok++;
        } else {
            crc_bad++;
            rk_log(RK_LOG_ERR, "k=%llu: slot failed the reader check (k=%llu)", (unsigned long long)lk, (unsigned long long)chk.k);
        }

        if (f.tag_seq != last_tag_seq) {
            if (last_tag_seq != 0 || f.tag_seq > 1) {
                rk_log(RK_LOG_INFO, "k=%llu TAG read: tag_seq=%u id=%d odo_a=%.2f m odo_b=%.2f m", (unsigned long long)k,
                       (unsigned)f.tag_seq, f.tag_id, f.tag_odo_a_m, f.tag_odo_b_m);
            }
            last_tag_seq = f.tag_seq;
        }

        /* ---- once per second (frame time): log ---- */
        if (frame_count % 20 == 0) {
            double dt_s = (double)(now - win_start) / 1e9;
            double rate = dt_s > 0 ? (double)win_frames / dt_s : 0.0;
            rk_log(RK_LOG_INFO, "k=%llu rate=%.2f Hz crc_ok=%ld crc_bad=%ld v_a=%.2f v_b=%.2f km/h odo_a=%.1f m tag_seq=%u tag=%d brake=%s pulses A=%ld B=%ld",
                   (unsigned long long)k, rate, crc_ok, crc_bad, f.v_a_mps / RK_KMH, f.v_b_mps / RK_KMH, f.odo_a_m, (unsigned)f.tag_seq,
                   f.tag_id, brake_state == RK_BRK_RUN ? "RUN" : "EB_LATCHED", ch[0].sent, ch[1].sent);
            if (csv != NULL) {
                fprintf(csv, "%.2f,%llu,%.3f,%ld,%ld,%.3f,%.3f,%.2f,%.2f,%u,%d,%ld,%u\n", (double)(now - t0) / 1e9, (unsigned long long)k, rate,
                        crc_ok, crc_bad, f.v_a_mps / RK_KMH, f.v_b_mps / RK_KMH, f.odo_a_m, f.odo_b_m, (unsigned)f.tag_seq, f.tag_id,
                        world_stale, (unsigned)brake_state);
                fflush(csv);
            }
            win_start = now;
            win_frames = 0;
        }
        if (duration_s > 0 && (double)(now - t0) / 1e9 >= duration_s) {
            break;
        }
    }
    rk_log(RK_LOG_INFO, "stop: k=%llu frames=%llu crc_ok=%ld crc_bad=%ld world_stale=%ld", (unsigned long long)k,
           (unsigned long long)frame_count, crc_ok, crc_bad, world_stale);
    if (csv != NULL) {
        fclose(csv);
    }
    rk_log_cleanup();
    return crc_bad == 0 ? 0 : 1;
}
