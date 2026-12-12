/* Per-process logging (brief section 12): pid file in /tmp/rakshak/run, slog2 buffer set named after the process
 * (QNX only; other hosts log to stderr), a CSV event log in /tmp/rakshak/logs. Header only; one process, one TU.
 * Logging failures never stop a process: they are reported on stderr once and ignored. */
#pragma once
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __QNX__
#include <sys/slog2.h>
#endif

#define RK_RUN_DIR "/tmp/rakshak/run"
#define RK_LOG_DIR "/tmp/rakshak/logs"

#define RK_LOG_ERR  0
#define RK_LOG_WARN 1
#define RK_LOG_INFO 2

static char rk_log_name_[32];
static int  rk_log_verbose_;      /* also echo to stderr */
#ifdef __QNX__
static slog2_buffer_t rk_log_buf_;
#endif

static inline int rk_mkdir_p(const char *path)
{
    char tmp[256];
    size_t n = strlen(path);
    if (n == 0 || n >= sizeof tmp) {
        return EINVAL;
    }
    memcpy(tmp, path, n + 1);
    for (size_t i = 1; i <= n; i++) {
        if (tmp[i] == '/' || tmp[i] == '\0') {
            char c = tmp[i];
            tmp[i] = '\0';
            if (mkdir(tmp, 0777) == -1 && errno != EEXIST) {
                return errno;
            }
            tmp[i] = c;
        }
    }
    return 0;
}

static inline void rk_log(int sev, const char *fmt, ...)
{
    char msg[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
#ifdef __QNX__
    if (rk_log_buf_ != NULL) {
        uint8_t s = sev == RK_LOG_ERR ? SLOG2_ERROR : (sev == RK_LOG_WARN ? SLOG2_WARNING : SLOG2_INFO);
        slog2f(rk_log_buf_, 0, s, "%s", msg);
    }
#endif
    if (rk_log_verbose_ || sev != RK_LOG_INFO) {
        fprintf(stderr, "%s: %s\n", rk_log_name_, msg);
    }
}

/* Creates the directories, writes the pid file and registers the slog2 buffer set. Returns 0 (problems are
 * reported but not fatal). */
static inline int rk_log_init(const char *name, int verbose)
{
    snprintf(rk_log_name_, sizeof rk_log_name_, "%s", name);
    rk_log_verbose_ = verbose;
    int e = rk_mkdir_p(RK_RUN_DIR);
    if (e == 0) {
        e = rk_mkdir_p(RK_LOG_DIR);
    }
    if (e != 0) {
        fprintf(stderr, "%s: cannot create /tmp/rakshak dirs: %s\n", name, strerror(e));
    }
    char path[128];
    snprintf(path, sizeof path, RK_RUN_DIR "/%s.pid", name);
    FILE *f = fopen(path, "w");
    if (f != NULL) {
        fprintf(f, "%d\n", (int)getpid());
        fclose(f);
    } else {
        fprintf(stderr, "%s: cannot write %s: %s\n", name, path, strerror(errno));
    }
#ifdef __QNX__
    slog2_buffer_set_config_t cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.num_buffers = 1;
    cfg.verbosity_level = SLOG2_INFO;
    cfg.buffer_set_name = rk_log_name_;
    cfg.buffer_config[0].buffer_name = "main";
    cfg.buffer_config[0].num_pages = 32;   /* 4 kB pages: a once-a-second log must outlast a long run */
    if (slog2_register(&cfg, &rk_log_buf_, 0) != 0) {
        fprintf(stderr, "%s: slog2_register failed: %s\n", name, strerror(errno));
        rk_log_buf_ = NULL;
    }
#endif
    return 0;
}

static inline void rk_log_cleanup(void)
{
    char path[128];
    snprintf(path, sizeof path, RK_RUN_DIR "/%s.pid", rk_log_name_);
    (void)unlink(path);
}

/* Open a CSV file in the log directory. truncate=1: new file with header; 0: append, header only if the file is new. */
static inline FILE *rk_csv_open(const char *fname, const char *header, int truncate)
{
    char path[160];
    snprintf(path, sizeof path, RK_LOG_DIR "/%s", fname);
    int existed = access(path, F_OK) == 0;
    FILE *f = fopen(path, truncate ? "w" : "a");
    if (f == NULL) {
        fprintf(stderr, "%s: cannot open %s: %s\n", rk_log_name_, path, strerror(errno));
        return NULL;
    }
    if (truncate || !existed) {
        fprintf(f, "%s\n", header);
        fflush(f);
    }
    return f;
}
