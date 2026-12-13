/* atp -c A|B: one supervision channel (brief sections 7.4, 8.3, 9.8). Class: vital.
 * Creates its own channel and publishes pid/chid in /rakshak_status_a|b so inputd can ConnectAttach and send frame
 * pulses. Per pulse: copy the next frame from the ring (strictly in order), rk_atp_step, fault hook, seal, devctl VOTE to
 * braked, write the status object. If the devctl fails it reconnects every 100 ms and sends HELLO again.
 * Blocking calls: MsgReceive on its own channel, and the devctl to braked (vital to vital, client to a higher-priority
 * server). Everything else (shared memory) is non-blocking. */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/neutrino.h>
#include <unistd.h>
#include "atp.h"
#include "rk_log.h"
#include "rk_msgs.h"
#include "rk_params.h"
#include "rk_qnx.h"
#include "rk_shm.h"
#include "rk_track_line1.h"

static volatile sig_atomic_t g_stop;
static void on_signal(int sig) { (void)sig; g_stop = 1; }

static rk_atp_state_t g_state;   /* ~1.6 MB: static */

static void usage(void)
{
    printf("usage: atp -c A|B [-v] [-h]\n"
           "  -c A|B   channel: which status object to publish and which devctl channel id to claim\n"
           "  -v       also log to stderr\n"
           "One supervision channel. Reads frames from /rakshak_frames on pulses from inputd and votes to /dev/rakshak/brake.\n");
}

static int brake_connect(uint32_t chan)
{
    int fd = open("/dev/rakshak/brake", O_RDWR);
    if (fd == -1) {
        return -1;
    }
    int rc = devctl(fd, RK_DCMD_HELLO, &chan, sizeof chan, NULL);
    if (rc != EOK) {
        close(fd);
        return -1;
    }
    return fd;
}

int main(int argc, char **argv)
{
    int chan = -1, verbose = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0) {
            usage();
            return 0;
        } else if (strcmp(argv[i], "-c") == 0 && i + 1 < argc) {
            const char *c = argv[++i];
            chan = (strcmp(c, "A") == 0) ? 0 : (strcmp(c, "B") == 0 ? 1 : -1);
        } else if (strcmp(argv[i], "-v") == 0) {
            verbose = 1;
        } else {
            fprintf(stderr, "atp: unknown argument '%s'\n", argv[i]);
            usage();
            return 2;
        }
    }
    if (chan < 0) {
        fprintf(stderr, "atp: -c A or -c B is required\n");
        usage();
        return 2;
    }
    const char *name = chan == 0 ? "atp-a" : "atp-b";
    rk_log_init(name, verbose);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    const rk_trackdb_t *db = rk_l1_trackdb();
    rk_atp_init(&g_state);

    /* our channel and status object: pid/chid first, so inputd can attach before we have seen any frame */
    int chid = ChannelCreate(0);
    if (chid == -1) {
        rk_log(RK_LOG_ERR, "ChannelCreate: %s", strerror(errno));
        return 1;
    }
    rk_shm_t st_shm;
    int e = rk_shm_create(&st_shm, chan == 0 ? RK_SHM_STATUS_A : RK_SHM_STATUS_B, sizeof(rk_status_shm_t));
    if (e != 0) {
        rk_log(RK_LOG_ERR, "cannot create status object: %s", strerror(e));
        return 1;
    }
    rk_status_shm_t *stp = st_shm.p;
    rk_sl_writer_init(&stp->sl);
    rk_status_t status;
    memset(&status, 0, sizeof status);
    status.pid = (int32_t)getpid();
    status.chid = chid;
    rk_sl_write(&stp->sl, &stp->d, &status, sizeof status);

    FILE *csv = rk_csv_open(chan == 0 ? "atp-a.csv" : "atp-b.csv",
                            "k,t_s,mode,status,cmd,reasons,release_req,v_est_kmh,pos_est_m,pos_max_m,pos_min_m,v_perm_kmh,d_target_m,brake_state,digest,step_us,resync,k_safe", 1);
    if (csv != NULL) {
        setvbuf(csv, NULL, _IOFBF, 1 << 14);
    }

    int fd = brake_connect((uint32_t)chan);
    rk_log(RK_LOG_INFO, "start: channel %c pid %d chid %d, brake interface %s", chan == 0 ? 'A' : 'B', (int)getpid(), chid,
           fd >= 0 ? "connected" : "not yet available");
    int64_t last_try_ns = rk_mono_ns();

    rk_shm_t frames_shm, fault_shm;
    int have_frames = 0, have_fault = 0;
    uint32_t last_corrupt = 0;
    int corrupt_primed = 0;
    uint64_t next_k = 0;
    uint32_t frames_done = 0, votes_failed = 0;
    unsigned prev_status = 99, prev_cmd = 99, prev_mode = 99;
    uint32_t prev_reasons = 0xffffffffu;
    int64_t t_start = rk_mono_ns();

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
        if (rcvid != 0 || pulse.code != RK_PULSE_FRAME) {
            continue;
        }
        int64_t now = rk_mono_ns();
        if (!have_frames) {
            have_frames = rk_shm_open_ro(&frames_shm, RK_SHM_FRAMES, sizeof(rk_frames_shm_t), 0) == 0;
            if (!have_frames) {
                continue;
            }
        }
        const rk_frames_shm_t *ring = frames_shm.p;

        /* ---- the next frame, strictly in order (brief 9.8 catch-up rule) ---- */
        uint64_t latest = atomic_load_explicit(&ring->latest_k, memory_order_acquire);
        if (latest == 0) {
            continue;
        }
        if (next_k == 0) {
            next_k = latest;   /* first pulse after (re)start: join at the newest frame */
        }
        rk_frame_t f;
        memcpy(&f, &ring->slot[next_k % RK_RING], sizeof f);
        if (f.k != next_k) {   /* frame fell out of the ring: jump to the newest; libatp sees the k gap and holds the EB until resync */
            rk_log(RK_LOG_WARN, "frame %llu no longer in the ring (latest %llu): jumping", (unsigned long long)next_k, (unsigned long long)latest);
            next_k = latest;
            memcpy(&f, &ring->slot[next_k % RK_RING], sizeof f);
        }
        next_k = f.k + 1;

        /* ---- step, fault hook, seal ---- */
        int64_t t0 = rk_mono_ns();
        rk_vote_t vote;
        rk_atp_dbg_t dbg;
        rk_atp_step(&g_state, &f, db, &vote, &dbg);
#ifdef RAKSHAK_FAULT_HOOKS
        if (!have_fault && (frames_done % 20) == 0) {
            have_fault = rk_shm_open_ro(&fault_shm, RK_SHM_FAULT, sizeof(rk_fault_shm_t), 0) == 0;
        }
        if (have_fault) {
            rk_fault_t fl;
            const rk_fault_shm_t *fs = fault_shm.p;
            if (rk_sl_read(&fs->sl, &fs->d, &fl, sizeof fl) == 0) {
                if (corrupt_primed && fl.corrupt_seq != last_corrupt && (fl.corrupt_mask & (1u << chan))) {
                    uint64_t bits;   /* a single-event upset in this channel's RAM */
                    memcpy(&bits, &g_state.v_hist[0], sizeof bits);
                    bits ^= 1u;
                    memcpy(&g_state.v_hist[0], &bits, sizeof bits);
                    rk_log(RK_LOG_WARN, "fault hook: flipped the LSB of v_hist[0] at k=%llu", (unsigned long long)f.k);
                }
                last_corrupt = fl.corrupt_seq;
                corrupt_primed = 1;
            }
        }
#else
        (void)have_fault; (void)fault_shm; (void)last_corrupt; (void)corrupt_primed;
#endif
        rk_atp_seal_vote(&vote, (uint32_t)chan, rk_atp_digest(&g_state, &vote));
        int64_t step_us = (rk_mono_ns() - t0) / 1000;

        /* ---- vote ---- */
        if (fd < 0 && now - last_try_ns >= 100000000LL) {
            last_try_ns = now;
            fd = brake_connect((uint32_t)chan);
            if (fd >= 0) {
                rk_log(RK_LOG_INFO, "brake interface connected (HELLO sent)");
            }
        }
        if (fd >= 0) {
            int rc = devctl(fd, RK_DCMD_VOTE, &vote, sizeof vote, NULL);
            if (rc != EOK) {
                votes_failed++;
                rk_log(RK_LOG_WARN, "VOTE k=%llu failed: %s; reconnecting", (unsigned long long)vote.k, strerror(rc));
                close(fd);
                fd = -1;
                last_try_ns = now;
            }
        }
        frames_done++;

        /* ---- status object ---- */
        memset(&status, 0, sizeof status);
        status.pid = (int32_t)getpid();
        status.chid = chid;
        status.vote = vote;
        status.mrsp_here_mps = dbg.mrsp_here_mps;
        status.tgt_kind = dbg.tgt_kind;
        status.tgt_id = dbg.tgt_id;
        status.tgt_pos_m = dbg.tgt_pos_m;
        status.tgt_svl_m = dbg.tgt_svl_m;
        status.tgt_v_mps = dbg.tgt_v_mps;
        status.lim_i_m = dbg.lim_i_m;
        status.lim_p_m = dbg.lim_p_m;
        status.lim_w_m = dbg.lim_w_m;
        status.lim_sbi_m = dbg.lim_sbi_m;
        status.lim_ebi_m = dbg.lim_ebi_m;
        status.frames_done = frames_done;
        status.votes_failed = votes_failed;
        rk_sl_write(&stp->sl, &stp->d, &status, sizeof status);

        /* ---- logs: every change of mode, status, command or reasons, and a CSV row per frame ---- */
        if (vote.status != prev_status || vote.cmd != prev_cmd || vote.mode != prev_mode || vote.reasons != prev_reasons) {
            static const char *const st_name[] = { "NoS", "IndS", "OvS", "WaS", "IntS" };
            static const char *const cmd_name[] = { "NONE", "SB", "EB" };
            static const char *const mode_name[] = { "STANDBY", "FS", "TRIP", "POST_TRIP", "ON_SIGHT" };
            rk_log(RK_LOG_INFO, "k=%llu mode=%s status=%s cmd=%s reasons=0x%x pos_est=%.1f v=%.1f km/h v_perm=%.1f km/h d_target=%.0f%s",
                   (unsigned long long)vote.k, vote.mode < 5 ? mode_name[vote.mode] : "?", vote.status < 5 ? st_name[vote.status] : "?",
                   vote.cmd < 3 ? cmd_name[vote.cmd] : "?", vote.reasons, vote.pos_est_m, vote.v_est_mps / RK_KMH, vote.v_perm_mps / RK_KMH,
                   vote.d_target_m, dbg.resynced ? " (resync)" : "");
            prev_status = vote.status;
            prev_cmd = vote.cmd;
            prev_mode = vote.mode;
            prev_reasons = vote.reasons;
        }
        if (csv != NULL) {
            fprintf(csv, "%llu,%.2f,%u,%u,%u,0x%x,%u,%.2f,%.1f,%.1f,%.1f,%.2f,%.1f,%u,%016llx,%lld,%d,%.3f\n", (unsigned long long)vote.k,
                    (double)(now - t_start) / 1e9, vote.mode, vote.status, vote.cmd, vote.reasons, vote.release_req, vote.v_est_mps / RK_KMH,
                    vote.pos_est_m, vote.pos_max_m, vote.pos_min_m, vote.v_perm_mps / RK_KMH, vote.d_target_m, f.brake_state,
                    (unsigned long long)vote.digest, (long long)step_us, dbg.resynced, vote.k_safe_used);
            if ((frames_done % 20) == 0) {
                fflush(csv);
            }
        }
    }
    rk_log(RK_LOG_INFO, "stop: frames=%u votes_failed=%u", frames_done, votes_failed);
    if (csv != NULL) {
        fclose(csv);
    }
    if (fd >= 0) {
        close(fd);
    }
    rk_log_cleanup();
    return 0;
}
