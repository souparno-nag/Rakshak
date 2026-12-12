/* faultctl: test tool (brief sections 7.2, 15). Class: test, runs as root.
 *   init           create /rakshak_fault with everything clear (start_dev.sh does this first)
 *   kill <name>    SIGKILL the process whose pid is in /tmp/rakshak/run/<name>.pid; prints the frame number and time
 *   status         print braked's state, counters and event ring from /rakshak_brake_out
 * More commands (stall, corrupt, radio, sbfail, slip, tagskip) arrive with M5. */
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rk_log.h"
#include "rk_msgs.h"
#include "rk_shm.h"

static void usage(void)
{
    printf("usage: faultctl init | kill <name> | status | -h\n"
           "  init         create /rakshak_fault, all faults clear\n"
           "  kill <name>  SIGKILL the pid in /tmp/rakshak/run/<name>.pid (braked, inputd, atp-a, atp-b, simd, trackd, ...)\n"
           "  status       braked's state, counters and event ring\n");
}

static int cmd_init(void)
{
    rk_shm_t s;
    int e = rk_shm_create(&s, RK_SHM_FAULT, sizeof(rk_fault_shm_t));
    if (e != 0) {
        fprintf(stderr, "faultctl: cannot create %s: %s\n", RK_SHM_FAULT, strerror(e));
        return 1;
    }
    rk_fault_shm_t *f = s.p;
    rk_fault_t clear;
    memset(&clear, 0, sizeof clear);
    clear.tacho_a_scale = 1.0;
    rk_sl_writer_init(&f->sl);
    rk_sl_write(&f->sl, &f->d, &clear, sizeof clear);
    printf("faultctl: %s initialised (all clear)\n", RK_SHM_FAULT);
    return 0;
}

static uint64_t frames_latest(void)
{
    rk_shm_t s;
    if (rk_shm_open_ro(&s, RK_SHM_FRAMES, sizeof(rk_frames_shm_t), 0) != 0) {
        return 0;
    }
    return atomic_load_explicit(&((const rk_frames_shm_t *)s.p)->latest_k, memory_order_acquire);
}

static int cmd_kill(const char *name)
{
    char path[128];
    snprintf(path, sizeof path, RK_RUN_DIR "/%s.pid", name);
    FILE *f = fopen(path, "r");
    int pid = 0;
    if (f == NULL || fscanf(f, "%d", &pid) != 1 || pid <= 1) {
        fprintf(stderr, "faultctl: no pid in %s\n", path);
        if (f != NULL) {
            fclose(f);
        }
        return 1;
    }
    fclose(f);
    uint64_t k = frames_latest();
    int64_t t = rk_mono_ns();
    if (kill(pid, SIGKILL) == -1) {
        fprintf(stderr, "faultctl: kill %d: %s\n", pid, strerror(errno));
        return 1;
    }
    printf("faultctl: killed %s pid %d at latest_k=%llu mono=%.3f s\n", name, pid, (unsigned long long)k, (double)t / 1e9);
    return 0;
}

static int cmd_status(void)
{
    rk_shm_t s;
    int e = rk_shm_open_ro(&s, RK_SHM_BRAKE_OUT, sizeof(rk_brake_out_shm_t), 0);
    if (e != 0) {
        fprintf(stderr, "faultctl: %s: %s\n", RK_SHM_BRAKE_OUT, strerror(e));
        return 1;
    }
    const rk_brake_out_shm_t *b = s.p;
    rk_brake_out_t o;
    if (rk_sl_read(&b->sl, &b->d, &o, sizeof o) != 0) {
        fprintf(stderr, "faultctl: brake_out busy\n");
        return 1;
    }
    static const char *const rn[] = { "-", "INIT", "MISMATCH", "TIMEOUT", "CHANNEL_LOST", "INPUT_LOST", "BAD_VOTE" };
    static const char *const cn[] = { "NONE", "SB", "EB" };
    printf("braked: state=%s applied=%s reason=%s heartbeat=%llu last_eval_k=%llu latest_k=%llu\n", o.state == RK_BRK_RUN ? "RUN" : "EB_LATCHED",
           o.applied < 3 ? cn[o.applied] : "?", o.reason < 7 ? rn[o.reason] : "?", (unsigned long long)o.heartbeat, (unsigned long long)o.last_eval_k,
           (unsigned long long)frames_latest());
    printf("latches by reason:");
    for (int i = 1; i < 7; i++) {
        printf(" %s=%u", rn[i], o.cnt[i]);
    }
    printf("\nevents (oldest first):\n");
    uint32_t n = o.ev_head < RK_BRAKE_EVENTS ? o.ev_head : RK_BRAKE_EVENTS;
    for (uint32_t i = 0; i < n; i++) {
        const rk_brake_ev_t *ev = &o.ev[(o.ev_head - n + i) % RK_BRAKE_EVENTS];
        printf("  mono=%.3f s k=%llu reason=%s channel=%d\n", (double)ev->mono_ns / 1e9, (unsigned long long)ev->k, ev->reason < 7 ? rn[ev->reason] : "?",
               ev->channel < 2 ? (int)ev->channel : -1);
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2 || strcmp(argv[1], "-h") == 0) {
        usage();
        return argc < 2 ? 2 : 0;
    }
    if (strcmp(argv[1], "init") == 0) {
        return cmd_init();
    }
    if (strcmp(argv[1], "kill") == 0 && argc >= 3) {
        return cmd_kill(argv[2]);
    }
    if (strcmp(argv[1], "status") == 0) {
        return cmd_status();
    }
    fprintf(stderr, "faultctl: unknown command '%s'\n", argv[1]);
    usage();
    return 2;
}
