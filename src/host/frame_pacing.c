#include "frame_pacing.h"

#include "frame_metrics.h"
#include "jpt_frame_pacer.h"
#include "jpt_render_queue.h"

/* The monitor can change (window moved, display mode): its rate is asked again this often. */
#define REFRESH_RECHECK_NS 2000000000LL

static struct {
    int limit, vsync;
    double (*refresh_source)(void);
    double refresh_hz;
    int64_t refresh_checked_ns;
    jpt_pacer_t pacer;
} P;

void frame_pacing_configure(int fps_limit, int vsync) {
    P.limit = fps_limit;
    P.vsync = vsync != 0;
    P.refresh_checked_ns = 0;
}

void frame_pacing_set_vsync(int vsync) { P.vsync = vsync != 0; }

void frame_pacing_set_refresh_source(double (*refresh_hz)(void)) {
    P.refresh_source = refresh_hz;
    P.refresh_checked_ns = 0;
}

static void refresh_target(int64_t now) {
    if (P.refresh_source && (!P.refresh_checked_ns || now - P.refresh_checked_ns >= REFRESH_RECHECK_NS)) {
        P.refresh_hz = P.refresh_source();
        P.refresh_checked_ns = now;
    }
    jpt_pacer_set_rate(&P.pacer, jpt_fps_target(P.limit, P.vsync, P.refresh_hz));
}

double frame_pacing_target_fps(void) { return jpt_fps_target(P.limit, P.vsync, P.refresh_hz); }

void frame_pacing_end_frame(void (*latency_wait)(void)) {
    int64_t start = jpt_rq_now_ns(), now, wait;
    if (latency_wait) latency_wait();
    now = jpt_rq_now_ns();
    refresh_target(now);
    wait = jpt_pacer_next(&P.pacer, now);
    if (!latency_wait && wait <= 0) return;
    jpt_pacer_sleep_ns(wait);
    fm_note_pacing((double)(jpt_rq_now_ns() - start) / 1e6);
}
