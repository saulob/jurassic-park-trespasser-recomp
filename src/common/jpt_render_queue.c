#include "jpt_render_queue.h"

#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
typedef SRWLOCK rq_lock_t;
typedef CONDITION_VARIABLE rq_cond_t;
typedef HANDLE rq_thread_t;
static void lock_init(rq_lock_t* l) { InitializeSRWLock(l); }
static void lock_free(rq_lock_t* l) { (void)l; }
static void lock_take(rq_lock_t* l) { AcquireSRWLockExclusive(l); }
static void lock_give(rq_lock_t* l) { ReleaseSRWLockExclusive(l); }
static void cond_init(rq_cond_t* c) { InitializeConditionVariable(c); }
static void cond_free(rq_cond_t* c) { (void)c; }
static void cond_wait(rq_cond_t* c, rq_lock_t* l) { SleepConditionVariableSRW(c, l, INFINITE, 0); }
static void cond_wake_all(rq_cond_t* c) { WakeAllConditionVariable(c); }
int64_t jpt_rq_now_ns(void) {
    static LARGE_INTEGER f;
    LARGE_INTEGER t;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return (int64_t)((double)t.QuadPart * 1e9 / (double)f.QuadPart);
}
#else
#include <pthread.h>
#include <time.h>
typedef pthread_mutex_t rq_lock_t;
typedef pthread_cond_t rq_cond_t;
typedef pthread_t rq_thread_t;
static void lock_init(rq_lock_t* l) { pthread_mutex_init(l, NULL); }
static void lock_free(rq_lock_t* l) { pthread_mutex_destroy(l); }
static void lock_take(rq_lock_t* l) { pthread_mutex_lock(l); }
static void lock_give(rq_lock_t* l) { pthread_mutex_unlock(l); }
static void cond_init(rq_cond_t* c) { pthread_cond_init(c, NULL); }
static void cond_free(rq_cond_t* c) { pthread_cond_destroy(c); }
static void cond_wait(rq_cond_t* c, rq_lock_t* l) { pthread_cond_wait(c, l); }
static void cond_wake_all(rq_cond_t* c) { pthread_cond_broadcast(c); }
int64_t jpt_rq_now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}
#endif

struct jpt_render_queue {
    jpt_rq_config_t cfg;
    rq_lock_t lock;
    rq_cond_t work;  /* producer -> consumer: a packet or stop */
    rq_cond_t done;  /* consumer -> producer: a packet executed */
    rq_thread_t thread;
    int thread_running, stop, failed;
    jpt_rq_item_t slots[JPT_RQ_SLOTS];
    int64_t submitted_ns[JPT_RQ_SLOTS];
    /* serials: submitted >= executed >= delivered; slot of s is (s - 1) % JPT_RQ_SLOTS */
    uint64_t submitted, executed, delivered;
    unsigned frames_pending;
    jpt_rq_stats_t stats;
};

static double ms_between(int64_t a, int64_t b) { return b > a ? (double)(b - a) / 1e6 : 0.0; }

static jpt_rq_item_t* slot_of(jpt_render_queue_t* q, uint64_t serial) {
    return &q->slots[(serial - 1u) % JPT_RQ_SLOTS];
}

/* Caller holds the lock; returns with it held. */
static void execute_one(jpt_render_queue_t* q, uint64_t serial, int inline_run) {
    jpt_rq_item_t* item = slot_of(q, serial);
    int64_t start = jpt_rq_now_ns(), end;
    int status;
    item->queued_ms = ms_between(q->submitted_ns[(serial - 1u) % JPT_RQ_SLOTS], start);
    item->present_ms = 0.0;
    item->ran_inline = inline_run;
    lock_give(&q->lock);
    status = q->cfg.execute ? q->cfg.execute(q->cfg.user, item) : JPT_RQ_OK;
    end = jpt_rq_now_ns();
    lock_take(&q->lock);
    item->status = status;
    item->exec_ms = ms_between(start, end);
    item->done_ns = end;
    q->executed = serial;
    if (item->frame && q->frames_pending) q->frames_pending--;
    q->stats.exec_ms += item->exec_ms;
    q->stats.present_ms += item->present_ms;
    if (inline_run) q->stats.inline_packets++;
    if (item->frame) {
        if (inline_run) q->stats.frames_sync++;
        else q->stats.frames_async++;
    }
    if (status == JPT_RQ_FATAL) {
        q->stats.failures++;
        if (!inline_run && !q->failed) {
            q->failed = 1;
            q->stats.fallback = JPT_RQ_FALLBACK_WORKER_FAILED;
        }
    }
    cond_wake_all(&q->done);
}

#ifdef _WIN32
static DWORD WINAPI render_thread(LPVOID arg)
#else
static void* render_thread(void* arg)
#endif
{
    jpt_render_queue_t* q = (jpt_render_queue_t*)arg;
    lock_take(&q->lock);
    while (!q->stop && !q->failed) {
        if (q->executed < q->submitted) {
            execute_one(q, q->executed + 1u, 0);
            continue;
        }
        {
            int64_t idle = jpt_rq_now_ns();
            cond_wait(&q->work, &q->lock);
            q->stats.consumer_wait_ms += ms_between(idle, jpt_rq_now_ns());
        }
    }
    cond_wake_all(&q->done);
    lock_give(&q->lock);
#ifdef _WIN32
    return 0;
#else
    return NULL;
#endif
}

static int inline_mode(const jpt_render_queue_t* q) { return !q->thread_running || q->failed; }

/* Caller holds the lock. After a failure the render thread has stopped: what it left is executed here, in order. */
static void run_inline_pending(jpt_render_queue_t* q) {
    while (inline_mode(q) && q->executed < q->submitted) execute_one(q, q->executed + 1u, 1);
}

/* Caller holds the lock; the callbacks run without it. */
static unsigned deliver(jpt_render_queue_t* q) {
    unsigned n = 0;
    while (q->delivered < q->executed) {
        uint64_t serial = q->delivered + 1u;
        jpt_rq_item_t* item = slot_of(q, serial);
        if (q->cfg.complete) {
            lock_give(&q->lock);
            q->cfg.complete(q->cfg.user, item);
            lock_take(&q->lock);
        }
        q->delivered = serial;
        n++;
    }
    return n;
}

jpt_render_queue_t* jpt_rq_create(const jpt_rq_config_t* cfg) {
    jpt_render_queue_t* q = (jpt_render_queue_t*)calloc(1, sizeof *q);
    if (!q) return NULL;
    if (cfg) q->cfg = *cfg;
    if (q->cfg.max_frames < 1u) q->cfg.max_frames = 1u;
    if (q->cfg.max_frames > JPT_RQ_MAX_FRAMES) q->cfg.max_frames = JPT_RQ_MAX_FRAMES;
    lock_init(&q->lock);
    cond_init(&q->work);
    cond_init(&q->done);
    if (!q->cfg.threaded) {
        q->stats.fallback = JPT_RQ_FALLBACK_DISABLED;
        return q;
    }
#ifdef _WIN32
    q->thread = CreateThread(NULL, 0, render_thread, q, 0, NULL);
    q->thread_running = q->thread != NULL;
#else
    q->thread_running = pthread_create(&q->thread, NULL, render_thread, q) == 0;
#endif
    if (!q->thread_running) q->stats.fallback = JPT_RQ_FALLBACK_THREAD_START;
    return q;
}

static void stop_thread(jpt_render_queue_t* q) {
    if (!q->thread_running) return;
    lock_take(&q->lock);
    q->stop = 1;
    cond_wake_all(&q->work);
    lock_give(&q->lock);
#ifdef _WIN32
    WaitForSingleObject(q->thread, INFINITE);
    CloseHandle(q->thread);
#else
    pthread_join(q->thread, NULL);
#endif
    q->thread_running = 0;
}

void jpt_rq_destroy(jpt_render_queue_t* q) {
    if (!q) return;
    jpt_rq_drain(q, JPT_RQ_BARRIER_SHUTDOWN);
    stop_thread(q);
    cond_free(&q->done);
    cond_free(&q->work);
    lock_free(&q->lock);
    free(q);
}

int jpt_rq_threaded(const jpt_render_queue_t* q) { return q && q->thread_running && !q->failed; }

jpt_rq_fallback_t jpt_rq_fallback(const jpt_render_queue_t* q) { return q ? q->stats.fallback : JPT_RQ_FALLBACK_DISABLED; }

const char* jpt_rq_fallback_name(jpt_rq_fallback_t f) {
    static const char* const names[JPT_RQ_FALLBACK_COUNT] = { "none", "threaded rendering off",
                                                              "render thread could not start",
                                                              "render thread failed", "not supported by the device" };
    return (unsigned)f < JPT_RQ_FALLBACK_COUNT ? names[f] : "?";
}

const char* jpt_rq_barrier_name(jpt_rq_barrier_t b) {
    static const char* const names[JPT_RQ_BARRIER_COUNT] = { "readback",  "query",     "resize",  "device", "external",
                                                             "swapchain", "queue use", "shutdown" };
    return (unsigned)b < JPT_RQ_BARRIER_COUNT ? names[b] : "?";
}

uint64_t jpt_rq_submit(jpt_render_queue_t* q, const void* payload, size_t size, int frame) {
    jpt_rq_item_t* item;
    int64_t wait_start;
    unsigned pending;
    uint64_t serial;
    if (!q || size > JPT_RQ_PAYLOAD_MAX) return 0;
    lock_take(&q->lock);
    run_inline_pending(q);
    deliver(q);
    wait_start = jpt_rq_now_ns();
    while (q->submitted - q->delivered >= JPT_RQ_SLOTS || (frame && q->frames_pending >= q->cfg.max_frames)) {
        run_inline_pending(q);
        if (deliver(q)) continue;
        if (q->submitted - q->delivered < JPT_RQ_SLOTS && !(frame && q->frames_pending >= q->cfg.max_frames)) break;
        cond_wait(&q->done, &q->lock);
    }
    q->stats.producer_wait_ms += ms_between(wait_start, jpt_rq_now_ns());
    serial = ++q->submitted;
    item = slot_of(q, serial);
    memset(item, 0, offsetof(jpt_rq_item_t, payload));
    item->serial = serial;
    item->frame = frame != 0;
    item->size = size;
    if (size) memcpy(item->payload, payload, size);
    q->submitted_ns[(serial - 1u) % JPT_RQ_SLOTS] = jpt_rq_now_ns();
    if (frame) {
        q->frames_pending++;
        q->stats.frames++;
        if (q->frames_pending > q->stats.frames_high_water) q->stats.frames_high_water = q->frames_pending;
    }
    q->stats.packets++;
    q->stats.payload_bytes += size;
    pending = (unsigned)(q->submitted - q->executed);
    if (pending > q->stats.depth_high_water) q->stats.depth_high_water = pending;
    q->stats.depth_sum += pending;
    q->stats.depth_samples++;
    if (inline_mode(q)) {
        run_inline_pending(q);
        deliver(q);
    } else {
        cond_wake_all(&q->work);
    }
    lock_give(&q->lock);
    return serial;
}

unsigned jpt_rq_poll(jpt_render_queue_t* q) {
    unsigned n;
    if (!q) return 0;
    lock_take(&q->lock);
    run_inline_pending(q);
    n = deliver(q);
    lock_give(&q->lock);
    return n;
}

static void wait_until(jpt_render_queue_t* q, uint64_t serial) {
    while (q->executed < serial) {
        run_inline_pending(q);
        if (q->executed >= serial) break;
        cond_wait(&q->done, &q->lock);
    }
}

void jpt_rq_drain(jpt_render_queue_t* q, jpt_rq_barrier_t reason) {
    int64_t start;
    if (!q) return;
    start = jpt_rq_now_ns();
    lock_take(&q->lock);
    if ((unsigned)reason < JPT_RQ_BARRIER_COUNT) q->stats.barriers[reason]++;
    wait_until(q, q->submitted);
    deliver(q);
    q->stats.barrier_wait_ms += ms_between(start, jpt_rq_now_ns());
    lock_give(&q->lock);
}

void jpt_rq_wait_executed(jpt_render_queue_t* q, uint64_t serial) {
    int64_t start;
    if (!q) return;
    start = jpt_rq_now_ns();
    lock_take(&q->lock);
    if (serial > q->submitted) serial = q->submitted;
    wait_until(q, serial);
    deliver(q);
    q->stats.barrier_wait_ms += ms_between(start, jpt_rq_now_ns());
    lock_give(&q->lock);
}

unsigned jpt_rq_pending(const jpt_render_queue_t* q) {
    unsigned n;
    if (!q) return 0;
    lock_take((rq_lock_t*)&q->lock);
    n = (unsigned)(q->submitted - q->executed);
    lock_give((rq_lock_t*)&q->lock);
    return n;
}

uint64_t jpt_rq_last_serial(const jpt_render_queue_t* q) {
    uint64_t s;
    if (!q) return 0;
    lock_take((rq_lock_t*)&q->lock);
    s = q->submitted;
    lock_give((rq_lock_t*)&q->lock);
    return s;
}

uint64_t jpt_rq_executed_serial(const jpt_render_queue_t* q) {
    uint64_t s;
    if (!q) return 0;
    lock_take((rq_lock_t*)&q->lock);
    s = q->executed;
    lock_give((rq_lock_t*)&q->lock);
    return s;
}

void jpt_rq_get_stats(const jpt_render_queue_t* q, jpt_rq_stats_t* out) {
    if (!out) return;
    if (!q) {
        memset(out, 0, sizeof *out);
        out->fallback = JPT_RQ_FALLBACK_DISABLED;
        return;
    }
    lock_take((rq_lock_t*)&q->lock);
    *out = q->stats;
    lock_give((rq_lock_t*)&q->lock);
}
