#include "linux_vulkan.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_video.h>

#include "jpt_display.h"
#include "jpt_present_policy.h"
#include "linux_d3d.h"
#include "linux_log.h"
#include "frame_metrics.h"
#include "frame_pacing.h"
#include "render_queue_metrics.h"
#include "perf_sections.h"
#include "jpt_perf_policy.h"
#include "resource_workers.h"
#include "scene_light.h"
#include "vk_context.h"
#include "vk_renderer.h"

typedef struct {
    int configured;
    jpt_config_t cfg;
    jpt_perf_policy_t perf;
    char env_renderer[32];
    char cli_renderer[32];
    char cli_gpu[JPT_GPU_LABEL_MAX];
    char cache_path[512];
    jpt_renderer_decision_t decision;
    char notice[512];
    int active;

    jpt_vk_renderer_t* renderer;
    int scene_begun;
    unsigned generation;
    uint32_t win_w, win_h;
    uint32_t rt_w, rt_h;
    int fullscreen;
    uint8_t* frame_rgba;
    size_t frame_rgba_cap;
    jpt_rq_stats_t rq_fed;
    struct SDL_Window* window;
} lx_vk_state_t;

static lx_vk_state_t g_vk;

static double lx_display_refresh_hz(void) {
    const SDL_DisplayMode* mode;
    SDL_DisplayID display;
    if (!g_vk.window) return 0.0;
    display = SDL_GetDisplayForWindow(g_vk.window);
    mode = display ? SDL_GetCurrentDisplayMode(display) : NULL;
    return mode && mode->refresh_rate > 0.0f ? (double)mode->refresh_rate : 0.0;
}

static const lx_gpu_ops_t k_gpu_ops;

/* The Linux host times frames when it presents them (linux_screen.c); a frame the render thread executed adds its
 * Present time and counts as rendered. */
static void queued_frame_presented(void* user, const jpt_vk_presented_t* p) {
    (void)user;
    fm_frame_rendered();
    if (p->presented) fm_note_present(p->present_ms);
}

static void vk_log_bridge(const char* msg, void* user) {
    (void)user;
    if (msg && msg[0]) lx_log("vulkan", "%s", msg);
}

void lx_vk_set_cli_overrides(const char* renderer_opt, const char* gpu_opt) {
    if (renderer_opt && renderer_opt[0]) snprintf(g_vk.cli_renderer, sizeof g_vk.cli_renderer, "%s", renderer_opt);
    else g_vk.cli_renderer[0] = 0;
    if (gpu_opt && gpu_opt[0]) snprintf(g_vk.cli_gpu, sizeof g_vk.cli_gpu, "%s", gpu_opt);
    else g_vk.cli_gpu[0] = 0;
}

void lx_vk_set_env_renderer(const char* renderer_env) {
    if (renderer_env && renderer_env[0]) snprintf(g_vk.env_renderer, sizeof g_vk.env_renderer, "%s", renderer_env);
    else g_vk.env_renderer[0] = 0;
}

void lx_vk_configure(const jpt_config_t* cfg, const char* cache_dir) {
    jpt_renderer_selection_t rsel;
    jpt_renderer_t req = JPT_RENDERER_AUTO;
    jpt_vk_probe_result_t probe;
    const char* gpu_req = "";

    if (cfg) g_vk.cfg = *cfg;
    else jpt_config_defaults(&g_vk.cfg);
    {
        jpt_perf_request_t request;
        char line[512];
        memset(&request, 0, sizeof request);
        request.requested = g_vk.cfg.performance_optimizations;
        request.renderer = g_vk.cfg.renderer;
        request.force_threaded = g_vk.cfg.force_threaded;
        request.force_frame_queue = g_vk.cfg.force_frame_queue;
        request.force_low_latency = g_vk.cfg.force_low_latency;
        request.force_shader_cache = g_vk.cfg.force_shader_cache;
        request.force_bindless = g_vk.cfg.force_bindless;
        jpt_perf_policy_decide(&request, &g_vk.perf);
        jpt_perf_policy_describe(&request, &g_vk.perf, line, sizeof line);
        lx_log("settings", "%s; World Detail %s", line, jpt_world_detail_keys[g_vk.cfg.world_detail]);
    }
    frame_pacing_configure(g_vk.cfg.fps_limit, g_vk.cfg.vsync);
    frame_pacing_set_refresh_source(lx_display_refresh_hz);

    jpt_renderer_select_request(g_vk.cfg.renderer_from_ini, (jpt_renderer_t)g_vk.cfg.renderer, g_vk.env_renderer,
                                g_vk.cli_renderer, &rsel);
    jpt_config_apply(&g_vk.cfg, JPT_KEY_RENDERER, jpt_renderer_key(rsel.requested));
    if (g_vk.cli_gpu[0]) jpt_config_apply(&g_vk.cfg, JPT_KEY_GRAPHICS_CARD, g_vk.cli_gpu);

    lx_log("Linux settings",
           "renderer selection: ini=%s, env(TRESPASSER_RENDERER)=%s%s, cli=%s -> requested=%s (source=%s)",
           rsel.ini_present ? jpt_renderer_key(rsel.ini_value) : "unset",
           rsel.env_present ? g_vk.env_renderer : "unset",
           rsel.env_present ? (!rsel.env_valid ? " [invalid, ignored]"
                                               : (rsel.env_ignored ? " [ignored]" : ""))
                            : "",
           rsel.cli_present ? g_vk.cli_renderer : "unset", jpt_renderer_key(rsel.requested),
           jpt_renderer_source_name(rsel.source));

    req = rsel.requested;
    gpu_req = g_vk.cfg.graphics_card;

    if (cache_dir && cache_dir[0] && g_vk.perf.shader_cache)
        snprintf(g_vk.cache_path, sizeof g_vk.cache_path, "%s/vulkan_pipeline.cache", cache_dir);
    else
        g_vk.cache_path[0] = 0;

    memset(&probe, 0, sizeof probe);
    int vk_ok = (req == JPT_RENDERER_SOFTWARE) ? 0 : jpt_vk_probe_headless(gpu_req, &probe);
    jpt_renderer_resolve_policy(req, 0 /* Linux */, 0 /* D3D11 */, vk_ok, probe.summary, &g_vk.decision);
    g_vk.active = (g_vk.decision.chosen == JPT_RENDERER_VULKAN) ? 1 : 0;
    g_vk.configured = 1;
    lx_d3d_set_gpu(g_vk.active ? &k_gpu_ops : NULL);
    if (g_vk.active && g_vk.perf.workers && !rw_pool()) {
        if (rw_start(0))
            lx_log("renderer", "shader compilation and pipeline prewarming: %u worker threads (%u logical processors)",
                   rw_threads(), jpt_wp_logical_processors());
        else
            lx_log("renderer", "shader compilation and pipeline prewarming: no worker thread could start; done on the "
                   "game thread");
        fm_set_resource_workers(rw_threads());
    }

    lx_log("renderer", "requested=%s chosen=%s%s (%s)", jpt_renderer_key(g_vk.decision.requested),
           jpt_renderer_key(g_vk.decision.chosen), g_vk.decision.fallback ? " [fallback]" : "", g_vk.decision.reason);
    g_vk.notice[0] = 0;
    if (req != JPT_RENDERER_SOFTWARE && g_vk.decision.chosen == JPT_RENDERER_SOFTWARE)
        snprintf(g_vk.notice, sizeof g_vk.notice, "Vulkan could not start: %s. The game runs with the Software renderer.",
                 probe.summary[0] ? probe.summary : g_vk.decision.reason);
}

const char* lx_vk_graphics_notice(void) { return g_vk.notice; }

int lx_vk_active(void) { return g_vk.active; }

const jpt_renderer_decision_t* lx_vk_decision(void) { return &g_vk.decision; }

static jpt_size_t render_box(uint32_t width, uint32_t height) {
    jpt_size_t box = jpt_render_box(g_vk.cfg.render_preset, g_vk.cfg.aspect, (int)width, (int)height);
    if (g_vk.cfg.render_preset < 0 && g_vk.cfg.render_w > 0 && g_vk.cfg.render_h > 0) {
        box.width = g_vk.cfg.render_w;
        box.height = g_vk.cfg.render_h;
    }
    return box;
}

void lx_vk_window_failed(const char* why) {
    g_vk.active = 0;
    lx_d3d_set_gpu(NULL);
    g_vk.decision.chosen = JPT_RENDERER_SOFTWARE;
    g_vk.decision.fallback = 1;
    snprintf(g_vk.decision.reason, sizeof g_vk.decision.reason, "Vulkan window init failed: %s", why);
    snprintf(g_vk.notice, sizeof g_vk.notice, "Vulkan could not start: %s. The game runs with the Software renderer.", why);
}

int lx_vk_attach_window(struct SDL_Window* window, uint32_t width, uint32_t height, int fullscreen) {
    jpt_vk_renderer_desc_t desc;
    char err[256] = { 0 };

    if (!g_vk.active || !window) return 0;
    if (g_vk.renderer) jpt_vk_renderer_destroy(g_vk.renderer);
    g_vk.generation++;
    g_vk.scene_begun = 0;

    memset(&desc, 0, sizeof desc);
    desc.window = window;
    g_vk.window = window;
    desc.gpu_request = g_vk.cfg.graphics_card;
    desc.cache_path = g_vk.cache_path[0] ? g_vk.cache_path : NULL;
    desc.workers = rw_pool();
    desc.bindless = g_vk.perf.bindless;
    desc.log_fn = vk_log_bridge;

    jpt_size_t box = render_box(width, height);
    desc.cfg.guest_w = 640;
    desc.cfg.guest_h = 480;
    desc.cfg.internal_w = (uint32_t)(box.width > 0 ? box.width : (int)width);
    desc.cfg.internal_h = (uint32_t)(box.height > 0 ? box.height : (int)height);
    desc.cfg.window_w = width;
    desc.cfg.window_h = height;
    desc.cfg.aspect_idx = g_vk.cfg.aspect;
    desc.cfg.stretch = g_vk.cfg.stretch;
    desc.cfg.vsync = g_vk.cfg.vsync;
    desc.cfg.msaa = g_vk.cfg.msaa ? g_vk.cfg.msaa : 1u;
    desc.cfg.texture_filter = g_vk.cfg.texture_filter;
    desc.cfg.ao_level = g_vk.cfg.ambient_occlusion;
    desc.cfg.water_refraction = g_vk.cfg.water_refraction;
    desc.cfg.enhanced_sky = g_vk.cfg.enhanced_sky;
    desc.cfg.fov_degrees = g_vk.cfg.fov;

    g_vk.renderer = jpt_vk_renderer_create(&desc, err, sizeof err);
    if (!g_vk.renderer) {
        lx_log("vulkan", "Vulkan window initialization failed (%s); falling back to Software", err);
        lx_vk_window_failed(err);
        return 0;
    }

    if (g_vk.perf.threaded) {
        int threaded = jpt_vk_renderer_set_threading(g_vk.renderer, 1, queued_frame_presented, NULL);
        jpt_vk_renderer_queue_stats(g_vk.renderer, &g_vk.rq_fed);
        fm_set_render_thread(threaded && g_vk.rq_fed.fallback == JPT_RQ_FALLBACK_NONE);
        lx_log("vulkan", "threaded rendering: %s; one frame queued for the render thread at most (two frame slots)",
               threaded ? jpt_rq_fallback_name(g_vk.rq_fed.fallback) : "could not start");
    }
    g_vk.rt_w = desc.cfg.internal_w;
    g_vk.rt_h = desc.cfg.internal_h;
    g_vk.win_w = width;
    g_vk.win_h = height;
    g_vk.fullscreen = fullscreen ? 1 : 0;
    jpt_vk_renderer_set_present_options(g_vk.renderer, g_vk.cfg.vsync, g_vk.fullscreen, g_vk.cfg.stretch);
    return 1;
}

void lx_vk_on_resize(uint32_t width, uint32_t height) {
    if (width && height) {
        g_vk.win_w = width;
        g_vk.win_h = height;
    }
    if (g_vk.renderer) jpt_vk_renderer_on_resize(g_vk.renderer, width, height);
}

void lx_vk_set_fullscreen(int fullscreen) {
    g_vk.fullscreen = fullscreen ? 1 : 0;
    if (g_vk.renderer) jpt_vk_renderer_set_present_options(g_vk.renderer, g_vk.cfg.vsync, g_vk.fullscreen, g_vk.cfg.stretch);
}

static void convert_lx_frame_rgba(const lx_frame_t* f) {
    size_t need = (size_t)f->width * (size_t)f->height * 4u;
    if (need > g_vk.frame_rgba_cap) {
        uint8_t* grown = (uint8_t*)realloc(g_vk.frame_rgba, need);
        if (!grown) return;
        g_vk.frame_rgba = grown;
        g_vk.frame_rgba_cap = need;
    }
    const uint8_t* src = (const uint8_t*)f->pixels;
    for (int y = 0; y < f->height; y++) {
        const uint8_t* row = src + (size_t)y * (size_t)f->pitch;
        uint8_t* dst = g_vk.frame_rgba + (size_t)y * (size_t)f->width * 4u;
        if (f->format == LX_PF_RGB565) {
            for (int x = 0; x < f->width; x++) {
                uint16_t p = (uint16_t)(row[x * 2] | (row[x * 2 + 1] << 8));
                uint32_t r5 = (p >> 11) & 31u, g6 = (p >> 5) & 63u, b5 = p & 31u;
                dst[x * 4 + 0] = (uint8_t)((r5 << 3) | (r5 >> 2));
                dst[x * 4 + 1] = (uint8_t)((g6 << 2) | (g6 >> 4));
                dst[x * 4 + 2] = (uint8_t)((b5 << 3) | (b5 >> 2));
                dst[x * 4 + 3] = 255;
            }
        } else {
            for (int x = 0; x < f->width; x++) {
                dst[x * 4 + 0] = row[x * 4 + 2];
                dst[x * 4 + 1] = row[x * 4 + 1];
                dst[x * 4 + 2] = row[x * 4 + 0];
                dst[x * 4 + 3] = 255;
            }
        }
    }
}

static int open_frame(void) {
    if (!g_vk.renderer || jpt_vk_renderer_is_device_lost(g_vk.renderer)) return 0;
    if (!g_vk.scene_begun) g_vk.scene_begun = jpt_vk_renderer_begin_frame(g_vk.renderer);
    return g_vk.scene_begun;
}

static uint64_t grew(uint64_t now, uint64_t before) { return now > before ? now - before : 0u; }
static double grew_ms(double now, double before) { return now > before ? now - before : 0.0; }

/* The renderer's cumulative counters since the last presented frame; a new renderer starts from zero. */
static void feed_frame_metrics(void) {
    static jpt_vk_renderer_stats_t prev;
    static const jpt_vk_renderer_t* owner;
    jpt_vk_renderer_stats_t now;
    if (owner != g_vk.renderer) {
        memset(&prev, 0, sizeof prev);
        owner = g_vk.renderer;
    }
    memset(&now, 0, sizeof now);
    jpt_vk_renderer_get_stats(g_vk.renderer, &now);
    fm_count(FM_DRAW_CALLS, grew(now.draw_calls_requested, prev.draw_calls_requested));
    fm_count(FM_BATCHES, grew(now.draw_calls_recorded, prev.draw_calls_recorded));
    fm_count(FM_UPLOADS, grew(now.texture_updates, prev.texture_updates));
    fm_count(FM_UPLOAD_BYTES, grew(now.texture_upload_bytes, prev.texture_upload_bytes));
    fm_count(FM_TEXTURE_MISSES, grew(now.textures_created, prev.textures_created));
    fm_count(FM_READBACKS, grew(now.scene_readbacks, prev.scene_readbacks) + grew(now.last_frame_readbacks, prev.last_frame_readbacks));
    fm_count(FM_READBACK_BYTES, grew(now.scene_readback_pixels, prev.scene_readback_pixels) * 2u);
    fm_count(FM_COPIES, grew(now.last_frame_copies, prev.last_frame_copies) +
                            grew(now.water_scene_copies, prev.water_scene_copies) + grew(now.msaa_resolves, prev.msaa_resolves));
    fm_count(FM_COPY_BYTES, grew(now.copy_bytes_history, prev.copy_bytes_history) +
                                grew(now.copy_bytes_water, prev.copy_bytes_water) +
                                grew(now.copy_bytes_resolve, prev.copy_bytes_resolve));
    fm_count(FM_COPY_HISTORY_BYTES, grew(now.copy_bytes_history, prev.copy_bytes_history));
    fm_count(FM_COPY_WATER_BYTES, grew(now.copy_bytes_water, prev.copy_bytes_water));
    fm_count(FM_COPY_RESOLVE_BYTES, grew(now.copy_bytes_resolve, prev.copy_bytes_resolve));
    fm_count(FM_PIPELINE_HITS, grew(now.pipeline_cache_hits, prev.pipeline_cache_hits));
    fm_count(FM_PIPELINE_MISSES, grew(now.pipelines_created, prev.pipelines_created));
    fm_count(FM_SHADER_BUILDS, grew(now.pipelines_created, prev.pipelines_created));
    fm_count(FM_FIRST_USE_BUILDS, grew(now.pipelines_first_use, prev.pipelines_first_use));
    fm_time(FM_T_FIRST_USE_BUILD, grew_ms(now.first_use_ms, prev.first_use_ms));
    fm_time(FM_T_SUBMIT, grew_ms(now.cpu_draw_ms, prev.cpu_draw_ms) + grew_ms(now.cpu_submit_ms, prev.cpu_submit_ms));
    fm_time(FM_T_UPLOAD, grew_ms(now.cpu_upload_ms, prev.cpu_upload_ms));
    fm_time(FM_T_READBACK, grew_ms(now.cpu_readback_ms, prev.cpu_readback_ms));
    fm_time(FM_T_SYNC, grew_ms(now.cpu_sync_ms, prev.cpu_sync_ms));
    fm_note_swap_wait(grew_ms(now.cpu_acquire_ms, prev.cpu_acquire_ms));
    if (now.gpu_samples > prev.gpu_samples) {
        double n = (double)(now.gpu_samples - prev.gpu_samples);
        fm_gpu_sample(grew_ms(now.gpu_total_ms, prev.gpu_total_ms) / n);
        fm_gpu_elapsed_sample(grew_ms(now.gpu_elapsed_ms, prev.gpu_elapsed_ms) / n);
    }
    prev = now;
}

static void latency_wait(void) {
    if (g_vk.renderer) jpt_vk_renderer_latency_wait(g_vk.renderer);
}

static void close_frame(void) {
    int64_t start = perf_section_begin();
    int queued = jpt_vk_renderer_threaded(g_vk.renderer), ok;
    if (!queued) fm_frame_rendered();
    jpt_vk_renderer_set_timings(g_vk.renderer, fm_detail());
    {
        const scene_light_t* sun = scene_light_current();
        jpt_lighting_params_t lp;
        jpt_lighting_params_init(&lp, 1.0f, 1.0f);
        if (sun->valid) {
            memcpy(lp.light, sun->view, sizeof lp.light);
            lp.strength = sun->intensity;
            lp.ambient = sun->ambient;
        }
        jpt_vk_renderer_set_lighting(g_vk.renderer, jpt_lighting_enhanced() && sun->valid, &lp);
    }
    ok = jpt_vk_renderer_end_and_present(g_vk.renderer);
    if (ok && !queued) fm_note_present((double)(perf_section_begin() - start) / 1e6);
    if (queued) {
        jpt_rq_stats_t now;
        jpt_vk_renderer_poll(g_vk.renderer);
        jpt_vk_renderer_queue_stats(g_vk.renderer, &now);
        fm_note_queue_depth((unsigned)(now.packets - now.frames_async - now.frames_sync));
        rq_metrics_feed(&now, &g_vk.rq_fed);
    }
    feed_frame_metrics();
    g_vk.scene_begun = 0;
    if (ok) frame_pacing_end_frame(g_vk.perf.low_latency ? latency_wait : NULL);
}

/* The picture in its own shape inside the whole window (as the SDL renderer shows it), whatever shape the 3D target has. */
void lx_vk_present_frame(const lx_frame_t* frame) {
    static const uint8_t black[4] = { 0, 0, 0, 255 };
    jpt_vk_layer_opts_t opts = { 1, 0, 0, 0, NULL };
    lx_view_t view;
    float rect[4];
    if (!frame || !frame->pixels || frame->width <= 0 || frame->height <= 0 || !open_frame()) return;
    jpt_vk_renderer_set_present_options(g_vk.renderer, g_vk.cfg.vsync, g_vk.fullscreen, 1);
    jpt_vk_renderer_set_ao_params(g_vk.renderer, JPT_AO_OFF, 0.0f, 0);
    jpt_vk_renderer_clear_layer(g_vk.renderer, JPT_LAYER_HOST_OVERLAYS);
    convert_lx_frame_rgba(frame);
    if (g_vk.frame_rgba) {
        view = lx_present_view((int)g_vk.win_w, (int)g_vk.win_h, frame->width, frame->height, g_vk.cfg.stretch);
        rect[0] = (float)view.x / (float)g_vk.win_w;
        rect[1] = (float)view.y / (float)g_vk.win_h;
        rect[2] = (float)(view.x + view.w) / (float)g_vk.win_w;
        rect[3] = (float)(view.y + view.h) / (float)g_vk.win_h;
        jpt_vk_renderer_submit_layer_ex(g_vk.renderer, JPT_LAYER_VIDEO, black, 1, 1, &opts);
        opts.norm_rect = rect;
        jpt_vk_renderer_submit_layer_ex(g_vk.renderer, JPT_LAYER_FRONTEND_HD, g_vk.frame_rgba, (uint32_t)frame->width,
                                        (uint32_t)frame->height, &opts);
    }
    close_frame();
}

void lx_vk_present_scene(const lx_scene_frame_t* frame) {
    const jpt_vk_layer_opts_t opts = { 1, 2, 0, 0, NULL };
    if (!frame || !open_frame()) return;
    jpt_vk_renderer_set_present_options(g_vk.renderer, g_vk.cfg.vsync, g_vk.fullscreen, g_vk.cfg.stretch);
    jpt_vk_renderer_clear_layer(g_vk.renderer, JPT_LAYER_VIDEO);
    jpt_vk_renderer_clear_layer(g_vk.renderer, JPT_LAYER_FRONTEND_HD);
    if (frame->overlay)
        jpt_vk_renderer_submit_layer_ex(g_vk.renderer, JPT_LAYER_HOST_OVERLAYS, frame->overlay, (uint32_t)frame->overlay_w,
                                        (uint32_t)frame->overlay_h, &opts);
    else
        jpt_vk_renderer_clear_layer(g_vk.renderer, JPT_LAYER_HOST_OVERLAYS);
    close_frame();
}

void lx_vk_shutdown(void) {
    if (g_vk.renderer) {
        jpt_vk_renderer_stats_t st;
        jpt_vk_renderer_get_stats(g_vk.renderer, &st);
        lx_log("vulkan", "pipelines: %llu created, %llu taken from the list of earlier sessions, %llu created at their "
               "first draw inside a frame (%.1f ms)", (unsigned long long)st.pipelines_created,
               (unsigned long long)st.pipelines_prewarmed, (unsigned long long)st.pipelines_first_use, st.first_use_ms);
        lx_log("vulkan", "bindless textures: %s; %llu draws through the bindless set, %llu fell back to per-batch "
               "descriptors (set full), %llu indices in use at most, %llu retired after their frames",
               jpt_vk_renderer_bindless(g_vk.renderer) ? "on" : "off", (unsigned long long)st.bindless_draws,
               (unsigned long long)st.bindless_fallback_draws, (unsigned long long)st.bindless_slots_peak,
               (unsigned long long)st.bindless_retired);
        jpt_vk_renderer_destroy(g_vk.renderer);
        g_vk.renderer = NULL;
    }
    free(g_vk.frame_rgba);
    g_vk.frame_rgba = NULL;
    g_vk.frame_rgba_cap = 0;
    g_vk.scene_begun = 0;
    g_vk.generation++;
}

/* ---- the operations linux_d3d_target.c draws with ---- */

static int gpu_available(void) { return g_vk.active && lx_window_backend() != lx_virtual_backend(); }

/* The target keeps the guest's shape inside the launcher's render resolution. */
static void size_target(uint32_t legacy_w, uint32_t legacy_h) {
    const jpt_size_t box = render_box(g_vk.win_w, g_vk.win_h);
    unsigned w = legacy_w, h = legacy_h;
    jpt_choose_render_size((unsigned)box.width, (unsigned)box.height, (int)g_vk.win_w, (int)g_vk.win_h, legacy_w, legacy_h, &w, &h);
    jpt_vk_renderer_set_guest_size(g_vk.renderer, legacy_w, legacy_h);
    if (!w || !h || (w == g_vk.rt_w && h == g_vk.rt_h)) return;
    if (!jpt_vk_renderer_set_internal_size(g_vk.renderer, w, h)) return;
    g_vk.rt_w = w;
    g_vk.rt_h = h;
    lx_log("vulkan", "3D render target %ux%u for a %ux%u screen", w, h, legacy_w, legacy_h);
}

static int gpu_begin(uint32_t legacy_w, uint32_t legacy_h) {
    if (!g_vk.renderer) return 0;
    if (!g_vk.scene_begun) size_target(legacy_w, legacy_h);
    return open_frame();
}

static void gpu_target_size(uint32_t* w, uint32_t* h) {
    *w = g_vk.rt_w;
    *h = g_vk.rt_h;
}

static int gpu_uses_mips(void) { return g_vk.cfg.texture_filter != JPT_FILTER_ORIGINAL; }

static uint64_t gpu_texture_create(const jpt_render_tex_desc_t* desc, const void* pixels) {
    return g_vk.renderer ? jpt_vk_renderer_create_texture(g_vk.renderer, desc, pixels) : 0;
}

static int gpu_texture_update(uint64_t id, const jpt_render_tex_desc_t* desc, const void* pixels, const jpt_render_rect_t* dirty) {
    return g_vk.renderer && jpt_vk_renderer_update_texture(g_vk.renderer, id, desc, pixels, dirty);
}

static int gpu_texture_alive(uint64_t id) { return g_vk.renderer && jpt_vk_renderer_texture_alive(g_vk.renderer, id); }

static void gpu_texture_destroy(uint64_t id) {
    if (g_vk.renderer && id) jpt_vk_renderer_destroy_texture(g_vk.renderer, id);
}

static void gpu_scissor(int enabled, int32_t x, int32_t y, uint32_t w, uint32_t h) {
    jpt_vk_renderer_set_viewport(g_vk.renderer, 0, 0, g_vk.rt_w, g_vk.rt_h);
    jpt_vk_renderer_set_scissor(g_vk.renderer, enabled, x, y, w, h);
}

static int gpu_draw(const jpt_render_state_t* state, int prim, const jpt_render_vertex_t* vertices, uint32_t count,
                    const uint16_t* indices, uint32_t index_count) {
    return jpt_vk_renderer_draw(g_vk.renderer, state, (jpt_render_prim_t)prim, vertices, count, indices, NULL, index_count) ==
           JPT_VK_DRAW_SUBMITTED;
}

static void gpu_clear(int color, uint32_t argb, int depth, float z) {
    jpt_vk_renderer_clear(g_vk.renderer, color, argb, depth, z, depth, 0);
}

static void gpu_select_waves(uint32_t slot) { jpt_vk_renderer_select_waves(g_vk.renderer, slot); }

static void gpu_water_params(float strength, float rhw_metre, const float b[4], const float* waves, uint32_t w, uint32_t h) {
    jpt_vk_renderer_set_water_params(g_vk.renderer, strength, rhw_metre, b[0], b[1], b[2], b[3], waves, w, h);
}

static void gpu_sky_params(const float s[5]) { jpt_vk_renderer_set_sky_params(g_vk.renderer, s[0], s[1], s[2], s[3], s[4]); }

static void gpu_ao_params(int level, float tan_half_height, int gameplay) {
    jpt_vk_renderer_set_ao_params(g_vk.renderer, level, tan_half_height, gameplay);
}

static int gpu_read_scene(const jpt_render_rect_t* box, uint32_t legacy_w, uint32_t legacy_h, uint16_t* out, size_t pitch) {
    return jpt_vk_renderer_read_scene_rgb565(g_vk.renderer, box, legacy_w, legacy_h, out, pitch);
}

static int gpu_read_last(uint16_t* out, uint32_t w, uint32_t h, size_t pitch) {
    return g_vk.renderer && jpt_vk_renderer_read_last_frame_rgb565(g_vk.renderer, out, w, h, pitch);
}

static int gpu_overlay(const uint32_t* bgra, size_t pitch, const jpt_render_rect_t* box, uint32_t legacy_w, uint32_t legacy_h, int opaque) {
    return jpt_vk_renderer_draw_overlay(g_vk.renderer, bgra, pitch, box, legacy_w, legacy_h, opaque);
}

static unsigned gpu_generation(void) { return g_vk.generation; }

static int gpu_multisampled(void) { return g_vk.renderer && jpt_vk_renderer_active_msaa(g_vk.renderer) > 1; }

_Static_assert(LX_GPU_WAVE_SLOTS == JPT_VK_WAVE_SLOTS, "one wave field per renderer slot");

static const lx_gpu_ops_t k_gpu_ops = {
    "Vulkan",          gpu_available,     gpu_begin,         gpu_target_size,     gpu_uses_mips, gpu_texture_create,
    gpu_texture_update, gpu_texture_alive, gpu_texture_destroy, gpu_scissor,       gpu_draw,      gpu_clear,
    gpu_select_waves,  gpu_water_params,  gpu_sky_params,    gpu_ao_params,       gpu_read_scene, gpu_read_last,
    gpu_overlay,       gpu_generation,   gpu_multisampled,
};
