/* trackd: wayside simulation (brief sections 7.2, 11.1). Class: simulation. Computes the automatic signal aspects
 * (S6 back to S1; a forced aspect from the scenario wins; otherwise RED if train B occupies the block ahead, else it
 * follows the next signal) and publishes a radio message at 1 Hz of simulated time in /rakshak_radio. The scenario's
 * radio-off window and /rakshak_fault.radio_off stop the messages (the sequence number then stops too). */
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/neutrino.h>
#include "rk_log.h"
#include "rk_msgs.h"
#include "rk_params.h"
#include "rk_qnx.h"
#include "rk_scenarios.h"
#include "rk_shm.h"
#include "rk_track_line1.h"

static volatile sig_atomic_t g_stop;
static void on_signal(int sig) { (void)sig; g_stop = 1; }

static void usage(void)
{
    printf("usage: trackd [-s scenario | -S file] [-v] [-h]\n"
           "  -s name   scenario (forced aspects, radio-off window), default normal\n"
           "  -S file   read the scenario name from the first line of this file\n"
           "  -v        also log to stderr\n"
           "Publishes /rakshak_radio once per simulated second, driven by the simulation time in /rakshak_world.\n");
}

/* Aspects from S6 back to S1 (brief 11.1). occupied[i]: train B is in the block from signal i to signal i+1. */
static void compute_aspects(const rk_scenario_t *sc, const int occupied[RK_L1_N_SIG], int asp[RK_L1_N_SIG])
{
    asp[RK_L1_N_SIG - 1] = RK_ASPECT_RED;   /* the end of the line is always RED */
    for (int i = RK_L1_N_SIG - 2; i >= 0; i--) {
        if (sc->forced_aspect[i] != 0) {
            asp[i] = rk_forced_aspect(sc->forced_aspect[i]);   /* RK_FORCE_UNKNOWN is a defective signal: aspect UNKNOWN (counts as danger) */
        } else if (occupied[i]) {
            asp[i] = RK_ASPECT_RED;
        } else if (asp[i + 1] == RK_ASPECT_RED || asp[i + 1] == RK_ASPECT_UNKNOWN) {
            asp[i] = RK_ASPECT_YELLOW;
        } else if (asp[i + 1] == RK_ASPECT_YELLOW) {
            asp[i] = RK_ASPECT_DYELLOW;
        } else {
            asp[i] = RK_ASPECT_GREEN;
        }
    }
}

int main(int argc, char **argv)
{
    const char *scen_name = "normal", *scen_file = NULL;
    int verbose = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0) {
            usage();
            return 0;
        } else if (strcmp(argv[i], "-s") == 0 && i + 1 < argc) {
            scen_name = argv[++i];
        } else if (strcmp(argv[i], "-S") == 0 && i + 1 < argc) {
            scen_file = argv[++i];
        } else if (strcmp(argv[i], "-v") == 0) {
            verbose = 1;
        } else {
            fprintf(stderr, "trackd: unknown argument '%s'\n", argv[i]);
            usage();
            return 2;
        }
    }
    const rk_scenario_t *sc = scen_file != NULL ? rk_scenario_load(scen_file) : rk_scenario_find(scen_name);
    if (sc == NULL) {
        fprintf(stderr, "trackd: unknown scenario '%s'\n", scen_file != NULL ? scen_file : scen_name);
        usage();
        return 2;
    }
    rk_log_init("trackd", verbose);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    rk_log(RK_LOG_INFO, "start scenario=%s", sc->name);

    rk_shm_t rshm;
    int e = rk_shm_create(&rshm, RK_SHM_RADIO, sizeof(rk_radio_shm_t));
    if (e != 0) {
        rk_log(RK_LOG_ERR, "cannot create %s: %s", RK_SHM_RADIO, strerror(e));
        return 1;
    }
    rk_radio_shm_t *radio = rshm.p;
    rk_sl_writer_init(&radio->sl);
    FILE *csv = rk_csv_open("trackd.csv", "sim_t_s,radio_seq,S1,S2,S3,S4,S5,S6,radio_off,B_rear_m,B_front_m", 1);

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
    rk_shm_t fshm;
    int have_fault = 0;

    int chid = ChannelCreate(0);
    timer_t timer;
    if (chid == -1 || (e = rk_pulse_timer(chid, RK_PULSE_TICK, 100000000LL, &timer)) != 0) {
        rk_log(RK_LOG_ERR, "timer or channel: %s", strerror(chid == -1 ? errno : e));
        return 1;
    }

    uint32_t seq = 0;
    double next_pub_s = 0.0;
    int last_off = 0;
    int asp_prev[RK_L1_N_SIG] = { 0 };
    int peer_logged = 0;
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
        if (!have_fault) {
            have_fault = rk_shm_open_ro(&fshm, RK_SHM_FAULT, sizeof(rk_fault_shm_t), 0) == 0;
        }
        int fault_off = 0;
        if (have_fault) {
            rk_fault_t fl;
            const rk_fault_shm_t *fs = fshm.p;
            if (rk_sl_read(&fs->sl, &fs->d, &fl, sizeof fl) == 0) {
                fault_off = fl.radio_off;
            }
        }
        int off = fault_off || (sc->radio_off_from_s >= 0.0 && t_s >= sc->radio_off_from_s && t_s < sc->radio_off_to_s);
        if (off != last_off) {
            rk_log(RK_LOG_INFO, "t=%.1f radio %s", t_s, off ? "OFF" : "ON");
            last_off = off;
        }
        if (off || t_s < next_pub_s) {
            continue;
        }
        next_pub_s = (double)(long)t_s + 1.0;   /* 1 Hz of simulated time */
        int occupied[RK_L1_N_SIG] = { 0 };
        if (w.b_valid) {
            for (int i = 0; i < RK_L1_N_SIG; i++) {
                double from = rk_l1_sig_pos[i], to = (i + 1 < RK_L1_N_SIG) ? rk_l1_sig_pos[i + 1] : RK_L1_LENGTH_M;
                occupied[i] = w.b_front_m > from && w.b_rear_m < to;
            }
        }
        int asp[RK_L1_N_SIG];
        compute_aspects(sc, occupied, asp);
        rk_radio_t r;
        memset(&r, 0, sizeof r);
        r.seq = ++seq;
        r.t_ns = w.sim_t_ns;
        r.n_sig = RK_L1_N_SIG;
        for (int i = 0; i < RK_L1_N_SIG; i++) {
            r.sig[i].id = i + 1;
            r.sig[i].aspect = asp[i];
        }
        if (w.b_valid) {   /* train B is equipped: it is in the radio message as a peer (N1, N3); train ids: A is 1, B is 2 */
            r.peer[0].id = 2;
            r.peer[0].valid = 1;
            r.peer[0].dir = w.b_dir;
            r.peer[0].front_m = w.b_front_m;
            r.peer[0].rear_m = w.b_rear_m;
            r.peer[0].v_mps = w.b_v_mps;
            if (!peer_logged) {
                rk_log(RK_LOG_INFO, "t=%.1f peer B in the radio message: rear %.0f m, front %.0f m, dir %+d, %.1f km/h", t_s, w.b_rear_m, w.b_front_m,
                       w.b_dir, w.b_v_mps / RK_KMH);
                peer_logged = 1;
            }
        }
        rk_sl_write(&radio->sl, &radio->d, &r, sizeof r);
        if (memcmp(asp, asp_prev, sizeof asp) != 0) {
            rk_log(RK_LOG_INFO, "t=%.1f aspects S1..S6 = %d %d %d %d %d %d (0 UNKNOWN, 1 RED, 2 YELLOW, 3 DYELLOW, 4 GREEN)", t_s, asp[0], asp[1], asp[2], asp[3],
                   asp[4], asp[5]);
            memcpy(asp_prev, asp, sizeof asp);
        }
        if (csv != NULL) {
            fprintf(csv, "%.1f,%u,%d,%d,%d,%d,%d,%d,%d,%.1f,%.1f\n", t_s, (unsigned)r.seq, asp[0], asp[1], asp[2], asp[3], asp[4], asp[5], off,
                    w.b_valid ? w.b_rear_m : -1.0, w.b_valid ? w.b_front_m : -1.0);
            fflush(csv);
        }
    }
    rk_log(RK_LOG_INFO, "stop: %u radio messages", (unsigned)seq);
    if (csv != NULL) {
        fclose(csv);
    }
    rk_log_cleanup();
    return 0;
}
