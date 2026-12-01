/*
 * Host overhead of one renderer backend on the shared command stream of renderer_workload.h: the backend's own code
 * from the game's calls to the recorded commands, with no window, no swapchain and no presentation. Built twice:
 * renderer_benchmark_d3d11 and renderer_benchmark_vulkan. tools/renderer_benchmark.py compares their output.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "renderer_workload.h"

#ifdef BENCH_VULKAN
#include "ddraw/vk_win_test.h"
#include "vk_context.h"
#define BENCH_NAME "vulkan"
#else
#include "ce_effects.h"
#define BENCH_NAME "d3d11"
#endif

#define WARMUP_FRAMES 40
#define MEASURED_FRAMES 240

static dd_surface_t* g_polygon_surface;
dd_surface_t* dd_surface_from(void* iface) { return iface ? g_polygon_surface : NULL; }

static int compare_double(const void* a, const void* b) {
    double x = *(const double*)a, y = *(const double*)b;
    return x < y ? -1 : x > y;
}

static double percentile(double* sorted, int n, double p) {
    int i = (int)(p * (double)(n - 1) + 0.5);
    return sorted[i < 0 ? 0 : i >= n ? n - 1 : i];
}

#ifndef BENCH_VULKAN
unsigned long long d3d11_be_test_water_copies(void);
size_t d3d11_be_test_water_bytes(void);
int d3d11_be_test_composed_row(d3d_device_t* dev, UINT y, uint16_t* row);

static void water_shift(wl_rig_t* g, double difference) {
    dd_surface_t* texture = &g->texture[2];
    const RECT full = { 0, 0, WL_TEX_SIZE, WL_TEX_SIZE };
    uint16_t* texels = (uint16_t*)texture->bits;
    size_t count = (size_t)texture->pitch * texture->height / 2;
    for (size_t texel = 0; texel < count; texel++) {
        texels[texel] = 0x8FFFu;
        fx_water_store((uintptr_t)(texels + texel), difference, 0.0);
    }
    g->ops->surface_cpu_written(texture, &full);
}

static int water_present(const uint16_t* row) {
    for (int x = WL_W / 2; x < WL_W; x++)
        if ((row[x] & 0x1Fu) != 0) return 1;
    return 0;
}

static void water_scene(wl_rig_t* g, const wl_vertex_t* water, const wl_vertex_t* left) {
    const D3DRECT full = { 0, 0, WL_W, WL_H };
    const jpt_win_backend_ops_t* ops = g->ops;
    wl_defaults(g);
    g->dev.in_scene = 1;
    ops->begin_scene(&g->dev);
    ops->clear(&g->dev, 1, &full, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFFFF0000u, 0.0f);
    wl_set_texture(g, -1);
    wl_draw(g, left, NULL, 0);
    wl_set_render(g, D3DRENDERSTATE_SRCBLEND, D3DBLEND_SRCALPHA);
    wl_set_render(g, D3DRENDERSTATE_DESTBLEND, D3DBLEND_INVSRCALPHA);
    wl_set_render(g, D3DRENDERSTATE_ALPHABLENDENABLE, 1);
    wl_set_render(g, D3DRENDERSTATE_ZWRITEENABLE, 0);
    wl_set_texture(g, 2);
    wl_draw(g, water, NULL, 0);
}

static int interleaved_water(wl_rig_t* g) {
    const jpt_win_backend_ops_t* ops = g->ops;
    D3DRECT full = { 0, 0, WL_W, WL_H };
    wl_vertex_t water[4], object[4];
    dd_surface_t* texture = &g->texture[2];
    unsigned long long copies = d3d11_be_test_water_copies();
    memset(texture->bits, 0, (size_t)texture->pitch * texture->height);
    fx_water_store((uintptr_t)texture->bits, 0.0, 0.0);
    ops->configure_effects(1, 0);
    ops->texture_loaded(texture, texture);
    wl_defaults(g);
    wl_quad(water, 0, 0, WL_W, WL_H, 0.6f, 0x00000000u, 0xFF000000u);
    wl_quad(object, WL_W / 2, 0, WL_W / 2, WL_H, 0.4f, 0xFF0000FFu, 0xFF000000u);
    g->dev.in_scene = 1;
    ops->begin_scene(&g->dev);
    ops->clear(&g->dev, 1, &full, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFFFF0000u, 0.0f);
    wl_set_render(g, D3DRENDERSTATE_SRCBLEND, D3DBLEND_SRCALPHA);
    wl_set_render(g, D3DRENDERSTATE_DESTBLEND, D3DBLEND_INVSRCALPHA);
    wl_set_render(g, D3DRENDERSTATE_ALPHABLENDENABLE, 1);
    wl_set_texture(g, 2);
    wl_draw(g, water, NULL, 0);
    wl_set_render(g, D3DRENDERSTATE_ALPHABLENDENABLE, 0);
    wl_set_texture(g, -1);
    wl_draw(g, object, NULL, 0);
    wl_set_render(g, D3DRENDERSTATE_ALPHABLENDENABLE, 1);
    wl_set_texture(g, 2);
    wl_draw(g, water, NULL, 0);
    ops->end_scene(&g->dev);
    g->dev.in_scene = 0;
    ops->surface_cpu_access(&g->target, 0, CPU_ACCESS_BLT_SOURCE);
    const uint16_t* row = (const uint16_t*)(g->target.bits + (WL_H / 2) * g->target.pitch);
    uint16_t composed[WL_W] = { 0 };
    int ok = row[WL_W / 4] == 0xF800u && row[3 * WL_W / 4] == 0x001Fu &&
             d3d11_be_test_composed_row(&g->dev, WL_H / 2, composed) &&
             composed[3 * WL_W / 4] == 0x001Fu && d3d11_be_test_water_copies() - copies == 1;
    printf("interleaved water preserves scene color: %s (0x%04X, 0x%04X)\n", ok ? "pass" : "FAIL",
           (unsigned)row[WL_W / 4], (unsigned)row[3 * WL_W / 4]);
    return ok;
}

static int water_capture_feedback(wl_rig_t* g) {
    static const WORD first[] = { 0, 1, 3 }, second[] = { 1, 2, 3 };
    static const WORD both[] = { 0, 1, 3, 1, 2, 3 };
    const jpt_win_backend_ops_t* ops = g->ops;
    const D3DRECT full = { 0, 0, WL_W, WL_H };
    wl_vertex_t water[4], stripe[4], object[4], foreground[4];
    dd_surface_t* texture = &g->texture[2];
    uint16_t animated[2][WL_W];
    unsigned dark_edges = 0, captures_measured = 0;
    int ok = 1;
    wl_quad(water, 0, 0, WL_W, WL_H, 0.6f, 0, 0xFF000000u);
    wl_quad(stripe, 0, 0, 120, WL_H, 0.4f, 0xFF101010u, 0xFF000000u);
    wl_quad(object, 400, 90, 80, 60, 0.45f, 0xFF008800u, 0xFF000000u);
    wl_quad(foreground, 380, 310, 16, 12, 0.8f, 0xFF00FF00u, 0xFF000000u);
    g->target.zbuffer = &g->texture[0];

    for (int phase = 0; phase < 2; phase++) {
        for (size_t offset = 0; offset < (size_t)texture->pitch * texture->height; offset += 2)
            fx_water_store((uintptr_t)(texture->bits + offset), phase ? -0.625 : -0.5, 0.0);
        for (int interleaved = 0; interleaved < 2; interleaved++) {
            const unsigned long long captures = d3d11_be_test_water_copies();
            wl_defaults(g);
            g->dev.in_scene = 1;
            ops->begin_scene(&g->dev);
            ops->clear(&g->dev, 1, &full, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFFEEEEEEu, 0.0f);
            wl_set_texture(g, -1);
            wl_draw(g, stripe, NULL, 0);
            if (!interleaved) wl_draw(g, object, NULL, 0);
            wl_set_render(g, D3DRENDERSTATE_SRCBLEND, D3DBLEND_SRCALPHA);
            wl_set_render(g, D3DRENDERSTATE_DESTBLEND, D3DBLEND_INVSRCALPHA);
            wl_set_render(g, D3DRENDERSTATE_ALPHABLENDENABLE, 1);
            wl_set_render(g, D3DRENDERSTATE_ZWRITEENABLE, 0);
            wl_set_texture(g, 2);
            for (unsigned pair = 0; pair < (interleaved ? 30u : 1u); ++pair) {
                wl_draw(g, water, interleaved ? first : both, interleaved ? 3u : 6u);
                if (interleaved) {
                    wl_set_render(g, D3DRENDERSTATE_ALPHABLENDENABLE, 0);
                    wl_set_texture(g, -1);
                    wl_draw(g, object, NULL, 0);
                    wl_set_render(g, D3DRENDERSTATE_ALPHABLENDENABLE, 1);
                    wl_set_texture(g, 2);
                    wl_draw(g, water, second, 3);
                    ops->end_scene(&g->dev);
                }
            }
            wl_set_render(g, D3DRENDERSTATE_ALPHABLENDENABLE, 0);
            wl_set_render(g, D3DRENDERSTATE_ZWRITEENABLE, 1);
            wl_set_texture(g, -1);
            wl_draw(g, foreground, NULL, 0);
            ops->end_scene(&g->dev);
            g->dev.in_scene = 0;
            ops->surface_cpu_access(&g->target, 0, CPU_ACCESS_BLT_SOURCE);
            const uint16_t* row = (const uint16_t*)(g->target.bits + 315 * g->target.pitch);
            ok &= (row[360] >> 11) > 27;
            if (interleaved) {
                RECT changed = { 350, 315, 351, 316 };
                uint16_t* cpu = (uint16_t*)(g->target.bits + 315 * g->target.pitch);
                cpu[350] &= 0xF800u;
                ops->surface_cpu_written(&g->target, &changed);
            }
            uint16_t composed[WL_W] = { 0 };
            ok &= d3d11_be_test_composed_row(&g->dev, 315, composed);
            captures_measured += (unsigned)(d3d11_be_test_water_copies() - captures);
            ok &= d3d11_be_test_water_copies() - captures == 1;
            if (!interleaved) memcpy(animated[phase], composed, sizeof composed);
            unsigned edge = composed[260] >> 11;
            if (interleaved) dark_edges += edge < 8;
            ok &= edge > 27;
            ok &= (composed[180] >> 11) < 8;
            ok &= composed[388] == 0x07E0u;
            if (interleaved) ok &= (composed[350] & 0x07FFu) == 0 && (composed[350] >> 11) > 27;
        }
    }
    g->target.zbuffer = NULL;
    ok &= animated[0][210] != animated[1][210];
    printf("D3D11 water feedback: %u captures for 4 frames (2 with 60 water batches), dark shared edge in %u, "
           "animated displacement %s, pixel checks %s\n", captures_measured, dark_edges,
           animated[0][210] != animated[1][210] ? "pass" : "FAILED", ok ? "passed" : "failed");
    return ok && !dark_edges;
}

static int water_setting(wl_rig_t* g) {
    const jpt_win_backend_ops_t* ops = g->ops;
    dd_surface_t* texture = &g->texture[2];
    wl_vertex_t water[4], left[4];
    uint16_t composed[WL_W], plain[WL_W];
    unsigned long long copies;
    int ok;
    water_shift(g, -0.024);
    ops->configure_effects(1, 0);
    ops->texture_loaded(texture, texture);
    wl_quad(water, 0, 0, WL_W, WL_H, 0.6f, 0x800000FFu, 0xFF000000u);
    wl_quad(left, 0, 0, WL_W / 2, WL_H, 0.5f, 0xFFFFFFFFu, 0xFF000000u);
    water_scene(g, water, left);
    ops->end_scene(&g->dev);
    g->dev.in_scene = 0;
    ops->surface_cpu_access(&g->target, 0, CPU_ACCESS_BLT_SOURCE);
    memcpy(plain, g->target.bits + (WL_H / 2) * g->target.pitch, sizeof plain);
    copies = d3d11_be_test_water_copies();
    ok = water_present(plain);
    ok &= d3d11_be_test_composed_row(&g->dev, WL_H / 2, composed);
    ok &= d3d11_be_test_water_copies() - copies == 1 && composed[WL_W / 2] != plain[WL_W / 2];
    ops->configure_effects(0, 0);
    water_scene(g, water, left);
    ops->end_scene(&g->dev);
    g->dev.in_scene = 0;
    ops->surface_cpu_access(&g->target, 0, CPU_ACCESS_BLT_SOURCE);
    memcpy(plain, g->target.bits + (WL_H / 2) * g->target.pitch, sizeof plain);
    copies = d3d11_be_test_water_copies();
    ok &= water_present(plain);
    ok &= d3d11_be_test_composed_row(&g->dev, WL_H / 2, composed);
    ok &= d3d11_be_test_water_copies() == copies;
    ok &= !memcmp(composed, plain, sizeof plain);
    ops->configure_effects(1, 0);
    printf("D3D11 water setting: enabled %s, disabled original path %s\n", ok ? "composes" : "FAILED",
           ok ? "preserved" : "FAILED");
    return ok;
}

static int water_geometry_writes(wl_rig_t* g) {
    const jpt_win_backend_ops_t* ops = g->ops;
    dd_surface_t* texture = &g->texture[2];
    wl_vertex_t water[4], left[4];
    uint16_t composed[WL_W], plain[WL_W];
    const unsigned long long copies = d3d11_be_test_water_copies();
    RECT changed = { 200, 55, 202, 56 };
    water_shift(g, -0.024);
    ops->configure_effects(1, 0);
    ops->texture_loaded(texture, texture);
    wl_quad(water, 0, 0, WL_W, WL_H, 0.6f, 0x800000FFu, 0xFF000000u);
    wl_quad(left, 0, 0, WL_W / 2, WL_H, 0.5f, 0xFFFFFFFFu, 0xFF000000u);
    water_scene(g, water, left);
    wl_polygon(g, 0, 60, 40);
    ops->end_scene(&g->dev);
    g->dev.in_scene = 0;
    ops->surface_cpu_access(&g->target, 0, CPU_ACCESS_BLT_SOURCE);
    memcpy(plain, g->target.bits + 55 * g->target.pitch, sizeof plain);
    ((uint16_t*)(g->target.bits + 55 * g->target.pitch))[200] = 0xF800u;
    ((uint16_t*)(g->target.bits + 55 * g->target.pitch))[201] = 0xF800u;
    ops->surface_cpu_written(&g->target, &changed);
    int ok = d3d11_be_test_composed_row(&g->dev, 55, composed);
    ok &= d3d11_be_test_water_copies() - copies == 1;
    ok &= composed[80] == plain[80];
    ok &= (composed[200] & 0x07FFu) == 0 && (composed[200] >> 11) > 27;
    ok &= composed[WL_W / 2] != plain[WL_W / 2];
    printf("D3D11 water CPU/GPU writes: GPU polygon %s, CPU pixel %s, water still composed %s\n",
           composed[80] == plain[80] ? "clears coverage" : "FAILED",
           (composed[200] & 0x07FFu) == 0 && (composed[200] >> 11) > 27 ? "clears coverage" : "FAILED",
           composed[WL_W / 2] != plain[WL_W / 2] ? "pass" : "FAILED");
    return ok;
}
#endif

int main(int argc, char** argv) {
    static wl_rig_t rig;
    static double samples[WL_CAT_COUNT + 2][MEASURED_FRAMES];
    const jpt_win_backend_ops_t* ops;
    double before[WL_CAT_COUNT], startup_ms, scene_total, flip_median = 0.0, flip_p95 = 0.0, flip_p99 = 0.0;
    int n = 0;
    const char* out_path = argc > 1 ? argv[1] : NULL;
    int stats_on = 0;
    FILE* out = stdout;
    double t0;

    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--stats")) stats_on = 1;
        if (!strcmp(argv[i], "--mutate")) g_wl_mutation = 0x9e3779b9u;
    }
#ifdef BENCH_VULKAN
    jpt_vk_probe_result_t probe;
    if (!jpt_vk_probe_headless("", &probe) || !probe.available) {
        printf("renderer_benchmark_vulkan: 0 checks, 0 failures (no Vulkan device: %s)\n", probe.summary);
        return 0;
    }
    vk_win_test_enable_headless(WL_W, WL_H);
    vk_win_test_set_stats(stats_on);
    ops = &jpt_vulkan_backend_ops;
#else
    jpt_win_renderer_cfg_t cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.requested = JPT_RENDERER_D3D11;
    cfg.filter = D3DR_FILTER_BILINEAR;
    cfg.msaa = 1;
    ops = &jpt_d3d11_backend_ops;
    ops->configure(&cfg);
    if (!ops->startup()) {
        printf("renderer_benchmark_d3d11: 0 checks, 0 failures (no Direct3D 11 device)\n");
        return 0;
    }
#endif
    t0 = wl_now_ms();
    if (!wl_open(&rig, ops)) {
        printf("renderer_benchmark_%s: FAIL the backend did not attach\n", BENCH_NAME);
        return 1;
    }
    g_polygon_surface = &rig.target;
    for (int f = 0; f < WARMUP_FRAMES; f++) {
        wl_frame(&rig, (unsigned)f);
#ifdef BENCH_VULKAN
        ops->flip(&rig.target, 0);
#endif
    }
    startup_ms = wl_now_ms() - t0;
    memset(rig.ms, 0, sizeof rig.ms);
    rig.draws = rig.state_changes = rig.texture_updates = rig.polygons = 0;
    rig.stream_hash = 14695981039346656037ull;
    for (int f = 0; f < MEASURED_FRAMES; f++) {
        double frame_start;
        memcpy(before, rig.ms, sizeof before);
        frame_start = wl_now_ms();
        wl_frame(&rig, (unsigned)(WARMUP_FRAMES + f));
        scene_total = wl_now_ms() - frame_start;
        for (int c = 0; c < WL_CAT_COUNT; c++) samples[c][n] = rig.ms[c] - before[c];
        samples[WL_CAT_COUNT][n] = scene_total;
#ifdef BENCH_VULKAN
        {
            double flip_start = wl_now_ms();
            ops->flip(&rig.target, 0);
            samples[WL_CAT_COUNT + 1][n] = wl_now_ms() - flip_start;
        }
#endif
        n++;
    }
#ifdef BENCH_VULKAN
    {
        int c = WL_CAT_COUNT + 1;
        qsort(samples[c], (size_t)n, sizeof samples[c][0], compare_double);
        flip_median = percentile(samples[c], n, 0.5);
        flip_p95 = percentile(samples[c], n, 0.95);
        flip_p99 = percentile(samples[c], n, 0.99);
    }
#endif
    if (out_path) out = fopen(out_path, "w");
    if (!out) out = stdout;
    fprintf(out, "backend %s\n", BENCH_NAME);
    fprintf(out, "stream %016llx draws %llu state_changes %llu texture_updates %llu polygons %llu frames %d warmup %d startup_ms %.1f\n",
            rig.stream_hash, rig.draws, rig.state_changes, rig.texture_updates, rig.polygons, n, WARMUP_FRAMES, startup_ms);
    for (int c = 0; c <= WL_CAT_COUNT; c++) {
        qsort(samples[c], (size_t)n, sizeof samples[c][0], compare_double);
        fprintf(out, "metric %s median %.4f p95 %.4f p99 %.4f\n", c == WL_CAT_COUNT ? "total backend time per frame" : k_wl_category_names[c],
                percentile(samples[c], n, 0.5), percentile(samples[c], n, 0.95), percentile(samples[c], n, 0.99));
    }
#ifdef BENCH_VULKAN
    fprintf(out, "extra submit and flip (Vulkan only, includes waiting for the GPU) median %.4f p95 %.4f p99 %.4f\n", flip_median, flip_p95, flip_p99);
    {
        jpt_vk_renderer_stats_t st;
        vk_win_test_stats(&st);
        fprintf(out, "vulkan draws %llu recorded %llu merged %llu descriptor_updates %llu descriptor_cache_hits %llu pipeline_hits %llu\n", (unsigned long long)st.draws,
                (unsigned long long)st.draw_calls_recorded, (unsigned long long)st.draw_calls_merged,
                (unsigned long long)st.descriptor_updates, (unsigned long long)st.descriptor_cache_hits,
                (unsigned long long)st.pipeline_cache_hits);
        if (stats_on) fprintf(out, "vulkan cpu_ms draw %.1f descriptor %.1f pipeline %.1f upload %.1f submit %.1f\n", st.cpu_draw_ms, st.cpu_descriptor_ms, st.cpu_pipeline_ms, st.cpu_upload_ms, st.cpu_submit_ms);
    }
#endif
    if (out != stdout) fclose(out);
#ifndef BENCH_VULKAN
    wl_close(&rig);
    if (!wl_open(&rig, ops)) return 1;
    int water_ok = interleaved_water(&rig);
    water_ok &= water_capture_feedback(&rig);
    water_ok &= water_geometry_writes(&rig);
    water_ok &= water_setting(&rig);
    n += 4;
    printf("D3D11 water auxiliary memory at 1x MSAA: %llu bytes\n", (unsigned long long)d3d11_be_test_water_bytes());
    for (unsigned samples = 4; samples <= 8; samples *= 2) {
        wl_close(&rig);
        cfg.msaa = samples;
        ops->configure(&cfg);
        if (!wl_open(&rig, ops)) return 1;
        water_ok &= interleaved_water(&rig);
        water_ok &= water_capture_feedback(&rig);
        water_ok &= water_geometry_writes(&rig);
        n += 3;
        printf("D3D11 water auxiliary memory at %ux MSAA: %llu bytes\n", samples,
               (unsigned long long)d3d11_be_test_water_bytes());
    }
    water_ok &= d3d11_be_test_water_bytes() > 0;
#endif
    wl_close(&rig);
#ifdef BENCH_VULKAN
    vk_win_test_shutdown();
#else
    water_ok &= d3d11_be_test_water_bytes() == 0;
    if (!water_ok) return 1;
#endif
    printf("renderer_benchmark_%s: %d checks, 0 failures\n", BENCH_NAME, n);
    return 0;
}
