/* cpuhog: test tool (brief sections 7.2, 15). Class: test, runs as root.
 * Starts one busy thread per CPU in the list, each pinned to its CPU at the given FIFO priority, for the given time.
 * Used for the isolation runs: a hog below priority 50 on the channels' CPUs must change nothing; a hog above one channel
 * must make braked time out and apply EB (fails safe). Logs one line to /tmp/rakshak/logs/faults.csv when it starts. */
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/neutrino.h>
#include "rk_log.h"
#include "rk_msgs.h"
#include "rk_shm.h"

typedef struct { int cpu, prio; int64_t end_ns; volatile uint64_t spins; int err; } hog_t;
static volatile sig_atomic_t g_stop;
static void on_signal(int sig) { (void)sig; g_stop = 1; }

static void usage(void)
{
    printf("usage: cpuhog -p prio -C cpu-list -t seconds [-h]\n"
           "  -p prio      FIFO priority of the busy threads (1-63; 49 = below the channels, 51 = above)\n"
           "  -C cpus      CPUs to load, e.g. 2,3 or 1-3 (one busy thread per CPU, pinned)\n"
           "  -t seconds   how long to run\n"
           "Stops early on SIGTERM or SIGINT.\n");
}

static void *hog_main(void *arg)
{
    hog_t *h = arg;
    if (ThreadCtl(_NTO_TCTL_RUNMASK, (void *)(uintptr_t)(1u << h->cpu)) == -1) {
        h->err = errno;
        return NULL;
    }
    struct sched_param sp;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = h->prio;
    int e = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    if (e != 0) {
        h->err = e;
        return NULL;
    }
    while (!g_stop) {
        for (int i = 0; i < 200000; i++) {
            h->spins++;
        }
        if (rk_mono_ns() >= h->end_ns) {
            break;
        }
    }
    return NULL;
}

/* "2,3" or "1-3" or "0,2-3" into a mask. Returns 0 on success. */
static int parse_cpus(const char *s, unsigned *mask)
{
    *mask = 0;
    while (*s != '\0') {
        char *end;
        long a = strtol(s, &end, 10);
        if (end == s || a < 0 || a > 31) {
            return -1;
        }
        long b = a;
        s = end;
        if (*s == '-') {
            b = strtol(s + 1, &end, 10);
            if (end == s + 1 || b < a || b > 31) {
                return -1;
            }
            s = end;
        }
        for (long c = a; c <= b; c++) {
            *mask |= 1u << c;
        }
        if (*s == ',') {
            s++;
        } else if (*s != '\0') {
            return -1;
        }
    }
    return *mask != 0 ? 0 : -1;
}

int main(int argc, char **argv)
{
    int prio = 0;
    double secs = 0;
    const char *cpus = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0) {
            usage();
            return 0;
        } else if (strcmp(argv[i], "-p") == 0 && i + 1 < argc) {
            prio = atoi(argv[++i]);
        } else if (strcmp(argv[i], "-C") == 0 && i + 1 < argc) {
            cpus = argv[++i];
        } else if (strcmp(argv[i], "-t") == 0 && i + 1 < argc) {
            secs = atof(argv[++i]);
        } else {
            fprintf(stderr, "cpuhog: unknown argument '%s'\n", argv[i]);
            usage();
            return 2;
        }
    }
    unsigned mask;
    if (prio < 1 || prio > 63 || cpus == NULL || parse_cpus(cpus, &mask) != 0 || !(secs > 0)) {
        usage();
        return 2;
    }
    rk_log_init("cpuhog", 1);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    uint64_t k = 0;
    rk_shm_t fr;
    if (rk_shm_open_ro(&fr, RK_SHM_FRAMES, sizeof(rk_frames_shm_t), 0) == 0) {
        k = atomic_load_explicit(&((const rk_frames_shm_t *)fr.p)->latest_k, memory_order_acquire);
    }
    FILE *csv = rk_csv_open("faults.csv", "mono_s,k,fault,arg,detected,frames,reason,ticks", 0);
    if (csv != NULL) {
        fprintf(csv, "%.3f,%llu,cpuhog,p%d C%s %.1fs,,,,\n", (double)rk_mono_ns() / 1e9, (unsigned long long)k, prio, cpus, secs);
        fclose(csv);
    }

    hog_t h[32];
    pthread_t th[32];
    int n = 0;
    int64_t end = rk_mono_ns() + (int64_t)(secs * 1e9);
    for (int c = 0; c < 32; c++) {
        if (mask & (1u << c)) {
            memset(&h[n], 0, sizeof h[n]);
            h[n].cpu = c;
            h[n].prio = prio;
            h[n].end_ns = end;
            if (pthread_create(&th[n], NULL, hog_main, &h[n]) != 0) {
                fprintf(stderr, "cpuhog: pthread_create: %s\n", strerror(errno));
                g_stop = 1;
                break;
            }
            n++;
        }
    }
    rk_log(RK_LOG_INFO, "hogging %d CPU(s) (%s) at %dF for %.1f s, latest_k=%llu", n, cpus, prio, secs, (unsigned long long)k);
    int rc = 0;
    for (int i = 0; i < n; i++) {
        pthread_join(th[i], NULL);
        if (h[i].err != 0) {
            fprintf(stderr, "cpuhog: cpu %d: %s\n", h[i].cpu, strerror(h[i].err));
            rc = 1;
        }
    }
    rk_log(RK_LOG_INFO, "done");
    rk_log_cleanup();
    return rc;
}
