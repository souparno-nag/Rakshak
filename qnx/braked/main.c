/* braked: the 2oo2 voter and brake interface (brief section 10). Class: vital. A resource manager:
 *   /dev/rakshak/brake         S_IFCHR 0600 owned by -u/-g: HELLO and VOTE devctls only; read and write give ENOSYS
 *   /dev/rakshak/brake-status  S_IFCHR 0444: read returns one status line
 * Starts in EB_LATCHED (reason INIT). A 10 ms tick watches latest_k, evaluates the votes of frame K-1 each time latest_k
 * moves to K, and writes /rakshak_brake_out (applied command, state, heartbeat, counters, event ring).
 * Blocking calls: dispatch_block (MsgReceive on its own channel) only. Single threaded. */
#include <sys/iofunc.h>
#include <sys/dispatch.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rk_log.h"
#include "rk_msgs.h"
#include "rk_params.h"
#include "rk_qnx.h"
#include "rk_shm.h"

#define TICK_NS          10000000LL
#define INPUT_LOST_NS    150000000LL
#define RELEASE_AGREE    10
#define VOTE_HIST        8

static volatile sig_atomic_t g_stop;
static void on_signal(int sig) { (void)sig; g_stop = 1; }

typedef struct {
    uint32_t state, reason, applied, agree_count;
    uint64_t last_eval_k, heartbeat;
    uint32_t cnt[8];
    rk_brake_ev_t ev[RK_BRAKE_EVENTS];
    uint32_t ev_head;
    rk_vote_t votes[2][VOTE_HIST];     /* recent votes per channel, indexed by k % VOTE_HIST (see evaluate) */
    int      have_vote[2][VOTE_HIST];
    void    *bound[2];                 /* the OCB that said HELLO for each channel */
    uint64_t seen_k;                   /* latest_k as of the last change */
    int64_t  seen_t_ns;
    int      input_lost;               /* latched for this stall already */
    uint32_t n_mismatch, n_timeout, n_chan_lost, n_input_lost, n_bad_vote;
    rk_shm_t frames, out;
    int      have_frames;
    rk_brake_out_shm_t *outp;
    FILE    *csv;
} braked_t;

static braked_t B;
static const char *const k_state_name[] = { "EB_LATCHED", "RUN" };
static const char *const k_cmd_name[] = { "NONE", "SB", "EB" };
static const char *const k_reason_name[] = { "-", "INIT", "MISMATCH", "TIMEOUT", "CHANNEL_LOST", "INPUT_LOST", "BAD_VOTE" };

static const char *reason_name(uint32_t r) { return r < 7 ? k_reason_name[r] : "?"; }

static void publish(void)
{
    rk_brake_out_t o;
    memset(&o, 0, sizeof o);
    o.heartbeat = B.heartbeat;
    o.state = B.state;
    o.reason = B.reason;
    o.applied = B.applied;
    o.agree_count = B.agree_count;
    o.last_eval_k = B.last_eval_k;
    memcpy(o.cnt, B.cnt, sizeof o.cnt);
    memcpy(o.ev, B.ev, sizeof o.ev);
    o.ev_head = B.ev_head;
    rk_sl_write(&B.outp->sl, &B.outp->d, &o, sizeof o);
}

static uint64_t current_k(void)
{
    return B.have_frames ? atomic_load_explicit(&((const rk_frames_shm_t *)B.frames.p)->latest_k, memory_order_acquire) : 0;
}

static void event(const char *what, uint32_t reason, uint32_t channel)
{
    uint64_t k = current_k();
    rk_brake_ev_t *e = &B.ev[B.ev_head % RK_BRAKE_EVENTS];
    e->k = k;
    e->mono_ns = rk_mono_ns();
    e->reason = reason;
    e->channel = channel;
    B.ev_head++;
    rk_log(RK_LOG_INFO, "%s k=%llu reason=%s channel=%d state=%s applied=%s", what, (unsigned long long)k, reason_name(reason),
           channel < 2 ? (int)channel : -1, k_state_name[B.state], k_cmd_name[B.applied]);
    if (B.csv != NULL) {
        fprintf(B.csv, "%.3f,%llu,%s,%s,%d,%s,%s\n", (double)e->mono_ns / 1e9, (unsigned long long)k, what, reason_name(reason),
                channel < 2 ? (int)channel : -1, k_state_name[B.state], k_cmd_name[B.applied]);
        fflush(B.csv);
    }
}

/* latch(r): state EB_LATCHED, applied EB. The first reason of a latched episode is the one recorded and counted:
 * repeated failures while already latched (e.g. TIMEOUT every frame after a channel died) only reset agree_count. */
static void latch(uint32_t r, uint32_t channel)
{
    if (B.state == RK_BRK_RUN) {
        B.state = RK_BRK_EB_LATCHED;
        B.reason = r;
        B.cnt[r]++;
        switch (r) {
        case RK_BR_MISMATCH: B.n_mismatch++; break;
        case RK_BR_TIMEOUT: B.n_timeout++; break;
        case RK_BR_CHANNEL_LOST: B.n_chan_lost++; break;
        case RK_BR_INPUT_LOST: B.n_input_lost++; break;
        case RK_BR_BAD_VOTE: B.n_bad_vote++; break;
        default: break;
        }
        B.applied = RK_CMD_EB;
        B.agree_count = 0;
        event("LATCH", r, channel);
    } else {
        B.applied = RK_CMD_EB;
        B.agree_count = 0;
        static int64_t last_diag_ns;   /* why a release keeps failing, at most once a second */
        int64_t now = rk_mono_ns();
        if (now - last_diag_ns > 1000000000LL) {
            last_diag_ns = now;
            rk_log(RK_LOG_INFO, "still latched; this cycle would be %s (channel %d, latest_k=%llu)", reason_name(r),
                   channel < 2 ? (int)channel : -1, (unsigned long long)current_k());
        }
    }
    publish();
}

/* ---- the 10 ms tick ---- */

/* The vote for frame ke is looked up by k: a channel votes for frame K within microseconds of its pulse, usually before
 * this 10 ms tick has even noticed K, so a single "latest vote" slot would already hold the vote for K when K-1 is due. */
static const rk_vote_t *vote_for(int c, uint64_t k)
{
    int i = (int)(k % VOTE_HIST);
    return (B.have_vote[c][i] && B.votes[c][i].k == k) ? &B.votes[c][i] : NULL;
}

static void evaluate(uint64_t ke)
{
    const rk_vote_t *a = vote_for(0, ke), *b = vote_for(1, ke);
    B.last_eval_k = ke;
    if (a == NULL || b == NULL) {
        latch(RK_BR_TIMEOUT, a == NULL ? 0u : 1u);
        return;
    }
    if (a->cmd != b->cmd || a->digest != b->digest) {
        latch(RK_BR_MISMATCH, 2);
        return;
    }
    uint32_t agreed = a->cmd;
    if (B.state == RK_BRK_RUN) {
        B.applied = agreed;
    } else if (agreed == RK_CMD_NONE && a->release_req && b->release_req) {
        if (++B.agree_count >= RELEASE_AGREE) {
            B.state = RK_BRK_RUN;
            B.reason = RK_BR_NONE;
            B.applied = RK_CMD_NONE;
            B.agree_count = 0;
            event("RELEASED", RK_BR_NONE, 2);
        }
    } else {
        B.agree_count = 0;
    }
}

static int on_tick(message_context_t *ctp, int code, unsigned flags, void *handle)
{
    (void)ctp; (void)code; (void)flags; (void)handle;
    int64_t now = rk_mono_ns();
    B.heartbeat++;
    if (!B.have_frames && (B.heartbeat % 20) == 0) {   /* inputd creates the frames object: try again every 200 ms */
        B.have_frames = rk_shm_open_ro(&B.frames, RK_SHM_FRAMES, sizeof(rk_frames_shm_t), 0) == 0;
    }
    if (B.have_frames) {
        uint64_t lk = current_k();
        if (lk != B.seen_k) {
            uint64_t prev = B.seen_k;
            B.seen_k = lk;
            B.seen_t_ns = now;
            B.input_lost = 0;
            if (prev != 0 && lk >= 2) {
                evaluate(lk - 1);
            }
        } else if (lk != 0 && !B.input_lost && now - B.seen_t_ns > INPUT_LOST_NS) {
            B.input_lost = 1;
            latch(RK_BR_INPUT_LOST, 2);
        }
    }
    publish();
    return 0;
}

/* ---- /dev/rakshak/brake ---- */

static int brake_devctl(resmgr_context_t *ctp, io_devctl_t *msg, RESMGR_OCB_T *ocb)
{
    int status = iofunc_devctl_default(ctp, msg, ocb);
    if (status != _RESMGR_DEFAULT) {
        return status;
    }
    void *data = _DEVCTL_DATA(msg->i);
    int err = EOK;
    switch (msg->i.dcmd) {
    case RK_DCMD_HELLO: {
        uint32_t c;
        if (msg->i.nbytes < (int)sizeof c) {
            err = EINVAL;
            break;
        }
        memcpy(&c, data, sizeof c);
        if (c > 1) {
            err = EINVAL;
        } else if (B.bound[c] != NULL && B.bound[c] != ocb) {
            err = EBUSY;
        } else {
            B.bound[c] = ocb;
            event("HELLO", RK_BR_NONE, c);
        }
        break;
    }
    case RK_DCMD_VOTE: {
        rk_vote_t v;
        if (msg->i.nbytes < (int)sizeof v) {
            err = EINVAL;
            break;
        }
        memcpy(&v, data, sizeof v);
        int c = (ocb == B.bound[0]) ? 0 : ((ocb == B.bound[1]) ? 1 : -1);
        if (c < 0 || v.magic != RK_MAGIC_VOTE || v.version != RK_VERSION || v.crc32 != rk_vote_crc(&v) || v.channel != (uint32_t)c) {
            latch(RK_BR_BAD_VOTE, c < 0 ? 2u : (uint32_t)c);
            err = EPERM;
            break;
        }
        B.votes[c][v.k % VOTE_HIST] = v;
        B.have_vote[c][v.k % VOTE_HIST] = 1;
        break;
    }
    default:
        return ENOSYS;
    }
    if (err != EOK) {
        return err;
    }
    memset(&msg->o, 0, sizeof msg->o);
    msg->o.ret_val = 0;
    msg->o.nbytes = 0;
    return _RESMGR_PTR(ctp, &msg->o, sizeof msg->o);
}

static int brake_close_ocb(resmgr_context_t *ctp, void *reserved, RESMGR_OCB_T *ocb)
{
    for (int c = 0; c < 2; c++) {
        if (B.bound[c] == ocb) {
            B.bound[c] = NULL;
            latch(RK_BR_CHANNEL_LOST, (uint32_t)c);
        }
    }
    return iofunc_close_ocb_default(ctp, reserved, ocb);
}

static int enosys_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb)
{
    (void)ctp; (void)msg; (void)ocb;
    return ENOSYS;
}

static int enosys_write(resmgr_context_t *ctp, io_write_t *msg, RESMGR_OCB_T *ocb)
{
    (void)ctp; (void)msg; (void)ocb;
    return ENOSYS;
}

/* ---- /dev/rakshak/brake-status ---- */

static int status_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb)
{
    int status = iofunc_read_verify(ctp, msg, ocb, NULL);
    if (status != EOK) {
        return status;
    }
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) {
        return ENOSYS;
    }
    char line[256];
    int n = snprintf(line, sizeof line, "state=%s applied=%s reason=%s k=%llu mismatch=%u timeout=%u chan_lost=%u input_lost=%u\n",
                     k_state_name[B.state], k_cmd_name[B.applied], B.state == RK_BRK_RUN ? "-" : reason_name(B.reason),
                     (unsigned long long)B.last_eval_k, B.n_mismatch, B.n_timeout, B.n_chan_lost, B.n_input_lost);
    int nleft = n - (int)ocb->offset;   /* one line: later reads on the same open see the end */
    if (nleft < 0) {
        nleft = 0;
    }
    int nbytes = (int)msg->i.nbytes < nleft ? (int)msg->i.nbytes : nleft;
    if (nbytes > 0) {
        if (resmgr_msgwrite(ctp, line + ocb->offset, (size_t)nbytes, 0) == -1) {
            return errno;
        }
        ocb->offset += nbytes;
    }
    _IO_SET_READ_NBYTES(ctp, nbytes);
    return _RESMGR_NPARTS(0);
}

static void usage(void)
{
    printf("usage: braked [-u uid] [-g gid] [-v] [-h]\n"
           "  -u uid   owner of /dev/rakshak/brake (the ATP user, default 1001)\n"
           "  -g gid   group of /dev/rakshak/brake (default 1001)\n"
           "  -v       also log to stderr\n"
           "The 2oo2 voter and brake interface. Must run as root (it attaches a path). Starts with the EB latched.\n");
}

int main(int argc, char **argv)
{
    int uid = 1001, gid = 1001, verbose = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0) {
            usage();
            return 0;
        } else if (strcmp(argv[i], "-u") == 0 && i + 1 < argc) {
            uid = atoi(argv[++i]);
        } else if (strcmp(argv[i], "-g") == 0 && i + 1 < argc) {
            gid = atoi(argv[++i]);
        } else if (strcmp(argv[i], "-v") == 0) {
            verbose = 1;
        } else {
            fprintf(stderr, "braked: unknown argument '%s'\n", argv[i]);
            usage();
            return 2;
        }
    }
    rk_log_init("braked", verbose);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    B.state = RK_BRK_EB_LATCHED;   /* P1: starts with the EB applied */
    B.reason = RK_BR_INIT;
    B.applied = RK_CMD_EB;
    B.csv = rk_csv_open("braked.csv", "t_s,k,event,reason,channel,state,applied", 1);

    int e = rk_shm_create(&B.out, RK_SHM_BRAKE_OUT, sizeof(rk_brake_out_shm_t));
    if (e != 0) {
        rk_log(RK_LOG_ERR, "cannot create %s: %s", RK_SHM_BRAKE_OUT, strerror(e));
        return 1;
    }
    B.outp = B.out.p;
    rk_sl_writer_init(&B.outp->sl);
    publish();

    dispatch_t *dpp = dispatch_create();
    if (dpp == NULL) {
        rk_log(RK_LOG_ERR, "dispatch_create: %s", strerror(errno));
        return 1;
    }
    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof rattr);
    rattr.nparts_max = 1;
    rattr.msg_max_size = 2048;
    resmgr_connect_funcs_t connect_funcs;
    resmgr_io_funcs_t io_brake, io_status;
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs, _RESMGR_IO_NFUNCS, &io_brake);
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs, _RESMGR_IO_NFUNCS, &io_status);
    io_brake.devctl = brake_devctl;
    io_brake.close_ocb = brake_close_ocb;
    io_brake.read = enosys_read;
    io_brake.write = enosys_write;
    io_status.read = status_read;
    io_status.write = enosys_write;

    iofunc_attr_t attr_brake, attr_status;
    iofunc_attr_init(&attr_brake, S_IFCHR | 0600, NULL, NULL);
    attr_brake.uid = (uid_t)uid;
    attr_brake.gid = (gid_t)gid;
    iofunc_attr_init(&attr_status, S_IFCHR | 0444, NULL, NULL);
    attr_status.uid = (uid_t)uid;
    attr_status.gid = (gid_t)gid;
    if (resmgr_attach(dpp, &rattr, "/dev/rakshak/brake", _FTYPE_ANY, 0, &connect_funcs, &io_brake, &attr_brake) == -1) {
        rk_log(RK_LOG_ERR, "resmgr_attach /dev/rakshak/brake: %s", strerror(errno));
        return 1;
    }
    if (resmgr_attach(dpp, &rattr, "/dev/rakshak/brake-status", _FTYPE_ANY, 0, &connect_funcs, &io_status, &attr_status) == -1) {
        rk_log(RK_LOG_ERR, "resmgr_attach /dev/rakshak/brake-status: %s", strerror(errno));
        return 1;
    }

    /* 10 ms tick: a pulse attached to this dispatch handle, fired by a periodic timer */
    int coid = message_connect(dpp, MSG_FLAG_SIDE_CHANNEL);
    int pcode = pulse_attach(dpp, MSG_FLAG_ALLOC_PULSE, 0, on_tick, NULL);
    if (coid == -1 || pcode == -1) {
        rk_log(RK_LOG_ERR, "tick pulse: %s", strerror(errno));
        return 1;
    }
    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, coid, SIGEV_PULSE_PRIO_INHERIT, pcode, 0);
    timer_t timer;
    struct itimerspec its;
    its.it_value.tv_sec = 0;
    its.it_value.tv_nsec = TICK_NS;
    its.it_interval = its.it_value;
    if (timer_create(CLOCK_MONOTONIC, &ev, &timer) == -1 || timer_settime(timer, 0, &its, NULL) == -1) {
        rk_log(RK_LOG_ERR, "tick timer: %s", strerror(errno));
        return 1;
    }
    event("START", RK_BR_INIT, 2);

    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    while (!g_stop) {
        dispatch_context_t *c2 = dispatch_block(ctp);
        if (c2 == NULL) {
            if (errno == EINTR) {
                continue;
            }
            rk_log(RK_LOG_ERR, "dispatch_block: %s", strerror(errno));
            break;
        }
        ctp = c2;
        dispatch_handler(ctp);
    }
    rk_log(RK_LOG_INFO, "stop");
    if (B.csv != NULL) {
        fclose(B.csv);
    }
    rk_log_cleanup();
    return 0;
}
