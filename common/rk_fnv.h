/* FNV-1a 64-bit (brief section 9.9). Header only. Feed fields one by one, never raw structs (padding). */
#pragma once
#include <stdint.h>
#include <string.h>

#define RK_FNV_OFFSET 0xcbf29ce484222325ull
#define RK_FNV_PRIME  0x100000001b3ull

static inline uint64_t rk_fnv_bytes(uint64_t h, const void *data, size_t n)
{
    const unsigned char *p = (const unsigned char *)data;
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= RK_FNV_PRIME;
    }
    return h;
}

/* Integers go in as little-endian bytes of fixed width, doubles as their IEEE-754 bit pattern. */
static inline uint64_t rk_fnv_u64(uint64_t h, uint64_t v)
{
    for (int i = 0; i < 8; i++) {
        h ^= (v >> (8 * i)) & 0xffu;
        h *= RK_FNV_PRIME;
    }
    return h;
}

static inline uint64_t rk_fnv_u32(uint64_t h, uint32_t v)
{
    for (int i = 0; i < 4; i++) {
        h ^= (v >> (8 * i)) & 0xffu;
        h *= RK_FNV_PRIME;
    }
    return h;
}

static inline uint64_t rk_fnv_f64(uint64_t h, double d)
{
    uint64_t bits;
    memcpy(&bits, &d, sizeof bits);
    return rk_fnv_u64(h, bits);
}
