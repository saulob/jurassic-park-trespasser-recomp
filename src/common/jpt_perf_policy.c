#include "jpt_perf_policy.h"

#include <stdio.h>
#include <string.h>

#include "jpt_renderer.h"

static int resolved_renderer(const jpt_perf_request_t* in) {
    if (in->renderer == JPT_RENDERER_AUTO) return in->is_windows ? JPT_RENDERER_D3D11 : JPT_RENDERER_VULKAN;
    return in->renderer;
}

static int pick(int forced, int policy) { return forced >= 0 ? forced != 0 : policy; }

/* Low latency stays a command-line choice: its wait before each frame trades frame rate for input delay. A frame queue
 * of one keeps the render thread's overlap without adding a frame of delay. */
void jpt_perf_policy_decide(const jpt_perf_request_t* in, jpt_perf_policy_t* out) {
    const int renderer = resolved_renderer(in);
    const int hardware = renderer == JPT_RENDERER_D3D11 || renderer == JPT_RENDERER_VULKAN;
    const int on = in->requested && hardware;
    memset(out, 0, sizeof *out);
    out->threaded = hardware && pick(in->force_threaded, on);
    out->threaded_needs_driver_lists = out->threaded && in->force_threaded < 0 && renderer == JPT_RENDERER_D3D11;
    out->low_latency = hardware && pick(in->force_low_latency, 0);
    out->frame_queue = in->force_frame_queue == 2 && !out->low_latency ? 2u : 1u;
    out->shader_cache = hardware && pick(in->force_shader_cache, on);
    out->bindless = renderer == JPT_RENDERER_VULKAN && pick(in->force_bindless, on);
    out->workers = on;
}

static const char* source(int forced) { return forced >= 0 ? " (command line)" : ""; }

static const char* on_off(int v) { return v ? "on" : "off"; }

void jpt_perf_policy_describe(const jpt_perf_request_t* in, const jpt_perf_policy_t* p, char* out, size_t cap) {
    const int renderer = resolved_renderer(in);
    const int hardware = renderer == JPT_RENDERER_D3D11 || renderer == JPT_RENDERER_VULKAN;
    if (!cap) return;
    if (!hardware) {
        snprintf(out, cap, "performance optimizations %s: not used by the Software renderer", on_off(in->requested));
        return;
    }
    snprintf(out, cap,
             "performance optimizations %s; effective: render thread %s%s%s, frame queue %u%s, low latency %s%s, "
             "shader and pipeline caches %s%s, parallel shader compilation and pipeline prewarming %s, bindless "
             "textures %s%s",
             on_off(in->requested), on_off(p->threaded), source(in->force_threaded),
             p->threaded_needs_driver_lists ? " (only with the driver's own command lists)" : "", p->frame_queue,
             source(in->force_frame_queue), on_off(p->low_latency), source(in->force_low_latency),
             on_off(p->shader_cache), source(in->force_shader_cache), on_off(p->workers),
             renderer == JPT_RENDERER_VULKAN ? (p->bindless ? "on when the device supports them" : "off") : "n/a",
             renderer == JPT_RENDERER_VULKAN ? source(in->force_bindless) : "");
}
