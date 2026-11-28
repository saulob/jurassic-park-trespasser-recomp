/* Feeds a render queue's cumulative statistics into the frame metrics as per-frame deltas (guest thread). */
#ifndef JPT_RENDER_QUEUE_METRICS_H
#define JPT_RENDER_QUEUE_METRICS_H

#include "frame_metrics.h"
#include "jpt_render_queue.h"

static inline void rq_metrics_feed(const jpt_rq_stats_t* now, jpt_rq_stats_t* prev) {
    unsigned long long barriers = 0, before = 0;
    for (int i = 0; i < JPT_RQ_BARRIER_COUNT; i++) {
        barriers += now->barriers[i];
        before += prev->barriers[i];
    }
    fm_count(FM_RT_PACKETS, now->packets - prev->packets);
    fm_count(FM_RT_FRAMES_ASYNC, now->frames_async - prev->frames_async);
    fm_count(FM_RT_FRAMES_SYNC, now->frames_sync - prev->frames_sync);
    fm_count(FM_RT_BARRIERS, barriers - before);
    fm_count(FM_RT_PAYLOAD_BYTES, (uint64_t)(now->payload_bytes - prev->payload_bytes));
    fm_note_producer_wait(now->producer_wait_ms - prev->producer_wait_ms);
    fm_time(FM_T_BARRIER_WAIT, now->barrier_wait_ms - prev->barrier_wait_ms);
    fm_time(FM_T_CONSUMER_WAIT, now->consumer_wait_ms - prev->consumer_wait_ms);
    fm_time(FM_T_RENDER_EXEC, now->exec_ms - prev->exec_ms);
    *prev = *now;
}

#endif
