/* telemd: telemetry for the DMI (brief sections 7.2, 8.4). Class: non-vital, priority 10 RR, CPU 0, uid 1002.
 *
 * A single-threaded TCP server (port 7400 by default, NDJSON). On connect it sends one "hello" line (track, train,
 * parameters, enum names, scenario, recent events). Then, 20 times a second, it reads the shared-memory objects of the
 * other processes (read-only, seqlock, never blocking) and sends a "tick" line to every client. "event" lines follow
 * `braked`'s event ring and the channels' mode, status and command changes. Commands from a client (pilot, ack, sos,
 * override) are turned into writes of /rakshak_dmi_cmd, the only object telemd writes.
 *
 * Nothing vital depends on this process (brief P2): it never sends a message to a vital process, every socket is
 * non-blocking, and a client that does not keep up loses ticks (and is disconnected if it stays stuck). Units on the wire
 * are SI (m, m/s, s) like the C structs; the DMI converts to km/h for display.
 * Curve samples (permitted-speed and EBI curves over the next 4 km, 50 m apart) are recomputed at 2 Hz with libcurves for
 * the active target of the channel status (display only; the vital curves are the channels' own). */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#include "curves.h"
#include "rk_log.h"
#include "rk_msgs.h"
#include "rk_params.h"
#include "rk_scenarios.h"
#include "rk_shm.h"
#include "rk_track_line1.h"

#define MAX_CLIENTS     4
#define OUT_CAP         (96 * 1024)   /* per client: only events can pile up in it, ticks are dropped while it is not empty */
#define IN_CAP          512
#define TICK_NS         50000000LL
#define CURVE_NS        500000000LL
#define CURVE_N         81            /* 4 km at 50 m, both ends included */
#define CURVE_DX        50.0
#define STUCK_NS        5000000000LL  /* a client with unsent data for this long is closed */
#define REOPEN_AGE_NS   3000000000LL  /* a source that has not changed for this long is reopened (writer restarted) */
#define HIST_N          64            /* event lines kept for the hello of a new client */
#define LINE_CAP        1024
#define BTN_DEBOUNCE_NS 100000000LL

static volatile sig_atomic_t g_stop;
static void on_signal(int sig) { (void)sig; g_stop = 1; }

/* ------------------------------------------------------------------ JSON writer */

typedef struct { char *p; size_t cap, len; int over; } jb_t;

static void jb_init(jb_t *j, char *buf, size_t cap) { j->p = buf; j->cap = cap; j->len = 0; j->over = 0; if (cap > 0) { buf[0] = '\0'; } }

static void jf(jb_t *j, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void jf(jb_t *j, const char *fmt, ...)
{
    if (j->over) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(j->p + j->len, j->cap - j->len, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= j->cap - j->len) {
        j->over = 1;
        return;
    }
    j->len += (size_t)n;
}

static void jcomma_trim(jb_t *j) { if (!j->over && j->len > 0 && j->p[j->len - 1] == ',') { j->len--; j->p[j->len] = '\0'; } }
static void jopen(jb_t *j, const char *key, char c) { if (key != NULL) { jf(j, "\"%s\":%c", key, c); } else { jf(j, "%c", c); } }
static void jclose(jb_t *j, char c) { jcomma_trim(j); jf(j, "%c,", c); }
static void jnum_raw(jb_t *j, double v, int dec) { if (isfinite(v)) { jf(j, "%.*f,", dec, v); } else { jf(j, "null,"); } }
static void jnum(jb_t *j, const char *key, double v, int dec) { jf(j, "\"%s\":", key); jnum_raw(j, v, dec); }
static void ji(jb_t *j, const char *key, long long v) { jf(j, "\"%s\":%lld,", key, v); }
static void jb(jb_t *j, const char *key, int v) { jf(j, "\"%s\":%s,", key, v ? "true" : "false"); }
static void jnull(jb_t *j, const char *key) { jf(j, "\"%s\":null,", key); }
static void jhex(jb_t *j, const char *key, uint64_t v) { jf(j, "\"%s\":\"%016llx\",", key, (unsigned long long)v); }
/* Strings here are fixed names from this file; escape the few characters that could break a line anyway. */
static void jstr_raw(jb_t *j, const char *s)
{
    jf(j, "\"");
    for (; *s != '\0'; s++) {
        if (*s == '"' || *s == '\\') {
            jf(j, "\\%c", *s);
        } else if ((unsigned char)*s < 0x20) {
            jf(j, " ");
        } else {
            jf(j, "%c", *s);
        }
    }
    jf(j, "\",");
}
static void js(jb_t *j, const char *key, const char *s) { jf(j, "\"%s\":", key); jstr_raw(j, s); }

/* ------------------------------------------------------------------ names (also sent in hello) */

static const char *const k_mode[]   = { "STANDBY", "FS", "TRIP", "POST_TRIP", "ON_SIGHT" };
static const char *const k_status[] = { "NoS", "IndS", "OvS", "WaS", "IntS" };
static const char *const k_cmd[]    = { "NONE", "SB", "EB" };
static const char *const k_aspect[] = { "UNKNOWN", "RED", "YELLOW", "DOUBLE_YELLOW", "GREEN" };
static const char *const k_bstate[] = { "EB_LATCHED", "RUN" };
static const char *const k_breason[] = { "-", "INIT", "MISMATCH", "TIMEOUT", "CHANNEL_LOST", "INPUT_LOST", "BAD_VOTE" };
static const char *const k_rbit[] = { "STANDBY", "OVERSPEED", "TARGET_EOA", "TARGET_SPEED", "TARGET_PEER", "TRIP", "RADIO_TIMEOUT",
                                      "TAG_MISSED", "TACHO_FAULT", "INPUT_INVALID", "SOS" };
static const char *const k_tgtkind[] = { "NONE", "EOA", "SPEED", "PEER", "END" };
#define NAMES(a) ((int)(sizeof(a) / sizeof((a)[0])))
static const char *name_of(const char *const *tab, int n, uint32_t i) { return i < (uint32_t)n ? tab[i] : "?"; }

/* ------------------------------------------------------------------ sources */

typedef struct {
    const char *name;
    size_t      size;
    rk_shm_t    shm;
    int         have;
    int64_t     changed_ns;     /* monotonic time of the last observed change */
    uint64_t    last_val;       /* what "changed" is measured on */
    int         ever;
    int         no_reopen;      /* the writer is legitimately quiet for long stretches (radio: off for 20 s in a scenario) */
    int64_t     next_reopen_ns;
} src_t;

static src_t S_world  = { RK_SHM_WORLD, sizeof(rk_world_shm_t), .changed_ns = 0 };
static src_t S_radio  = { RK_SHM_RADIO, sizeof(rk_radio_shm_t), .no_reopen = 1 };
static src_t S_frames = { RK_SHM_FRAMES, sizeof(rk_frames_shm_t), .changed_ns = 0 };
static src_t S_sta    = { RK_SHM_STATUS_A, sizeof(rk_status_shm_t), .changed_ns = 0 };
static src_t S_stb    = { RK_SHM_STATUS_B, sizeof(rk_status_shm_t), .changed_ns = 0 };
static src_t S_brake  = { RK_SHM_BRAKE_OUT, sizeof(rk_brake_out_shm_t), .changed_ns = 0 };
static src_t S_advice = { RK_SHM_ADVICE, sizeof(rk_advice_shm_t), .changed_ns = 0 };

/* One non-blocking attempt to open a source, or to re-open it when its writer has gone quiet (a restarted writer that
 * created a new object, as after stop.sh and start_dev.sh). The change timestamp is kept across a re-open, so the age of a
 * dead writer keeps growing; a new object with other contents resets it through src_seen. */
static void src_try_open(src_t *s, int64_t now)
{
    if (s->have) {
        if (s->no_reopen || !s->ever || now - s->changed_ns <= REOPEN_AGE_NS || now < s->next_reopen_ns) {
            return;
        }
        s->next_reopen_ns = now + REOPEN_AGE_NS;
    }
    rk_shm_t n;
    if (rk_shm_open_ro(&n, s->name, s->size, 0) != 0) {
        return;
    }
    if (s->have) {
        rk_shm_close(&s->shm);
    } else {
        s->changed_ns = now;
    }
    s->shm = n;
    s->have = 1;
}

static void src_seen(src_t *s, uint64_t val, int64_t now)
{
    if (!s->ever || val != s->last_val) {
        s->changed_ns = now;
    }
    s->last_val = val;
    s->ever = 1;
}

static double src_age_s(const src_t *s, int64_t now) { return s->have && s->ever ? (double)(now - s->changed_ns) / 1e9 : -1.0; }

/* ------------------------------------------------------------------ state read each tick */

typedef struct {
    int has_world, has_radio, has_status[2], has_brake, has_advice;
    rk_world_t  w;
    rk_radio_t  r;
    rk_status_t st[2];
    rk_brake_out_t bo;
    rk_advice_t adv;
    uint64_t latest_k;
} snap_t;

static snap_t g_snap;
static rk_shm_t g_dmi_shm;
static rk_dmi_cmd_shm_t *g_dmi;
static rk_dmi_cmd_t g_cmd;

/* ------------------------------------------------------------------ events */

static char g_hist[HIST_N][LINE_CAP];
static int  g_hist_n, g_hist_head;       /* lines kept, next slot */
static uint64_t g_ev_id;

typedef struct {
    int      fd;
    char     out[OUT_CAP];
    size_t   len, off;
    char     in[IN_CAP];
    size_t   in_len;
    int      discard;               /* inside an over-long input line */
    int64_t  pending_since_ns;
    uint64_t dropped, sent_ticks;
    char     peer[48];
} client_t;

static client_t g_cl[MAX_CLIENTS];

static void client_close(client_t *c, const char *why);

/* Queue a line for one client; returns 0, or -1 if it did not fit (the caller closes the client). */
static int client_queue(client_t *c, const char *line, size_t n)
{
    if (c->fd < 0) {
        return 0;
    }
    if (c->len - c->off + n > OUT_CAP) {
        return -1;
    }
    if (c->off > 0 && c->len + n > OUT_CAP) {          /* compact */
        memmove(c->out, c->out + c->off, c->len - c->off);
        c->len -= c->off;
        c->off = 0;
    }
    if (c->len + n > OUT_CAP) {
        return -1;
    }
    if (c->len == c->off) {
        c->len = c->off = 0;
        c->pending_since_ns = rk_mono_ns();
    }
    memcpy(c->out + c->len, line, n);
    c->len += n;
    return 0;
}

static void client_flush(client_t *c)
{
    while (c->fd >= 0 && c->off < c->len) {
        ssize_t n = send(c->fd, c->out + c->off, c->len - c->off, 0);
        if (n > 0) {
            c->off += (size_t)n;
        } else if (n == -1 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            return;
        } else if (n == -1 && errno == EINTR) {
            continue;
        } else {
            client_close(c, strerror(errno));
            return;
        }
    }
    if (c->fd >= 0 && c->off == c->len) {
        c->off = c->len = 0;
    }
}

static int n_clients(void)
{
    int n = 0;
    for (int i = 0; i < MAX_CLIENTS; i++) {
        n += g_cl[i].fd >= 0;
    }
    return n;
}

static void cmd_publish(void);

static void client_close(client_t *c, const char *why)
{
    if (c->fd < 0) {
        return;
    }
    rk_log(RK_LOG_INFO, "client %s closed: %s (ticks sent %llu, dropped %llu)", c->peer, why, (unsigned long long)c->sent_ticks,
           (unsigned long long)c->dropped);
    close(c->fd);
    c->fd = -1;
    c->len = c->off = c->in_len = 0;
    if (n_clients() == 0 && g_cmd.manual && g_cmd.notch != 0) {   /* nobody is driving: close the throttle */
        g_cmd.notch = 0;
        cmd_publish();
    }
}

static void broadcast(const char *line, size_t n)
{
    for (int i = 0; i < MAX_CLIENTS; i++) {
        client_t *c = &g_cl[i];
        if (c->fd >= 0) {
            if (client_queue(c, line, n) != 0) {
                client_close(c, "too slow for events");
            } else {
                client_flush(c);
            }
        }
    }
}

static double sim_t_s(const snap_t *s) { return s->has_world ? (double)s->w.sim_t_ns / 1e9 : 0.0; }

static void emit_event(const snap_t *s, uint64_t k, const char *src, const char *code, const char *detail, double t_s)
{
    char line[LINE_CAP];
    jb_t j;
    jb_init(&j, line, sizeof line - 2);
    jf(&j, "{");
    js(&j, "type", "event");
    ji(&j, "id", (long long)++g_ev_id);
    ji(&j, "k", (long long)k);
    jnum(&j, "t", t_s, 3);
    js(&j, "src", src);
    js(&j, "code", code);
    js(&j, "detail", detail);
    jcomma_trim(&j);
    jf(&j, "}\n");
    (void)s;
    if (j.over) {
        return;
    }
    size_t n = j.len;
    memcpy(g_hist[g_hist_head], line, n + 1);
    g_hist_head = (g_hist_head + 1) % HIST_N;
    if (g_hist_n < HIST_N) {
        g_hist_n++;
    }
    broadcast(line, n);
}

/* braked's ring holds {k, mono, reason, channel}: START is (INIT, 2), HELLO is (NONE, 0|1), RELEASED is (NONE, 2),
 * anything else is a LATCH and the reason is the code. */
static uint64_t g_brk_head;
static int g_brk_seen;

static void braked_events(const snap_t *s)
{
    if (!s->has_brake) {
        return;
    }
    uint64_t head = s->bo.ev_head;
    if (!g_brk_seen || head < g_brk_head) {     /* first sight, or braked restarted: its ring starts again */
        g_brk_head = head > RK_BRAKE_EVENTS ? head - RK_BRAKE_EVENTS : 0;
        g_brk_seen = 1;
    }
    if (head - g_brk_head > RK_BRAKE_EVENTS) {
        g_brk_head = head - RK_BRAKE_EVENTS;
    }
    for (; g_brk_head < head; g_brk_head++) {
        const rk_brake_ev_t *e = &s->bo.ev[g_brk_head % RK_BRAKE_EVENTS];
        const char *code, *detail = "";
        char d[8];
        if (e->reason == RK_BR_INIT) {
            code = "START";
        } else if (e->reason == RK_BR_NONE) {
            code = e->channel < 2 ? "HELLO" : "RELEASED";
        } else {
            code = name_of(k_breason, NAMES(k_breason), e->reason);
        }
        if (e->channel < 2) {
            d[0] = (char)('A' + e->channel);
            d[1] = '\0';
            detail = d;
        }
        double t = sim_t_s(s);
        if (s->has_world && e->mono_ns > 0) {
            t -= (double)(s->w.mono_ns - e->mono_ns) / 1e9;
        }
        emit_event(s, e->k, "braked", code, detail, t < 0 ? 0 : t);
    }
}

typedef struct { int valid; uint64_t k; uint32_t mode, status, cmd; int hi; int64_t nos_since_ns; } chobs_t;
static chobs_t g_obs[2];

/* Mode changes, command changes and upward status changes of a channel. A status flickers around a limit (tacho noise), so
 * only a rise above the highest status of this episode is reported; the episode ends after 2 s of NoS. */
static void observe_channel(const snap_t *s, int c, int64_t now)
{
    chobs_t *o = &g_obs[c];
    if (!s->has_status[c]) {
        return;
    }
    const rk_vote_t *v = &s->st[c].vote;
    if (v->k == 0 || (o->valid && v->k == o->k)) {
        return;
    }
    char src[8];
    snprintf(src, sizeof src, "atp.%c", 'A' + c);
    if (o->valid) {
        if (v->mode != o->mode) {
            char d[40];
            snprintf(d, sizeof d, "%s>%s", name_of(k_mode, NAMES(k_mode), o->mode), name_of(k_mode, NAMES(k_mode), v->mode));
            emit_event(s, v->k, src, "MODE", d, sim_t_s(s));
        }
        if (v->cmd != o->cmd) {
            emit_event(s, v->k, src, "CMD", name_of(k_cmd, NAMES(k_cmd), v->cmd), sim_t_s(s));
        }
        if ((int)v->status > o->hi) {
            emit_event(s, v->k, src, "STATUS", name_of(k_status, NAMES(k_status), v->status), sim_t_s(s));
            o->hi = (int)v->status;
        }
    }
    if (v->status == RK_ST_NOS) {
        if (o->nos_since_ns == 0) {
            o->nos_since_ns = now;
        } else if (now - o->nos_since_ns >= 2000000000LL) {
            o->hi = 0;
        }
    } else {
        o->nos_since_ns = 0;
    }
    o->valid = 1;
    o->k = v->k;
    o->mode = v->mode;
    o->status = v->status;
    o->cmd = v->cmd;
}

/* ------------------------------------------------------------------ DMI command object */

static void cmd_publish(void)
{
    if (g_dmi == NULL) {
        return;
    }
    g_cmd.seq++;
    rk_sl_write(&g_dmi->sl, &g_dmi->d, &g_cmd, sizeof g_cmd);
}

/* Minimal extraction from a one-line JSON object written by our own bridge: "key":"string" and "key":number. */
static const char *json_find(const char *line, const char *key)
{
    char pat[40];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = strstr(line, pat);
    if (p == NULL) {
        return NULL;
    }
    p += strlen(pat);
    while (*p == ' ') {
        p++;
    }
    if (*p != ':') {
        return NULL;
    }
    p++;
    while (*p == ' ') {
        p++;
    }
    return p;
}

static int json_str(const char *line, const char *key, char *out, size_t cap)
{
    const char *p = json_find(line, key);
    if (p == NULL || *p != '"') {
        return 0;
    }
    p++;
    size_t n = 0;
    while (*p != '"' && *p != '\0' && n + 1 < cap) {
        out[n++] = *p++;
    }
    out[n] = '\0';
    return *p == '"';
}

static int json_num(const char *line, const char *key, double *out)
{
    const char *p = json_find(line, key);
    if (p == NULL) {
        return 0;
    }
    char *end;
    double v = strtod(p, &end);
    if (end == p || !isfinite(v)) {
        return 0;
    }
    *out = v;
    return 1;
}

static int64_t g_btn_ns[3];

static void handle_command(client_t *c, const char *line)
{
    char type[24];
    if (!json_str(line, "type", type, sizeof type)) {
        return;
    }
    int64_t now = rk_mono_ns();
    if (strcmp(type, "pilot") == 0) {
        char mode[16];
        double th, br;
        if (json_str(line, "mode", mode, sizeof mode)) {
            g_cmd.manual = strcmp(mode, "manual") == 0;
        }
        if (json_num(line, "throttle", &th)) {
            g_cmd.notch = th < 0 ? 0 : (th > RK_TRAC_NOTCHES ? RK_TRAC_NOTCHES : (int32_t)(th + 0.5));
        }
        if (json_num(line, "brake", &br)) {
            g_cmd.handle = br < 0 ? 0 : (br > 1 ? 1 : br);
        }
        if (!g_cmd.manual) {
            g_cmd.notch = 0;
            g_cmd.handle = 0;
        }
        cmd_publish();
    } else if (strcmp(type, "ack") == 0 || strcmp(type, "sos") == 0 || strcmp(type, "override") == 0) {
        int b = type[0] == 'a' ? 0 : (type[0] == 's' ? 1 : 2);
        if (now - g_btn_ns[b] < BTN_DEBOUNCE_NS) {
            return;
        }
        g_btn_ns[b] = now;
        uint32_t *cnt = b == 0 ? &g_cmd.ack_cnt : (b == 1 ? &g_cmd.sos_cnt : &g_cmd.override_cnt);
        (*cnt)++;
        cmd_publish();
        rk_log(RK_LOG_INFO, "client %s pressed %s", c->peer, type);
    }
}

static void client_read(client_t *c)
{
    char buf[256];
    for (;;) {
        ssize_t n = recv(c->fd, buf, sizeof buf, 0);
        if (n == 0) {
            client_close(c, "peer closed");
            return;
        }
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return;
            }
            if (errno == EINTR) {
                continue;
            }
            client_close(c, strerror(errno));
            return;
        }
        for (ssize_t i = 0; i < n; i++) {
            if (buf[i] == '\n') {
                if (!c->discard) {
                    c->in[c->in_len] = '\0';
                    handle_command(c, c->in);
                }
                c->in_len = 0;
                c->discard = 0;
            } else if (c->in_len + 1 < IN_CAP) {
                c->in[c->in_len++] = buf[i];
            } else {
                c->discard = 1;
            }
        }
    }
}

/* ------------------------------------------------------------------ curve samples (display only) */

typedef struct {
    int       valid;
    int       ch;                  /* which channel's status it was computed from */
    double    x[CURVE_N], vperm[CURVE_N], vebi[CURVE_N];
    double    vebi_ref[CURVE_N];   /* N2: the EBI curve at K_safe 0.9, only when the channel uses a lower K */
    int       has_ref;
    double    k_safe;
    int       tgt_kind;
    double    tgt_pos, tgt_v;
    uint64_t  seq;
} curve_t;

static curve_t g_curve;
static rk_target_t g_target;          /* ~192 kB: static */
static rk_target_t g_target_ref;      /* the same target at K_safe 0.9, for the reference EBI curve */
static int g_target_ref_ok;
static int g_target_ref_kind;
static double g_target_ref_pos, g_target_ref_v;
static int g_target_ok;
static int g_target_kind;
static double g_target_pos, g_target_v, g_target_k;

/* MRSP over the train (rear to front) with the active TSRs of the radio message, as the channels compute it. */
static double mrsp_window(const snap_t *s, double x)
{
    double lo = x - RK_TRAIN_LENGTH_M;
    double v = rk_l1_mrsp_over(lo, x);
    if (s->has_radio) {
        for (int i = 0; i < RK_MAX_TSR; i++) {
            const rk_tsr_t *t = &s->r.tsr[i];
            if (t->active && t->start_m <= x && t->end_m > lo && t->v_mps < v) {
                v = t->v_mps;
            }
        }
    }
    return v;
}

/* EBI curve: the highest speed at which the EBI of this target is still not passed with the front at x (EB is commanded when
 * pos_max > EBI). Capped at the ceiling EBI of the MRSP. */
static double ebi_speed(const rk_target_t *t, double x, double margin, double vm, double vt)
{
    double hi = vm + rk_dv_ebi(vm), lo = vt;
    rk_limits_t lim;
    int r = rk_limits_m(t, hi, 0.0, margin, &lim);
    if (r == 0 || (r == 1 && x + margin <= lim.ebi)) {
        return hi;
    }
    r = rk_limits_m(t, lo, 0.0, margin, &lim);
    if (r == 1 && !(x + margin <= lim.ebi)) {
        return lo;
    }
    for (int n = 0; n < RK_BISECT_ITERS; n++) {
        double mid = (lo + hi) / 2;
        r = rk_limits_m(t, mid, 0.0, margin, &lim);
        if (r == 0 || (r == 1 && x + margin <= lim.ebi)) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    return lo;
}

static void curve_update(const snap_t *s, int64_t now)
{
    g_curve.valid = 0;
    /* channel A unless it has gone quiet; then B (a killed channel must not freeze the planning area) */
    int fresh_a = s->has_status[0] && src_age_s(&S_sta, now) < 0.5;
    int fresh_b = s->has_status[1] && src_age_s(&S_stb, now) < 0.5;
    int ch = fresh_a ? 0 : (fresh_b ? 1 : (s->has_status[0] ? 0 : (s->has_status[1] ? 1 : -1)));
    if (ch < 0) {
        return;
    }
    const rk_status_t *st = &s->st[ch];
    const rk_vote_t *v = &st->vote;
    if (st->tgt_kind == 0 || !isfinite(st->tgt_pos_m) || !(v->k_safe_used > 0.0) || v->k_safe_used > 1.0) {
        return;
    }
    rk_target_kind_t kind = st->tgt_kind == 2 ? RK_TARGET_SPEED : RK_TARGET_EOA;
    double vt = kind == RK_TARGET_SPEED ? st->tgt_v_mps : 0.0;
    if (!g_target_ok || g_target_kind != (int)kind || g_target_pos != st->tgt_pos_m || g_target_v != vt || g_target_k != v->k_safe_used) {
        g_target_ok = rk_target_build(&g_target, kind, st->tgt_pos_m, vt, v->k_safe_used, rk_l1_grad, NULL) == 0;
        g_target_kind = (int)kind;
        g_target_pos = st->tgt_pos_m;
        g_target_v = vt;
        g_target_k = v->k_safe_used;
        if (!g_target_ok) {
            return;
        }
    }
    /* N2: when K_safe is below 0.9 the curve at 0.9 is built too, so the graph can show the EBI moving earlier */
    int ref_ok = 0;
    if (v->k_safe_used < RK_K_SAFE - 1e-9) {
        if (!g_target_ref_ok || g_target_ref_kind != (int)kind || g_target_ref_pos != st->tgt_pos_m || g_target_ref_v != vt) {
            g_target_ref_ok = rk_target_build(&g_target_ref, kind, st->tgt_pos_m, vt, RK_K_SAFE, rk_l1_grad, NULL) == 0;
            g_target_ref_kind = (int)kind;
            g_target_ref_pos = st->tgt_pos_m;
            g_target_ref_v = vt;
        }
        ref_ok = g_target_ref_ok;
    }
    double margin = v->pos_max_m - v->pos_est_m;
    if (!(margin >= 0.0) || !isfinite(margin)) {
        margin = 0.0;
    }
    double x0 = floor(v->pos_est_m / CURVE_DX) * CURVE_DX;
    for (int i = 0; i < CURVE_N; i++) {
        double x = x0 + (double)i * CURVE_DX;
        double vm = mrsp_window(s, x);
        g_curve.x[i] = x;
        g_curve.vperm[i] = rk_permitted_speed_m(&g_target, x, margin, vm, 0.0);
        g_curve.vebi[i] = ebi_speed(&g_target, x, margin, vm, vt);
        if (ref_ok) {
            g_curve.vebi_ref[i] = ebi_speed(&g_target_ref, x, margin, vm, vt);
        }
    }
    g_curve.valid = 1;
    g_curve.has_ref = ref_ok;
    g_curve.ch = ch;
    g_curve.k_safe = v->k_safe_used;
    g_curve.tgt_kind = st->tgt_kind;
    g_curve.tgt_pos = st->tgt_pos_m;
    g_curve.tgt_v = st->tgt_v_mps;
    g_curve.seq++;
}

/* ------------------------------------------------------------------ JSON for hello and tick */

static void put_channel(jb_t *j, const char *key, const snap_t *s, int c, double age_s)
{
    if (!s->has_status[c]) {
        jnull(j, key);
        return;
    }
    const rk_status_t *st = &s->st[c];
    const rk_vote_t *v = &st->vote;
    jopen(j, key, '{');
    ji(j, "k", (long long)v->k);
    jnum(j, "age_s", age_s, 3);
    js(j, "cmd", name_of(k_cmd, NAMES(k_cmd), v->cmd));
    js(j, "status", name_of(k_status, NAMES(k_status), v->status));
    js(j, "mode", name_of(k_mode, NAMES(k_mode), v->mode));
    ji(j, "cmd_i", v->cmd);
    ji(j, "status_i", v->status);
    ji(j, "mode_i", v->mode);
    ji(j, "reasons", v->reasons);
    ji(j, "release_req", v->release_req);
    jnum(j, "v_est", v->v_est_mps, 3);
    jnum(j, "pos_est", v->pos_est_m, 2);
    jnum(j, "pos_max", v->pos_max_m, 2);
    jnum(j, "pos_min", v->pos_min_m, 2);
    jnum(j, "v_perm", v->v_perm_mps, 3);
    jnum(j, "v_target", v->v_target_mps, 3);
    jnum(j, "d_target", v->d_target_m, 1);
    jnum(j, "k_safe", v->k_safe_used, 2);
    jhex(j, "digest", v->digest);
    jnum(j, "mrsp", st->mrsp_here_mps, 3);
    jopen(j, "tgt", '{');
    js(j, "kind", name_of(k_tgtkind, NAMES(k_tgtkind), (uint32_t)st->tgt_kind));
    ji(j, "id", st->tgt_id);
    jnum(j, "pos", st->tgt_pos_m, 1);
    jnum(j, "svl", st->tgt_svl_m, 1);
    jnum(j, "v", st->tgt_v_mps, 3);
    jclose(j, '}');
    jopen(j, "lim", '{');
    jnum(j, "i", st->lim_i_m, 1);
    jnum(j, "w", st->lim_w_m, 1);
    jnum(j, "p", st->lim_p_m, 1);
    jnum(j, "sbi", st->lim_sbi_m, 1);
    jnum(j, "ebi", st->lim_ebi_m, 1);
    jclose(j, '}');
    ji(j, "frames", st->frames_done);
    ji(j, "failed", st->votes_failed);
    jclose(j, '}');
}

static void put_names(jb_t *j, const char *key, const char *const *tab, int n)
{
    jopen(j, key, '[');
    for (int i = 0; i < n; i++) {
        jstr_raw(j, tab[i]);
    }
    jclose(j, ']');
}

static int build_tick(jb_t *j, const snap_t *s, int64_t now, int with_curve)
{
    jf(j, "{");
    js(j, "type", "tick");
    jnum(j, "t", sim_t_s(s), 3);
    ji(j, "k", (long long)s->latest_k);
    ji(j, "tick", s->has_world ? (long long)s->w.sim_tick : 0);
    jopen(j, "age", '{');
    jnum(j, "world", src_age_s(&S_world, now), 3);
    jnum(j, "brake", src_age_s(&S_brake, now), 3);
    jnum(j, "frames", src_age_s(&S_frames, now), 3);
    jnum(j, "a", src_age_s(&S_sta, now), 3);
    jnum(j, "b", src_age_s(&S_stb, now), 3);
    jclose(j, '}');
    if (s->has_world) {
        const rk_world_t *w = &s->w;
        jopen(j, "trainA", '{');
        jnum(j, "front", w->a_front_m, 2);
        jnum(j, "rear", w->a_front_m - RK_TRAIN_LENGTH_M, 2);
        jnum(j, "v", w->a_v_mps, 3);
        jnum(j, "a", w->a_acc_mps2, 3);
        ji(j, "dir", 1);
        jnum(j, "sb", w->a_sb_effort, 3);
        jnum(j, "eb", w->a_eb_effort, 3);
        ji(j, "notch", w->a_notch);
        jb(j, "lockout", w->a_lockout);
        js(j, "rak_cmd", name_of(k_cmd, NAMES(k_cmd), (uint32_t)w->a_rak_cmd));
        jb(j, "eb_failsafe", w->a_eb_failsafe);
        jnum(j, "v_tacho_a", w->v_a_mps, 3);
        jnum(j, "v_tacho_b", w->v_b_mps, 3);
        jnum(j, "odo_a", w->odo_a_m, 2);
        jnum(j, "odo_b", w->odo_b_m, 2);
        jclose(j, '}');
        jopen(j, "trainB", '{');
        jb(j, "valid", w->b_valid);
        jnum(j, "front", w->b_front_m, 2);
        jnum(j, "rear", w->b_rear_m, 2);
        jnum(j, "v", w->b_v_mps, 3);
        ji(j, "dir", w->b_dir);
        jclose(j, '}');
        jopen(j, "cab", '{');
        ji(j, "ack", w->ack_seq);
        ji(j, "sos", w->sos_seq);
        ji(j, "override", w->override_seq);
        ji(j, "tag_seq", w->tag_seq);
        ji(j, "tag_id", w->tag_id);
        jb(j, "sb_fail", w->sb_fail);
        jb(j, "rain", w->rain);
        ji(j, "slide", w->slide);   /* cumulative wheel-slide events */
        jclose(j, '}');
    } else {
        jnull(j, "trainA");
        jnull(j, "trainB");
        jnull(j, "cab");
    }
    jopen(j, "dmi", '{');                      /* what telemd holds for simd: the DMI shows this, not its own guess */
    jb(j, "manual", g_cmd.manual);
    ji(j, "notch", g_cmd.notch);
    jnum(j, "handle", g_cmd.handle, 2);
    ji(j, "ack", g_cmd.ack_cnt);
    ji(j, "sos", g_cmd.sos_cnt);
    ji(j, "override", g_cmd.override_cnt);
    jclose(j, '}');
    jopen(j, "atp", '{');
    put_channel(j, "A", s, 0, src_age_s(&S_sta, now));
    put_channel(j, "B", s, 1, src_age_s(&S_stb, now));
    jclose(j, '}');
    if (s->has_brake) {
        const rk_brake_out_t *b = &s->bo;
        jopen(j, "braked", '{');
        js(j, "state", name_of(k_bstate, NAMES(k_bstate), b->state));
        js(j, "reason", name_of(k_breason, NAMES(k_breason), b->reason));
        js(j, "applied", name_of(k_cmd, NAMES(k_cmd), b->applied));
        ji(j, "state_i", b->state);
        ji(j, "reason_i", b->reason);
        ji(j, "applied_i", b->applied);
        ji(j, "agree", b->agree_count);
        ji(j, "last_eval_k", (long long)b->last_eval_k);
        ji(j, "heartbeat", (long long)b->heartbeat);
        jopen(j, "cnt", '[');
        for (int i = 0; i < 8; i++) {
            jf(j, "%u,", (unsigned)b->cnt[i]);
        }
        jclose(j, ']');
        jclose(j, '}');
    } else {
        jnull(j, "braked");
    }
    if (s->has_radio) {
        const rk_radio_t *r = &s->r;
        jopen(j, "radio", '{');
        ji(j, "seq", r->seq);
        jnum(j, "age_s", s->has_world ? (double)(s->w.sim_t_ns - r->t_ns) / 1e9 : -1.0, 3);
        jb(j, "sos", r->sos);
        jopen(j, "sig", '[');
        for (int i = 0; i < r->n_sig && i < RK_MAX_SIG; i++) {
            jf(j, "{\"id\":%d,\"aspect\":\"%s\",\"aspect_i\":%d},", r->sig[i].id,
               name_of(k_aspect, NAMES(k_aspect), (uint32_t)r->sig[i].aspect), r->sig[i].aspect);
        }
        jclose(j, ']');
        jopen(j, "tsr", '[');
        for (int i = 0; i < RK_MAX_TSR; i++) {
            if (r->tsr[i].active) {
                jf(j, "{\"start\":%.1f,\"end\":%.1f,\"v\":%.3f},", r->tsr[i].start_m, r->tsr[i].end_m, r->tsr[i].v_mps);
            }
        }
        jclose(j, ']');
        jopen(j, "peers", '[');
        for (int i = 0; i < RK_MAX_PEER; i++) {
            if (r->peer[i].valid) {
                jf(j, "{\"id\":%d,\"dir\":%d,\"front\":%.1f,\"rear\":%.1f,\"v\":%.3f,\"sos\":%d},", r->peer[i].id, r->peer[i].dir,
                   r->peer[i].front_m, r->peer[i].rear_m, r->peer[i].v_mps, r->peer[i].sos);
            }
        }
        jclose(j, ']');
        jclose(j, '}');
    } else {
        jnull(j, "radio");
    }
    if (s->has_advice) {
        jopen(j, "advisor", '{');
        jnum(j, "k_safe", s->adv.k_safe, 3);
        jnum(j, "p", s->adv.p_low_adh, 3);
        jnum(j, "age_s", s->has_world ? (double)(s->w.sim_t_ns - s->adv.t_ns) / 1e9 : -1.0, 3);
        jclose(j, '}');
    } else {
        jnull(j, "advisor");
    }
    if (with_curve && g_curve.valid) {
        jopen(j, "curve", '{');
        ji(j, "seq", (long long)g_curve.seq);
        js(j, "from", g_curve.ch == 0 ? "A" : "B");
        ji(j, "tgt_kind", g_curve.tgt_kind);
        jnum(j, "tgt_pos", g_curve.tgt_pos, 1);
        jnum(j, "tgt_v", g_curve.tgt_v, 3);
        jnum(j, "k_safe", g_curve.k_safe, 2);
        jopen(j, "x", '[');
        for (int i = 0; i < CURVE_N; i++) {
            jf(j, "%.0f,", g_curve.x[i]);
        }
        jclose(j, ']');
        jopen(j, "vperm", '[');
        for (int i = 0; i < CURVE_N; i++) {
            jf(j, "%.2f,", g_curve.vperm[i]);
        }
        jclose(j, ']');
        jopen(j, "vebi", '[');
        for (int i = 0; i < CURVE_N; i++) {
            jf(j, "%.2f,", g_curve.vebi[i]);
        }
        jclose(j, ']');
        if (g_curve.has_ref) {   /* N2: the EBI curve at K_safe 0.9, for comparison with the lowered one */
            jopen(j, "vebi_ref", '[');
            for (int i = 0; i < CURVE_N; i++) {
                jf(j, "%.2f,", g_curve.vebi_ref[i]);
            }
            jclose(j, ']');
        }
        jclose(j, '}');
    }
    jcomma_trim(j);
    jf(j, "}\n");
    return j->over ? -1 : 0;
}

static int build_hello(jb_t *j, const snap_t *s)
{
    jf(j, "{");
    js(j, "type", "hello");
    ji(j, "version", 1);
    const rk_scenario_t *sc = s->has_world ? rk_scenario_get(s->w.scenario) : NULL;
    js(j, "scenario", sc != NULL ? sc->name : "unknown");
    jopen(j, "track", '{');
    jnum(j, "length", RK_L1_LENGTH_M, 0);
    jopen(j, "signals", '[');
    for (int i = 0; i < RK_L1_N_SIG; i++) {
        jf(j, "{\"id\":%d,\"name\":\"%s\",\"pos\":%.1f},", i + 1, rk_l1_sig_name[i], rk_l1_sig_pos[i]);
    }
    jclose(j, ']');
    jopen(j, "tags", '[');
    for (int i = 0; i < RK_L1_N_TAG; i++) {
        jf(j, "{\"id\":%d,\"pos\":%.1f},", i, rk_l1_tag_pos[i]);
    }
    jclose(j, ']');
    jopen(j, "segments", '[');
    for (int i = 0; i < RK_L1_N_SEG; i++) {
        jf(j, "{\"from\":%.1f,\"to\":%.1f,\"v\":%.3f},", rk_l1_seg[i].from_m, rk_l1_seg[i].to_m, rk_l1_seg[i].v_mps);
    }
    jclose(j, ']');
    /* gradient runs, sampled from the same function the curves use */
    jopen(j, "gradient", '[');
    {
        double run_from = 0.0, run_g = rk_l1_grad(NULL, 0.0);
        for (double x = 10.0; x <= RK_L1_LENGTH_M + 10.0; x += 10.0) {
            double g = x <= RK_L1_LENGTH_M ? rk_l1_grad(NULL, x) : NAN;
            if (!(g == run_g)) {
                if (run_g != 0.0) {
                    jf(j, "{\"from\":%.1f,\"to\":%.1f,\"g\":%.6f},", run_from, x, run_g);
                }
                run_from = x;
                run_g = g;
            }
        }
    }
    jclose(j, ']');
    /* display-only landmarks from brief 11.1 (not in the onboard database) */
    jf(j, "\"features\":[{\"kind\":\"level_crossing\",\"pos\":5500.0,\"whistle_from\":4900.0},"
          "{\"kind\":\"speed_board\",\"pos\":4150.0},{\"kind\":\"speed_board\",\"pos\":7350.0},"
          "{\"kind\":\"station\",\"name\":\"A\",\"pos\":650.0},{\"kind\":\"station\",\"name\":\"B\",\"pos\":11500.0}],");
    jclose(j, '}');
    jopen(j, "train", '{');
    jnum(j, "length", RK_TRAIN_LENGTH_M, 1);
    jnum(j, "mass", RK_TRAIN_MASS_KG, 0);
    jnum(j, "vmax", RK_TRAIN_VMAX, 3);
    ji(j, "notches", RK_TRAC_NOTCHES);
    jclose(j, '}');
    jopen(j, "params", '{');
    jnum(j, "a_sb", RK_A_SB, 3);
    jnum(j, "a_eb_low", RK_A_EB_LOW, 3);
    jnum(j, "a_eb_mid", RK_A_EB_MID, 3);
    jnum(j, "a_eb_high", RK_A_EB_HIGH, 3);
    jnum(j, "k_safe", RK_K_SAFE, 2);
    jnum(j, "t_be", RK_T_BE, 2);
    jnum(j, "t_bs", RK_T_BS, 2);
    jnum(j, "t_warning", RK_T_WARNING, 2);
    jnum(j, "t_driver", RK_T_DRIVER, 2);
    jnum(j, "t_indication", rk_t_indication(), 2);
    jnum(j, "t_radio_timeout", RK_T_RADIO_TIMEOUT, 2);
    jnum(j, "t_cycle", RK_T_CYCLE_S, 3);
    jnum(j, "svl_offset", RK_SVL_OFFSET, 1);
    jnum(j, "v_onsight", RK_V_ONSIGHT, 3);
    jclose(j, '}');
    jopen(j, "enums", '{');
    put_names(j, "mode", k_mode, NAMES(k_mode));
    put_names(j, "status", k_status, NAMES(k_status));
    put_names(j, "cmd", k_cmd, NAMES(k_cmd));
    put_names(j, "aspect", k_aspect, NAMES(k_aspect));
    put_names(j, "braked_state", k_bstate, NAMES(k_bstate));
    put_names(j, "braked_reason", k_breason, NAMES(k_breason));
    put_names(j, "reason_bits", k_rbit, NAMES(k_rbit));
    put_names(j, "target_kind", k_tgtkind, NAMES(k_tgtkind));
    jclose(j, '}');
    jopen(j, "events", '[');
    for (int i = 0; i < g_hist_n; i++) {
        const char *l = g_hist[(g_hist_head - g_hist_n + i + HIST_N) % HIST_N];
        size_t n = strlen(l);
        if (n > 0 && l[n - 1] == '\n') {
            n--;
        }
        if (!j->over && j->len + n + 2 < j->cap) {
            memcpy(j->p + j->len, l, n);
            j->len += n;
            j->p[j->len++] = ',';
            j->p[j->len] = '\0';
        } else {
            j->over = 1;
        }
    }
    jclose(j, ']');
    jcomma_trim(j);
    jf(j, "}\n");
    return j->over ? -1 : 0;
}

/* ------------------------------------------------------------------ main loop */

/* Reads every source without blocking. A failed seqlock read keeps the previous copy (the "has" flags stay set once a
 * source has been read); how fresh each source is comes from its age, not from the flags. */
static void read_sources(snap_t *s, int64_t now)
{
    src_t *all[] = { &S_world, &S_radio, &S_frames, &S_sta, &S_stb, &S_brake, &S_advice };
    static int64_t last_open_ns;
    if (now - last_open_ns >= 1000000000LL) {
        last_open_ns = now;
        for (size_t i = 0; i < sizeof all / sizeof all[0]; i++) {
            src_try_open(all[i], now);
        }
    }
    if (S_world.have) {
        const rk_world_shm_t *p = S_world.shm.p;
        rk_world_t t;
        if (rk_sl_read(&p->sl, &p->d, &t, sizeof t) == 0) {
            s->w = t;
            s->has_world = 1;
            src_seen(&S_world, t.sim_tick, now);
        }
    }
    if (S_radio.have) {
        const rk_radio_shm_t *p = S_radio.shm.p;
        rk_radio_t t;
        if (rk_sl_read(&p->sl, &p->d, &t, sizeof t) == 0) {
            s->r = t;
            s->has_radio = 1;
            src_seen(&S_radio, t.seq, now);
        }
    }
    if (S_frames.have) {
        s->latest_k = atomic_load_explicit(&((const rk_frames_shm_t *)S_frames.shm.p)->latest_k, memory_order_acquire);
        src_seen(&S_frames, s->latest_k, now);
    }
    src_t *st[2] = { &S_sta, &S_stb };
    for (int c = 0; c < 2; c++) {
        if (st[c]->have) {
            const rk_status_shm_t *p = st[c]->shm.p;
            rk_status_t t;
            if (rk_sl_read(&p->sl, &p->d, &t, sizeof t) == 0) {
                s->st[c] = t;
                s->has_status[c] = 1;
                src_seen(st[c], t.vote.k, now);
            }
        }
    }
    if (S_brake.have) {
        const rk_brake_out_shm_t *p = S_brake.shm.p;
        rk_brake_out_t t;
        if (rk_sl_read(&p->sl, &p->d, &t, sizeof t) == 0) {
            s->bo = t;
            s->has_brake = 1;
            src_seen(&S_brake, t.heartbeat, now);
        }
    }
    if (S_advice.have) {
        const rk_advice_shm_t *p = S_advice.shm.p;
        rk_advice_t t;
        if (rk_sl_read(&p->sl, &p->d, &t, sizeof t) == 0) {
            s->adv = t;
            s->has_advice = 1;
        }
    }
}

static int listen_on(int port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd == -1) {
        return -1;
    }
    int one = 1;
    (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons((uint16_t)port);
    if (bind(fd, (struct sockaddr *)&a, sizeof a) == -1 || listen(fd, 4) == -1) {
        int e = errno;
        close(fd);
        errno = e;
        return -1;
    }
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl == -1 || fcntl(fd, F_SETFL, fl | O_NONBLOCK) == -1) {
        int e = errno;
        close(fd);
        errno = e;
        return -1;
    }
    return fd;
}

static char g_buf[32 * 1024];

static void accept_client(int lfd, const snap_t *snap)
{
    struct sockaddr_in a;
    socklen_t al = sizeof a;
    int fd = accept(lfd, (struct sockaddr *)&a, &al);
    if (fd == -1) {
        return;
    }
    client_t *c = NULL;
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (g_cl[i].fd < 0) {
            c = &g_cl[i];
            break;
        }
    }
    int fl = fcntl(fd, F_GETFL, 0);
    if (c == NULL || fl == -1 || fcntl(fd, F_SETFL, fl | O_NONBLOCK) == -1) {
        close(fd);
        return;
    }
    int one = 1;
    (void)setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    memset(c, 0, sizeof *c);
    c->fd = fd;
    snprintf(c->peer, sizeof c->peer, "%s:%d", inet_ntoa(a.sin_addr), (int)ntohs(a.sin_port));
    jb_t j;
    jb_init(&j, g_buf, sizeof g_buf);
    if (build_hello(&j, snap) != 0 || client_queue(c, g_buf, j.len) != 0) {
        client_close(c, "hello does not fit");
        return;
    }
    rk_log(RK_LOG_INFO, "client %s connected (%d)", c->peer, n_clients());
    client_flush(c);
}

static void usage(void)
{
    printf("usage: telemd [-p port] [-v] [-h]\n"
           "  -p port   TCP port for the DMI bridge (default 7400)\n"
           "  -v        also log to stderr\n"
           "NDJSON telemetry server (hello, tick at 20 Hz, event) and DMI commands (pilot, ack, sos, override).\n"
           "Reads the shared-memory objects read-only; writes only /rakshak_dmi_cmd.\n");
}

int main(int argc, char **argv)
{
    int port = 7400, verbose = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0) {
            usage();
            return 0;
        } else if (strcmp(argv[i], "-p") == 0 && i + 1 < argc) {
            port = atoi(argv[++i]);
            if (port <= 0 || port > 65535) {
                fprintf(stderr, "telemd: bad port\n");
                return 2;
            }
        } else if (strcmp(argv[i], "-v") == 0) {
            verbose = 1;
        } else {
            fprintf(stderr, "telemd: unknown argument '%s'\n", argv[i]);
            usage();
            return 2;
        }
    }
    rk_log_init("telemd", verbose);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    for (int i = 0; i < MAX_CLIENTS; i++) {
        g_cl[i].fd = -1;
    }

    int e = rk_shm_create(&g_dmi_shm, RK_SHM_DMI_CMD, sizeof(rk_dmi_cmd_shm_t));
    if (e != 0) {
        rk_log(RK_LOG_ERR, "cannot create %s: %s", RK_SHM_DMI_CMD, strerror(e));
        return 1;
    }
    g_dmi = g_dmi_shm.p;
    rk_sl_writer_init(&g_dmi->sl);
    memset(&g_cmd, 0, sizeof g_cmd);
    {
        rk_dmi_cmd_t old;
        if (rk_sl_read(&g_dmi->sl, &g_dmi->d, &old, sizeof old) == 0) {   /* a restart keeps the counters simd diffs against */
            g_cmd.seq = old.seq;
            g_cmd.ack_cnt = old.ack_cnt;
            g_cmd.sos_cnt = old.sos_cnt;
            g_cmd.override_cnt = old.override_cnt;
        }
    }
    cmd_publish();

    int lfd = listen_on(port);
    if (lfd == -1) {
        rk_log(RK_LOG_ERR, "cannot listen on port %d: %s", port, strerror(errno));
        return 1;
    }
    rk_log(RK_LOG_INFO, "listening on port %d", port);

    int64_t next_tick = rk_mono_ns(), next_curve = next_tick;
    int curve_pending = 0;
    while (!g_stop) {
        int64_t now = rk_mono_ns();
        struct pollfd pf[1 + MAX_CLIENTS];
        int map[1 + MAX_CLIENTS], np = 0;
        pf[np].fd = lfd;
        pf[np].events = POLLIN;
        map[np++] = -1;
        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (g_cl[i].fd >= 0) {
                pf[np].fd = g_cl[i].fd;
                pf[np].events = POLLIN | (g_cl[i].off < g_cl[i].len ? POLLOUT : 0);
                map[np++] = i;
            }
        }
        int64_t wait_ns = next_tick - now;
        int wait_ms = wait_ns <= 0 ? 0 : (int)((wait_ns + 999999) / 1000000);
        int pr = poll(pf, (nfds_t)np, wait_ms);
        if (pr == -1 && errno != EINTR) {
            rk_log(RK_LOG_ERR, "poll: %s", strerror(errno));
            break;
        }
        if (pr > 0) {
            for (int i = 0; i < np; i++) {
                if (pf[i].revents == 0) {
                    continue;
                }
                if (map[i] < 0) {
                    accept_client(lfd, &g_snap);
                    continue;
                }
                client_t *c = &g_cl[map[i]];
                if (pf[i].revents & (POLLIN | POLLHUP | POLLERR)) {
                    client_read(c);
                }
                if (c->fd >= 0 && (pf[i].revents & POLLOUT)) {
                    client_flush(c);
                }
                if (c->fd >= 0 && (pf[i].revents & (POLLERR | POLLNVAL))) {
                    client_close(c, "socket error");
                }
            }
        }
        now = rk_mono_ns();
        if (now < next_tick) {
            continue;
        }
        next_tick += TICK_NS;
        if (next_tick < now) {                       /* we were late: skip the missed ticks, do not burst */
            next_tick = now + TICK_NS;
        }

        read_sources(&g_snap, now);
        braked_events(&g_snap);
        observe_channel(&g_snap, 0, now);
        observe_channel(&g_snap, 1, now);
        if (now >= next_curve) {
            next_curve = now + CURVE_NS;
            curve_update(&g_snap, now);
            curve_pending = 1;
        }

        jb_t jt, jc;
        jb_init(&jt, g_buf, sizeof g_buf / 2);
        int with_curve_ok = build_tick(&jt, &g_snap, now, 0) == 0;
        /* A tick with the curve samples is sent on the 2 Hz recompute and to a client for its first tick; build it lazily. */
        char *bufc = g_buf + sizeof g_buf / 2;
        int have_c = 0;
        for (int i = 0; i < MAX_CLIENTS; i++) {
            client_t *c = &g_cl[i];
            if (c->fd < 0) {
                continue;
            }
            if (c->len != c->off) {                  /* still sending the last one: drop this tick for this client */
                c->dropped++;
                if (now - c->pending_since_ns > STUCK_NS) {
                    client_close(c, "stuck");
                }
                continue;
            }
            int want_curve = curve_pending || c->sent_ticks == 0;
            const char *line = g_buf;
            size_t n = jt.len;
            if (want_curve && g_curve.valid) {
                if (!have_c) {
                    jb_init(&jc, bufc, sizeof g_buf / 2);
                    have_c = build_tick(&jc, &g_snap, now, 1) == 0;
                }
                if (have_c) {
                    line = bufc;
                    n = jc.len;
                } else if (!with_curve_ok) {
                    continue;
                }
            } else if (!with_curve_ok) {
                continue;
            }
            if (client_queue(c, line, n) != 0) {
                client_close(c, "tick does not fit");
                continue;
            }
            c->sent_ticks++;
            client_flush(c);
        }
        curve_pending = 0;
    }
    rk_log(RK_LOG_INFO, "stop");
    for (int i = 0; i < MAX_CLIENTS; i++) {
        client_close(&g_cl[i], "shutdown");
    }
    close(lfd);
    rk_log_cleanup();
    return 0;
}
