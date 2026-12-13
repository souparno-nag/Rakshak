/* advisord: the adhesion advisor (brief 4.2 N2, 7.2, 19 N2 extra). Class: non-vital, priority 8 RR, CPU 0, uid 1002.
 *
 * Once a second of simulated time it reads /rakshak_world (rain flag, train A's position, wheel-slide events, brake efforts), computes
 * the features and the logistic model of tools/train_advisor.py (qnx/advisord/advisor.h, coeffs.h) and publishes
 * k = 0.9 - 0.2 p in /rakshak_advice with a sequence number. inputd copies it into the frames; libatp clamps it to [0.5, 0.9], so the
 * advisor can only make braking more cautious. Nothing waits on this process: if it dies the advice goes stale after 5 s and the
 * channels use 0.9 (brief 7.5). SLM starts it again. It never sends a message to anyone and never blocks on anything but its own timer.
 * The model is a small learned model trained on synthetic data (brief 6, rule 10). */
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/neutrino.h>
#include "advisor.h"
#include "rk_log.h"
#include "rk_msgs.h"
#include "rk_params.h"
#include "rk_qnx.h"
#include "rk_shm.h"

static volatile sig_atomic_t g_stop;
static void on_signal(int sig) { (void)sig; g_stop = 1; }

static void usage(void)
{
    printf("usage: advisord [-v] [-h]\n"
           "  -v   also log to stderr\n"
           "Reads /rakshak_world, publishes /rakshak_advice (k = 0.9 - 0.2 p) once per simulated second.\n");
}

int main(int argc, char **argv)
{
    int verbose = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0) {
            usage();
            return 0;
        } else if (strcmp(argv[i], "-v") == 0) {
            verbose = 1;
        } else {
            fprintf(stderr, "advisord: unknown argument '%s'\n", argv[i]);
            usage();
            return 2;
        }
    }
    rk_log_init("advisord", verbose);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    rk_log(RK_LOG_INFO, "start: model w = {%.3f, %.3f, %.3f}, b = %.3f (tools/train_advisor.py, synthetic data)", RK_ADV_W[0], RK_ADV_W[1], RK_ADV_W[2], RK_ADV_B);

    rk_shm_t ashm;
    int e = rk_shm_create(&ashm, RK_SHM_ADVICE, sizeof(rk_advice_shm_t));
    if (e != 0) {
        rk_log(RK_LOG_ERR, "cannot create %s: %s", RK_SHM_ADVICE, strerror(e));
        return 1;
    }
    rk_advice_shm_t *advice = ashm.p;
    rk_sl_writer_init(&advice->sl);
    uint32_t seq = advice->d.seq;   /* a restarted advisord goes on counting: inputd sees every message as new */
    FILE *csv = rk_csv_open("advisord.csv", "sim_t_s,seq,rain,pos_m,slide_events,sb_eff,eb_eff,rain_x,slides_per_km,demand,p,k", 1);

    rk_shm_t wshm;
    int announced = 0;
    while (!g_stop) {
        e = rk_shm_open_ro(&wshm, RK_SHM_WORLD, sizeof(rk_world_shm_t), 1000);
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
    const rk_world_shm_t *world = wshm.p;

    int chid = ChannelCreate(0);
    timer_t timer;
    if (chid == -1 || (e = rk_pulse_timer(chid, RK_PULSE_TICK, 100000000LL, &timer)) != 0) {
        rk_log(RK_LOG_ERR, "timer or channel: %s", strerror(chid == -1 ? errno : e));
        return 1;
    }

    rk_adv_t adv;
    rk_adv_init(&adv);
    double next_s = 0.0;
    while (!g_stop) {
        struct _pulse pulse;
        int rcvid = MsgReceive(chid, &pulse, sizeof pulse, NULL);
        if (rcvid == -1) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (rcvid != 0 || pulse.code != RK_PULSE_TICK) {
            continue;
        }
        rk_world_t w;
        if (rk_sl_read(&world->sl, &world->d, &w, sizeof w) != 0) {
            continue;
        }
        double t_s = (double)w.sim_t_ns / 1e9;
        if (t_s < next_s) {
            continue;
        }
        next_s = (double)(long)t_s + 1.0;   /* 1 Hz of simulated time */
        rk_adv_in_t in = { w.rain != 0, w.a_front_m, (uint32_t)w.slide, w.a_sb_effort, w.a_eb_effort, w.a_v_mps };
        rk_adv_out_t out;
        rk_adv_step(&adv, &in, &out);
        rk_advice_t m;
        memset(&m, 0, sizeof m);
        m.seq = ++seq;
        m.k_safe = out.k;
        m.t_ns = w.sim_t_ns;
        m.p_low_adh = out.p;
        rk_sl_write(&advice->sl, &advice->d, &m, sizeof m);
        if (csv != NULL) {
            fprintf(csv, "%.1f,%u,%d,%.1f,%u,%.3f,%.3f,%.0f,%.3f,%.3f,%.4f,%.4f\n", t_s, (unsigned)m.seq, w.rain, w.a_front_m, (unsigned)w.slide, w.a_sb_effort,
                    w.a_eb_effort, out.x[0], out.x[1], out.x[2], out.p, out.k);
            fflush(csv);
        }
        if (((long)t_s % 10) == 0) {
            rk_log(RK_LOG_INFO, "t=%.0f rain=%d slides/km=%.2f demand=%.2f p=%.3f k=%.3f", t_s, w.rain, out.x[1], out.x[2], out.p, out.k);
        }
    }
    rk_log(RK_LOG_INFO, "stop: %u advice messages", (unsigned)seq);
    if (csv != NULL) {
        fclose(csv);
    }
    rk_log_cleanup();
    return 0;
}
