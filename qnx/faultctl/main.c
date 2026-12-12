/* faultctl: test tool (brief sections 7.2, 9.9, 15). Class: test, runs as root. It is the only writer of /rakshak_fault.
 *   init                       create /rakshak_fault with everything clear (start_dev.sh does this first)
 *   kill <name>                SIGKILL the pid in /tmp/rakshak/run/<name>.pid
 *   stall <name> <seconds>     SIGSTOP, wait, SIGCONT
 *   corrupt <a|b>              flip a bit of one channel's state (the fault hook in atp; the digests then differ)
 *   radio on|off               trackd stops or resumes its radio messages
 *   sbfail on|off              the plant's service brake stops working
 *   slip a <pct> <seconds>     tacho A reads pct percent high for that long (then back to normal)
 *   tagskip <first_id> <count> the plant does not read these tags (count 0 clears)
 *   ack                        one ACK press through the plant's cab counter (for scripts)
 *   status [-b]                braked's state, counters and event ring; -b: one machine-readable line
 *   trace <file> <label>       until SIGTERM: sample /rakshak_brake_out and the frame ring every millisecond and append a line to <file>
 *                              whenever one of them changes, about one line per frame (the evidence of the SLM-masked kills, see tools/summarize_runs.py):
 *                              label,mono_s,latest_k,frame_k,frame_crc_ok,ack_seq,frame_brake_state,state,applied,reason,heartbeat,
 *                              last_eval_k,agree_count,cnt_total,ev_head,hb_reset      (hb_reset: braked's heartbeat went down = a new braked)
 * Option -w (before the command) watches for the reaction of kill, stall and corrupt: braked latching, or the plant's
 * fail-safe EB when braked itself is dead. Every injection appends one line to /tmp/rakshak/logs/faults.csv:
 *   mono_s,k,fault,arg,detected,frames,reason,ticks
 * k = latest frame when injected; frames = 50 ms cycles until detected, the larger of the growth of latest_k and of braked's
 * 10 ms tick counter divided by 5 (latest_k stands still when inputd is the fault); ticks = braked ticks. Counts, not times. */
#include <errno.h>
#include <unistd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "rk_log.h"
#include "rk_msgs.h"
#include "rk_shm.h"

static const char *const k_reason[] = { "-", "INIT", "MISMATCH", "TIMEOUT", "CHANNEL_LOST", "INPUT_LOST", "BAD_VOTE" };
static const char *const k_cmd[] = { "NONE", "SB", "EB" };

static void usage(void)
{
    printf("usage: faultctl [-w] init | kill <name> | stall <name> <s> | corrupt <a|b> | radio on|off | sbfail on|off |\n"
           "                slip a <pct> <s> | tagskip <first_id> <count> | ack | status [-b] | trace <file> <label> | -h\n"
           "  trace <file> <label>   record braked's state and the frame sequence until SIGTERM (evidence for scripts)\n"
           "  names: braked inputd atp-a atp-b simd trackd telemd (pid in /tmp/rakshak/run/<name>.pid)\n"
           "  -w     wait for the reaction of kill, stall and corrupt and record how many frames it took\n"
           "Each injection appends a line to /tmp/rakshak/logs/faults.csv (frame k and monotonic time).\n");
}

static rk_shm_t g_fault_shm;
static int g_have_fault;

static int fault_open(void)
{
    if (g_have_fault) {
        return 0;
    }
    int e = rk_shm_create(&g_fault_shm, RK_SHM_FAULT, sizeof(rk_fault_shm_t));
    if (e != 0) {
        fprintf(stderr, "faultctl: cannot open %s: %s\n", RK_SHM_FAULT, strerror(e));
        return -1;
    }
    rk_sl_writer_init(&((rk_fault_shm_t *)g_fault_shm.p)->sl);
    g_have_fault = 1;
    return 0;
}

/* Read-modify-write under the seqlock; fn changes only the fields it means to. */
static int fault_update(void (*fn)(rk_fault_t *, const void *), const void *arg)
{
    if (fault_open() != 0) {
        return -1;
    }
    rk_fault_shm_t *f = g_fault_shm.p;
    rk_fault_t cur;
    if (rk_sl_read(&f->sl, &f->d, &cur, sizeof cur) != 0) {
        memset(&cur, 0, sizeof cur);
        cur.tacho_a_scale = 1.0;
    }
    fn(&cur, arg);
    cur.seq++;
    rk_sl_write(&f->sl, &f->d, &cur, sizeof cur);
    return 0;
}

static int cmd_init(void)
{
    if (fault_open() != 0) {
        return 1;
    }
    rk_fault_shm_t *f = g_fault_shm.p;
    rk_fault_t clear;
    memset(&clear, 0, sizeof clear);
    clear.tacho_a_scale = 1.0;
    rk_sl_write(&f->sl, &f->d, &clear, sizeof clear);
    printf("faultctl: %s initialised (all clear)\n", RK_SHM_FAULT);
    return 0;
}

static uint64_t frames_latest(void)
{
    static rk_shm_t s;
    static int have;
    if (!have) {
        if (rk_shm_open_ro(&s, RK_SHM_FRAMES, sizeof(rk_frames_shm_t), 0) != 0) {
            return 0;
        }
        have = 1;
    }
    return atomic_load_explicit(&((const rk_frames_shm_t *)s.p)->latest_k, memory_order_acquire);
}

static int brake_read(rk_brake_out_t *o)
{
    static rk_shm_t s;
    static int have;
    if (!have) {
        if (rk_shm_open_ro(&s, RK_SHM_BRAKE_OUT, sizeof(rk_brake_out_shm_t), 0) != 0) {
            return -1;
        }
        have = 1;
    }
    const rk_brake_out_shm_t *b = s.p;
    return rk_sl_read(&b->sl, &b->d, o, sizeof *o);
}

static int world_read(rk_world_t *t)
{
    static rk_shm_t s;
    static int have;
    if (!have) {
        if (rk_shm_open_ro(&s, RK_SHM_WORLD, sizeof(rk_world_shm_t), 0) != 0) {
            return -1;
        }
        have = 1;
    }
    const rk_world_shm_t *w = s.p;
    return rk_sl_read(&w->sl, &w->d, t, sizeof *t);
}

static int world_failsafe(void)
{
    rk_world_t t;
    return world_read(&t) == 0 && t.a_eb_failsafe;
}

/* ---- injection log ---- */

typedef struct { int64_t mono_ns; uint64_t k; uint64_t hb; } stamp_t;
static stamp_t stamp_now(void)
{
    stamp_t s = { rk_mono_ns(), frames_latest(), 0 };
    rk_brake_out_t o;
    if (brake_read(&o) == 0) {
        s.hb = o.heartbeat;
    }
    return s;
}

static void log_fault(const stamp_t *st, const char *fault, const char *arg, int detected, long frames, const char *reason, long ticks)
{
    FILE *f = rk_csv_open("faults.csv", "mono_s,k,fault,arg,detected,frames,reason,ticks", 0);
    if (f == NULL) {
        return;
    }
    if (detected < 0) {
        fprintf(f, "%.3f,%llu,%s,%s,,,,\n", (double)st->mono_ns / 1e9, (unsigned long long)st->k, fault, arg);
    } else {
        fprintf(f, "%.3f,%llu,%s,%s,%d,%ld,%s,%ld\n", (double)st->mono_ns / 1e9, (unsigned long long)st->k, fault, arg, detected, frames, reason, ticks);
    }
    fclose(f);
}

/* ---- watching the reaction ---- */

typedef struct { uint32_t head; uint32_t state; } base_t;

static base_t watch_base(void)
{
    base_t b = { 0, RK_BRK_RUN };
    rk_brake_out_t o;
    if (brake_read(&o) == 0) {
        b.head = o.ev_head;
        b.state = o.state;
    }
    return b;
}

/* Polls every millisecond until braked has latched (a new event with a latch reason) or the plant's fail-safe is on.
 * Returns 1 if detected, with the frame count and a reason name. */
static int watch_wait(const base_t *base, const stamp_t *st, double timeout_s, long *frames, const char **reason, long *ticks)
{
    int64_t end = rk_mono_ns() + (int64_t)(timeout_s * 1e9);
    struct timespec ms = { 0, 1000000L };
    while (rk_mono_ns() < end) {
        rk_brake_out_t o;
        if (brake_read(&o) == 0 && o.ev_head > base->head) {
            uint32_t n = o.ev_head - base->head;
            if (n > RK_BRAKE_EVENTS) {
                n = RK_BRAKE_EVENTS;
            }
            for (uint32_t i = 0; i < n; i++) {
                const rk_brake_ev_t *e = &o.ev[(o.ev_head - n + i) % RK_BRAKE_EVENTS];
                if (e->reason >= RK_BR_MISMATCH && e->reason < 7) {
                    *ticks = (long)o.heartbeat - (long)st->hb;
                    long fk = (long)e->k - (long)st->k;       /* the frame braked was on when it latched */
                    long ft = (*ticks + 2) / 5;               /* braked ticks as 50 ms cycles, rounded */
                    *frames = fk > ft ? fk : ft;
                    *reason = k_reason[e->reason];
                    return 1;
                }
            }
        }
        if (world_failsafe()) {
            *frames = (long)frames_latest() - (long)st->k;
            *ticks = 0;
            *reason = "PLANT_FAILSAFE";
            return 1;
        }
        nanosleep(&ms, NULL);
    }
    return 0;
}

static int pid_of(const char *name)
{
    char path[128];
    snprintf(path, sizeof path, RK_RUN_DIR "/%s.pid", name);
    FILE *f = fopen(path, "r");
    int pid = 0;
    if (f == NULL || fscanf(f, "%d", &pid) != 1 || pid <= 1) {
        fprintf(stderr, "faultctl: no pid in %s\n", path);
        pid = 0;
    }
    if (f != NULL) {
        fclose(f);
    }
    return pid;
}

static int g_watch;

static int cmd_kill(const char *name)
{
    int pid = pid_of(name);
    if (pid == 0) {
        return 1;
    }
    base_t base = watch_base();
    stamp_t st = stamp_now();
    if (kill(pid, SIGKILL) == -1) {
        fprintf(stderr, "faultctl: kill %d: %s\n", pid, strerror(errno));
        return 1;
    }
    printf("faultctl: killed %s pid %d at latest_k=%llu mono=%.3f s\n", name, pid, (unsigned long long)st.k, (double)st.mono_ns / 1e9);
    if (!g_watch) {
        log_fault(&st, "kill", name, -1, 0, "", 0);
        return 0;
    }
    long frames = 0, ticks = 0;
    const char *why = "";
    int d = base.state == RK_BRK_RUN && watch_wait(&base, &st, 1.0, &frames, &why, &ticks);
    printf("faultctl: %s", d ? "detected" : "NOT DETECTED");
    if (d) {
        printf(" by %s after %ld frame(s)", why, frames);
    }
    printf("\n");
    log_fault(&st, "kill", name, d, frames, d ? why : (base.state == RK_BRK_RUN ? "NONE" : "ALREADY_LATCHED"), ticks);
    return d ? 0 : 3;
}

static int cmd_stall(const char *name, double secs)
{
    int pid = pid_of(name);
    if (pid == 0 || !(secs > 0)) {
        return 1;
    }
    base_t base = watch_base();
    stamp_t st = stamp_now();
    if (kill(pid, SIGSTOP) == -1) {
        fprintf(stderr, "faultctl: SIGSTOP %d: %s\n", pid, strerror(errno));
        return 1;
    }
    printf("faultctl: stopped %s pid %d for %.1f s at latest_k=%llu mono=%.3f s\n", name, pid, secs, (unsigned long long)st.k,
           (double)st.mono_ns / 1e9);
    long frames = 0, ticks = 0;
    const char *why = "";
    int d = -1;
    int64_t t0 = rk_mono_ns();
    if (g_watch) {
        d = base.state == RK_BRK_RUN && watch_wait(&base, &st, secs, &frames, &why, &ticks);
    }
    int64_t left = (int64_t)(secs * 1e9) - (rk_mono_ns() - t0);
    if (left > 0) {
        struct timespec ts = { (time_t)(left / 1000000000LL), (long)(left % 1000000000LL) };
        while (nanosleep(&ts, &ts) == -1 && errno == EINTR) {
        }
    }
    if (kill(pid, SIGCONT) == -1) {
        fprintf(stderr, "faultctl: SIGCONT %d: %s\n", pid, strerror(errno));
    }
    char arg[64];
    snprintf(arg, sizeof arg, "%s %.1fs", name, secs);
    if (g_watch) {
        printf("faultctl: %s", d ? "detected" : "NOT DETECTED");
        if (d) {
            printf(" by %s after %ld frame(s)", why, frames);
        }
        printf("\n");
    }
    log_fault(&st, "stall", arg, d, frames, d > 0 ? why : (d == 0 ? (base.state == RK_BRK_RUN ? "NONE" : "ALREADY_LATCHED") : ""), ticks);
    return d == 0 ? 3 : 0;
}

static void set_corrupt(rk_fault_t *f, const void *arg)
{
    f->corrupt_mask = *(const unsigned *)arg;
    f->corrupt_seq++;
}

static int cmd_corrupt(const char *ch)
{
    unsigned mask = (ch[0] == 'a' || ch[0] == 'A') ? 1u : ((ch[0] == 'b' || ch[0] == 'B') ? 2u : 0u);
    if (mask == 0 || ch[1] != '\0') {
        fprintf(stderr, "faultctl: corrupt takes a or b\n");
        return 2;
    }
    base_t base = watch_base();
    stamp_t st = stamp_now();
    if (fault_update(set_corrupt, &mask) != 0) {
        return 1;
    }
    printf("faultctl: corrupt channel %c requested at latest_k=%llu mono=%.3f s\n", ch[0], (unsigned long long)st.k, (double)st.mono_ns / 1e9);
    if (!g_watch) {
        log_fault(&st, "corrupt", ch, -1, 0, "", 0);
        return 0;
    }
    long frames = 0, ticks = 0;
    const char *why = "";
    int d = base.state == RK_BRK_RUN && watch_wait(&base, &st, 1.0, &frames, &why, &ticks);
    printf("faultctl: %s", d ? "detected" : "NOT DETECTED");
    if (d) {
        printf(" by %s after %ld frame(s)", why, frames);
    }
    printf("\n");
    log_fault(&st, "corrupt", ch, d, frames, d ? why : (base.state == RK_BRK_RUN ? "NONE" : "ALREADY_LATCHED"), ticks);
    return d ? 0 : 3;
}

static void set_radio(rk_fault_t *f, const void *arg) { f->radio_off = *(const int *)arg; }
static void set_sbfail(rk_fault_t *f, const void *arg) { f->sb_fail = *(const int *)arg; }
static void set_scale(rk_fault_t *f, const void *arg) { f->tacho_a_scale = *(const double *)arg; }
static void set_tagskip(rk_fault_t *f, const void *arg) { f->tag_skip_mask = *(const unsigned *)arg; }
static void bump_ack(rk_fault_t *f, const void *arg) { (void)arg; f->ack_cnt++; }

static int parse_onoff(const char *s)
{
    return strcmp(s, "on") == 0 ? 1 : (strcmp(s, "off") == 0 ? 0 : -1);
}

static int cmd_switch(const char *what, const char *arg, void (*fn)(rk_fault_t *, const void *), int invert)
{
    int v = parse_onoff(arg);
    if (v < 0) {
        fprintf(stderr, "faultctl: %s takes on or off\n", what);
        return 2;
    }
    int field = invert ? !v : v;       /* "radio off" sets radio_off = 1 */
    stamp_t st = stamp_now();
    if (fault_update(fn, &field) != 0) {
        return 1;
    }
    printf("faultctl: %s %s at latest_k=%llu mono=%.3f s\n", what, arg, (unsigned long long)st.k, (double)st.mono_ns / 1e9);
    log_fault(&st, what, arg, -1, 0, "", 0);
    return 0;
}

static int cmd_slip(const char *which, double pct, double secs)
{
    if ((which[0] != 'a' && which[0] != 'A') || which[1] != '\0' || !(secs > 0) || !(pct > -100.0)) {
        fprintf(stderr, "faultctl: slip a <pct> <seconds>\n");
        return 2;
    }
    double scale = 1.0 + pct / 100.0;
    stamp_t st = stamp_now();
    if (fault_update(set_scale, &scale) != 0) {
        return 1;
    }
    printf("faultctl: tacho A %+.1f %% for %.1f s at latest_k=%llu mono=%.3f s\n", pct, secs, (unsigned long long)st.k, (double)st.mono_ns / 1e9);
    char arg[64];
    snprintf(arg, sizeof arg, "a %+.1f%% %.1fs", pct, secs);
    log_fault(&st, "slip", arg, -1, 0, "", 0);
    struct timespec ts = { (time_t)secs, (long)((secs - (double)(time_t)secs) * 1e9) };
    while (nanosleep(&ts, &ts) == -1 && errno == EINTR) {
    }
    double one = 1.0;
    fault_update(set_scale, &one);
    printf("faultctl: tacho A back to normal\n");
    return 0;
}

static int cmd_tagskip(int first, int count)
{
    if (first < 0 || count < 0 || first + count > 32) {
        fprintf(stderr, "faultctl: tagskip <first_id> <count>\n");
        return 2;
    }
    unsigned mask = 0;
    for (int i = first; i < first + count; i++) {
        mask |= 1u << i;
    }
    stamp_t st = stamp_now();
    if (fault_update(set_tagskip, &mask) != 0) {
        return 1;
    }
    printf("faultctl: tags %d..%d not read (mask 0x%x) at latest_k=%llu mono=%.3f s\n", first, first + count - 1, mask, (unsigned long long)st.k,
           (double)st.mono_ns / 1e9);
    char arg[48];
    snprintf(arg, sizeof arg, "%d x%d", first, count);
    log_fault(&st, "tagskip", arg, -1, 0, "", 0);
    return 0;
}

static int cmd_ack(void)
{
    stamp_t st = stamp_now();
    if (fault_update(bump_ack, NULL) != 0) {
        return 1;
    }
    printf("faultctl: ACK pressed at latest_k=%llu\n", (unsigned long long)st.k);
    log_fault(&st, "ack", "", -1, 0, "", 0);
    return 0;
}

static int cmd_status(int brief)
{
    rk_brake_out_t o;
    if (brake_read(&o) != 0) {
        fprintf(stderr, "faultctl: %s: not readable\n", RK_SHM_BRAKE_OUT);
        return 1;
    }
    uint32_t n = o.ev_head < RK_BRAKE_EVENTS ? o.ev_head : RK_BRAKE_EVENTS;
    uint64_t latch_k = 0;
    const char *latch_reason = "-";
    for (uint32_t i = 0; i < n; i++) {
        const rk_brake_ev_t *ev = &o.ev[(o.ev_head - n + i) % RK_BRAKE_EVENTS];
        if (ev->reason >= RK_BR_MISMATCH && ev->reason < 7) {
            latch_k = ev->k;
            latch_reason = k_reason[ev->reason];
        }
    }
    const char *state = o.state == RK_BRK_RUN ? "RUN" : "EB_LATCHED";
    const char *applied = o.applied < 3 ? k_cmd[o.applied] : "?";
    const char *reason = o.reason < 7 ? k_reason[o.reason] : "?";
    if (brief) {
        rk_world_t w;
        if (world_read(&w) != 0) {
            memset(&w, 0, sizeof w);
        }
        printf("state=%s applied=%s reason=%s latch_k=%llu latch_reason=%s latest_k=%llu failsafe=%d heartbeat=%llu sim_t=%.2f front=%.1f v_kmh=%.1f\n",
               state, applied, reason, (unsigned long long)latch_k, latch_reason, (unsigned long long)frames_latest(), w.a_eb_failsafe,
               (unsigned long long)o.heartbeat, (double)w.sim_t_ns / 1e9, w.a_front_m, w.a_v_mps * 3.6);
        return 0;
    }
    printf("braked: state=%s applied=%s reason=%s heartbeat=%llu last_eval_k=%llu latest_k=%llu\n", state, applied, reason,
           (unsigned long long)o.heartbeat, (unsigned long long)o.last_eval_k, (unsigned long long)frames_latest());
    printf("latches by reason:");
    for (int i = 1; i < 7; i++) {
        printf(" %s=%u", k_reason[i], o.cnt[i]);
    }
    printf("\nevents (oldest first):\n");
    for (uint32_t i = 0; i < n; i++) {
        const rk_brake_ev_t *ev = &o.ev[(o.ev_head - n + i) % RK_BRAKE_EVENTS];
        printf("  mono=%.3f s k=%llu reason=%s channel=%d\n", (double)ev->mono_ns / 1e9, (unsigned long long)ev->k,
               ev->reason < 7 ? k_reason[ev->reason] : "?", ev->channel < 2 ? (int)ev->channel : -1);
    }
    return 0;
}

/* ---- trace: what braked and the frame ring did, sampled every millisecond (counts and states, no time claims) ---- */

static volatile sig_atomic_t g_trace_stop;
static void trace_on_signal(int sig) { (void)sig; g_trace_stop = 1; }

static int cmd_trace(const char *file, const char *label)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = trace_on_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    int existed = access(file, F_OK) == 0;
    FILE *f = fopen(file, "a");
    if (f == NULL) {
        fprintf(stderr, "faultctl: cannot open %s: %s\n", file, strerror(errno));
        return 1;
    }
    if (!existed) {
        fprintf(f, "label,mono_s,latest_k,frame_k,frame_crc_ok,ack_seq,frame_brake_state,state,applied,reason,heartbeat,last_eval_k,agree_count,cnt_total,ev_head,hb_reset\n");
    }
    static rk_shm_t fs;
    int have_frames = 0;
    uint64_t prev_hb = 0;
    unsigned long long key[9] = { 0 }, last[9];
    int first = 1;
    struct timespec ms = { 0, 1000000 };
    while (!g_trace_stop) {
        rk_brake_out_t o;
        if (brake_read(&o) == 0) {
            if (!have_frames && rk_shm_open_ro(&fs, RK_SHM_FRAMES, sizeof(rk_frames_shm_t), 0) == 0) {
                have_frames = 1;
            }
            uint64_t lk = 0, fk = 0, ack = 0, fbs = 0;
            int crc_ok = 0;
            if (have_frames) {
                const rk_frames_shm_t *fr = fs.p;
                lk = atomic_load_explicit(&fr->latest_k, memory_order_acquire);
                if (lk != 0) {
                    rk_frame_t cp = fr->slot[lk % RK_RING];
                    fk = cp.k;
                    ack = cp.ack_seq;
                    fbs = cp.brake_state;
                    crc_ok = cp.magic == RK_MAGIC_FRAME && cp.k == lk && cp.crc32 == rk_frame_crc(&cp);
                }
            }
            uint32_t cnt_total = 0;
            for (int i = 0; i < 8; i++) {
                cnt_total += o.cnt[i];
            }
            int reset = o.heartbeat < prev_hb;
            prev_hb = o.heartbeat;
            key[0] = lk; key[1] = o.state; key[2] = o.applied; key[3] = o.reason; key[4] = 0;   /* last_eval_k and the heartbeat are logged but do not trigger a line: one line per frame */
            key[5] = cnt_total; key[6] = o.ev_head; key[7] = ack; key[8] = (unsigned long long)reset;
            if (first || memcmp(key, last, sizeof key) != 0 || reset) {
                fprintf(f, "%s,%.6f,%llu,%llu,%d,%llu,%llu,%u,%u,%u,%llu,%llu,%u,%u,%u,%d\n", label, (double)rk_mono_ns() / 1e9, (unsigned long long)lk,
                        (unsigned long long)fk, crc_ok, (unsigned long long)ack, (unsigned long long)fbs, o.state, o.applied, o.reason,
                        (unsigned long long)o.heartbeat, (unsigned long long)o.last_eval_k, o.agree_count, cnt_total, o.ev_head, reset);
                fflush(f);
                memcpy(last, key, sizeof key);
                first = 0;
            }
        }
        nanosleep(&ms, NULL);
    }
    fclose(f);
    return 0;
}

int main(int argc, char **argv)
{
    int a = 1;
    if (a < argc && strcmp(argv[a], "-w") == 0) {
        g_watch = 1;
        a++;
    }
    if (a >= argc || strcmp(argv[a], "-h") == 0) {
        usage();
        return a >= argc ? 2 : 0;
    }
    const char *c = argv[a];
    int n = argc - a - 1;
    char **v = argv + a + 1;
    if (strcmp(c, "init") == 0) {
        return cmd_init();
    }
    if (strcmp(c, "kill") == 0 && n == 1) {
        return cmd_kill(v[0]);
    }
    if (strcmp(c, "stall") == 0 && n == 2) {
        return cmd_stall(v[0], atof(v[1]));
    }
    if (strcmp(c, "corrupt") == 0 && n == 1) {
        return cmd_corrupt(v[0]);
    }
    if (strcmp(c, "radio") == 0 && n == 1) {
        return cmd_switch("radio", v[0], set_radio, 1);
    }
    if (strcmp(c, "sbfail") == 0 && n == 1) {
        return cmd_switch("sbfail", v[0], set_sbfail, 0);
    }
    if (strcmp(c, "slip") == 0 && n == 3) {
        return cmd_slip(v[0], atof(v[1]), atof(v[2]));
    }
    if (strcmp(c, "tagskip") == 0 && n == 2) {
        return cmd_tagskip(atoi(v[0]), atoi(v[1]));
    }
    if (strcmp(c, "ack") == 0 && n == 0) {
        return cmd_ack();
    }
    if (strcmp(c, "trace") == 0 && n == 2) {
        return cmd_trace(v[0], v[1]);
    }
    if (strcmp(c, "status") == 0 && n <= 1) {
        return cmd_status(n == 1 && strcmp(v[0], "-b") == 0);
    }
    fprintf(stderr, "faultctl: unknown or incomplete command '%s'\n", c);
    usage();
    return 2;
}
