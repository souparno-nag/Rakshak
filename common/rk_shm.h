/* POSIX shared memory helpers (brief section 8.1) and a monotonic clock. Objects appear under /dev/shmem on QNX.
 * One writer per object creates it (mode 0644, never truncated if it already exists); readers open read-only
 * and retry until it exists. */
#pragma once
#include <stddef.h>
#include <stdint.h>

typedef struct {
    void  *p;
    size_t size;
    int    fd;
} rk_shm_t;

/* Create (or reopen without truncating) and map read-write. Returns 0 or an errno value. */
int  rk_shm_create(rk_shm_t *s, const char *name, size_t size);
/* Open read-only and map. Retries every 50 ms until the object exists and is large enough.
 * timeout_ms: 0 = try once, <0 = retry forever. Returns 0, ENOENT/ETIMEDOUT when not found, or another errno. */
int  rk_shm_open_ro(rk_shm_t *s, const char *name, size_t size, int timeout_ms);
void rk_shm_close(rk_shm_t *s);
int  rk_shm_unlink(const char *name);

int64_t rk_mono_ns(void);
void    rk_sleep_ms(int ms);
