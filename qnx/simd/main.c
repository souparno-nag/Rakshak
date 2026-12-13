/* simd: the plant (brief sections 7.2, 11): train A physics at 100 Hz on a timer pulse, tachos with seeded noise,
 * RFID tag events, cab button counters, pilot models. Class: simulation. Writes /rakshak_world (seqlock).
 * Reads (all optional, all non-blocking): /rakshak_brake_out, /rakshak_status_a, /rakshak_dmi_cmd, /rakshak_fault. */
#include <errno.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/neutrino.h>
#include "plant.h"
#include "pilot.h"
#include "rk_log.h"
#include "rk_msgs.h"
#include "rk_qnx.h"
#include "rk_scenarios.h"
#include "rk_shm.h"
#include "rk_track_line1.h"

static volatile sig_atomic_t g_stop;
static void on_signal(int sig) { (void)sig; g_stop = 1; }

static void usage(void)
{
    printf("usage: simd [-s scenario | -S file] [-T seconds] [--seed n] [-v] [--no-brake-interface] [-h]\n"
           "  -s name   scenario (default normal): ");
    for (int i = 0; i < rk_scenario_count(); i++) {
        printf("%s%s", i ? ", " : "", rk_scenario_get(i)->name);
    }
    printf("\n  -T secs   end the run after this many simulated seconds (default: the scenario's timeout)\n"
           "  -S seed   tacho noise seed (default: the scenario's)\n"
           "  -v        also log to stderr\n"
           "  --no-brake-interface\n"
           "            TEST ONLY: ignore /rakshak_brake_out (no Rakshak braking, no heartbeat check) so simd can run\n"
           "            before braked exists. Without it a missing or stale braked applies the emergency brake.\n");
}

/* xorshift64* PRNG and a Gaussian from two uniforms (Box-Muller): seeded, so runs repeat. */
static uint64_t g_rng;
static double rng_uniform(void)
{
    g_rng ^= g_rng >> 12;
    g_rng ^= g_rng << 25;
    g_rng ^= g_rng >> 27;
    uint64_t r = g_rng * 2685821657736338717ull;
    return ((double)(r >> 11) + 0.5) / 9007199254740992.0;   /* (0,1) */
}
static double rng_gauss(void)
{
    double u1 = rng_uniform(), u2 = rng_uniform();
    return sqrt(-2.0 * log(u1)) * cos(2.0 * M_PI * u2);
}

typedef struct {   /* optional inputs, opened lazily */
    rk_shm_t brake, status_a, dmi, fault;
    int have_brake, have_status, have_dmi, have_fault;
} inputs_t;

static void try_open(rk_shm_t *s, int *have, const char *name, size_t size)
{
    if (!*have && rk_shm_open_ro(s, name, size, 0) == 0) {
        *have = 1;
    }
}

int main(int argc, char **argv)
{
    const char *scen_name = "normal";
    const char *scen_file = NULL;
    double timeout_override = -1.0;
    long seed_override = -1;
    int verbose = 0, no_brake = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0) {
            usage();
            return 0;
        } else if (strcmp(argv[i], "-s") == 0 && i + 1 < argc) {
            scen_name = argv[++i];
        } else if (strcmp(argv[i], "-T") == 0 && i + 1 < argc) {
            timeout_override = atof(argv[++i]);
        } else if (strcmp(argv[i], "-S") == 0 && i + 1 < argc) {
            scen_file = argv[++i];
        } else if (strcmp(argv[i], "--seed") == 0 && i + 1 < argc) {
            seed_override = atol(argv[++i]);
        } else if (strcmp(argv[i], "-v") == 0) {
            verbose = 1;
        } else if (strcmp(argv[i], "--no-brake-interface") == 0) {
            no_brake = 1;
        } else {
            fprintf(stderr, "simd: unknown argument '%s'\n", argv[i]);
            usage();
            return 2;
        }
    }
    const rk_scenario_t *sc = scen_file != NULL ? rk_scenario_load(scen_file) : rk_scenario_find(scen_name);
    if (sc == NULL) {
        fprintf(stderr, "simd: unknown scenario '%s'\n", scen_file != NULL ? scen_file : scen_name);
        usage();
        return 2;
    }
    double timeout_s = timeout_override > 0 ? timeout_override : sc->timeout_s;
    g_rng = (uint64_t)(seed_override >= 0 ? (uint64_t)seed_override : sc->seed) * 0x9E3779B97F4A7C15ull + 0x1234567ull;
    if (g_rng == 0) {
        g_rng = 88172645463325252ull;
    }

    rk_log_init("simd", verbose);
    rk_log(RK_LOG_INFO, "start scenario=%s pilot=%d timeout=%.0fs%s", sc->name, (int)sc->pilot, timeout_s,
           no_brake ? " TEST ONLY: --no-brake-interface (Rakshak braking and heartbeat check disabled)" : "");
    if (no_brake) {
        rk_log(RK_LOG_WARN, "--no-brake-interface is set: this run has no protection");
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    rk_shm_t world_shm;
    int e = rk_shm_create(&world_shm, RK_SHM_WORLD, sizeof(rk_world_shm_t));
    if (e != 0) {
        rk_log(RK_LOG_ERR, "cannot create %s: %s", RK_SHM_WORLD, strerror(e));
        return 1;
    }
    rk_world_shm_t *wshm = world_shm.p;
    rk_sl_writer_init(&wshm->sl);

    FILE *csv = rk_csv_open("simd.csv", "t_s,front_m,v_kmh,notch,handle,rak_cmd,failsafe,sb_eff,eb_eff,v_a_kmh,v_b_kmh,odo_a_m,odo_b_m,tag_seq,v_target_kmh,slides", 1);

    int chid = ChannelCreate(0);
    if (chid == -1) {
        rk_log(RK_LOG_ERR, "ChannelCreate: %s", strerror(errno));
        return 1;
    }
    timer_t timer;
    e = rk_pulse_timer(chid, RK_PULSE_TICK, RK_SIM_DT_NS, &timer);
    if (e != 0) {
        rk_log(RK_LOG_ERR, "timer: %s", strerror(e));
        return 1;
    }

    /* ---- state ---- */
    rk_plant_t plant;
    rk_plant_init(&plant, rk_l1_tag_pos[sc->start_tag]);
    rk_world_t w;
    memset(&w, 0, sizeof w);
    w.scenario = rk_scenario_index(sc);
    w.rain = sc->rain;
    w.tag_seq = 1;                      /* the mission starts standing on a tag */
    w.tag_id = sc->start_tag;
    inputs_t in;
    memset(&in, 0, sizeof in);

    double eoa_m = rk_l1_sig_pos[RK_L1_N_SIG - 1];   /* first forced-danger (RED or UNKNOWN) signal ahead, else S6: what the pilot knows */
    int eoa_sig = RK_L1_N_SIG - 1;
    for (int i = 0; i < RK_L1_N_SIG; i++) {
        if (rk_l1_sig_pos[i] > plant.front_m && rk_forced_is_danger(sc->forced_aspect[i])) {
            eoa_m = rk_l1_sig_pos[i];
            eoa_sig = i;
            break;
        }
    }
    /* The run's final target: eoa_m, or with a train B standing ahead (N1) the peer EOA: B's rear - 20 m - 50 m (brief 9.6). */
    double final_m = eoa_m;
    char final_name[16];
    snprintf(final_name, sizeof final_name, "S%d", eoa_sig + 1);
    if (sc->b_present && sc->b_dir == 1 && sc->b_front_m - sc->b_len_m > plant.front_m) {
        final_m = sc->b_front_m - sc->b_len_m - RK_PEER_MARGIN_M - RK_SVL_OFFSET;
        snprintf(final_name, sizeof final_name, "peer B");
    }
    if (sc->b_present) {   /* train B (display, and trackd's radio peers): it stands (or moves at b_v_mps) */
        w.b_valid = 1;
        w.b_dir = sc->b_dir;
        w.b_front_m = sc->b_front_m;
        w.b_rear_m = sc->b_front_m - sc->b_len_m;
        w.b_v_mps = sc->b_v_mps;
    }
    int sig_red[RK_L1_N_SIG];            /* aspects simd knows: forced reds and UNKNOWNs, and S6 always red */
    for (int i = 0; i < RK_L1_N_SIG; i++) {
        sig_red[i] = rk_forced_is_danger(sc->forced_aspect[i]) || i == RK_L1_N_SIG - 1;
    }
    int pilot_overridden = 0;            /* AGGRESSIVE has pressed OVERRIDE (N1) */

    uint64_t tick = 0;
    uint64_t hb_prev = 0;
    int hb_stale_ticks = 0, hb_seen = 0;
    int rak_cmd = RK_CMD_NONE, failsafe = 0;
    uint32_t brake_state = RK_BRK_EB_LATCHED;
    uint64_t latch_total = 0;
    uint64_t status_k_prev = 0;
    int status_stale = 0;
    double v_perm_a = 0.0;
    int status_ok = 0, a_status = 0, a_mode = 0, a_cmd = 0;
    double standstill_s = 0.0, last_ack_s = -100.0;
    int ever_moved = 0;
    uint32_t dmi_ack_prev = 0, dmi_sos_prev = 0, dmi_ovr_prev = 0, fault_ack_prev = 0;
    int fault_ack_valid = 0;
    int dmi_prev_valid = 0;
    double max_v = 0.0;
    double first_i = -1, first_w = -1, first_sb = -1, first_eb = -1;
    int spads = 0;
    int sig_passed[RK_L1_N_SIG] = { 0 };
    double prev_front = plant.front_m;
    const char *end_reason = "signal";
    double v_target_kmh = 0.0;
    rk_pilot_out_t pout;
    memset(&pout, 0, sizeof pout);

    if (csv != NULL) {
        setvbuf(csv, NULL, _IOFBF, 1 << 14);
    }
    int64_t t_start_mono = rk_mono_ns();
    rk_log(RK_LOG_INFO, "running: front=%.1f m on tag %d, final target %s at %.0f m", plant.front_m, sc->start_tag, final_name, final_m);

    while (!g_stop) {
        struct _pulse pulse;
        int rcvid = MsgReceive(chid, &pulse, sizeof pulse, NULL);
        if (rcvid == -1) {
            if (errno == EINTR) {
                continue;
            }
            rk_log(RK_LOG_ERR, "MsgReceive: %s", strerror(errno));
            end_reason = "error";
            break;
        }
        if (rcvid != 0 || pulse.code != RK_PULSE_TICK) {
            continue;
        }
        tick++;
        double t_s = (double)tick * RK_SIM_DT_S;

        /* ---- 1. inputs (non-blocking; absent objects are retried every second) ---- */
        if ((tick % 100) == 1) {
            if (!no_brake) {
                try_open(&in.brake, &in.have_brake, RK_SHM_BRAKE_OUT, sizeof(rk_brake_out_shm_t));
            }
            try_open(&in.status_a, &in.have_status, RK_SHM_STATUS_A, sizeof(rk_status_shm_t));
            try_open(&in.dmi, &in.have_dmi, RK_SHM_DMI_CMD, sizeof(rk_dmi_cmd_shm_t));
            try_open(&in.fault, &in.have_fault, RK_SHM_FAULT, sizeof(rk_fault_shm_t));
        }
        /* Brake interface (section 10.3): a missing or stale braked means EB. */
        if (no_brake) {
            rak_cmd = RK_CMD_NONE;
            failsafe = 0;
        } else {
            rk_brake_out_t bo;
            int ok = in.have_brake && rk_sl_read(&((const rk_brake_out_shm_t *)in.brake.p)->sl, &((const rk_brake_out_shm_t *)in.brake.p)->d, &bo, sizeof bo) == 0;
            if (ok) {
                if (!hb_seen || bo.heartbeat != hb_prev) {
                    hb_stale_ticks = 0;
                } else {
                    hb_stale_ticks++;
                }
                hb_seen = 1;
                hb_prev = bo.heartbeat;
                brake_state = bo.state;
                rak_cmd = (int)bo.applied;
                if (bo.state == RK_BRK_EB_LATCHED) {
                    rak_cmd = RK_CMD_EB;
                }
                latch_total = 0;
                for (int i = 0; i < 8; i++) {
                    latch_total += bo.cnt[i];
                }
            } else {
                hb_stale_ticks++;
            }
            failsafe = !ok || hb_stale_ticks >= RK_BRAKED_HB_STALE_TICKS;
            if (failsafe) {
                rak_cmd = RK_CMD_EB;
                brake_state = RK_BRK_EB_LATCHED;
            }
        }
        /* Channel A status (pilot v_perm, auto-ACK conditions, first-intervention positions). */
        status_ok = 0;
        if (in.have_status) {
            rk_status_t st;
            const rk_status_shm_t *ss = in.status_a.p;
            if (rk_sl_read(&ss->sl, &ss->d, &st, sizeof st) == 0 && st.vote.magic == RK_MAGIC_VOTE) {
                if (st.vote.k != status_k_prev) {
                    status_k_prev = st.vote.k;
                    status_stale = 0;
                } else {
                    status_stale++;
                }
                status_ok = status_stale < 20;   /* k must advance within 200 ms */
                v_perm_a = st.vote.v_perm_mps;
                a_status = (int)st.vote.status;
                a_mode = (int)st.vote.mode;
                a_cmd = (int)st.vote.cmd;
            }
        }
        if (!status_ok) {
            a_status = RK_ST_NOS;
            a_cmd = RK_CMD_NONE;
            a_mode = RK_MODE_FS;
        }
        rk_dmi_cmd_t dmi;
        memset(&dmi, 0, sizeof dmi);
        int dmi_ok = 0;
        if (in.have_dmi) {
            const rk_dmi_cmd_shm_t *ds = in.dmi.p;
            dmi_ok = rk_sl_read(&ds->sl, &ds->d, &dmi, sizeof dmi) == 0;
        }
        rk_fault_t flt;
        memset(&flt, 0, sizeof flt);
        int fault_ok = 0;
        if (in.have_fault) {
            const rk_fault_shm_t *fs = in.fault.p;
            if (rk_sl_read(&fs->sl, &fs->d, &flt, sizeof flt) != 0) {
                memset(&flt, 0, sizeof flt);
            } else {
                fault_ok = 1;
            }
        }
        if (fault_ok) {   /* ACK presses from scripts (faultctl ack) take the same path as the DMI's */
            if (fault_ack_valid) {
                w.ack_seq += flt.ack_cnt - fault_ack_prev;
            }
            fault_ack_prev = flt.ack_cnt;
            fault_ack_valid = 1;
        }
        int sb_fail = flt.sb_fail || (sc->sb_fail_from_s >= 0.0 && t_s >= sc->sb_fail_from_s);

        /* ---- 2. cab buttons: DMI presses, then the autopilot's ACK rule ---- */
        if (dmi_ok) {
            if (dmi_prev_valid) {
                w.ack_seq += dmi.ack_cnt - dmi_ack_prev;
                w.sos_seq += dmi.sos_cnt - dmi_sos_prev;
                w.override_seq += dmi.override_cnt - dmi_ovr_prev;
            }
            dmi_ack_prev = dmi.ack_cnt;
            dmi_sos_prev = dmi.sos_cnt;
            dmi_ovr_prev = dmi.override_cnt;
            dmi_prev_valid = 1;
        }
        if (plant.v_mps == 0.0) {
            standstill_s += RK_SIM_DT_S;
        } else {
            standstill_s = 0.0;
        }
        rk_pilot_model_t model = sc->pilot;
        if (dmi_ok && dmi.manual) {
            model = RK_PILOT_MANUAL;
        }
        if (model != RK_PILOT_MANUAL && !no_brake) {
            int need_ack = brake_state == RK_BRK_EB_LATCHED || a_mode == RK_MODE_STANDBY || a_mode == RK_MODE_TRIP
                           || (status_ok && (a_cmd == RK_CMD_SB || a_cmd == RK_CMD_EB));
            if (need_ack && standstill_s >= 2.0 && t_s - last_ack_s >= 3.0) {
                w.ack_seq++;
                last_ack_s = t_s;
                rk_log(RK_LOG_INFO, "t=%.1f pilot presses ACK (standstill %.1f s, braked %s, mode %d, cmd A %d)", t_s, standstill_s,
                       brake_state == RK_BRK_EB_LATCHED ? "latched" : "run", a_mode, a_cmd);
            }
        }

        /* ---- 3. pilot ---- */
        rk_pilot_in_t pin = { model, plant.v_mps, plant.front_m, status_ok, v_perm_a, dmi.notch, dmi.handle, a_status, eoa_m, standstill_s, pilot_overridden };
        if (rk_pilot_wants_override(&pin)) {   /* AGGRESSIVE (N1): 5 s at the defective signal, then OVERRIDE, once */
            w.override_seq++;
            pilot_overridden = pin.overridden = 1;
            rk_log(RK_LOG_INFO, "t=%.1f pilot presses OVERRIDE (standstill %.1f s, %.1f m before the signal at %.0f m)", t_s, standstill_s,
                   eoa_m - plant.front_m, eoa_m);
        }
        rk_pilot_step(&pin, &pout);
        if (model != RK_PILOT_MANUAL && !no_brake && plant.v_mps == 0.0 && brake_state == RK_BRK_EB_LATCHED) {
            pout.notch = 0;   /* standing with the EB latched (mission start, recovery): the pilot waits with the throttle closed */
        }
        /* A driver who obeys does not open the throttle while Rakshak's command is still applied: the new permitted speed can reach the
         * pilot a tick before braked drops the command, and the plant would lock the traction out until the throttle is closed
         * (found on the VM in radio_loss: the pilot never closed it again). INATTENTIVE and OVERSPEED keep the throttle up on purpose. */
        if (rk_pilot_obeys(&pin) && rak_cmd != RK_CMD_NONE) {
            pout.notch = 0;
        }
        v_target_kmh = pout.v_target_mps / RK_KMH;

        /* ---- 4. plant ---- */
        rk_plant_in_t pi = { pout.notch, pout.handle, rak_cmd, sc->f_adh, sb_fail, 0 };
        rk_plant_step(&plant, &pi, RK_SIM_DT_S, rk_l1_grad, NULL);
        if (plant.v_mps > 0.0) {
            ever_moved = 1;
        }
        if (plant.v_mps > max_v) {
            max_v = plant.v_mps;
        }

        /* ---- 5. sensors ---- */
        double scale_a = (flt.tacho_a_scale > 0.0) ? flt.tacho_a_scale : 1.0;
        double v_a = 0.0, v_b = 0.0;
        if (plant.v_mps > 0.0) {   /* both read exactly 0 at standstill */
            v_a = plant.v_mps * RK_TACHO_A_BIAS * scale_a * (1.0 + RK_TACHO_NOISE_SIGMA * rng_gauss());
            v_b = plant.v_mps * RK_TACHO_B_BIAS * (1.0 + RK_TACHO_NOISE_SIGMA * rng_gauss());
            if (v_a < 0.0) { v_a = 0.0; }
            if (v_b < 0.0) { v_b = 0.0; }
        }
        w.v_a_mps = v_a;
        w.v_b_mps = v_b;
        w.odo_a_m += v_a * RK_SIM_DT_S;
        w.odo_b_m += v_b * RK_SIM_DT_S;
        for (int i = 0; i < RK_L1_N_TAG; i++) {   /* RFID: the front passed a tag within this step */
            if (rk_l1_tag_pos[i] > prev_front && rk_l1_tag_pos[i] <= plant.front_m && !(flt.tag_skip_mask & (1u << i))) {
                w.tag_seq++;
                w.tag_id = i;
                w.tag_odo_a_m = w.odo_a_m;
                w.tag_odo_b_m = w.odo_b_m;
                rk_log(RK_LOG_INFO, "t=%.2f tag %d read at %.0f m (tag_seq %u, odo A %.2f B %.2f)", t_s, i, rk_l1_tag_pos[i],
                       (unsigned)w.tag_seq, w.odo_a_m, w.odo_b_m);
            }
        }
        for (int i = 0; i < RK_L1_N_SIG; i++) {   /* the front passed a signal */
            if (rk_l1_sig_pos[i] > prev_front && rk_l1_sig_pos[i] <= plant.front_m && !sig_passed[i]) {
                sig_passed[i] = 1;
                if (sig_red[i] && status_ok && a_mode == RK_MODE_ON_SIGHT) {   /* OVERRIDE is the authority to pass (N1) */
                    rk_log(RK_LOG_INFO, "t=%.2f front passed %s (danger) under OVERRIDE (ON_SIGHT) at %.1f km/h: not a SPAD", t_s,
                           rk_l1_sig_name[i], plant.v_mps / RK_KMH);
                } else if (sig_red[i]) {
                    spads++;
                    rk_log(RK_LOG_WARN, "t=%.2f SPAD: front passed %s (RED or UNKNOWN) at %.0f m at %.1f km/h", t_s, rk_l1_sig_name[i],
                           rk_l1_sig_pos[i], plant.v_mps / RK_KMH);
                } else {
                    rk_log(RK_LOG_INFO, "t=%.2f front passed %s at %.1f km/h", t_s, rk_l1_sig_name[i], plant.v_mps / RK_KMH);
                }
            }
        }
        prev_front = plant.front_m;

        /* first intervention positions (from channel A's status and the applied command) */
        if (status_ok) {
            if (first_i < 0 && a_status == RK_ST_INDS) { first_i = plant.front_m; }
            if (first_w < 0 && a_status == RK_ST_WAS) { first_w = plant.front_m; }
        }
        if (first_sb < 0 && rak_cmd == RK_CMD_SB) { first_sb = plant.front_m; }
        if (first_eb < 0 && rak_cmd == RK_CMD_EB && !failsafe && ever_moved) { first_eb = plant.front_m; }

        /* ---- 6. publish ---- */
        w.sim_tick = tick;
        w.sim_t_ns = (int64_t)tick * RK_SIM_DT_NS;
        w.mono_ns = rk_mono_ns();
        w.a_front_m = plant.front_m;
        w.a_v_mps = plant.v_mps;
        w.a_acc_mps2 = plant.acc_mps2;
        w.a_sb_effort = plant.sb_eff;
        w.a_eb_effort = plant.eb_eff;
        w.a_notch = plant.notch;
        w.a_lockout = plant.lockout;
        w.a_rak_cmd = rak_cmd;
        w.a_eb_failsafe = failsafe;
        w.sb_fail = sb_fail;
        w.slide = (int32_t)plant.slide_events;
        rk_sl_write(&wshm->sl, &wshm->d, &w, sizeof w);

        if (csv != NULL && (tick % 10) == 0) {
            fprintf(csv, "%.2f,%.2f,%.2f,%d,%.2f,%d,%d,%.3f,%.3f,%.2f,%.2f,%.2f,%.2f,%u,%.1f,%u\n", t_s, plant.front_m, plant.v_mps / RK_KMH,
                    plant.notch, pout.handle, rak_cmd, failsafe, plant.sb_eff, plant.eb_eff, v_a / RK_KMH, v_b / RK_KMH, w.odo_a_m,
                    w.odo_b_m, (unsigned)w.tag_seq, v_target_kmh, (unsigned)plant.slide_events);
        }
        if ((tick % 1000) == 0) {
            rk_log(RK_LOG_INFO, "t=%.0f front=%.0f m v=%.1f km/h notch=%d handle=%.2f rak_cmd=%d%s", t_s, plant.front_m,
                   plant.v_mps / RK_KMH, plant.notch, pout.handle, rak_cmd, failsafe ? " (braked missing: fail-safe EB)" : "");
        }

        /* ---- 7. end of run ---- */
        if (t_s >= timeout_s) {
            end_reason = "timeout";
            break;
        }
        if (plant.front_m >= RK_L1_LENGTH_M) {
            end_reason = "end_of_line";
            break;
        }
        if (ever_moved && standstill_s > 10.0 && plant.front_m >= final_m - 300.0) {
            end_reason = "standstill_at_target";
            break;
        }
    }

    /* ---- summary (brief 11.5) ---- */
    double t_end = (double)tick * RK_SIM_DT_S;
    FILE *sum = rk_csv_open("summary.csv",
                            "scenario,end_reason,sim_time_s,stop_pos_m,eoa_m,margin_to_eoa_m,max_speed_kmh,first_I_m,first_W_m,first_SB_m,first_EB_m,spads,latches", 0);
    if (sum != NULL) {
        char fi[24] = "", fw[24] = "", fsb[24] = "", feb[24] = "";   /* empty when the event never happened */
        if (first_i >= 0) { snprintf(fi, sizeof fi, "%.1f", first_i); }
        if (first_w >= 0) { snprintf(fw, sizeof fw, "%.1f", first_w); }
        if (first_sb >= 0) { snprintf(fsb, sizeof fsb, "%.1f", first_sb); }
        if (first_eb >= 0) { snprintf(feb, sizeof feb, "%.1f", first_eb); }
        fprintf(sum, "%s,%s,%.1f,%.1f,%.0f,%.1f,%.1f,%s,%s,%s,%s,%d,%llu\n", sc->name, end_reason, t_end, plant.front_m, final_m,
                final_m - plant.front_m, max_v / RK_KMH, fi, fw, fsb, feb, spads, (unsigned long long)latch_total);
        fclose(sum);
    }
    rk_log(RK_LOG_INFO, "SUMMARY scenario=%s end=%s t=%.1fs stop_pos=%.1f m final_target=%s@%.0f m margin=%.1f m max_speed=%.1f km/h spads=%d latches=%llu wall=%.1fs",
           sc->name, end_reason, t_end, plant.front_m, final_name, final_m, final_m - plant.front_m, max_v / RK_KMH, spads,
           (unsigned long long)latch_total, (double)(rk_mono_ns() - t_start_mono) / 1e9);
    printf("simd summary: scenario=%s end=%s sim_time=%.1fs stop_pos=%.1f m (%s at %.0f m, margin %.1f m) max_speed=%.1f km/h spads=%d\n",
           sc->name, end_reason, t_end, plant.front_m, final_name, final_m, final_m - plant.front_m, max_v / RK_KMH, spads);
    if (csv != NULL) {
        fclose(csv);
    }
    rk_log_cleanup();
    return 0;
}
