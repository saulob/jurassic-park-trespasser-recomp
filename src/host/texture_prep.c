#include "texture_prep.h"

#include <stdlib.h>
#include <string.h>

#include "ddraw/d3d_translate.h"
#include "frame_metrics.h"
#include "jpt_render_queue.h"
#include "resource_workers.h"

enum { E_EMPTY, E_PENDING, E_ORPHAN, E_TAKEN };
enum { DROP_STALE, DROP_SUPERSEDED, DROP_EVICTED, DROP_RELEASED };

typedef struct {
    const void* owner;
    int state;
    tp_params_t p;
    uint8_t* snap;
    uint32_t* chain;
    size_t snap_cap, chain_cap;
    uint64_t serial;
    jpt_wp_job_t* job;
    int drop_reason; /* E_ORPHAN */
    /* written by the job */
    int alpha_kind;
    uint64_t hash;
    double convert_ms, mips_ms, total_ms;
} tp_entry_t;

#define FREE_BUFFERS 16u
#define HISTORY_SETS 256u
#define HISTORY_WAYS 4u
#define MAX_IDLE_STREAK 6u

/* Advisory only: a wrong or lost entry changes which writes are prepared ahead, never what is uploaded. */
typedef struct {
    const void* owner;
    uint8_t writes;      /* since the texture's last whole upload */
    uint8_t last_writes; /* in the cycle before; 0 unknown */
    uint8_t idle_streak; /* results evicted in a row before any upload asked for them */
    uint8_t skip;        /* writes still left to the upload after those idle results */
} tp_history_t;

static struct {
    tp_entry_t e[TP_SLOTS];
    struct { void* p; size_t cap; } free_list[FREE_BUFFERS];
    unsigned free_count;
    size_t free_bytes;
    uint64_t serial;
    size_t bytes, bytes_peak;
    unsigned long long allocations, reuses;
    tp_history_t history[HISTORY_SETS][HISTORY_WAYS];
    unsigned history_victim;
} S;

static double ms_since(int64_t start) { return (double)(jpt_rq_now_ns() - start) / 1e6; }

static size_t row_bytes(const tp_params_t* p) { return (size_t)p->width * (size_t)d3dt_format_bytes(p->format); }

static size_t chain_bytes(const tp_params_t* p) { return d3dt_mip_chain_texels(p->width, p->height, p->levels) * 4u; }

void tp_prepare_now(const tp_params_t* p, const uint8_t* bits, size_t pitch, uint32_t* chain, int* alpha_kind,
                    double* convert_ms, double* mips_ms) {
    int64_t start = jpt_rq_now_ns(), mark;
    for (unsigned y = 0; y < p->height; y++) {
        const uint8_t* in = bits + (size_t)y * pitch;
        uint32_t* out = chain + (size_t)y * p->width;
        if (p->format == D3DT_FMT_PAL8)
            d3dt_convert_row_pal8(in, out, p->width, p->palette, p->keyed, p->key_low, p->key_high);
        else
            d3dt_convert_row(p->format, in, out, p->width, p->keyed, p->key_low, p->key_high);
    }
    *alpha_kind = d3dt_alpha_kind(chain, (size_t)p->width * p->height);
    mark = jpt_rq_now_ns();
    d3dt_build_mips(chain, p->width, p->height, p->levels, *alpha_kind);
    if (convert_ms) *convert_ms = (double)(mark - start) / 1e6;
    if (mips_ms) *mips_ms = ms_since(mark);
}

static void run_job(void* ctx) {
    tp_entry_t* e = (tp_entry_t*)ctx;
    int64_t start = jpt_rq_now_ns();
    const tp_params_t* p = &e->p;
    tp_prepare_now(p, e->snap, row_bytes(p), e->chain, &e->alpha_kind, &e->convert_ms, &e->mips_ms);
    e->hash = d3dt_rows_hash(e->snap, row_bytes(p), (unsigned)d3dt_format_bytes(p->format), 0, 0, p->width, p->height,
                             p->palette_sum, p->keyed, p->key_low, p->key_high);
    e->total_ms = ms_since(start);
}

static void* take_buffer(size_t bytes, size_t* cap) {
    unsigned best = FREE_BUFFERS;
    void* b;
    for (unsigned i = 0; i < S.free_count; i++)
        if (S.free_list[i].cap >= bytes && (best == FREE_BUFFERS || S.free_list[i].cap < S.free_list[best].cap)) best = i;
    if (best != FREE_BUFFERS) {
        b = S.free_list[best].p;
        *cap = S.free_list[best].cap;
        S.free_bytes -= *cap;
        S.free_list[best] = S.free_list[--S.free_count];
        S.reuses++;
        fm_count(FM_STAGING_REUSES, 1);
        return b;
    }
    b = malloc(bytes);
    *cap = b ? bytes : 0;
    if (b) {
        S.allocations++;
        fm_count(FM_STAGING_ALLOCS, 1);
    }
    return b;
}

static void give_buffer(void* b, size_t cap) {
    if (!b) return;
    if (S.free_count == FREE_BUFFERS) {
        unsigned smallest = 0;
        for (unsigned i = 1; i < S.free_count; i++)
            if (S.free_list[i].cap < S.free_list[smallest].cap) smallest = i;
        if (S.free_list[smallest].cap >= cap) {
            free(b);
            return;
        }
        S.free_bytes -= S.free_list[smallest].cap;
        free(S.free_list[smallest].p);
        S.free_list[smallest] = S.free_list[--S.free_count];
    }
    S.free_list[S.free_count].p = b;
    S.free_list[S.free_count].cap = cap;
    S.free_count++;
    S.free_bytes += cap;
}

static void clear_entry(tp_entry_t* e) {
    S.bytes -= e->snap_cap + e->chain_cap;
    give_buffer(e->snap, e->snap_cap);
    give_buffer(e->chain, e->chain_cap);
    memset(e, 0, sizeof *e);
}

static tp_history_t* history(const void* owner, int create) {
    uintptr_t v = (uintptr_t)owner;
    tp_history_t* set = S.history[((v >> 4) ^ (v >> 12)) & (HISTORY_SETS - 1u)];
    tp_history_t* empty = NULL;
    for (unsigned w = 0; w < HISTORY_WAYS; w++) {
        if (set[w].owner == owner) return &set[w];
        if (!set[w].owner && !empty) empty = &set[w];
    }
    if (!create) return NULL;
    if (!empty) empty = &set[S.history_victim++ % HISTORY_WAYS];
    memset(empty, 0, sizeof *empty);
    empty->owner = owner;
    return empty;
}

static void forget_history(const void* owner) {
    tp_history_t* h = history(owner, 0);
    if (h) memset(h, 0, sizeof *h);
}

static void note_idle_result(const void* owner) {
    tp_history_t* h = owner ? history(owner, 0) : NULL;
    if (!h) return;
    if (h->idle_streak < MAX_IDLE_STREAK) h->idle_streak++;
    h->skip = (uint8_t)((1u << h->idle_streak) - 1u);
    h->writes = 0;
}

/* A write is prepared ahead only when it is likely the last before an upload: a texture written k times between its
 * last two uploads is prepared from its k-th write on, and one whose results were evicted unused skips a growing
 * number of writes until an upload asks for it again. */
static int admit_write(const void* owner) {
    tp_history_t* h = history(owner, 1);
    if (h->writes < 255u) h->writes++;
    if (h->skip) {
        h->skip--;
        return 0;
    }
    return h->last_writes <= 1u || h->writes >= h->last_writes;
}

/* A whole upload closes the texture's write cycle. */
static void note_upload(const void* owner, int had_entry) {
    tp_history_t* h = history(owner, 0);
    if (!h) return;
    if (h->writes) h->last_writes = h->writes;
    h->writes = 0;
    if (!had_entry && h->skip) {
        h->skip = 0;
        if (h->idle_streak) h->idle_streak--;
    }
}

/* The job's time counts whether its result was used or not. */
static void charge_worker(const tp_entry_t* e) {
    fm_count(FM_TP_COMPLETED, 1);
    fm_time(FM_T_TEX_PREP_WORKER, e->total_ms);
    fm_time(FM_T_TEX_CONVERT, e->convert_ms);
    fm_time(FM_T_TEX_MIPS, e->mips_ms);
}

static void count_discard(int reason) {
    if (reason == DROP_SUPERSEDED) fm_count(FM_TP_SUPERSEDED, 1);
    else if (reason == DROP_EVICTED) fm_count(FM_TP_EVICTED, 1);
    else if (reason == DROP_RELEASED) fm_count(FM_TP_RELEASED, 1);
}

/* A job no one will take: freed now if it never ran, or once it has finished. A stale job counts as stale only. */
static void drop_entry(tp_entry_t* e, int reason) {
    jpt_worker_pool_t* pool = rw_pool();
    if (e->state == E_EMPTY) return;
    if (e->job) {
        if (jpt_wp_cancel(pool, e->job)) {
            if (reason != DROP_STALE) fm_count(FM_TP_CANCELLED, 1);
            jpt_wp_release(pool, e->job);
            e->job = NULL;
        } else if (!jpt_wp_finished(pool, e->job)) {
            if (reason == DROP_EVICTED) note_idle_result(e->owner);
            e->owner = NULL;
            e->state = E_ORPHAN;
            e->drop_reason = reason;
            return;
        } else {
            charge_worker(e);
            count_discard(reason);
            if (reason == DROP_EVICTED) note_idle_result(e->owner);
            jpt_wp_release(pool, e->job);
            e->job = NULL;
        }
    }
    clear_entry(e);
}

static void reap_orphans(void) {
    for (unsigned i = 0; i < TP_SLOTS; i++)
        if (S.e[i].state == E_ORPHAN && jpt_wp_finished(rw_pool(), S.e[i].job)) {
            charge_worker(&S.e[i]);
            count_discard(S.e[i].drop_reason);
            jpt_wp_release(rw_pool(), S.e[i].job);
            S.e[i].job = NULL;
            clear_entry(&S.e[i]);
        }
}

static tp_entry_t* find(const void* owner) {
    for (unsigned i = 0; i < TP_SLOTS; i++)
        if (S.e[i].owner == owner && (S.e[i].state == E_PENDING || S.e[i].state == E_TAKEN)) return &S.e[i];
    return NULL;
}

static void drop_largest_free_buffer(void) {
    unsigned largest = 0;
    for (unsigned i = 1; i < S.free_count; i++)
        if (S.free_list[i].cap > S.free_list[largest].cap) largest = i;
    S.free_bytes -= S.free_list[largest].cap;
    free(S.free_list[largest].p);
    S.free_list[largest] = S.free_list[--S.free_count];
}

/* A free slot, making room within the budget (jobs and the reuse list together) by giving back reusable buffers, then
 * by dropping the oldest results no upload has asked for. */
static tp_entry_t* free_slot(size_t bytes) {
    for (;;) {
        tp_entry_t* slot = NULL;
        tp_entry_t* oldest = NULL;
        for (unsigned i = 0; i < TP_SLOTS; i++) {
            tp_entry_t* e = &S.e[i];
            if (e->state == E_EMPTY && !slot) slot = e;
            if (e->state == E_PENDING && jpt_wp_finished(rw_pool(), e->job) && (!oldest || e->serial < oldest->serial))
                oldest = e;
        }
        if (slot && S.bytes + S.free_bytes + bytes <= TP_BUDGET_BYTES) return slot;
        if (S.free_count) {
            drop_largest_free_buffer();
            continue;
        }
        if (!oldest) return NULL;
        drop_entry(oldest, DROP_EVICTED);
    }
}

int tp_active(void) { return rw_pool() != NULL; }

static int same_params(const tp_params_t* a, const tp_params_t* b) {
    if (a->width != b->width || a->height != b->height || a->levels != b->levels || a->format != b->format ||
        a->keyed != b->keyed || a->palette_sum != b->palette_sum)
        return 0;
    if (a->keyed && (a->key_low != b->key_low || a->key_high != b->key_high)) return 0;
    return a->format != D3DT_FMT_PAL8 || !memcmp(a->palette, b->palette, sizeof a->palette);
}

static int same_rows(const tp_entry_t* e, const uint8_t* bits, size_t pitch) {
    size_t n = row_bytes(&e->p);
    for (unsigned y = 0; y < e->p.height; y++)
        if (memcmp(e->snap + (size_t)y * n, bits + (size_t)y * pitch, n)) return 0;
    return 1;
}

int tp_submit(const void* owner, const tp_params_t* p, const uint8_t* bits) {
    jpt_worker_pool_t* pool = rw_pool();
    int64_t start;
    size_t snap_bytes, out_bytes, n;
    tp_entry_t* e;
    if (!pool || !owner || !p || !bits || !p->width || !p->height || !p->levels || !d3dt_format_bytes(p->format) ||
        (size_t)p->width * p->height > TP_MAX_TEXELS)
        return 0;
    start = jpt_rq_now_ns();
    reap_orphans();
    if ((e = find(owner)) != NULL) drop_entry(e, DROP_SUPERSEDED);
    if (!admit_write(owner)) {
        fm_count(FM_TP_NOT_ADMITTED, 1);
        fm_time(FM_T_TP_GUEST, ms_since(start));
        return 0;
    }
    n = row_bytes(p);
    snap_bytes = n * p->height;
    out_bytes = chain_bytes(p);
    if (!(e = free_slot(snap_bytes + out_bytes))) {
        fm_count(FM_TP_REJECTED, 1);
        return 0;
    }
    e->snap = (uint8_t*)take_buffer(snap_bytes, &e->snap_cap);
    e->chain = (uint32_t*)take_buffer(out_bytes, &e->chain_cap);
    S.bytes += e->snap_cap + e->chain_cap;
    if (!e->snap || !e->chain) {
        clear_entry(e);
        fm_count(FM_TP_REJECTED, 1);
        return 0;
    }
    if (S.bytes > S.bytes_peak) S.bytes_peak = S.bytes;
    e->p = *p;
    for (unsigned y = 0; y < p->height; y++) memcpy(e->snap + (size_t)y * n, bits + (size_t)y * p->pitch, n);
    e->owner = owner;
    e->state = E_PENDING;
    e->serial = ++S.serial;
    e->job = jpt_wp_submit(pool, 0, run_job, e);
    if (!e->job) {
        clear_entry(e);
        fm_count(FM_TP_REJECTED, 1);
        fm_time(FM_T_TP_GUEST, ms_since(start));
        return 0;
    }
    fm_count(FM_TP_SUBMITTED, 1);
    fm_time(FM_T_TP_GUEST, ms_since(start));
    return 1;
}

int tp_take(const void* owner, const tp_params_t* p, const uint8_t* bits, tp_result_t* out) {
    jpt_worker_pool_t* pool = rw_pool();
    tp_entry_t* e = pool && owner ? find(owner) : NULL;
    int64_t start, waited;
    int ran;
    if (!pool || !owner) return 0;
    note_upload(owner, e && e->state == E_PENDING);
    if (!e || e->state != E_PENDING) return 0;
    start = jpt_rq_now_ns();
    if (!same_params(&e->p, p) || !same_rows(e, bits, p->pitch)) {
        drop_entry(e, DROP_STALE);
        fm_count(FM_TP_STALE, 1);
        fm_time(FM_T_TP_GUEST, ms_since(start));
        return 0;
    }
    waited = jpt_rq_now_ns();
    fm_time(FM_T_TP_GUEST, (double)(waited - start) / 1e6);
    if (jpt_wp_finished(pool, e->job)) {
        ran = JPT_WP_RAN_ON_WORKER;
        fm_count(FM_TP_READY, 1);
    } else {
        ran = jpt_wp_wait(pool, e->job);
        if (ran == JPT_WP_RAN_HERE) {
            fm_count(FM_TP_RAN_HERE, 1);
            fm_count(FM_TP_COMPLETED, 1);
            fm_time(FM_T_TEX_PREP_GUEST, e->total_ms);
        } else if (ran) {
            fm_count(FM_TP_WAITED, 1);
            fm_time(FM_T_TP_WAIT, ms_since(waited));
        }
    }
    jpt_wp_release(pool, e->job);
    e->job = NULL;
    if (!ran) {
        clear_entry(e);
        return 0;
    }
    if (ran == JPT_WP_RAN_HERE) {
        fm_time(FM_T_TEX_CONVERT, e->convert_ms);
        fm_time(FM_T_TEX_MIPS, e->mips_ms);
    } else {
        charge_worker(e);
    }
    {
        tp_history_t* h = history(owner, 0);
        if (h) h->idle_streak = 0;
    }
    e->state = E_TAKEN;
    out->chain = e->chain;
    out->alpha_kind = e->alpha_kind;
    out->hash = e->hash;
    return 1;
}

void tp_finish(const void* owner) {
    tp_entry_t* e = owner ? find(owner) : NULL;
    if (e && e->state == E_TAKEN) clear_entry(e);
}

void tp_forget(const void* owner) {
    tp_entry_t* e = owner ? find(owner) : NULL;
    if (e) drop_entry(e, DROP_RELEASED);
    if (owner) forget_history(owner);
}

void tp_forget_all(void) {
    jpt_worker_pool_t* pool = rw_pool();
    for (unsigned i = 0; i < TP_SLOTS; i++) {
        tp_entry_t* e = &S.e[i];
        if (e->state == E_EMPTY) continue;
        if (e->job) {
            if (jpt_wp_cancel(pool, e->job)) {
                fm_count(FM_TP_CANCELLED, 1);
            } else if (jpt_wp_wait(pool, e->job)) {
                charge_worker(e);
                count_discard(e->state == E_ORPHAN ? e->drop_reason : DROP_RELEASED);
            }
            jpt_wp_release(pool, e->job);
        }
        e->job = NULL;
        clear_entry(e);
    }
    while (S.free_count) drop_largest_free_buffer();
    memset(S.history, 0, sizeof S.history);
}

void tp_get_state(tp_state_t* out) {
    memset(out, 0, sizeof *out);
    for (unsigned i = 0; i < TP_SLOTS; i++) {
        if (S.e[i].state == E_PENDING || S.e[i].state == E_ORPHAN) out->in_flight++;
        if (S.e[i].state == E_PENDING && jpt_wp_finished(rw_pool(), S.e[i].job)) out->ready++;
    }
    out->bytes = S.bytes;
    out->free_bytes = S.free_bytes;
    out->bytes_peak = S.bytes_peak;
    out->allocations = S.allocations;
    out->reuses = S.reuses;
}
