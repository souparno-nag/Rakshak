/* Seqlock for single-writer shared-memory objects (brief section 8.1). Header only.
 * Writer: seq becomes odd, release fence, copy, seq becomes even (release).
 * Reader: load seq (acquire), skip if odd, copy, acquire fence, reload seq; retry up to 3 times, else stale.
 * The payload is copied through volatile bytes so the compiler can neither tear nor elide the copy. */
#pragma once
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

#define RK_SL_RETRIES 3

typedef struct {
    _Atomic uint32_t seq;
    uint32_t _pad;
} rk_seqlock_t;

static inline void rk_sl_copy_out(void *dst, const volatile void *src, size_t n)
{
    unsigned char *d = (unsigned char *)dst;
    const volatile unsigned char *s = (const volatile unsigned char *)src;
    for (size_t i = 0; i < n; i++) {
        d[i] = s[i];
    }
}

static inline void rk_sl_copy_in(volatile void *dst, const void *src, size_t n)
{
    volatile unsigned char *d = (volatile unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    for (size_t i = 0; i < n; i++) {
        d[i] = s[i];
    }
}

/* Call once when a writer (re)opens an object: a writer that died mid-update leaves seq odd. */
static inline void rk_sl_writer_init(rk_seqlock_t *sl)
{
    uint32_t s = atomic_load_explicit(&sl->seq, memory_order_relaxed);
    if (s & 1u) {
        atomic_store_explicit(&sl->seq, s + 1u, memory_order_release);
    }
}

static inline void rk_sl_write(rk_seqlock_t *sl, void *dst, const void *src, size_t n)
{
    uint32_t s = atomic_load_explicit(&sl->seq, memory_order_relaxed);
    atomic_store_explicit(&sl->seq, s + 1u, memory_order_relaxed);   /* odd */
    atomic_thread_fence(memory_order_release);
    rk_sl_copy_in(dst, src, n);
    atomic_store_explicit(&sl->seq, s + 2u, memory_order_release);   /* even */
}

/* Returns 0 with a consistent copy in dst, or -1 if the object stayed busy or changed (treat as stale). */
static inline int rk_sl_read(const rk_seqlock_t *sl, const void *src, void *dst, size_t n)
{
    for (int attempt = 0; attempt < RK_SL_RETRIES; attempt++) {
        uint32_t s1 = atomic_load_explicit(&sl->seq, memory_order_acquire);
        if (s1 & 1u) {
            continue;
        }
        rk_sl_copy_out(dst, src, n);
        atomic_thread_fence(memory_order_acquire);
        uint32_t s2 = atomic_load_explicit(&sl->seq, memory_order_relaxed);
        if (s1 == s2) {
            return 0;
        }
    }
    return -1;
}
