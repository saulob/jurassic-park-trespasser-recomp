/* A bounded producer/consumer queue of GPU submissions with one render thread, shared by the Direct3D 11 and Vulkan
 * renderers on both hosts. The producer is the guest thread: it records work, then submits it here as a fixed-size
 * packet copied by value. The render thread executes packets in submission order. Completions come back to the
 * producer, in order, from submit, poll and drain, never from the render thread. */
#ifndef JPT_RENDER_QUEUE_H
#define JPT_RENDER_QUEUE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define JPT_RQ_SLOTS 8u
#define JPT_RQ_PAYLOAD_MAX 96u
#define JPT_RQ_MAX_FRAMES 2u

/* Why the producer waited for the render thread to go idle. */
typedef enum {
    JPT_RQ_BARRIER_READBACK,   /* the CPU reads a GPU target or staging copy */
    JPT_RQ_BARRIER_QUERY,      /* query results only the immediate context can read */
    JPT_RQ_BARRIER_RESIZE,     /* swap chain resize, fullscreen change */
    JPT_RQ_BARRIER_DEVICE,     /* device loss, recreation, release */
    JPT_RQ_BARRIER_EXTERNAL,   /* code that keeps using the immediate context itself (videos, test overlays) */
    JPT_RQ_BARRIER_SWAPCHAIN,  /* the swap chain is about to be used by the producer (Vulkan acquire) */
    JPT_RQ_BARRIER_QUEUE,      /* the producer submits to the GPU queue itself (mid-frame flush, one-shot copies) */
    JPT_RQ_BARRIER_SHUTDOWN,
    JPT_RQ_BARRIER_COUNT
} jpt_rq_barrier_t;

typedef enum {
    JPT_RQ_FALLBACK_NONE,
    JPT_RQ_FALLBACK_DISABLED,       /* threaded rendering is off */
    JPT_RQ_FALLBACK_THREAD_START,   /* the render thread could not be created */
    JPT_RQ_FALLBACK_WORKER_FAILED,  /* a packet failed fatally on the render thread */
    JPT_RQ_FALLBACK_UNSUPPORTED,    /* the backend cannot record off its immediate context */
    JPT_RQ_FALLBACK_COUNT
} jpt_rq_fallback_t;

/* Return values of an execute callback. */
enum { JPT_RQ_OK = 0, JPT_RQ_FATAL = -1 };

typedef struct {
    uint64_t serial;
    int frame;          /* ends a frame: counts against the frame limit */
    int status;         /* the execute callback's result */
    int ran_inline;     /* executed on the producer thread (synchronous fallback) */
    double exec_ms;     /* whole execution on the consumer */
    double present_ms;  /* the part the callback reports as its Present call */
    double queued_ms;   /* from submit to the start of execution */
    int64_t done_ns;    /* monotonic clock at the end of execution */
    size_t size;
    unsigned char payload[JPT_RQ_PAYLOAD_MAX];
} jpt_rq_item_t;

/* Runs on the render thread (or inline in the synchronous fallback). May set item->present_ms. */
typedef int (*jpt_rq_execute_fn)(void* user, jpt_rq_item_t* item);
/* Runs on the producer thread, once per item, in serial order. It must not call back into the queue. */
typedef void (*jpt_rq_complete_fn)(void* user, const jpt_rq_item_t* item);

typedef struct {
    unsigned long long packets, frames, frames_async, frames_sync, inline_packets, failures;
    unsigned long long barriers[JPT_RQ_BARRIER_COUNT];
    size_t payload_bytes;
    unsigned depth_high_water, frames_high_water;
    unsigned long long depth_samples, depth_sum;
    double producer_wait_ms, barrier_wait_ms, consumer_wait_ms, exec_ms, present_ms;
    jpt_rq_fallback_t fallback;
} jpt_rq_stats_t;

typedef struct jpt_render_queue jpt_render_queue_t;

typedef struct {
    unsigned max_frames;  /* 1 or 2: frames submitted and not yet executed */
    int threaded;         /* 0: every packet executes inline at submit */
    jpt_rq_execute_fn execute;
    jpt_rq_complete_fn complete;
    void* user;
} jpt_rq_config_t;

/* NULL only when out of memory. A render thread that cannot start leaves a working synchronous queue. */
jpt_render_queue_t* jpt_rq_create(const jpt_rq_config_t* cfg);
/* Drains, delivers the remaining completions and joins the render thread. NULL is ignored. */
void jpt_rq_destroy(jpt_render_queue_t* q);

int jpt_rq_threaded(const jpt_render_queue_t* q);
jpt_rq_fallback_t jpt_rq_fallback(const jpt_render_queue_t* q);
const char* jpt_rq_fallback_name(jpt_rq_fallback_t f);
const char* jpt_rq_barrier_name(jpt_rq_barrier_t b);

/* Copies size bytes of payload. Waits (without spinning) while the slots are full or, for a frame, while max_frames
 * frames are pending. Returns the serial, 0 when size is too large. */
uint64_t jpt_rq_submit(jpt_render_queue_t* q, const void* payload, size_t size, int frame);
/* Delivers finished completions without waiting. Returns how many. */
unsigned jpt_rq_poll(jpt_render_queue_t* q);
/* Waits until every submitted packet has executed, then delivers the completions. Counted under reason. */
void jpt_rq_drain(jpt_render_queue_t* q, jpt_rq_barrier_t reason);
/* Waits until the packet with this serial (and every one before it) has executed. */
void jpt_rq_wait_executed(jpt_render_queue_t* q, uint64_t serial);
/* Packets submitted and not yet executed (the executing one included). */
unsigned jpt_rq_pending(const jpt_render_queue_t* q);
uint64_t jpt_rq_last_serial(const jpt_render_queue_t* q);
uint64_t jpt_rq_executed_serial(const jpt_render_queue_t* q);

void jpt_rq_get_stats(const jpt_render_queue_t* q, jpt_rq_stats_t* out);

/* A monotonic clock in nanoseconds, the same on both hosts. */
int64_t jpt_rq_now_ns(void);

#ifdef __cplusplus
}
#endif

#endif
