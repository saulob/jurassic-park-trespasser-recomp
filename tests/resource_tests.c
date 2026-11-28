/*
 * Resource preparation (headless, the same source runs on Linux): the worker pool's lifetime, deduplication, bounds,
 * cancellation and inline runs; texture preparation against the reference converters and mipmaps, with textures
 * changed, destroyed or dropped while their job waits; the shader/pipeline cache file's validation; and the threaded
 * frame metrics (overlapping Present, queue high water by packet and by frame).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <time.h>
#include <unistd.h>
#endif

#include "ddraw/d3d_translate.h"
#include "frame_metrics.h"
#include "jpt_blob_cache.h"
#include "jpt_fs.h"
#include "jpt_render_queue.h"
#include "jpt_worker_pool.h"
#include "resource_workers.h"
#include "texture_prep.h"

static int g_checks, g_failures;

#define CHECK(cond, ...)                                                                                               \
    do {                                                                                                               \
        g_checks++;                                                                                                    \
        if (!(cond)) {                                                                                                 \
            g_failures++;                                                                                              \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                                \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
        }                                                                                                              \
    } while (0)

static void sleep_ms(int ms) {
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
#endif
}

/* ---- the worker pool ---- */

static volatile long g_gate_open;
static volatile long g_gates_inside;

static void atomic_add(volatile long* v, long n) {
#ifdef _WIN32
    InterlockedExchangeAdd(v, n);
#else
    __atomic_fetch_add(v, n, __ATOMIC_SEQ_CST);
#endif
}

static long atomic_get(volatile long* v) {
#ifdef _WIN32
    return InterlockedCompareExchange(v, 0, 0);
#else
    return __atomic_load_n(v, __ATOMIC_SEQ_CST);
#endif
}

static void atomic_set(volatile long* v, long n) {
#ifdef _WIN32
    InterlockedExchange(v, n);
#else
    __atomic_store_n(v, n, __ATOMIC_SEQ_CST);
#endif
}

static void gate_job(void* ctx) {
    (void)ctx;
    atomic_add(&g_gates_inside, 1);
    while (!atomic_get(&g_gate_open)) sleep_ms(1);
}

static void count_job(void* ctx) { atomic_add((volatile long*)ctx, 1); }

/* Occupies every worker until open_gates(). */
static void close_gates(jpt_worker_pool_t* p, jpt_wp_job_t** held, unsigned n) {
    atomic_set(&g_gate_open, 0);
    atomic_set(&g_gates_inside, 0);
    for (unsigned i = 0; i < n; i++) held[i] = jpt_wp_submit(p, 0, gate_job, NULL);
    for (int spin = 0; spin < 5000 && atomic_get(&g_gates_inside) < (long)n; spin++) sleep_ms(1);
}

static void open_gates(jpt_worker_pool_t* p, jpt_wp_job_t** held, unsigned n) {
    atomic_set(&g_gate_open, 1);
    for (unsigned i = 0; i < n; i++) {
        jpt_wp_wait(p, held[i]);
        jpt_wp_release(p, held[i]);
    }
}

static void test_pool_lifecycle(void) {
    jpt_wp_config_t cfg = { 2, 0 };
    jpt_worker_pool_t* p;
    jpt_wp_job_t* held[2];
    jpt_wp_job_t* queued[4];
    jpt_wp_stats_t st;
    volatile long ran = 0;
    CHECK(jpt_wp_auto_threads(1) == 1 && jpt_wp_auto_threads(4) == 1 && jpt_wp_auto_threads(5) == 2 &&
              jpt_wp_auto_threads(8) == 3 && jpt_wp_auto_threads(64) == 3,
          "automatic worker count keeps three cores for the game, render and audio threads");
    CHECK(jpt_wp_logical_processors() >= 1, "processor count");
    p = jpt_wp_create(&cfg);
    CHECK(p && jpt_wp_threads(p) == 2, "two workers");
    if (!p) return;
    close_gates(p, held, 2);
    CHECK(atomic_get(&g_gates_inside) == 2, "both workers busy");
    for (int i = 0; i < 4; i++) queued[i] = jpt_wp_submit(p, 0, count_job, (void*)&ran);
    for (int i = 0; i < 4; i++) jpt_wp_release(p, queued[i]);
    atomic_set(&g_gate_open, 1);
    for (int i = 0; i < 2; i++) jpt_wp_release(p, held[i]);
    jpt_wp_destroy(p);
    CHECK(atomic_get(&ran) <= 4, "destroy cancels or finishes queued jobs, never runs one twice (%ld)", atomic_get(&ran));
    p = jpt_wp_create(&cfg);
    jpt_wp_get_stats(p, &st);
    CHECK(st.submitted == 0 && st.threads == 2, "fresh statistics");
    jpt_wp_destroy(p);
    jpt_wp_destroy(NULL);
}

static void test_pool_run_and_wait(void) {
    jpt_wp_config_t cfg = { 3, 0 };
    jpt_worker_pool_t* p = jpt_wp_create(&cfg);
    jpt_wp_job_t* jobs[48];
    volatile long counts[48];
    jpt_wp_stats_t st;
    int all_once = 1, handled = 0;
    if (!p) {
        CHECK(0, "pool");
        return;
    }
    for (int round = 0; round < 20; round++) {
        memset((void*)counts, 0, sizeof counts);
        for (int i = 0; i < 48; i++) jobs[i] = jpt_wp_submit(p, 0, count_job, (void*)&counts[i]);
        for (int i = 0; i < 48; i++) {
            if (jobs[i]) {
                jpt_wp_wait(p, jobs[i]);
                jpt_wp_release(p, jobs[i]);
                handled++;
            } else {
                counts[i] = 1;
            }
            if (counts[i] != 1) all_once = 0;
        }
    }
    jpt_wp_get_stats(p, &st);
    CHECK(all_once, "every job ran exactly once");
    CHECK(st.run_on_workers + st.run_inline == (unsigned long long)handled, "runs %llu + %llu == %d", st.run_on_workers,
          st.run_inline, handled);
    jpt_wp_destroy(p);
}

static void test_pool_dedup_bounds_cancel(void) {
    jpt_wp_config_t cfg = { 1, 6 };
    jpt_worker_pool_t* p = jpt_wp_create(&cfg);
    jpt_wp_job_t* held[1];
    jpt_wp_job_t *a, *b, *c, *extra[8];
    jpt_wp_stats_t st;
    volatile long ran_a = 0, ran_c = 0, ran_extra = 0;
    int refused = 0, accepted = 0;
    if (!p) {
        CHECK(0, "pool");
        return;
    }
    close_gates(p, held, 1);
    a = jpt_wp_submit(p, 42, count_job, (void*)&ran_a);
    b = jpt_wp_submit(p, 42, count_job, (void*)&ran_a);
    CHECK(a && a == b && jpt_wp_job_ctx(b) == (void*)&ran_a, "the same key while queued is one job");
    c = jpt_wp_submit(p, 0, count_job, (void*)&ran_c);
    CHECK(jpt_wp_cancel(p, c) == 1, "a queued job cancels");
    jpt_wp_release(p, c);
    CHECK(jpt_wp_cancel(p, a) == 0, "a job another holder shares is not cancelled");
    for (int i = 0; i < 8; i++) {
        extra[i] = jpt_wp_submit(p, 0, count_job, (void*)&ran_extra);
        if (extra[i]) accepted++;
        else refused++;
    }
    CHECK(refused > 0 && accepted + 2 <= 6, "the job bound refuses work (accepted %d, refused %d)", accepted, refused);
    CHECK(jpt_wp_wait(p, a) == JPT_WP_RAN_HERE, "a job no worker started runs on the waiting thread");
    jpt_wp_release(p, a);
    jpt_wp_release(p, b);
    open_gates(p, held, 1);
    for (int i = 0; i < 8; i++)
        if (extra[i]) {
            jpt_wp_wait(p, extra[i]);
            jpt_wp_release(p, extra[i]);
        }
    jpt_wp_get_stats(p, &st);
    CHECK(ran_a == 1 && ran_c == 0 && ran_extra == accepted, "ran a %ld, c %ld, extra %ld", ran_a, ran_c, ran_extra);
    CHECK(st.deduplicated == 1 && st.cancelled == 1 && st.rejected == (unsigned long long)refused, "statistics");
    CHECK(st.queue_high_water <= 6, "queue high water %u within the bound", st.queue_high_water);
    jpt_wp_destroy(p);
}

/* ---- texture preparation ---- */

typedef struct {
    int format;
    unsigned w, h, pitch;
    int keyed;
    uint32_t key_low, key_high;
} tex_case_t;

static uint32_t g_rand = 12345u;

static uint32_t next_rand(void) {
    g_rand = g_rand * 1664525u + 1013904223u;
    return g_rand >> 8;
}

static void fill_texture(uint8_t* bits, const tex_case_t* c) {
    for (size_t i = 0; i < (size_t)c->pitch * c->h; i++) bits[i] = (uint8_t)next_rand();
    if (c->format == D3DT_FMT_ARGB1555 || c->format == D3DT_FMT_ARGB4444)
        for (unsigned y = 0; y < c->h; y++)
            for (unsigned x = 0; x < c->w / 3; x++) memset(bits + (size_t)y * c->pitch + (size_t)x * 2, 0, 2);
}

static void make_params(const tex_case_t* c, tp_params_t* p) {
    memset(p, 0, sizeof *p);
    p->width = c->w;
    p->height = c->h;
    p->levels = d3dt_mip_count(c->w, c->h);
    p->pitch = c->pitch;
    p->format = c->format;
    p->keyed = c->keyed;
    p->key_low = c->key_low;
    p->key_high = c->key_high;
    if (c->format == D3DT_FMT_PAL8) {
        uint32_t sum = 2166136261u;
        for (int i = 0; i < 256; i++) {
            p->palette[i] = 0xFF000000u | next_rand();
            sum = (sum ^ p->palette[i]) * 16777619u;
        }
        p->palette_sum = sum;
    }
}

/* The renderer's own conversion, written out with the reference (non-SIMD) loops. */
static void reference_chain(const tp_params_t* p, const uint8_t* bits, uint32_t* chain, int* alpha_kind) {
    uint32_t* level = chain;
    for (unsigned y = 0; y < p->height; y++) {
        const uint8_t* in = bits + (size_t)y * p->pitch;
        if (p->format == D3DT_FMT_PAL8)
            d3dt_convert_row_pal8(in, chain + (size_t)y * p->width, p->width, p->palette, p->keyed, p->key_low, p->key_high);
        else
            d3dt_convert_row_reference(p->format, in, chain + (size_t)y * p->width, p->width, p->keyed, p->key_low,
                                       p->key_high);
    }
    *alpha_kind = d3dt_alpha_kind_reference(chain, (size_t)p->width * p->height);
    for (unsigned i = 1; i < p->levels; i++) {
        unsigned lw, lh;
        d3dt_mip_size(p->width, p->height, i - 1, &lw, &lh);
        d3dt_mip_downsample_reference(level, lw, lh, *alpha_kind, level + (size_t)lw * lh);
        level += (size_t)lw * lh;
    }
}

static const tex_case_t k_cases[] = {
    { D3DT_FMT_RGB565, 64, 32, 160, 0, 0, 0 },     { D3DT_FMT_XRGB1555, 32, 32, 64, 0, 0, 0 },
    { D3DT_FMT_ARGB1555, 128, 64, 256, 0, 0, 0 },  { D3DT_FMT_ARGB4444, 64, 64, 136, 0, 0, 0 },
    { D3DT_FMT_RGB565, 32, 16, 64, 1, 0x0000, 0x0841 }, { D3DT_FMT_PAL8, 64, 64, 72, 1, 0, 3 },
    { D3DT_FMT_XRGB4444, 16, 8, 32, 0, 0, 0 },     { D3DT_FMT_RGB565, 256, 256, 512, 0, 0, 0 },
};

static void test_prep_equivalence(void) {
    int owners[8] = { 0 };
    for (unsigned k = 0; k < sizeof k_cases / sizeof k_cases[0]; k++) {
        const tex_case_t* c = &k_cases[k];
        uint8_t* bits = (uint8_t*)malloc((size_t)c->pitch * c->h);
        tp_params_t p;
        tp_result_t r;
        uint32_t* expect;
        int alpha = -1, took;
        size_t texels;
        fill_texture(bits, c);
        make_params(c, &p);
        texels = d3dt_mip_chain_texels(p.width, p.height, p.levels);
        expect = (uint32_t*)malloc(texels * 4u);
        reference_chain(&p, bits, expect, &alpha);
        CHECK(tp_submit(&owners[k], &p, bits) == 1, "case %u submitted", k);
        took = tp_take(&owners[k], &p, bits, &r);
        CHECK(took == 1, "case %u taken", k);
        if (took) {
            CHECK(!memcmp(r.chain, expect, texels * 4u), "case %u: the workers' texels and mipmaps equal the reference", k);
            CHECK(r.alpha_kind == alpha, "case %u: alpha class %d, expected %d", k, r.alpha_kind, alpha);
            CHECK(r.hash == d3dt_rows_hash(bits, c->pitch, (unsigned)d3dt_format_bytes(c->format), 0, 0, c->w, c->h,
                                           p.palette_sum, p.keyed, p.key_low, p.key_high),
                  "case %u: change hash equals the renderer's", k);
            tp_finish(&owners[k]);
        }
        {
            uint32_t* now = (uint32_t*)malloc(texels * 4u);
            int kind = -1;
            tp_prepare_now(&p, bits, c->pitch, now, &kind, NULL, NULL);
            CHECK(!memcmp(now, expect, texels * 4u) && kind == alpha, "case %u: the guest-thread path matches too", k);
            free(now);
        }
        free(expect);
        free(bits);
    }
}

static void test_prep_changes_while_queued(void) {
    jpt_worker_pool_t* pool = rw_pool();
    const tex_case_t c = { D3DT_FMT_ARGB4444, 64, 64, 128, 0, 0, 0 };
    uint8_t bits[128 * 64];
    jpt_wp_job_t* held[4];
    unsigned workers = rw_threads();
    int owner_mutated = 0, owner_destroyed = 0, owner_palette = 0, owner_key = 0, owners_level[3] = { 0, 0, 0 };
    tp_params_t p, q;
    tp_result_t r;
    tp_state_t st;
    if (!pool || workers > 4) {
        CHECK(0, "workers");
        return;
    }
    fill_texture(bits, &c);
    make_params(&c, &p);
    close_gates(pool, held, workers);

    CHECK(tp_submit(&owner_mutated, &p, bits), "mutated: submitted");
    bits[100] ^= 0x5A;
    CHECK(tp_take(&owner_mutated, &p, bits, &r) == 0, "a texture written after its job started is never used stale");

    CHECK(tp_submit(&owner_destroyed, &p, bits), "destroyed: submitted");
    tp_forget(&owner_destroyed);
    CHECK(tp_take(&owner_destroyed, &p, bits, &r) == 0, "a destroyed texture's job is gone");

    q = p;
    q.format = D3DT_FMT_PAL8;
    q.pitch = 64;
    q.palette_sum = 1u;
    CHECK(tp_submit(&owner_palette, &q, bits), "palette: submitted");
    q.palette[7] ^= 1u;
    q.palette_sum = 2u;
    CHECK(tp_take(&owner_palette, &q, bits, &r) == 0, "a new palette needs a new preparation");

    q = p;
    CHECK(tp_submit(&owner_key, &q, bits), "key: submitted");
    q.keyed = 1;
    q.key_high = 0x0FFF;
    CHECK(tp_take(&owner_key, &q, bits, &r) == 0, "a new colour key needs a new preparation");

    for (int i = 0; i < 3; i++) CHECK(tp_submit(&owners_level[i], &p, bits), "level change: submitted");
    tp_forget_all();
    tp_get_state(&st);
    CHECK(st.in_flight == 0 && st.bytes == 0, "a level change or device loss drops every job (in flight %u, %zu bytes)",
          st.in_flight, st.bytes);
    for (int i = 0; i < 3; i++) CHECK(tp_take(&owners_level[i], &p, bits, &r) == 0, "nothing left to take");

    open_gates(pool, held, workers);
    tp_forget_all();
    tp_get_state(&st);
    CHECK(st.in_flight == 0, "no job left behind");
}

static void test_prep_budget_and_reuse(void) {
    jpt_worker_pool_t* pool = rw_pool();
    const tex_case_t c = { D3DT_FMT_RGB565, 512, 512, 1024, 0, 0, 0 };
    uint8_t* bits = (uint8_t*)malloc(1024 * 512);
    jpt_wp_job_t* held[4];
    unsigned workers = rw_threads();
    int owners[TP_SLOTS + 4], accepted = 0, refused = 0;
    tp_params_t p;
    tp_result_t r;
    tp_state_t before, after;
    if (!pool || !bits) {
        CHECK(0, "setup");
        free(bits);
        return;
    }
    fill_texture(bits, &c);
    make_params(&c, &p);
    close_gates(pool, held, workers);
    for (unsigned i = 0; i < TP_SLOTS + 4; i++) {
        if (tp_submit(&owners[i], &p, bits)) accepted++;
        else refused++;
    }
    tp_get_state(&after);
    CHECK(refused > 0 && after.bytes + after.free_bytes <= TP_BUDGET_BYTES,
          "the memory budget refuses jobs (%d accepted, %d refused, %zu bytes in jobs, %zu kept for reuse)", accepted,
          refused, after.bytes, after.free_bytes);
    open_gates(pool, held, workers);
    tp_forget_all();

    tp_get_state(&before);
    CHECK(tp_submit(&owners[0], &p, bits) && tp_take(&owners[0], &p, bits, &r), "one texture");
    tp_finish(&owners[0]);
    CHECK(tp_submit(&owners[1], &p, bits) && tp_take(&owners[1], &p, bits, &r), "the next one");
    tp_finish(&owners[1]);
    tp_get_state(&after);
    CHECK(after.reuses > before.reuses, "preparation buffers are reused (%llu -> %llu)", before.reuses, after.reuses);
    CHECK(after.bytes + after.free_bytes <= TP_BUDGET_BYTES, "buffers kept for reuse count against the budget");
    tp_forget_all();
    free(bits);
}

static void wait_all_finished(void) {
    tp_state_t st;
    for (int i = 0; i < 5000; i++) {
        tp_get_state(&st);
        if (st.ready == st.in_flight) return;
        sleep_ms(1);
    }
}

static void session_counts(fm_summary_t* s) {
    fm_frame_presented(16.0, 0);
    fm_summary(FM_SCOPE_SESSION, s);
}

/* Every job ends exactly once: used, stale, cancelled before start, or discarded after preparation with a reason. */
static void test_prep_lifecycle_and_admission(void) {
    const tex_case_t c = { D3DT_FMT_RGB565, 16, 16, 32, 0, 0, 0 };
    uint8_t bits[32 * 16];
    int multi = 0, once = 0, idle[TP_SLOTS + 1];
    tp_params_t p;
    tp_result_t r;
    fm_summary_t s;
    const double* n = s.per_frame;
    double ended;
    fill_texture(bits, &c);
    make_params(&c, &p);
    tp_forget_all();
    fm_reset();
    fm_frame_presented(0.0, 0);

    for (int w = 0; w < 3; w++) CHECK(tp_submit(&multi, &p, bits) == 1, "first cycle, write %d: no history, prepared", w);
    CHECK(tp_take(&multi, &p, bits, &r) == 1, "the last write's result is used");
    tp_finish(&multi);
    CHECK(tp_submit(&multi, &p, bits) == 0 && tp_submit(&multi, &p, bits) == 0,
          "a texture written 3 times per upload is not prepared at its first two writes");
    CHECK(tp_submit(&multi, &p, bits) == 1 && tp_take(&multi, &p, bits, &r) == 1, "its third write is, and is used");
    tp_finish(&multi);
    CHECK(tp_submit(&multi, &p, bits) == 0 && tp_take(&multi, &p, bits, &r) == 0,
          "an upload after fewer writes than predicted prepares on the guest thread");
    CHECK(tp_submit(&multi, &p, bits) == 1, "and the prediction follows the new cycle (one write)");
    CHECK(tp_take(&multi, &p, bits, &r) == 1, "used");
    tp_finish(&multi);

    for (unsigned i = 0; i <= TP_SLOTS; i++) {
        CHECK(tp_submit(&idle[i], &p, bits) == 1, "idle texture %u prepared", i);
        if (i + 1 == TP_SLOTS) wait_all_finished();
    }
    CHECK(tp_submit(&idle[0], &p, bits) == 0, "a texture whose result was evicted unused skips its next write");
    CHECK(tp_take(&idle[0], &p, bits, &r) == 0, "its upload prepares on the guest thread");
    CHECK(tp_submit(&idle[0], &p, bits) == 1, "an upload asking for it admits its next write");
    CHECK(tp_take(&idle[0], &p, bits, &r) == 1, "used");
    tp_finish(&idle[0]);

    CHECK(tp_submit(&once, &p, bits) == 1, "released: submitted");
    tp_forget(&once);
    tp_forget_all();
    session_counts(&s);
    ended = n[FM_TP_READY] + n[FM_TP_WAITED] + n[FM_TP_RAN_HERE] + n[FM_TP_STALE] + n[FM_TP_CANCELLED] +
            n[FM_TP_SUPERSEDED] + n[FM_TP_EVICTED] + n[FM_TP_RELEASED];
    CHECK(n[FM_TP_SUBMITTED] == ended, "every job ended once: %.0f submitted, %.0f ended", n[FM_TP_SUBMITTED], ended);
    CHECK(n[FM_TP_NOT_ADMITTED] == 4.0, "writes not admitted: %.0f", n[FM_TP_NOT_ADMITTED]);
    CHECK(n[FM_TP_SUPERSEDED] + n[FM_TP_CANCELLED] >= 2.0, "first-cycle writes were superseded or cancelled");
    CHECK(n[FM_TP_EVICTED] >= 1.0, "an unused result was evicted (%.0f)", n[FM_TP_EVICTED]);
    CHECK(n[FM_TP_COMPLETED] <= n[FM_TP_SUBMITTED] && n[FM_TP_COMPLETED] >= n[FM_TP_READY] + n[FM_TP_WAITED],
          "completed jobs (%.0f) lie between used and submitted", n[FM_TP_COMPLETED]);
    {
        char line[1600];
        CHECK(fm_format_resources(&s, 2, line, sizeof line) && strstr(line, "not admitted 4.00") &&
                  strstr(line, "discarded after preparation"),
              "resources line: %s", line);
    }
}

static void test_prep_without_workers(void) {
    const tex_case_t c = { D3DT_FMT_RGB565, 16, 16, 32, 0, 0, 0 };
    uint8_t bits[32 * 16];
    int owner = 0;
    tp_params_t p;
    tp_result_t r;
    fill_texture(bits, &c);
    make_params(&c, &p);
    CHECK(!tp_active() && tp_submit(&owner, &p, bits) == 0 && tp_take(&owner, &p, bits, &r) == 0,
          "with the workers off nothing is prepared ahead and every upload converts on its own thread");
}

/* ---- the shader and pipeline cache file ---- */

static char g_dir[512];

static int make_test_dir(void) {
    const char* base;
#ifdef _WIN32
    char tmp[MAX_PATH];
    DWORD n = GetTempPathA(sizeof tmp, tmp);
    if (!n || n >= sizeof tmp) return 0;
    base = tmp;
    snprintf(g_dir, sizeof g_dir, "%sjpt_resource_tests_%lu", base, (unsigned long)GetCurrentProcessId());
#else
    base = getenv("TMPDIR");
    if (!base || !base[0]) base = "/tmp";
    snprintf(g_dir, sizeof g_dir, "%s/jpt_resource_tests_%ld", base, (long)getpid());
#endif
    /* Only an absolute folder this test names itself is ever written or emptied. */
    if (!strstr(g_dir, "jpt_resource_tests_") || strlen(g_dir) < 24) return 0;
    return jpt_fs_mkdir(g_dir);
}

static void test_path(const char* name, char* out, size_t cap) {
#ifdef _WIN32
    snprintf(out, cap, "%s\\%s", g_dir, name);
#else
    snprintf(out, cap, "%s/%s", g_dir, name);
#endif
}

static void write_bytes(const char* path, const void* data, size_t n) {
    FILE* f = fopen(path, "wb");
    if (!f) return;
    fwrite(data, 1, n, f);
    fclose(f);
}

static size_t read_bytes(const char* path, void* data, size_t cap) {
    FILE* f = fopen(path, "rb");
    size_t n;
    if (!f) return 0;
    n = fread(data, 1, cap, f);
    fclose(f);
    return n;
}

static void test_blob_cache(void) {
    static unsigned char file[4096];
    const char a[] = "vertex shader bytes", b[] = "pixel shader bytes, longer";
    jpt_blob_t in[2] = { { a, sizeof a }, { b, sizeof b } }, out[2];
    char path[600], sub[600], tmp[620];
    void* storage = NULL;
    size_t n;
    if (!make_test_dir()) {
        CHECK(0, "temporary folder");
        return;
    }
    test_path("shaders.cache", path, sizeof path);
    CHECK(jpt_blob_cache_load(path, 7, 2, out, &storage) == JPT_BLOB_CACHE_MISSING, "a first session has no cache");
    CHECK(jpt_blob_cache_save(path, 7, in, 2), "saved");
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    CHECK(!jpt_fs_exists(tmp), "the temporary file is renamed over the cache");
    CHECK(jpt_blob_cache_load(path, 7, 2, out, &storage) == JPT_BLOB_CACHE_OK && out[0].size == sizeof a &&
              !memcmp(out[0].data, a, sizeof a) && out[1].size == sizeof b && !memcmp(out[1].data, b, sizeof b),
          "a warm cache returns the same blobs");
    free(storage);
    CHECK(jpt_blob_cache_load(path, 8, 2, out, &storage) == JPT_BLOB_CACHE_OTHER_FINGERPRINT && !storage,
          "another driver, device or shader set is rejected");
    CHECK(jpt_blob_cache_load(path, 7, 3, out, &storage) == JPT_BLOB_CACHE_BAD_HEADER, "another shader count is rejected");
    n = read_bytes(path, file, sizeof file);
    file[n - 12] ^= 0x01;
    write_bytes(path, file, n);
    CHECK(jpt_blob_cache_load(path, 7, 2, out, &storage) == JPT_BLOB_CACHE_DAMAGED, "a changed byte is rejected");
    write_bytes(path, file, n / 2);
    CHECK(jpt_blob_cache_load(path, 7, 2, out, &storage) != JPT_BLOB_CACHE_OK, "a truncated file is rejected");
    memcpy(file, "JPVK", 4);
    write_bytes(path, file, 64);
    CHECK(jpt_blob_cache_load(path, 7, 2, out, &storage) == JPT_BLOB_CACHE_BAD_HEADER, "an older cache format is rejected");
    {
        FILE* f = fopen(path, "wb");
        if (f) {
            fseek(f, (long)JPT_BLOB_CACHE_MAX_BYTES + 16, SEEK_SET);
            fputc(0, f);
            fclose(f);
        }
        CHECK(jpt_blob_cache_load(path, 7, 2, out, &storage) == JPT_BLOB_CACHE_TOO_LARGE, "an oversized file is rejected");
    }
    test_path("nested", sub, sizeof sub);
#ifdef _WIN32
    strcat(sub, "\\shaders.cache");
#else
    strcat(sub, "/shaders.cache");
#endif
    CHECK(jpt_blob_cache_save(sub, 7, in, 2), "the cache folder is created when missing");
    CHECK(!jpt_blob_cache_save(sub, 7, in, 0), "nothing to save is refused");
    jpt_fs_remove(sub);
    test_path("nested", sub, sizeof sub);
    jpt_fs_remove_dir(sub);
    jpt_fs_remove(path);
    jpt_fs_remove_dir(g_dir);
}

/* ---- threaded metrics ---- */

static void test_threaded_guest_time(void) {
    fm_summary_t s;
    double now = 0.0;
    fm_reset();
    fm_set_render_thread(1);
    fm_frame_presented(now, 1);
    for (int i = 0; i < 200; i++) {
        fm_note_present(12.0);
        fm_note_producer_wait(2.0);
        now += 17.0;
        fm_frame_presented(now, 1);
    }
    fm_summary(FM_SCOPE_SESSION, &s);
    CHECK(s.cpu_ms > 14.99 && s.cpu_ms < 15.01, "Present beside the guest thread is not taken from its time (%.2f)",
          s.cpu_ms);
    CHECK(s.present_ms > 11.99 && s.present_ms < 12.01 && s.producer_wait_ms > 1.99, "Present and the slot wait stay "
          "reported apart");
    fm_reset();
    fm_set_render_thread(0);
    fm_frame_presented(0.0, 1);
    fm_note_present(12.0);
    fm_frame_presented(17.0, 1);
    fm_summary(FM_SCOPE_SESSION, &s);
    CHECK(s.cpu_ms > 4.99 && s.cpu_ms < 5.01, "without a render thread Present is the guest's own wait (%.2f)", s.cpu_ms);
}

static void test_resources_line(void) {
    fm_summary_t s;
    char line[1600];
    fm_reset();
    fm_frame_presented(0.0, 0);
    fm_count(FM_TP_SUBMITTED, 2);
    fm_count(FM_TP_READY, 1);
    fm_count(FM_TP_RAN_HERE, 1);
    fm_time(FM_T_TEX_PREP_WORKER, 0.4);
    fm_count(FM_COPY_HISTORY_BYTES, 1048576u * 14u);
    fm_count(FM_REC_GEOMETRY_BYTES, 1048576u / 2u);
    fm_count(FM_REC_FRAMES, 1);
    fm_frame_presented(16.0, 0);
    fm_summary(FM_SCOPE_SESSION, &s);
    CHECK(fm_format_resources(&s, 3, line, sizeof line) == 1, "a frame with resource work has a resources line");
    CHECK(strstr(line, "on 3 workers") && strstr(line, "jobs 2.00, used 2.00") && strstr(line, "history 14.00 MB") &&
              strstr(line, "geometry 0.500 MB"),
          "resources line: %s", line);
    fm_reset();
    fm_frame_presented(0.0, 0);
    fm_count(FM_COPY_WATER_BYTES, 1048576u);
    fm_frame_presented(16.0, 0);
    fm_summary(FM_SCOPE_SESSION, &s);
    CHECK(fm_format_resources(&s, 0, line, sizeof line) == 1 && strstr(line, "recorded upload data: n/a"),
          "a renderer that records no command lists reports the recorded bytes as unavailable, not zero: %s", line);
    fm_reset();
    fm_frame_presented(0.0, 0);
    fm_frame_presented(16.0, 0);
    fm_summary(FM_SCOPE_SESSION, &s);
    CHECK(fm_format_resources(&s, 3, line, sizeof line) == 0, "no resources line without resource work");
}

static volatile long g_rq_gate;

static int blocking_execute(void* user, jpt_rq_item_t* item) {
    (void)user;
    (void)item;
    while (!atomic_get(&g_rq_gate)) sleep_ms(1);
    return JPT_RQ_OK;
}

/* Log 448 reported high 3 in the exit line and high 2 per frame: one counts every packet when submitted, the other the
 * packets pending right after a frame's submission. */
static void test_queue_high_water_kinds(void) {
    jpt_rq_config_t cfg;
    jpt_render_queue_t* q;
    jpt_rq_stats_t st;
    unsigned after_frame[2];
    int payload = 0;
    memset(&cfg, 0, sizeof cfg);
    cfg.max_frames = 2;
    cfg.threaded = 1;
    cfg.execute = blocking_execute;
    atomic_set(&g_rq_gate, 0);
    q = jpt_rq_create(&cfg);
    if (!q || !jpt_rq_threaded(q)) {
        CHECK(0, "render queue thread");
        jpt_rq_destroy(q);
        return;
    }
    jpt_rq_submit(q, &payload, sizeof payload, 1);
    after_frame[0] = jpt_rq_pending(q);
    jpt_rq_submit(q, &payload, sizeof payload, 1);
    after_frame[1] = jpt_rq_pending(q);
    jpt_rq_submit(q, &payload, sizeof payload, 0);
    jpt_rq_get_stats(q, &st);
    CHECK(st.depth_high_water == 3 && st.frames_high_water == 2,
          "every packet counts at submission (high %u), frames stay within the frame queue (%u)", st.depth_high_water,
          st.frames_high_water);
    CHECK(after_frame[0] <= 2 && after_frame[1] <= 2, "pending after each frame's submission: %u, %u", after_frame[0],
          after_frame[1]);
    atomic_set(&g_rq_gate, 1);
    jpt_rq_drain(q, JPT_RQ_BARRIER_SHUTDOWN);
    jpt_rq_destroy(q);
}

int main(void) {
    test_pool_lifecycle();
    test_pool_run_and_wait();
    test_pool_dedup_bounds_cancel();
    CHECK(rw_start(2) == 1 && rw_threads() == 2, "resource workers start");
    test_prep_equivalence();
    test_prep_changes_while_queued();
    test_prep_budget_and_reuse();
    test_prep_lifecycle_and_admission();
    tp_forget_all();
    rw_stop();
    test_prep_without_workers();
    test_blob_cache();
    test_threaded_guest_time();
    test_resources_line();
    test_queue_high_water_kinds();
    printf("resource_tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
