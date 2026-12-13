/* Tests for common/: CRC-32/IEEE, FNV-1a 64, the seqlock (threaded torn-read stress), shared memory, message sizes,
 * line 1 data and scenarios. Runs on the host and, via make qnx-test, on the QNX VM. */
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "rk_crc32.h"
#include "rk_fnv.h"
#include "rk_msgs.h"
#include "rk_scenarios.h"
#include "rk_seqlock.h"
#include "rk_shm.h"
#include "rk_track_line1.h"

static int g_fail, g_checks;

static void expect(int cond, const char *what)
{
    g_checks++;
    if (!cond) {
        printf("FAIL %s\n", what);
        g_fail++;
    }
}

/* ---- CRC-32/IEEE ---- */
static void test_crc(void)
{
    expect(rk_crc32("123456789", 9) == 0xCBF43926u, "crc32 check value of \"123456789\" is 0xCBF43926");
    expect(rk_crc32("", 0) == 0x00000000u, "crc32 of the empty string is 0");
    expect(rk_crc32("a", 1) == 0xE8B7BE43u, "crc32 of \"a\"");
    expect(rk_crc32("The quick brown fox jumps over the lazy dog", 43) == 0x414FA339u, "crc32 of the fox sentence");
    unsigned char zeros[32] = { 0 };
    expect(rk_crc32(zeros, 32) == 0x190A55ADu, "crc32 of 32 zero bytes");
    /* Frame and vote helpers cover exactly the bytes before the crc field. */
    rk_frame_t f;
    memset(&f, 0, sizeof f);
    f.magic = RK_MAGIC_FRAME;
    f.version = RK_VERSION;
    f.k = 7;
    f.crc32 = rk_frame_crc(&f);
    uint32_t good = f.crc32;
    f._pad1 = 0xdeadbeefu;   /* after the crc field: not covered */
    expect(rk_frame_crc(&f) == good, "frame crc ignores the bytes after the crc field");
    f.v_a_mps = 1.0;
    expect(rk_frame_crc(&f) != good, "frame crc changes with the contents");
    rk_vote_t v;
    memset(&v, 0, sizeof v);
    v.magic = RK_MAGIC_VOTE;
    uint32_t vc = rk_vote_crc(&v);
    v.digest ^= 1u;
    expect(rk_vote_crc(&v) != vc, "vote crc covers the digest");
}

/* ---- FNV-1a 64 ---- */
static void test_fnv(void)
{
    expect(rk_fnv_bytes(RK_FNV_OFFSET, "", 0) == 0xcbf29ce484222325ull, "fnv1a64 of \"\"");
    expect(rk_fnv_bytes(RK_FNV_OFFSET, "a", 1) == 0xaf63dc4c8601ec8cull, "fnv1a64 of \"a\"");
    expect(rk_fnv_bytes(RK_FNV_OFFSET, "foobar", 6) == 0x85944171f73967e8ull, "fnv1a64 of \"foobar\"");
    /* Field-wise helpers equal the byte-wise definition on little-endian serialisation. */
    uint64_t h1 = rk_fnv_u64(RK_FNV_OFFSET, 0x0102030405060708ull);
    const unsigned char le[8] = { 8, 7, 6, 5, 4, 3, 2, 1 };
    expect(h1 == rk_fnv_bytes(RK_FNV_OFFSET, le, 8), "fnv u64 feeds little-endian bytes");
    uint64_t h2 = rk_fnv_u32(RK_FNV_OFFSET, 0x01020304u);
    const unsigned char le4[4] = { 4, 3, 2, 1 };
    expect(h2 == rk_fnv_bytes(RK_FNV_OFFSET, le4, 4), "fnv u32 feeds little-endian bytes");
    expect(rk_fnv_f64(RK_FNV_OFFSET, 1.0) == rk_fnv_u64(RK_FNV_OFFSET, 0x3FF0000000000000ull), "fnv f64 hashes the IEEE-754 bits");
    expect(rk_fnv_f64(RK_FNV_OFFSET, 0.0) != rk_fnv_f64(RK_FNV_OFFSET, -0.0), "fnv f64 distinguishes -0.0 (bit exact)");
}

/* ---- seqlock: a writer fills 64 words with one value; a reader must never see a mix ---- */
#define SL_WORDS 64
typedef struct { rk_seqlock_t sl; uint64_t w[SL_WORDS]; } sl_obj_t;

static sl_obj_t g_obj;
static volatile int g_writer_done;
#define SL_WRITES 200000

static void *sl_writer(void *arg)
{
    (void)arg;
    uint64_t buf[SL_WORDS];
    for (uint64_t n = 1; n <= SL_WRITES; n++) {
        for (int i = 0; i < SL_WORDS; i++) {
            buf[i] = n;
        }
        rk_sl_write(&g_obj.sl, g_obj.w, buf, sizeof buf);
        if ((n & 15u) == 0) {
            sched_yield();
        }
    }
    g_writer_done = 1;
    return NULL;
}

static void test_seqlock(void)
{
    /* Single-threaded semantics. */
    sl_obj_t o;
    memset(&o, 0, sizeof o);
    uint64_t in[SL_WORDS], out[SL_WORDS];
    for (int i = 0; i < SL_WORDS; i++) {
        in[i] = 42;
    }
    rk_sl_write(&o.sl, o.w, in, sizeof in);
    expect(rk_sl_read(&o.sl, o.w, out, sizeof out) == 0 && memcmp(in, out, sizeof in) == 0, "seqlock read returns what was written");
    expect((atomic_load(&o.sl.seq) & 1u) == 0, "seq is even after a write");
    atomic_store(&o.sl.seq, 5u);   /* writer died mid-update */
    expect(rk_sl_read(&o.sl, o.w, out, sizeof out) == -1, "odd seq reads as stale after 3 retries");
    rk_sl_writer_init(&o.sl);
    expect((atomic_load(&o.sl.seq) & 1u) == 0 && rk_sl_read(&o.sl, o.w, out, sizeof out) == 0, "writer_init repairs an odd seq");

    /* Two threads. */
    memset(&g_obj, 0, sizeof g_obj);
    g_writer_done = 0;
    pthread_t th;
    if (pthread_create(&th, NULL, sl_writer, NULL) != 0) {
        expect(0, "create writer thread");
        return;
    }
    long ok = 0, stale = 0, torn = 0;
    uint64_t last = 0;
    long backwards = 0;
    while (!g_writer_done) {
        uint64_t buf[SL_WORDS];
        if (rk_sl_read(&g_obj.sl, g_obj.w, buf, sizeof buf) == 0) {
            ok++;
            for (int i = 1; i < SL_WORDS; i++) {
                if (buf[i] != buf[0]) {
                    torn++;
                    break;
                }
            }
            if (buf[0] < last) {
                backwards++;
            }
            last = buf[0];
        } else {
            stale++;
        }
    }
    pthread_join(th, NULL);
    printf("  seqlock stress: %ld good reads, %ld stale reads, %ld torn, %ld going backwards (%d writes)\n", ok, stale, torn, backwards, SL_WRITES);
    expect(torn == 0, "seqlock: no torn reads");
    expect(backwards == 0, "seqlock: values never go backwards");
    expect(ok > 100, "seqlock: reader got many consistent reads");
}

/* ---- shared memory ---- */
static void test_shm(void)
{
    char name[64];
    snprintf(name, sizeof name, "/rakshak_test_%d", (int)getpid());
    rk_shm_t w, r, r2;
    rk_shm_unlink(name);
    expect(rk_shm_open_ro(&r, name, 4096, 0) != 0, "open_ro of a missing object fails when not waiting");
    expect(rk_shm_open_ro(&r, name, 4096, 120) == ETIMEDOUT, "open_ro times out when the writer never shows up");
    expect(rk_shm_create(&w, name, 4096) == 0, "create");
    memset(w.p, 0, 4096);
    ((unsigned char *)w.p)[100] = 0x5a;
    expect(rk_shm_open_ro(&r, name, 4096, 1000) == 0, "reader opens an existing object");
    expect(((const unsigned char *)r.p)[100] == 0x5a, "reader sees the writer's bytes");
    ((unsigned char *)w.p)[100] = 0x77;
    expect(((const unsigned char *)r.p)[100] == 0x77, "reader sees later writes (shared mapping)");
    /* A restarted writer reopens without truncating. */
    rk_shm_close(&w);
    expect(rk_shm_create(&w, name, 4096) == 0 && ((unsigned char *)w.p)[100] == 0x77, "recreate keeps the contents");
    expect(rk_shm_open_ro(&r2, name, 8192, 0) != 0, "open_ro of a too-small object does not succeed");
    rk_shm_close(&r2);
    rk_shm_close(&r);
    rk_shm_close(&w);
    expect(rk_shm_unlink(name) == 0, "unlink");
    /* The frames object as inputd will use it. */
    snprintf(name, sizeof name, "/rakshak_test_fr_%d", (int)getpid());
    rk_shm_t fr;
    expect(rk_shm_create(&fr, name, sizeof(rk_frames_shm_t)) == 0, "create frames-sized object");
    rk_frames_shm_t *fs = fr.p;
    expect(atomic_load(&fs->latest_k) == 0, "a new frames object starts with latest_k = 0");
    atomic_store_explicit(&fs->latest_k, 5, memory_order_release);
    rk_shm_close(&fr);
    expect(rk_shm_create(&fr, name, sizeof(rk_frames_shm_t)) == 0 && atomic_load(&((rk_frames_shm_t *)fr.p)->latest_k) == 5,
           "restarted inputd sees latest_k and can continue from latest_k + 1");
    rk_shm_close(&fr);
    rk_shm_unlink(name);
}

/* ---- message sizes (also asserted at compile time) ---- */
static void test_msgs(void)
{
    expect(sizeof(rk_frame_t) == 424, "rk_frame_t is 424 bytes");
    expect(sizeof(rk_vote_t) == 120, "rk_vote_t is 120 bytes");
    expect(offsetof(rk_frame_t, crc32) == 416, "frame crc32 at offset 416");
    expect(offsetof(rk_vote_t, crc32) == 112, "vote crc32 at offset 112");
    expect(offsetof(rk_vote_t, channel) == 16, "vote channel at offset 16 (excluded from the digest)");
    expect(sizeof(rk_frames_shm_t) == 16 + 64 * 424, "frames object size");
    expect(offsetof(rk_frames_shm_t, slot) == 16, "frame slots 8-byte aligned after latest_k");
}

/* ---- line 1 and scenarios ---- */
static void test_line(void)
{
    expect(fabs(rk_l1_mrsp_at(500.0) - 60.0 * RK_KMH) < 1e-12, "MRSP 60 km/h at 500 m");
    expect(fabs(rk_l1_mrsp_at(1000.0) - 110.0 * RK_KMH) < 1e-12, "MRSP 110 km/h from 1000 m");
    expect(fabs(rk_l1_mrsp_at(4500.0) - 75.0 * RK_KMH) < 1e-12, "MRSP 75 km/h at 4500 m");
    expect(fabs(rk_l1_mrsp_at(11500.0) - 60.0 * RK_KMH) < 1e-12, "MRSP 60 km/h at 11500 m");
    expect(fabs(rk_l1_mrsp_over(1100.0, 1200.0) - 110.0 * RK_KMH) < 1e-12, "rear clear of the 60 zone: 110");
    expect(fabs(rk_l1_mrsp_over(900.0, 1100.0) - 60.0 * RK_KMH) < 1e-12, "rear still in the 60 zone: 60");
    expect(rk_l1_grad(NULL, 7999.9) == 0.0 && fabs(rk_l1_grad(NULL, 8000.0) + 1.0 / 150.0) < 1e-15
           && fabs(rk_l1_grad(NULL, 9999.9) + 1.0 / 150.0) < 1e-15 && rk_l1_grad(NULL, 10000.0) == 0.0, "gradient 1 in 150 falling over [8000, 10000)");
    expect(rk_l1_sig_pos[1] == 3000.0 && rk_l1_sig_pos[5] == 11900.0, "S2 at 3000, S6 at 11900");
    expect(rk_l1_tag_pos[0] == 650.0 && rk_l1_tag_pos[1] == 1000.0 && rk_l1_tag_pos[3] == 2950.0 && rk_l1_tag_pos[15] == 11850.0, "tags");
    int mono = 1;
    for (int i = 1; i < RK_L1_N_TAG; i++) {
        mono = mono && rk_l1_tag_pos[i] > rk_l1_tag_pos[i - 1];
    }
    expect(mono, "tag positions increase");
    double p;
    expect(rk_l1_next_signal(2999.0, &p) == 1 && p == 3000.0, "next signal after 2999 m is S2");
    expect(rk_l1_next_signal(12000.0, &p) == -1, "no signal after the end of the line");
}

static void test_scenarios(void)
{
    static const char *const names[] = { "normal", "spad", "spad_sbfail", "base", "campaign", "radio_loss" };
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++) {
        char msg[64];
        snprintf(msg, sizeof msg, "scenario %s exists", names[i]);
        expect(rk_scenario_find(names[i]) != NULL, msg);
    }
    expect(rk_scenario_find("nope") == NULL, "unknown scenario is NULL");
    const rk_scenario_t *s = rk_scenario_find("spad");
    expect(s && s->pilot == RK_PILOT_INATTENTIVE && s->forced_aspect[1] == RK_ASPECT_RED && s->forced_aspect[0] == 0 && s->start_tag == 0, "spad: INATTENTIVE, S2 forced RED, starts at T0");
    s = rk_scenario_find("spad_sbfail");
    expect(s && s->sb_fail_from_s == 0.0, "spad_sbfail: sb_fail from t = 0");
    s = rk_scenario_find("campaign");
    expect(s && s->pilot == RK_PILOT_HOLD && s->forced_aspect[0] == RK_ASPECT_RED, "campaign: HOLD, S1 forced RED");
    s = rk_scenario_find("radio_loss");
    expect(s && s->pilot == RK_PILOT_OBEY && s->forced_aspect[2] == RK_ASPECT_RED && s->radio_off_from_s == 60.0 && s->radio_off_to_s == 80.0, "radio_loss: S3 RED, radio off 60-80 s");
    s = rk_scenario_find("rear_end");
    expect(s && s->pilot == RK_PILOT_AGGRESSIVE && s->start_tag == 6 && s->forced_aspect[2] == RK_FORCE_UNKNOWN && s->forced_aspect[1] == 0,
           "rear_end: AGGRESSIVE, starts on the 5,000 m tag, S3 forced UNKNOWN");
    expect(s && s->b_present && s->b_dir == 1 && s->b_front_m == 6700.0 && s->b_len_m == 400.0 && s->b_v_mps == 0.0,
           "rear_end: train B stands, same direction, front 6,700 m, length 400 m");
    expect(rk_forced_aspect(RK_FORCE_UNKNOWN) == RK_ASPECT_UNKNOWN && rk_forced_aspect(RK_ASPECT_RED) == RK_ASPECT_RED && rk_forced_is_danger(RK_FORCE_UNKNOWN)
               && rk_forced_is_danger(RK_ASPECT_RED) && !rk_forced_is_danger(0) && !rk_forced_is_danger(RK_ASPECT_GREEN),
           "forced aspects: UNKNOWN and RED are danger, 0 is automatic");
    s = rk_scenario_find("adhesion_ai");
    expect(s && s->pilot == RK_PILOT_INATTENTIVE && s->forced_aspect[1] == RK_ASPECT_RED && s->f_adh == 0.75 && s->rain == 1 && s->sb_fail_from_s < 0.0,
           "adhesion_ai: spad on slippery rail (f_adh 0.75, rain), service brake works");
    s = rk_scenario_find("adhesion_ai_sbfail");
    expect(s && s->f_adh == 0.75 && s->rain == 1 && s->sb_fail_from_s == 0.0, "adhesion_ai_sbfail: the same with the service brake failed from t = 0");
    s = rk_scenario_find("spad");
    expect(s && !s->b_present, "scenarios without B have no train B");
    expect(rk_scenario_index(rk_scenario_find("base")) >= 0, "scenario index");
}

int main(void)
{
    printf("crc\n");       test_crc();
    printf("fnv\n");       test_fnv();
    printf("seqlock\n");   test_seqlock();
    printf("shm\n");       test_shm();
    printf("msgs\n");      test_msgs();
    printf("line1\n");     test_line();
    printf("scenarios\n"); test_scenarios();
    printf("%d checks, %d failures\n%s\n", g_checks, g_fail, g_fail == 0 ? "PASS" : "FAIL");
    return g_fail == 0 ? 0 : 1;
}
