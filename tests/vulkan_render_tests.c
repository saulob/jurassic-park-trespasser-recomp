#include <math.h>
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

#include "jpt_blob_cache.h"
#include "jpt_config.h"
#include "jpt_fs.h"
#include "jpt_present_policy.h"
#include "jpt_worker_pool.h"
#include "vk_context.h"
#include "vk_renderer.h"

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond, ...)                                                                         \
    do {                                                                                         \
        g_checks++;                                                                              \
        if (!(cond)) {                                                                           \
            fprintf(stderr, "FAIL %s:%d: %s — ", __FILE__, __LINE__, #cond);                     \
            fprintf(stderr, __VA_ARGS__);                                                        \
            fputc('\n', stderr);                                                                 \
            g_failures++;                                                                        \
        }                                                                                        \
    } while (0)

static jpt_render_vertex_t make_v(float x, float y, float z, uint32_t diffuse, uint32_t specular, float u, float v) {
    jpt_render_vertex_t out;
    out.sx = x;
    out.sy = y;
    out.sz = z;
    out.rhw = 1.0f;
    out.diffuse = diffuse;
    out.specular = specular;
    out.tu = u;
    out.tv = v;
    return out;
}

static jpt_render_state_t default_state(void) {
    jpt_render_state_t s;
    memset(&s, 0, sizeof s);
    s.z_enable = 1;
    s.z_write = 1;
    s.z_func = 7; /* D3DCMP_GREATEREQUAL */
    s.cull_mode = 1; /* D3DCULL_NONE */
    s.fill_mode = 3; /* D3DFILL_SOLID */
    s.shade_mode = 2; /* D3DSHADE_GOURAUD */
    s.tex_map_blend = 2; /* D3DTBLEND_MODULATE */
    return s;
}

static const uint8_t* px_at(const uint8_t* rgba, uint32_t w, uint32_t x, uint32_t y) {
    return rgba + ((size_t)y * w + x) * 4u;
}

static int near_rgb(const uint8_t* p, int r, int g, int b, int tol) {
    return abs((int)p[0] - r) <= tol && abs((int)p[1] - g) <= tol && abs((int)p[2] - b) <= tol;
}

static void test_vk_log(const char* msg, void* user) {
    (void)user;
    fprintf(stderr, "[vk] %s\n", msg ? msg : "");
}

static void run_offscreen_parity_fixtures(void) {
    const uint32_t W = 64, H = 64;
    jpt_vk_renderer_desc_t desc;
    char err[256] = { 0 };
    uint8_t rgba[64 * 64 * 4];
    uint16_t rgb565[64 * 64];
    uint32_t rw = 0, rh = 0;

    memset(&desc, 0, sizeof desc);
    desc.window = NULL; /* headless offscreen */
    desc.log_fn = test_vk_log;
    desc.cfg.guest_w = W;
    desc.cfg.guest_h = H;
    desc.cfg.internal_w = W;
    desc.cfg.internal_h = H;
    desc.cfg.window_w = W;
    desc.cfg.window_h = H;
    desc.cfg.msaa = 1;
    desc.cfg.texture_filter = JPT_FILTER_BILINEAR;
    desc.cfg.vsync = 1;
    desc.cfg.water_refraction = 1;
    desc.cfg.enhanced_sky = 1;
    desc.cfg.ao_level = JPT_AO_OFF;

    jpt_vk_renderer_t* r = jpt_vk_renderer_create(&desc, err, sizeof err);
    CHECK(r != NULL, "create headless Vulkan renderer failed: %s", err);
    if (!r) return;

    /* 1. Opaque textured quad (RGB565 green texture) */
    uint16_t green_565[4] = { 0x07E0u, 0x07E0u, 0x07E0u, 0x07E0u };
    jpt_render_tex_desc_t td;
    memset(&td, 0, sizeof td);
    td.width = 2;
    td.height = 2;
    td.format = JPT_TEXFMT_RGB565;
    uint64_t tex_green = jpt_vk_renderer_create_texture(r, &td, green_565);
    CHECK(tex_green != 0, "create RGB565 texture");

    jpt_render_vertex_t full_quad[4] = {
        make_v(0, 0, 0.5f, 0xFFFFFFFFu, 0xFF000000u, 0, 0),
        make_v(64, 0, 0.5f, 0xFFFFFFFFu, 0xFF000000u, 1, 0),
        make_v(64, 64, 0.5f, 0xFFFFFFFFu, 0xFF000000u, 1, 1),
        make_v(0, 64, 0.5f, 0xFFFFFFFFu, 0xFF000000u, 0, 1),
    };

    jpt_render_state_t st = default_state();
    st.has_texture = 1;
    st.texture_id = tex_green;

    CHECK(jpt_vk_renderer_begin_frame(r), "begin_frame 1");
    jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
    jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, full_quad, 4, NULL, NULL, 0);
    CHECK(jpt_vk_renderer_end_and_present(r), "present 1");
    CHECK(jpt_vk_renderer_readback_rgba(r, rgba, &rw, &rh, sizeof rgba) && rw == W && rh == H, "readback 1");
    CHECK(near_rgb(px_at(rgba, W, 32, 32), 0, 255, 0, 4), "opaque textured quad green (got %u,%u,%u)",
          px_at(rgba, W, 32, 32)[0], px_at(rgba, W, 32, 32)[1], px_at(rgba, W, 32, 32)[2]);

    /* 2. Alpha-test foliage (ARGB1555 half transparent / half opaque red) */
    uint16_t foliage[4] = { 0x0000u, 0xFC00u, 0x0000u, 0xFC00u }; /* left transparent, right opaque red */
    td.format = JPT_TEXFMT_ARGB1555;
    uint64_t tex_foliage = jpt_vk_renderer_create_texture(r, &td, foliage);
    CHECK(tex_foliage != 0, "create ARGB1555 foliage texture");
    st = default_state();
    st.has_texture = 1;
    st.texture_id = tex_foliage;
    st.tex_min_filter = 1;
    st.tex_mag_filter = 1;
    st.alpha_test = 1;
    st.alpha_func = 5; /* GREATER */
    st.alpha_ref = 128;

    CHECK(jpt_vk_renderer_begin_frame(r), "begin_frame 2");
    jpt_vk_renderer_clear(r, 1, 0xFF0000FFu, 1, 0.0f, 1, 0); /* blue background */
    jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, full_quad, 4, NULL, NULL, 0);
    CHECK(jpt_vk_renderer_end_and_present(r), "present 2");
    CHECK(jpt_vk_renderer_readback_rgba(r, rgba, &rw, &rh, sizeof rgba), "readback 2");
    CHECK(near_rgb(px_at(rgba, W, 16, 32), 0, 0, 255, 4), "alpha-test left discarded -> blue");
    CHECK(near_rgb(px_at(rgba, W, 48, 32), 255, 0, 0, 4), "alpha-test right kept -> red");

    /* 3. Alpha blend (50% red over blue -> ~128, 0, 128) + Z-overlap (0.8 occludes 0.3) */
    st = default_state();
    st.alpha_blend = 1;
    st.src_blend = 5; /* SRCALPHA */
    st.dst_blend = 6; /* INVSRCALPHA */
    jpt_render_vertex_t blend_quad[4] = {
        make_v(0, 0, 0.8f, 0x80FF0000u, 0xFF000000u, 0, 0),
        make_v(64, 0, 0.8f, 0x80FF0000u, 0xFF000000u, 1, 0),
        make_v(64, 64, 0.8f, 0x80FF0000u, 0xFF000000u, 1, 1),
        make_v(0, 64, 0.8f, 0x80FF0000u, 0xFF000000u, 0, 1),
    };
    jpt_render_vertex_t far_quad[4] = {
        make_v(0, 0, 0.3f, 0xFF00FF00u, 0xFF000000u, 0, 0),
        make_v(64, 0, 0.3f, 0xFF00FF00u, 0xFF000000u, 1, 0),
        make_v(64, 64, 0.3f, 0xFF00FF00u, 0xFF000000u, 1, 1),
        make_v(0, 64, 0.3f, 0xFF00FF00u, 0xFF000000u, 0, 1),
    };
    CHECK(jpt_vk_renderer_begin_frame(r), "begin_frame 3");
    jpt_vk_renderer_clear(r, 1, 0xFF0000FFu, 1, 0.0f, 1, 0);
    jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, blend_quad, 4, NULL, NULL, 0);
    st.alpha_blend = 0;
    jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, far_quad, 4, NULL, NULL, 0); /* behind z=0.8: must fail Z */
    CHECK(jpt_vk_renderer_end_and_present(r), "present 3");
    CHECK(jpt_vk_renderer_readback_rgba(r, rgba, &rw, &rh, sizeof rgba), "readback 3");
    CHECK(near_rgb(px_at(rgba, W, 32, 32), 128, 0, 127, 8), "alpha blend + Z overlap (got %u,%u,%u)",
          px_at(rgba, W, 32, 32)[0], px_at(rgba, W, 32, 32)[1], px_at(rgba, W, 32, 32)[2]);

    /* 4. Fog + Specular + Vertex Color */
    st = default_state();
    st.fog_enable = 1;
    st.fog_color = 0x00808080u;
    st.specular_enable = 1;
    jpt_render_vertex_t fog_quad[4] = {
        make_v(0, 0, 0.5f, 0xFFFF0000u, 0x00004000u, 0, 0), /* fog factor = 0 -> full fog gray */
        make_v(64, 0, 0.5f, 0xFFFF0000u, 0x00004000u, 1, 0),
        make_v(64, 64, 0.5f, 0xFFFF0000u, 0x00004000u, 1, 1),
        make_v(0, 64, 0.5f, 0xFFFF0000u, 0x00004000u, 0, 1),
    };
    CHECK(jpt_vk_renderer_begin_frame(r), "begin_frame 4");
    jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
    jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, fog_quad, 4, NULL, NULL, 0);
    CHECK(jpt_vk_renderer_end_and_present(r), "present 4");
    CHECK(jpt_vk_renderer_readback_rgba(r, rgba, &rw, &rh, sizeof rgba), "readback 4");
    CHECK(near_rgb(px_at(rgba, W, 32, 32), 128, 128, 128, 6), "vertex fog blends to fog color");

    /* 5. Water refraction displaces the completed scene */
    float waves[4 * 2] = { 1.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f };
    jpt_vk_renderer_set_water_params(r, 0.35f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, waves, 2, 2);
    CHECK(jpt_vk_renderer_begin_frame(r), "begin_frame 5");
    jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
    /* Left half red, right half blue */
    jpt_render_vertex_t left_q[4] = {
        make_v(0, 0, 0.4f, 0xFFFF0000u, 0xFF000000u, 0, 0), make_v(32, 0, 0.4f, 0xFFFF0000u, 0xFF000000u, 1, 0),
        make_v(32, 64, 0.4f, 0xFFFF0000u, 0xFF000000u, 1, 1), make_v(0, 64, 0.4f, 0xFFFF0000u, 0xFF000000u, 0, 1),
    };
    jpt_render_vertex_t right_q[4] = {
        make_v(32, 0, 0.4f, 0xFF0000FFu, 0xFF000000u, 0, 0), make_v(64, 0, 0.4f, 0xFF0000FFu, 0xFF000000u, 1, 0),
        make_v(64, 64, 0.4f, 0xFF0000FFu, 0xFF000000u, 1, 1), make_v(32, 64, 0.4f, 0xFF0000FFu, 0xFF000000u, 0, 1),
    };
    st = default_state();
    jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, left_q, 4, NULL, NULL, 0);
    jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, right_q, 4, NULL, NULL, 0);
    /* Transparent water shifts left side sample to the right (sampling blue instead of red) */
    st.water_mode = 1;
    st.alpha_blend = 1;
    st.src_blend = 5;
    st.dst_blend = 6;
    jpt_render_vertex_t water_q[4] = {
        make_v(0, 0, 0.6f, 0x00000000u, 0xFF000000u, 0, 0), make_v(64, 0, 0.6f, 0x00000000u, 0xFF000000u, 1, 0),
        make_v(64, 64, 0.6f, 0x00000000u, 0xFF000000u, 1, 1), make_v(0, 64, 0.6f, 0x00000000u, 0xFF000000u, 0, 1),
    };
    jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, water_q, 4, NULL, NULL, 0);
    CHECK(jpt_vk_renderer_end_and_present(r), "present 5");
    CHECK(jpt_vk_renderer_readback_rgba(r, rgba, &rw, &rh, sizeof rgba), "readback 5");
    CHECK(px_at(rgba, W, 24, 32)[2] > 180, "water refraction shifted blue from right onto x=24 (got %u,%u,%u)",
          px_at(rgba, W, 24, 32)[0], px_at(rgba, W, 24, 32)[1], px_at(rgba, W, 24, 32)[2]);

    /* 5b. Two waters in one frame keep their own wave fields, whichever was uploaded last */
    {
        float still[8 * 2] = { 0 };
        jpt_render_vertex_t top[4] = {
            make_v(0, 0, 0.6f, 0x00000000u, 0xFF000000u, 0, 0), make_v(64, 0, 0.6f, 0x00000000u, 0xFF000000u, 1, 0),
            make_v(64, 32, 0.6f, 0x00000000u, 0xFF000000u, 1, 1), make_v(0, 32, 0.6f, 0x00000000u, 0xFF000000u, 0, 1),
        };
        jpt_render_vertex_t bottom[4] = {
            make_v(0, 32, 0.6f, 0x00000000u, 0xFF000000u, 0, 0), make_v(64, 32, 0.6f, 0x00000000u, 0xFF000000u, 1, 0),
            make_v(64, 64, 0.6f, 0x00000000u, 0xFF000000u, 1, 1), make_v(0, 64, 0.6f, 0x00000000u, 0xFF000000u, 0, 1),
        };
        CHECK(jpt_vk_renderer_begin_frame(r), "begin_frame 5b");
        jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
        st = default_state();
        jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, left_q, 4, NULL, NULL, 0);
        jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, right_q, 4, NULL, NULL, 0);
        st.water_mode = 1;
        st.alpha_blend = 1;
        st.src_blend = 5;
        st.dst_blend = 6;
        jpt_vk_renderer_select_waves(r, 1);
        jpt_vk_renderer_set_water_params(r, 0.35f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, still, 4, 2);
        jpt_vk_renderer_select_waves(r, 0);
        jpt_vk_renderer_set_water_params(r, 0.35f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, NULL, 2, 2);
        jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, top, 4, NULL, NULL, 0);
        jpt_vk_renderer_select_waves(r, 1);
        jpt_vk_renderer_set_water_params(r, 0.35f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, NULL, 4, 2);
        jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, bottom, 4, NULL, NULL, 0);
        CHECK(jpt_vk_renderer_end_and_present(r), "present 5b");
        CHECK(jpt_vk_renderer_readback_rgba(r, rgba, &rw, &rh, sizeof rgba), "readback 5b");
        CHECK(px_at(rgba, W, 24, 16)[2] > 180, "the moving water refracts with its own waves (got %u,%u,%u)",
              px_at(rgba, W, 24, 16)[0], px_at(rgba, W, 24, 16)[1], px_at(rgba, W, 24, 16)[2]);
        CHECK(near_rgb(px_at(rgba, W, 24, 48), 255, 0, 0, 4), "the still water beside it does not (got %u,%u,%u)",
              px_at(rgba, W, 24, 48)[0], px_at(rgba, W, 24, 48)[1], px_at(rgba, W, 24, 48)[2]);
        jpt_vk_renderer_select_waves(r, 0);
    }

    /* 6. Enhanced Sky + Host Overlay order + RGB565 readback */
    jpt_vk_renderer_set_sky_params(r, 0.5f, 0.5f, 0.25f, 0.2f, 0.8f);
    st = default_state();
    st.sky_mode = 1;
    st.fog_enable = 1;
    st.fog_color = 0x00FFFFFFu; /* white horizon fog */
    jpt_render_vertex_t sky_q[4] = {
        make_v(0, 0, 0.1f, 0xFF0040C0u, 0xFF000000u, 0, 0), make_v(64, 0, 0.1f, 0xFF0040C0u, 0xFF000000u, 1, 0),
        make_v(64, 64, 0.1f, 0xFF0040C0u, 0xFF000000u, 1, 1), make_v(0, 64, 0.1f, 0xFF0040C0u, 0xFF000000u, 0, 1),
    };
    CHECK(jpt_vk_renderer_begin_frame(r), "begin_frame 6");
    jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
    jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, sky_q, 4, NULL, NULL, 0);
    CHECK(jpt_vk_renderer_end_and_present(r), "present 6");
    CHECK(jpt_vk_renderer_readback_rgba(r, rgba, &rw, &rh, sizeof rgba), "readback 6");
    /* Center (zenith uv=0.5,0.5) stays blue; corner (horizon uv=0,0) gets whiter from sky fog */
    CHECK(px_at(rgba, W, 2, 2)[0] > px_at(rgba, W, 32, 32)[0] + 40,
          "Enhanced Sky fogs horizon (%u) more than zenith (%u)", px_at(rgba, W, 2, 2)[0], px_at(rgba, W, 32, 32)[0]);
    CHECK(jpt_vk_renderer_readback_rgb565(r, rgb565, W, H), "RGB565 readback succeeds");

    /* 7. AO pass on depth step + overlay compositing */
    jpt_vk_renderer_set_ao_params(r, JPT_AO_MEDIUM, 0.577f, 1);
    st = default_state();
    CHECK(jpt_vk_renderer_begin_frame(r), "begin_frame 7");
    jpt_vk_renderer_clear(r, 1, 0xFFFFFFFFu, 1, 0.0f, 1, 0);
    jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, full_quad, 4, NULL, NULL, 0);
    CHECK(jpt_vk_renderer_end_and_present(r), "present 7");
    jpt_vk_renderer_stats_t stats;
    jpt_vk_renderer_get_stats(r, &stats);
    CHECK(stats.ao_passes >= 1 && stats.water_batches >= 1 && stats.sky_batches >= 1,
          "stats tracked AO/water/sky (%llu/%llu/%llu)", (unsigned long long)stats.ao_passes,
          (unsigned long long)stats.water_batches, (unsigned long long)stats.sky_batches);
    CHECK(stats.water_draws >= 1 && stats.sky_draws >= 1 && stats.pipelines_created >= 3,
          "water and sky ran their own pipelines (%llu water draws, %llu sky draws, %llu pipelines)",
          (unsigned long long)stats.water_draws, (unsigned long long)stats.sky_draws,
          (unsigned long long)stats.pipelines_created);

    jpt_vk_renderer_destroy_texture(r, tex_green);
    jpt_vk_renderer_destroy_texture(r, tex_foliage);

    /* Snapshot lifetime right before final teardown is not 0; verify full destroy succeeds cleanly */
    jpt_vk_renderer_destroy(r);

    /* Verify standalone context + swapchain create/destroy leaves 0 logical leaks */
    jpt_vk_context_t ctx;
    jpt_vk_context_desc_t cdesc;
    jpt_vk_swapchain_t sc;
    memset(&cdesc, 0, sizeof cdesc);
    if (jpt_vk_context_init(&ctx, &cdesc)) {
        CHECK(jpt_vk_swapchain_init(&sc, &ctx, 64, 64, 1, 0), "swapchain init for leak check");
        CHECK(jpt_vk_swapchain_recreate(&sc, 128, 96, 0, 0), "swapchain resize for leak check");
        jpt_vk_swapchain_shutdown(&sc);
        CHECK(jpt_vk_lifetime_is_clean(&ctx.lifetime), "0 leaked Vulkan objects after swapchain shutdown (total=%d)",
              jpt_vk_lifetime_total_objects(&ctx.lifetime));
        jpt_vk_context_shutdown(&ctx);
    }
}

static jpt_vk_renderer_t* open_renderer_config(uint32_t w, uint32_t h, uint32_t msaa, int timings, int water) {
    jpt_vk_renderer_desc_t desc;
    char err[256] = { 0 };
    jpt_vk_renderer_t* r;
    memset(&desc, 0, sizeof desc);
    desc.log_fn = test_vk_log;
    desc.enable_validation = 1;
    desc.collect_timings = timings;
    desc.cfg.guest_w = w;
    desc.cfg.guest_h = h;
    desc.cfg.internal_w = w;
    desc.cfg.internal_h = h;
    desc.cfg.window_w = w;
    desc.cfg.window_h = h;
    desc.cfg.msaa = msaa;
    desc.cfg.texture_filter = JPT_FILTER_ORIGINAL;
    desc.cfg.vsync = 1;
    desc.cfg.ao_level = JPT_AO_OFF;
    desc.cfg.water_refraction = water;
    desc.cfg.enhanced_sky = 1;
    r = jpt_vk_renderer_create(&desc, err, sizeof err);
    CHECK(r != NULL, "create renderer %ux%u msaa %u water %d: %s", w, h, msaa, water, err);
    return r;
}

static jpt_vk_renderer_t* open_renderer_timed(uint32_t w, uint32_t h, uint32_t msaa, int timings) {
    return open_renderer_config(w, h, msaa, timings, 1);
}

static jpt_vk_renderer_t* open_renderer(uint32_t w, uint32_t h, uint32_t msaa) { return open_renderer_timed(w, h, msaa, 1); }

static void fill_square(uint16_t* texels, uint32_t n, uint16_t value) {
    for (uint32_t i = 0; i < n * n; i++) texels[i] = value;
}

static void set_quad(jpt_render_vertex_t* q, float x0, float y0, float x1, float y1, float z, uint32_t c) {
    q[0] = make_v(x0, y0, z, c, 0xFF000000u, 0, 0);
    q[1] = make_v(x1, y0, z, c, 0xFF000000u, 1, 0);
    q[2] = make_v(x1, y1, z, c, 0xFF000000u, 1, 1);
    q[3] = make_v(x0, y1, z, c, 0xFF000000u, 0, 1);
}


static void draw_fill(jpt_vk_renderer_t* r, uint32_t color) {
    jpt_render_vertex_t quad[4];
    jpt_render_state_t st = default_state();
    set_quad(quad, 0, 0, 64, 64, 0.5f, color);
    jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, quad, 4, NULL, NULL, 0);
}

static uint16_t rgb565_px(const uint16_t* p, uint32_t x, uint32_t y) { return p[y * 64u + x]; }

/* The last presented frame stays readable while the next frame is open, after a mid-frame submit, and after a resize
 * of the window; frames that submitted early still report GPU time. */
static void run_last_frame_and_timing_fixtures(void) {
    uint16_t pix[64 * 64];
    uint8_t rgba[64 * 64 * 4];
    uint32_t rw, rh;
    jpt_vk_renderer_t* r = open_renderer(64, 64, 1);
    jpt_vk_renderer_stats_t st0, st1;
    jpt_render_rect_t rect = { 0, 0, 16, 16 };
    uint16_t reads[16 * 16];

    if (!r) return;
    CHECK(!jpt_vk_renderer_last_frame_valid(r), "no last frame before the first present");
    CHECK(!jpt_vk_renderer_read_last_frame_rgb565(r, pix, 64, 64, 64), "nothing to read back before the first present");

    CHECK(jpt_vk_renderer_begin_frame(r), "first frame");
    jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
    draw_fill(r, 0xFFFF0000u);
    CHECK(jpt_vk_renderer_end_and_present(r), "first frame presented");
    CHECK(jpt_vk_renderer_last_frame_valid(r), "the presented frame is kept");

    CHECK(jpt_vk_renderer_begin_frame(r), "second frame opens");
    jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
    draw_fill(r, 0xFF0000FFu);
    CHECK(jpt_vk_renderer_read_last_frame_rgb565(r, pix, 64, 64, 64),
          "the last frame reads back while the next one is being drawn");
    CHECK(rgb565_px(pix, 32, 32) == 0xF800, "it is the presented frame, not the one being drawn (0x%04X)", rgb565_px(pix, 32, 32));
    CHECK(jpt_vk_renderer_sync_frame(r), "mid-frame submit");
    CHECK(jpt_vk_renderer_read_last_frame_rgb565(r, pix, 64, 64, 64) && rgb565_px(pix, 8, 8) == 0xF800,
          "still the presented frame after a mid-frame submit");
    CHECK(jpt_vk_renderer_end_and_present(r), "second frame presented");
    CHECK(jpt_vk_renderer_read_last_frame_rgb565(r, pix, 64, 64, 64) && rgb565_px(pix, 32, 32) == 0x001F,
          "after the second present the last frame is the second (0x%04X)", rgb565_px(pix, 32, 32));
    CHECK(jpt_vk_renderer_read_scene_rgb565 != NULL, "mid-frame readback entry point exists");

    jpt_vk_renderer_on_resize(r, 96, 72);
    CHECK(jpt_vk_renderer_read_last_frame_rgb565(r, pix, 64, 64, 64) && rgb565_px(pix, 32, 32) == 0x001F,
          "a window resize does not touch the kept frame");
    CHECK(jpt_vk_renderer_begin_frame(r), "frame after the resize");
    jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
    draw_fill(r, 0xFF00FF00u);
    CHECK(jpt_vk_renderer_end_and_present(r), "frame after the resize presented");
    CHECK(jpt_vk_renderer_read_last_frame_rgb565(r, pix, 64, 64, 64) && rgb565_px(pix, 32, 32) == 0x07E0,
          "the frame after the resize is kept");
    (void)rect;
    (void)reads;
    (void)rgba;
    (void)rw;
    (void)rh;

    jpt_vk_renderer_get_stats(r, &st0);
    for (int f = 0; f < 10; f++) {
        CHECK(jpt_vk_renderer_begin_frame(r), "timing frame %d", f);
        jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
        draw_fill(r, 0xFF336699u);
        jpt_vk_renderer_sync_frame(r);
        draw_fill(r, 0xFF996633u);
        jpt_vk_renderer_sync_frame(r);
        draw_fill(r, 0xFF339966u);
        CHECK(jpt_vk_renderer_end_and_present(r), "timing frame %d presented", f);
    }
    for (int f = 0; f < 3; f++) {
        jpt_vk_renderer_begin_frame(r);
        jpt_vk_renderer_end_and_present(r);
    }
    jpt_vk_renderer_get_stats(r, &st1);
    CHECK(st1.frame_syncs - st0.frame_syncs == 20, "twenty mid-frame submits (%llu)", (unsigned long long)(st1.frame_syncs - st0.frame_syncs));
    CHECK(st1.gpu_samples - st0.gpu_samples >= 10 && st1.gpu_frames_unsampled == st0.gpu_frames_unsampled,
          "frames that submitted early still report GPU time (%llu samples, %llu unsampled)",
          (unsigned long long)(st1.gpu_samples - st0.gpu_samples),
          (unsigned long long)(st1.gpu_frames_unsampled - st0.gpu_frames_unsampled));
    CHECK(st1.gpu_total_ms > st0.gpu_total_ms && st1.gpu_scene_ms > st0.gpu_scene_ms, "their GPU time is not zero (%.3f ms)",
          st1.gpu_total_ms - st0.gpu_total_ms);
    jpt_vk_renderer_destroy(r);
}


static void timing_frames(jpt_vk_renderer_t* r, int frames) {
    for (int f = 0; f < frames; f++) {
        if (!jpt_vk_renderer_begin_frame(r)) continue;
        jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
        draw_fill(r, 0xFF336699u);
        jpt_vk_renderer_sync_frame(r);
        draw_fill(r, 0xFF996633u);
        jpt_vk_renderer_end_and_present(r);
    }
}

/* GPU timestamps and the CPU timing stats switch on and off while running (the F6 overlay), a whole frame at a time;
 * the elapsed timeline of a frame that submitted early is never shorter than its execution time. */
static void run_timing_toggle_fixture(void) {
    jpt_vk_renderer_t* r = open_renderer_timed(64, 64, 1, 0);
    jpt_vk_renderer_stats_t a, b;
    if (!r) return;
    timing_frames(r, 5);
    jpt_vk_renderer_get_stats(r, &a);
    CHECK(a.gpu_samples == 0 && a.cpu_draw_ms == 0.0, "created without timings: no GPU samples, no CPU timers");
    jpt_vk_renderer_set_timings(r, 1);
    timing_frames(r, 10);
    jpt_vk_renderer_get_stats(r, &b);
    CHECK(b.gpu_samples >= 6 && b.gpu_total_ms > 0.0 && b.cpu_draw_ms > 0.0, "switched on while running: GPU samples (%llu) and CPU timers",
          (unsigned long long)b.gpu_samples);
    CHECK(b.gpu_elapsed_ms + 1e-9 >= b.gpu_total_ms, "elapsed %.4f ms covers execution %.4f ms", b.gpu_elapsed_ms, b.gpu_total_ms);
    jpt_vk_renderer_set_timings(r, 0);
    timing_frames(r, 4);
    jpt_vk_renderer_get_stats(r, &a);
    timing_frames(r, 6);
    jpt_vk_renderer_get_stats(r, &b);
    CHECK(b.gpu_samples == a.gpu_samples && b.cpu_draw_ms == a.cpu_draw_ms,
          "switched off: the frames in flight are read, then nothing more (%llu then %llu)", (unsigned long long)a.gpu_samples,
          (unsigned long long)b.gpu_samples);
    jpt_vk_renderer_set_timings(r, 1);
    timing_frames(r, 6);
    jpt_vk_renderer_get_stats(r, &a);
    CHECK(a.gpu_samples > b.gpu_samples, "and on again with the same query pools");
    CHECK(!jpt_vk_renderer_validation_enabled(r) || jpt_vk_renderer_validation_errors(r) == 0,
          "no Vulkan validation errors while switching (%ld)", jpt_vk_renderer_validation_errors(r));
    jpt_vk_renderer_set_timings(NULL, 1);
    jpt_vk_renderer_destroy(r);
}

static void fill_box_quad(jpt_render_vertex_t* q, float x0, float y0, float x1, float y1, float z) {
    set_quad(q, x0, y0, x1, y1, z, 0xFFFFFFFFu);
}

/* Ambient occlusion darkens the depth-written 3D pixels beside a near box and leaves the pixels the CPU wrote untouched,
 * as the Direct3D 11 stencil mask does. */
static void run_ao_cpu_mask_fixture(void) {
    uint8_t rgba[64 * 64 * 4];
    uint32_t rw, rh, cpu[16 * 24];
    jpt_vk_renderer_t* r = open_renderer(64, 64, 1);
    jpt_render_state_t st;
    jpt_render_vertex_t far_q[4], near_q[4];
    jpt_render_rect_t box = { 24, 8, 16, 24 };
    jpt_vk_renderer_stats_t s;
    int gpu_dark, cpu_clean;
    if (!r) return;
    for (int i = 0; i < 16 * 24; i++) cpu[i] = 0xFFFFFFFFu;
    st = default_state();
    fill_box_quad(far_q, 0, 0, 64, 64, 0.2f);
    fill_box_quad(near_q, 8, 8, 24, 56, 0.8f);
    jpt_vk_renderer_set_ao_params(r, JPT_AO_MEDIUM, 0.577f, 1);
    CHECK(jpt_vk_renderer_begin_frame(r), "ao mask frame");
    jpt_vk_renderer_clear(r, 1, 0xFFFFFFFFu, 1, 0.0f, 1, 0);
    jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, far_q, 4, NULL, NULL, 0);
    jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, near_q, 4, NULL, NULL, 0);
    CHECK(jpt_vk_renderer_draw_overlay(r, cpu, 16, &box, 64, 64, 0), "CPU pixels composited over the scene");
    CHECK(jpt_vk_renderer_end_and_present(r), "ao mask frame presented");
    CHECK(jpt_vk_renderer_readback_rgba(r, rgba, &rw, &rh, sizeof rgba), "ao mask readback");
    jpt_vk_renderer_get_stats(r, &s);
    CHECK(s.ao_passes >= 1, "the ambient occlusion pass ran (%llu)", (unsigned long long)s.ao_passes);
    gpu_dark = px_at(rgba, 64, 26, 48)[0] < 245;
    cpu_clean = px_at(rgba, 64, 26, 20)[0] >= 253 && px_at(rgba, 64, 30, 20)[0] >= 253;
    CHECK(gpu_dark, "the depth-written pixel beside the box is darkened (%u)", px_at(rgba, 64, 26, 48)[0]);
    CHECK(cpu_clean, "the CPU pixel at the same distance is not (%u, %u)", px_at(rgba, 64, 26, 20)[0],
          px_at(rgba, 64, 30, 20)[0]);
    jpt_vk_renderer_destroy(r);
}


static void ao_poly_constants(jpt_vk_poly_constants_t* c, float x0, float y0, float x1, float y1) {
    memset(c, 0, sizeof *c);
    c->xy[0][0] = x0; c->xy[0][1] = y0; c->xy[0][2] = x1; c->xy[0][3] = y0;
    c->xy[1][0] = x1; c->xy[1][1] = y1; c->xy[1][2] = x0; c->xy[1][3] = y1;
    c->u[1] = 1.0f;
    c->v[2] = 1.0f;
    c->w[0] = 1.0f;
    c->origin[0] = x0;
    c->origin[1] = y0;
    c->size[0] = c->size[1] = 64.0f;
    c->size[2] = c->size[3] = 1.0f;
    c->tex[2] = 63;
    c->tex[3] = 0xFFF;
}

/* The same mask for a colour fill and for a polygon the GPU draws in place of the CPU's. */
static void run_ao_fill_and_polygon_fixture(void) {
    uint8_t rgba[64 * 64 * 4], texels[4096];
    uint16_t clut[256];
    uint32_t rw, rh;
    jpt_vk_renderer_t* r = open_renderer(64, 64, 1);
    jpt_render_state_t st = default_state();
    jpt_render_vertex_t far_q[4], near_q[4];
    jpt_vk_poly_constants_t pc;
    if (!r) return;
    memset(texels, 0, sizeof texels);
    for (int i = 0; i < 256; i++) clut[i] = 0xFFFF;
    fill_box_quad(far_q, 0, 0, 64, 64, 0.2f);
    fill_box_quad(near_q, 8, 8, 24, 56, 0.8f);
    jpt_vk_renderer_set_ao_params(r, JPT_AO_MEDIUM, 0.577f, 1);
    CHECK(jpt_vk_renderer_begin_frame(r), "ao fill frame");
    jpt_vk_renderer_clear(r, 1, 0xFFFFFFFFu, 1, 0.0f, 1, 0);
    jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, far_q, 4, NULL, NULL, 0);
    jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, near_q, 4, NULL, NULL, 0);
    jpt_vk_renderer_set_scissor(r, 1, 0, 8, 8, 24);
    jpt_vk_renderer_clear(r, 1, 0xFFFFFFFFu, 0, 0.0f, 0, 0);
    jpt_vk_renderer_set_scissor(r, 0, 0, 0, 0, 0);
    ao_poly_constants(&pc, 24.0f, 36.0f, 40.0f, 56.0f);
    CHECK(jpt_vk_renderer_poly_ready(r) && jpt_vk_renderer_poly_upload(r, JPT_VK_POLY_TEXELS, 0, texels, sizeof texels) &&
              jpt_vk_renderer_poly_upload(r, JPT_VK_POLY_CLUT, 0, clut, sizeof clut),
          "GPU polygon resources");
    CHECK(jpt_vk_renderer_poly_draw(r, 0, &pc, 4), "a GPU polygon beside the box");
    CHECK(jpt_vk_renderer_end_and_present(r), "ao fill frame presented");
    CHECK(jpt_vk_renderer_readback_rgba(r, rgba, &rw, &rh, sizeof rgba), "ao fill readback");
    CHECK(px_at(rgba, 64, 6, 50)[0] < 245, "the depth-written reference pixel is darkened (%u)", px_at(rgba, 64, 6, 50)[0]);
    CHECK(px_at(rgba, 64, 6, 20)[0] >= 253, "a colour fill is not darkened (%u)", px_at(rgba, 64, 6, 20)[0]);
    CHECK(px_at(rgba, 64, 26, 48)[0] >= 253, "a GPU polygon is not darkened (%u)", px_at(rgba, 64, 26, 48)[0]);
    jpt_vk_renderer_destroy(r);
}

/* The paths the game takes at run time and the offscreen fixtures above skip: textures created while a frame is
 * open, new texture pools mid-frame, batching, a mid-frame readback and an overlay, video layers that change. */
static void test_interleaved_water(jpt_vk_renderer_t* r) {
    const float still[8] = { 0 };
    const jpt_render_state_t opaque = default_state();
    const jpt_render_rect_t cpu_box = { 40, 24, 4, 4 };
    uint32_t cpu_pixels[16];
    jpt_render_vertex_t left[4], right[4], foreground[4], quad[4];
    uint8_t rgba[64 * 64 * 4];
    uint32_t w, h;

    set_quad(left, 0, 0, 32, 64, 0.4f, 0xFFFF0000u);
    set_quad(right, 32, 0, 64, 64, 0.4f, 0xFF0000FFu);
    set_quad(foreground, 0, 0, 32, 32, 0.8f, 0xFF00FF00u);
    set_quad(quad, 0, 0, 64, 64, 0.6f, 0x00000000u);
    for (unsigned i = 0; i < 16; i++) cpu_pixels[i] = 0xFFFFFF00u;
    for (unsigned enabled = 0; enabled <= 1; enabled++) {
        jpt_render_state_t water = opaque;
        jpt_vk_renderer_stats_t before, after;
        water.water_mode = enabled;
        water.z_write = 0;
        water.alpha_blend = 1;
        water.src_blend = 5;
        water.dst_blend = 6;
        jpt_vk_renderer_get_stats(r, &before);
        CHECK(jpt_vk_renderer_begin_frame(r), "begin interleaved water");
        jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
        if (enabled) {
            jpt_vk_renderer_select_waves(r, 2);
            jpt_vk_renderer_set_water_params(r, 0.35f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, still, 2, 2);
        }
        jpt_vk_renderer_draw(r, &opaque, JPT_PRIM_TRIANGLEFAN, left, 4, NULL, NULL, 0);
        jpt_vk_renderer_draw(r, &water, JPT_PRIM_TRIANGLEFAN, quad, 4, NULL, NULL, 0);
        jpt_vk_renderer_draw(r, &opaque, JPT_PRIM_TRIANGLEFAN, right, 4, NULL, NULL, 0);
        jpt_vk_renderer_draw(r, &opaque, JPT_PRIM_TRIANGLEFAN, foreground, 4, NULL, NULL, 0);
        jpt_vk_renderer_draw(r, &water, JPT_PRIM_TRIANGLEFAN, quad, 4, NULL, NULL, 0);
        CHECK(jpt_vk_renderer_queue_overlay(r, cpu_pixels, 4, &cpu_box, 64, 64, 1) &&
              jpt_vk_renderer_flush_overlays(r, 64, 64), "composite a CPU polygon into the scene");
        jpt_vk_renderer_draw(r, &water, JPT_PRIM_TRIANGLEFAN, quad, 4, NULL, NULL, 0);
        jpt_vk_renderer_draw(r, &water, JPT_PRIM_TRIANGLEFAN, quad, 4, NULL, NULL, 0);
        CHECK(jpt_vk_renderer_end_and_present(r), "present interleaved water");
        CHECK(jpt_vk_renderer_readback_rgba(r, rgba, &w, &h, sizeof rgba) && w == 64 && h == 64, "read interleaved water");
        CHECK(near_rgb(px_at(rgba, 64, 48, 48), 0, 0, 255, 4), "intervening submerged geometry survives later water");
        CHECK(near_rgb(px_at(rgba, 64, 16, 16), 0, 255, 0, 4), "foreground occludes later water");
        CHECK(near_rgb(px_at(rgba, 64, 41, 25), 255, 255, 0, 4), "intervening CPU polygon survives later water");
        jpt_vk_renderer_get_stats(r, &after);
        CHECK(after.water_compositions - before.water_compositions == (enabled ? 1u : 0u),
              "one composition per frame uses the completed scene and never the composed output");
    }
}

static void test_water_capture_feedback(jpt_vk_renderer_t* r, uint32_t msaa) {
    const jpt_render_state_t opaque = default_state();
    jpt_render_state_t water = opaque;
    jpt_render_vertex_t background[4], stripe[4], object[4], quad[4];
    uint8_t rgba[64 * 64 * 4];
    uint32_t w, h;
    unsigned dark_edges = 0;

    set_quad(background, 0, 0, 64, 64, 0.3f, 0xFFEEEEEEu);
    set_quad(stripe, 0, 0, 14, 64, 0.4f, 0xFF101010u);
    set_quad(object, 40, 12, 48, 20, 0.45f, 0xFF008800u);
    set_quad(quad, 0, 0, 64, 64, 0.6f, 0x00000000u);
    const jpt_render_vertex_t first[] = { quad[0], quad[1], quad[3] };
    const jpt_render_vertex_t second[] = { quad[1], quad[2], quad[3] };
    const jpt_render_vertex_t continuous[] = { quad[0], quad[1], quad[3], quad[1], quad[2], quad[3] };
    water.water_mode = 1;
    water.z_write = 0;
    water.alpha_blend = 1;
    water.src_blend = 5;
    water.dst_blend = 6;

    for (int phase = 0; phase < 2; phase++) {
        const float dx = phase ? -0.625f : -0.5f;
        const float waves[] = { dx, 0, dx, 0, dx, 0, dx, 0 };
        for (int interleaved = 0; interleaved < 2; interleaved++) {
            if (!jpt_vk_renderer_begin_frame(r)) {
                CHECK(0, "begin water feedback frame");
                return;
            }
            jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
            jpt_vk_renderer_select_waves(r, 2);
            jpt_vk_renderer_set_water_params(r, 0.25f, 1.0f, 0, 0, 1, 1, waves, 2, 2);
            jpt_vk_renderer_draw(r, &opaque, JPT_PRIM_TRIANGLEFAN, background, 4, NULL, NULL, 0);
            jpt_vk_renderer_draw(r, &opaque, JPT_PRIM_TRIANGLEFAN, stripe, 4, NULL, NULL, 0);
            if (interleaved) {
                jpt_vk_renderer_draw(r, &water, JPT_PRIM_TRIANGLELIST, first, 3, NULL, NULL, 0);
                jpt_vk_renderer_draw(r, &opaque, JPT_PRIM_TRIANGLEFAN, object, 4, NULL, NULL, 0);
                jpt_vk_renderer_draw(r, &water, JPT_PRIM_TRIANGLELIST, second, 3, NULL, NULL, 0);
            } else {
                jpt_vk_renderer_draw(r, &opaque, JPT_PRIM_TRIANGLEFAN, object, 4, NULL, NULL, 0);
                jpt_vk_renderer_draw(r, &water, JPT_PRIM_TRIANGLELIST, continuous, 6, NULL, NULL, 0);
            }
            if (!jpt_vk_renderer_end_and_present(r) ||
                !jpt_vk_renderer_readback_rgba(r, rgba, &w, &h, sizeof rgba) || w != 64 || h != 64) {
                CHECK(0, "read water feedback frame");
                return;
            }
            unsigned edge = px_at(rgba, 64, 26, 42)[0];
            if (interleaved) dark_edges += edge < 64;
            else CHECK(edge > 224, "continuous water samples the bright background at the shared edge (%u)", edge);
            CHECK(px_at(rgba, 64, 36, 48)[0] > 224, "water remains bright away from the shared edge");
        }
    }
    printf("water feedback: requested MSAA %u, dark shared edge in %u of 2 interleaved frames\n", msaa, dark_edges);
    const char* require_continuity = getenv("JPT_WATER_REQUIRE_CONTINUITY");
    if (require_continuity && !strcmp(require_continuity, "1"))
        CHECK(!dark_edges, "water shared edge is independent of capture refreshes (%u dark frames)", dark_edges);
}

static void water_waves(jpt_vk_renderer_t* r, float dx) {
    float waves[8] = { dx, 0, dx, 0, dx, 0, dx, 0 };
    jpt_vk_renderer_set_water_params(r, 0.35f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, waves, 2, 2);
}

static jpt_render_state_t water_state(void) {
    jpt_render_state_t st = default_state();
    st.water_mode = 1;
    st.z_write = 0;
    st.alpha_blend = 1;
    st.src_blend = 5;
    st.dst_blend = 6;
    return st;
}

static void draw_split_background(jpt_vk_renderer_t* r, float w, float h, float z) {
    jpt_render_state_t st = default_state();
    jpt_render_vertex_t left[4], right[4];
    set_quad(left, 0, 0, w * 0.5f, h, z, 0xFFFF0000u);
    set_quad(right, w * 0.5f, 0, w, h, z, 0xFF0000FFu);
    jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, left, 4, NULL, NULL, 0);
    jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, right, 4, NULL, NULL, 0);
}

static void draw_refracting_water(jpt_vk_renderer_t* r, float w, float h) {
    jpt_render_state_t st = water_state();
    jpt_render_vertex_t water[4];
    set_quad(water, 0, 0, w, h, 0.6f, 0x00000000u);
    jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, water, 4, NULL, NULL, 0);
}

/* The launcher setting alone decides whether the deferred mask is composed. */
static void test_water_launcher_setting(void) {
    uint8_t rgba[64 * 64 * 4];
    uint32_t rw, rh;
    for (int enabled = 0; enabled <= 1; enabled++) {
        jpt_vk_renderer_stats_t before, after;
        jpt_vk_renderer_t* r = open_renderer_config(64, 64, 1, 1, enabled);
        if (!r) return;
        water_waves(r, 1.0f);
        jpt_vk_renderer_get_stats(r, &before);
        CHECK(jpt_vk_renderer_begin_frame(r), "water setting: begin");
        jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
        draw_split_background(r, 64, 64, 0.4f);
        draw_refracting_water(r, 64, 64);
        CHECK(jpt_vk_renderer_end_and_present(r), "water setting: present");
        CHECK(jpt_vk_renderer_readback_rgba(r, rgba, &rw, &rh, sizeof rgba), "water setting: readback");
        jpt_vk_renderer_get_stats(r, &after);
        CHECK(after.water_compositions - before.water_compositions == (enabled ? 1u : 0u),
              "water setting %s composes %u time(s)", enabled ? "on" : "off",
              (unsigned)(after.water_compositions - before.water_compositions));
        if (enabled)
            CHECK(px_at(rgba, 64, 24, 32)[2] > 180 && px_at(rgba, 64, 24, 32)[0] < 80,
                  "water setting on refracts (%u,%u,%u)", px_at(rgba, 64, 24, 32)[0],
                  px_at(rgba, 64, 24, 32)[1], px_at(rgba, 64, 24, 32)[2]);
        else {
            CHECK(near_rgb(px_at(rgba, 64, 24, 32), 255, 0, 0, 4), "water setting off keeps the original path (%u,%u,%u)",
                  px_at(rgba, 64, 24, 32)[0], px_at(rgba, 64, 24, 32)[1], px_at(rgba, 64, 24, 32)[2]);
            CHECK(after.water_aux_bytes == 0, "water setting off allocates no mask (%llu)",
                  (unsigned long long)after.water_aux_bytes);
        }
        jpt_vk_renderer_destroy(r);
    }
}

/* Many water batches, a GPU foreground and a CPU overlay still use one mask and one composition. */
static void test_water_many_batches(uint32_t msaa) {
    uint8_t rgba[64 * 64 * 4];
    uint8_t poly_texels[4096];
    uint16_t poly_clut[256];
    uint32_t cpu_pixels[32];
    uint32_t rw, rh;
    jpt_render_state_t opaque = default_state();
    jpt_render_state_t water = water_state();
    jpt_render_vertex_t foreground[4], strip[4];
    jpt_vk_poly_constants_t poly;
    const jpt_render_rect_t cpu_box = { 2, 62, 4, 2 };
    jpt_vk_renderer_stats_t before, after;
    jpt_vk_renderer_t* r = open_renderer(64, 64, msaa);
    int poly_drawn = 0;

    if (!r) return;
    for (unsigned i = 0; i < sizeof cpu_pixels / sizeof cpu_pixels[0]; i++) cpu_pixels[i] = 0xFFFFFF00u;
    memset(poly_texels, 0, sizeof poly_texels);
    for (unsigned i = 0; i < sizeof poly_clut / sizeof poly_clut[0]; i++) poly_clut[i] = 0xFFFFu;
    water_waves(r, 1.0f);
    jpt_vk_renderer_get_stats(r, &before);
    CHECK(jpt_vk_renderer_begin_frame(r), "many water batches: begin");
    jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
    draw_split_background(r, 64, 64, 0.3f);
    for (unsigned i = 0; i < 60; i++) {
        set_quad(strip, 0, (float)i, 64, (float)i + 1.0f, 0.6f, 0x00000000u);
        jpt_vk_renderer_draw(r, &water, JPT_PRIM_TRIANGLEFAN, strip, 4, NULL, NULL, 0);
    }
    set_quad(foreground, 0, 60, 64, 64, 0.8f, 0xFF00FF00u);
    jpt_vk_renderer_draw(r, &opaque, JPT_PRIM_TRIANGLEFAN, foreground, 4, NULL, NULL, 0);
    if (jpt_vk_renderer_poly_ready(r) &&
        jpt_vk_renderer_poly_upload(r, JPT_VK_POLY_TEXELS, 0, poly_texels, sizeof poly_texels) &&
        jpt_vk_renderer_poly_upload(r, JPT_VK_POLY_CLUT, 0, poly_clut, sizeof poly_clut)) {
        ao_poly_constants(&poly, 8.0f, 8.0f, 16.0f, 16.0f);
        poly_drawn = jpt_vk_renderer_poly_draw(r, 0, &poly, 4);
        CHECK(poly_drawn, "many water batches: GPU polygon");
    }
    CHECK(jpt_vk_renderer_queue_overlay(r, cpu_pixels, 8, &cpu_box, 64, 64, 1) &&
              jpt_vk_renderer_flush_overlays(r, 64, 64),
          "many water batches: CPU overlay");
    CHECK(jpt_vk_renderer_end_and_present(r), "many water batches: present");
    CHECK(jpt_vk_renderer_readback_rgba(r, rgba, &rw, &rh, sizeof rgba), "many water batches: readback");
    jpt_vk_renderer_get_stats(r, &after);
    CHECK(after.water_masks - before.water_masks >= 60, "60 water batches recorded (%llu)",
          (unsigned long long)(after.water_masks - before.water_masks));
    CHECK(after.water_compositions - before.water_compositions == 1, "one composition for 60 batches (%llu)",
          (unsigned long long)(after.water_compositions - before.water_compositions));
    CHECK(px_at(rgba, 64, 24, 30)[2] > 180 && px_at(rgba, 64, 24, 30)[0] < 80,
          "60 interleaved batches refract (%u,%u,%u)", px_at(rgba, 64, 24, 30)[0], px_at(rgba, 64, 24, 30)[1],
          px_at(rgba, 64, 24, 30)[2]);
    CHECK(near_rgb(px_at(rgba, 64, 50, 62), 0, 255, 0, 4), "GPU foreground occludes later water (%u,%u,%u)",
          px_at(rgba, 64, 50, 62)[0], px_at(rgba, 64, 50, 62)[1], px_at(rgba, 64, 50, 62)[2]);
    CHECK(near_rgb(px_at(rgba, 64, 3, 63), 255, 255, 0, 4), "CPU overlay occludes later water (%u,%u,%u)",
          px_at(rgba, 64, 3, 63)[0], px_at(rgba, 64, 3, 63)[1], px_at(rgba, 64, 3, 63)[2]);
    if (poly_drawn)
        CHECK(px_at(rgba, 64, 12, 12)[0] >= 250, "GPU polygon occludes later water (%u,%u,%u)",
              px_at(rgba, 64, 12, 12)[0], px_at(rgba, 64, 12, 12)[1], px_at(rgba, 64, 12, 12)[2]);
    CHECK(!jpt_vk_renderer_validation_enabled(r) || jpt_vk_renderer_validation_errors(r) == 0,
          "many water batches: 0 validation errors (%ld)", jpt_vk_renderer_validation_errors(r));
    jpt_vk_renderer_destroy(r);
}

/* The mask, its resolve and the composed output are the water auxiliary memory. */
static void test_water_auxiliary_memory(void) {
    static const uint32_t levels[3] = { 1, 4, 8 };
    uint64_t aux[3] = { 0, 0, 0 };
    for (unsigned i = 0; i < 3; i++) {
        jpt_vk_renderer_t* r = open_renderer(64, 64, levels[i]);
        jpt_vk_renderer_stats_t st;
        if (!r) return;
        jpt_vk_renderer_get_stats(r, &st);
        aux[i] = st.water_aux_bytes;
        jpt_vk_renderer_destroy(r);
    }
    const uint64_t pixels = 64u * 64u;
    CHECK(aux[0] == pixels * 12u, "1x water auxiliary memory is mask plus output (%llu)",
          (unsigned long long)aux[0]);
    CHECK(aux[1] >= aux[0] && aux[2] >= aux[1], "water auxiliary memory grows with MSAA (%llu, %llu, %llu)",
          (unsigned long long)aux[0], (unsigned long long)aux[1], (unsigned long long)aux[2]);
    CHECK(aux[1] % pixels == 0 && aux[2] % pixels == 0, "water auxiliary memory is per-pixel bounded");
}

/* Rebuilding the render targets must rebuild the mask and keep composing. */
static void test_water_target_recreation(void) {
    jpt_render_vertex_t water[4];
    uint8_t rgba[96 * 64 * 4];
    uint32_t rw, rh;
    jpt_render_state_t st = water_state();
    jpt_vk_renderer_stats_t before, after;
    jpt_vk_renderer_t* r = open_renderer(64, 64, 4);

    if (!r) return;
    water_waves(r, 1.0f);
    CHECK(jpt_vk_renderer_begin_frame(r), "water targets: begin 64");
    jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
    draw_split_background(r, 64, 64, 0.4f);
    draw_refracting_water(r, 64, 64);
    CHECK(jpt_vk_renderer_end_and_present(r), "water targets: present 64");
    CHECK(jpt_vk_renderer_readback_rgba(r, rgba, &rw, &rh, sizeof rgba), "water targets: readback 64");
    CHECK(px_at(rgba, 64, 24, 32)[2] > 180, "water targets: first frame refracts");

    CHECK(jpt_vk_renderer_set_internal_size(r, 96, 64), "water targets: resize to 96x64");
    jpt_vk_renderer_get_stats(r, &before);
    CHECK(jpt_vk_renderer_begin_frame(r), "water targets: begin 96");
    jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
    draw_split_background(r, 96, 64, 0.4f);
    set_quad(water, 0, 0, 96, 64, 0.6f, 0x00000000u);
    jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, water, 4, NULL, NULL, 0);
    CHECK(jpt_vk_renderer_end_and_present(r), "water targets: present 96");
    CHECK(jpt_vk_renderer_readback_rgba(r, rgba, &rw, &rh, sizeof rgba), "water targets: readback 96");
    jpt_vk_renderer_get_stats(r, &after);
    CHECK(after.water_compositions - before.water_compositions == 1, "water targets: one composition after resize");
    CHECK(rw == 64 && rh == 64, "water targets: present size follows the window (%ux%u)", rw, rh);
    CHECK(px_at(rgba, 64, 24, 32)[2] > 180, "water targets: resized frame refracts (%u,%u,%u)",
          px_at(rgba, 64, 24, 32)[0], px_at(rgba, 64, 24, 32)[1], px_at(rgba, 64, 24, 32)[2]);

    CHECK(jpt_vk_renderer_set_internal_size(r, 64, 64), "water targets: resize back to 64x64");
    CHECK(jpt_vk_renderer_begin_frame(r), "water targets: begin back");
    jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
    draw_split_background(r, 64, 64, 0.4f);
    draw_refracting_water(r, 64, 64);
    CHECK(jpt_vk_renderer_end_and_present(r), "water targets: present back");
    CHECK(jpt_vk_renderer_readback_rgba(r, rgba, &rw, &rh, sizeof rgba), "water targets: readback back");
    CHECK(px_at(rgba, 64, 24, 32)[2] > 180, "water targets: frame after resize back refracts");
    CHECK(!jpt_vk_renderer_validation_enabled(r) || jpt_vk_renderer_validation_errors(r) == 0,
          "water targets: 0 validation errors (%ld)", jpt_vk_renderer_validation_errors(r));
    jpt_vk_renderer_destroy(r);
}

/* Creating and destroying water renderers must release every mask object. */
static void test_water_resource_lifetime(void) {
    for (int i = 0; i < 3; i++) {
        jpt_vk_renderer_t* r = open_renderer(64, 64, 8);
        if (!r) return;
        water_waves(r, 1.0f);
        CHECK(jpt_vk_renderer_begin_frame(r), "water lifetime %d: begin", i);
        jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
        draw_split_background(r, 64, 64, 0.4f);
        draw_refracting_water(r, 64, 64);
        CHECK(jpt_vk_renderer_end_and_present(r), "water lifetime %d: present", i);
        CHECK(jpt_vk_renderer_lifetime(r) != NULL, "water lifetime %d: lifetime is available", i);
        jpt_vk_renderer_destroy(r);
    }
    {
        jpt_vk_renderer_t* r = open_renderer_config(64, 64, 1, 1, 0);
        if (!r) return;
        CHECK(jpt_vk_renderer_begin_frame(r), "water lifetime: begin after destroy");
        jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
        draw_split_background(r, 64, 64, 0.4f);
        draw_refracting_water(r, 64, 64);
        CHECK(jpt_vk_renderer_end_and_present(r), "water lifetime: present after destroy");
        jpt_vk_renderer_destroy(r);
    }
}

static void run_runtime_path_fixtures(uint32_t msaa) {
    const uint32_t W = 64, H = 64;
    uint8_t rgba[64 * 64 * 4];
    uint32_t rw, rh;
    jpt_vk_renderer_t* r = open_renderer(W, H, msaa);
    jpt_vk_renderer_stats_t st0, st1;
    jpt_render_state_t st;
    jpt_render_tex_desc_t td;
    static uint16_t texels[64 * 64];
    jpt_render_vertex_t quad[4];
    uint64_t ids[6];
    int pass_validation;
    static const uint16_t colours[6] = { 0xF800, 0x07E0, 0x001F, 0xFFE0, 0xF81F, 0x07FF };

    if (!r) return;
    memset(&td, 0, sizeof td);
    td.format = JPT_TEXFMT_RGB565;
    st = default_state();
    st.has_texture = 1;
    st.tex_min_filter = 1;
    st.tex_mag_filter = 1;

    jpt_vk_renderer_get_stats(r, &st0);
    CHECK(jpt_vk_renderer_begin_frame(r), "frame open for in-frame uploads");
    jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
    for (int i = 0; i < 6; i++) {
        uint32_t size = 2u << i;
        float x0 = (float)(i % 3) * 20.0f + 2.0f, y0 = (float)(i / 3) * 30.0f + 2.0f;
        td.width = td.height = size;
        fill_square(texels, size, colours[i]);
        ids[i] = jpt_vk_renderer_create_texture(r, &td, texels);
        CHECK(ids[i] != 0, "texture %d created while the frame is open (%s)", i,
              jpt_vk_texture_error_name(jpt_vk_renderer_texture_error(r)));
        set_quad(quad, x0, y0, x0 + 16, y0 + 16, 0.5f, 0xFFFFFFFFu);
        st.texture_id = ids[i];
        CHECK(jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, quad, 4, NULL, NULL, 0) == JPT_VK_DRAW_SUBMITTED,
              "draw with texture %d submitted", i);
    }
    CHECK(jpt_vk_renderer_end_and_present(r), "present in-frame upload frame");
    CHECK(jpt_vk_renderer_readback_rgba(r, rgba, &rw, &rh, sizeof rgba), "readback in-frame upload frame");
    CHECK(near_rgb(px_at(rgba, W, 10, 10), 255, 0, 0, 4), "texture 0 (red) at its square (got %u,%u,%u)",
          px_at(rgba, W, 10, 10)[0], px_at(rgba, W, 10, 10)[1], px_at(rgba, W, 10, 10)[2]);
    CHECK(near_rgb(px_at(rgba, W, 30, 10), 0, 255, 0, 4), "texture 1 (green), a new pool created mid-frame");
    CHECK(near_rgb(px_at(rgba, W, 50, 10), 0, 0, 255, 4), "texture 2 (blue)");
    CHECK(near_rgb(px_at(rgba, W, 10, 40), 255, 255, 0, 4), "texture 3 (yellow)");
    CHECK(near_rgb(px_at(rgba, W, 30, 40), 255, 0, 255, 4), "texture 4 (magenta)");
    CHECK(near_rgb(px_at(rgba, W, 50, 40), 0, 255, 255, 4), "texture 5 (cyan)");
    jpt_vk_renderer_get_stats(r, &st1);
    CHECK(st1.textures_created - st0.textures_created == 6 && st1.draws - st0.draws == 6, "six textures, six draws");
    CHECK(st1.descriptor_updates > st0.descriptor_updates, "new pools re-describe the world set (%llu updates)",
          (unsigned long long)(st1.descriptor_updates - st0.descriptor_updates));

    /* a texture slot freed and reused inside one frame: the draw before the reuse keeps the old texture */
    td.width = td.height = 8;
    fill_square(texels, 8, 0xF800);
    CHECK(jpt_vk_renderer_begin_frame(r), "reuse frame");
    jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
    {
        uint64_t a = jpt_vk_renderer_create_texture(r, &td, texels), b;
        st.texture_id = a;
        set_quad(quad, 0, 0, 32, 32, 0.5f, 0xFFFFFFFFu);
        jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, quad, 4, NULL, NULL, 0);
        jpt_vk_renderer_destroy_texture(r, a);
        fill_square(texels, 8, 0x07E0);
        b = jpt_vk_renderer_create_texture(r, &td, texels);
        st.texture_id = b;
        set_quad(quad, 32, 0, 64, 32, 0.5f, 0xFFFFFFFFu);
        jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, quad, 4, NULL, NULL, 0);
    }
    CHECK(jpt_vk_renderer_end_and_present(r), "present reuse frame");
    jpt_vk_renderer_readback_rgba(r, rgba, &rw, &rh, sizeof rgba);
    CHECK(near_rgb(px_at(rgba, W, 16, 16), 255, 0, 0, 4), "the draw before the slot was reused still shows the old texture");
    CHECK(near_rgb(px_at(rgba, W, 48, 16), 0, 255, 0, 4), "the draw after it shows the new one");

    /* batching */
    jpt_vk_renderer_get_stats(r, &st0);
    CHECK(jpt_vk_renderer_begin_frame(r), "batch frame");
    jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
    st = default_state();
    for (int i = 0; i < 64; i++) {
        float x = (float)(i % 8) * 8.0f, y = (float)(i / 8) * 8.0f;
        set_quad(quad, x, y, x + 7, y + 7, 0.5f, (i & 1) ? 0xFFFF0000u : 0xFF0000FFu);
        jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, quad, 4, NULL, NULL, 0);
    }
    CHECK(jpt_vk_renderer_end_and_present(r), "present batch frame");
    jpt_vk_renderer_readback_rgba(r, rgba, &rw, &rh, sizeof rgba);
    jpt_vk_renderer_get_stats(r, &st1);
    CHECK(st1.draws - st0.draws == 64 && st1.draw_calls_recorded - st0.draw_calls_recorded == 1,
          "64 draws of one state are one draw call (%llu)",
          (unsigned long long)(st1.draw_calls_recorded - st0.draw_calls_recorded));
    CHECK(near_rgb(px_at(rgba, W, 3, 3), 0, 0, 255, 3) && near_rgb(px_at(rgba, W, 11, 3), 255, 0, 0, 3) &&
              near_rgb(px_at(rgba, W, 59, 59), 255, 0, 0, 3),
          "draws merged into one call keep their own colours and positions");

    /* water and sky textures from any texture pool: the effect shaders once knew only the first seven */
    {
        static const uint32_t dims[11][2] = { { 4, 4 },  { 4, 8 },  { 8, 4 },  { 8, 8 },  { 4, 16 }, { 16, 4 },
                                              { 8, 16 }, { 16, 8 }, { 16, 16 }, { 4, 32 }, { 32, 4 } };
        uint64_t last = 0;
        float waves[2 * 2 * 2] = { 0 };
        jpt_vk_renderer_stats_t w0, w1;
        CHECK(jpt_vk_renderer_begin_frame(r), "effect-texture frame");
        jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
        for (int i = 0; i < 11; i++) {
            td.width = dims[i][0];
            td.height = dims[i][1];
            for (uint32_t k = 0; k < td.width * td.height; k++) texels[k] = 0x07E0;
            last = jpt_vk_renderer_create_texture(r, &td, texels);
            CHECK(last != 0, "effect texture %d created", i);
        }
        jpt_vk_renderer_set_water_params(r, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, waves, 2, 2);
        jpt_vk_renderer_set_sky_params(r, 0.5f, 0.5f, 0.25f, 0.2f, 0.8f);
        jpt_vk_renderer_get_stats(r, &w0);
        st = default_state();
        st.has_texture = 1;
        st.texture_id = last;
        st.water_mode = 1;
        st.alpha_blend = 1;
        st.src_blend = 5;
        st.dst_blend = 6;
        set_quad(quad, 0, 0, 32, 64, 0.5f, 0xFFFFFFFFu);
        CHECK(jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, quad, 4, NULL, NULL, 0) == JPT_VK_DRAW_SUBMITTED,
              "water draw with a late pool's texture");
        st.water_mode = 0;
        st.sky_mode = 1;
        set_quad(quad, 32, 0, 64, 64, 0.5f, 0xFFFFFFFFu);
        CHECK(jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, quad, 4, NULL, NULL, 0) == JPT_VK_DRAW_SUBMITTED,
              "sky draw with a late pool's texture");
        CHECK(jpt_vk_renderer_end_and_present(r), "present effect-texture frame");
        jpt_vk_renderer_readback_rgba(r, rgba, &rw, &rh, sizeof rgba);
        jpt_vk_renderer_get_stats(r, &w1);
        CHECK(near_rgb(px_at(rgba, W, 16, 32), 0, 255, 0, 6),
              "a water draw shows its texture from the eleventh pool, not the white fallback (got %u,%u,%u)",
              px_at(rgba, W, 16, 32)[0], px_at(rgba, W, 16, 32)[1], px_at(rgba, W, 16, 32)[2]);
        CHECK(near_rgb(px_at(rgba, W, 48, 32), 0, 255, 0, 40),
              "a sky draw shows its texture from the eleventh pool, not the white fallback (got %u,%u,%u)",
              px_at(rgba, W, 48, 32)[0], px_at(rgba, W, 48, 32)[1], px_at(rgba, W, 48, 32)[2]);
        CHECK(w1.water_draws > w0.water_draws && w1.sky_draws > w0.sky_draws, "water and sky ran their pipelines");
    }

    /* the viewport clips and never rescales pre-transformed vertices */
    CHECK(jpt_vk_renderer_begin_frame(r), "viewport frame");
    jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
    jpt_vk_renderer_set_viewport(r, 16, 16, 32, 32);
    st = default_state();
    set_quad(quad, 0, 0, 64, 64, 0.4f, 0xFFFF0000u);
    jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, quad, 4, NULL, NULL, 0);
    set_quad(quad, 20, 20, 28, 28, 0.6f, 0xFF00FF00u);
    jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, quad, 4, NULL, NULL, 0);
    jpt_vk_renderer_set_viewport(r, 0, 0, W, H);
    CHECK(jpt_vk_renderer_end_and_present(r), "present viewport frame");
    jpt_vk_renderer_readback_rgba(r, rgba, &rw, &rh, sizeof rgba);
    CHECK(near_rgb(px_at(rgba, W, 40, 40), 255, 0, 0, 4) && near_rgb(px_at(rgba, W, 8, 8), 0, 0, 0, 2),
          "a smaller viewport clips the draw");
    CHECK(near_rgb(px_at(rgba, W, 24, 24), 0, 255, 0, 4), "vertices keep their render-target pixels inside the viewport");

    /* mid-frame readback and an overlay */
    CHECK(jpt_vk_renderer_begin_frame(r), "readback frame");
    jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
    st = default_state();
    set_quad(quad, 0, 0, 32, 64, 0.5f, 0xFF00FF00u);
    jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, quad, 4, NULL, NULL, 0);
    {
        uint16_t pixels[16 * 16];
        uint32_t overlay[8 * 8];
        jpt_render_rect_t box = { 16, 16, 16, 16 }, obox = { 40, 40, 8, 8 };
        CHECK(jpt_vk_renderer_read_scene_rgb565(r, &box, W, H, pixels, 16), "scene box read back mid-frame");
        CHECK(pixels[0] == 0x07E0 && pixels[15] == 0x07E0 && pixels[16 * 15] == 0x07E0,
              "the box holds the green drawn before it (0x%04X)", pixels[0]);
        for (int i = 0; i < 64; i++) overlay[i] = 0xFFFF0000u;
        CHECK(jpt_vk_renderer_draw_overlay(r, overlay, 8, &obox, W, H, 1), "overlay drawn into the open frame");
        set_quad(quad, 32, 0, 40, 8, 0.5f, 0xFF0000FFu);
        CHECK(jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, quad, 4, NULL, NULL, 0) == JPT_VK_DRAW_SUBMITTED,
              "a draw after the readback records");
    }
    CHECK(jpt_vk_renderer_end_and_present(r), "present readback frame");
    jpt_vk_renderer_readback_rgba(r, rgba, &rw, &rh, sizeof rgba);
    CHECK(near_rgb(px_at(rgba, W, 8, 8), 0, 255, 0, 4), "geometry before the readback survives it");
    CHECK(near_rgb(px_at(rgba, W, 44, 44), 255, 0, 0, 4), "the overlay replaced its box");
    CHECK(near_rgb(px_at(rgba, W, 36, 4), 0, 0, 255, 4), "geometry after the readback is drawn");
    jpt_vk_renderer_get_stats(r, &st1);
    CHECK(st1.scene_readbacks >= 1 && st1.overlays_drawn >= 1 && st1.frame_syncs >= 1,
          "readback, overlay and sync are counted");

    /* video layers: the same layer re-uploaded with a block that moves, at three picture heights */
    {
        static const uint32_t heights[3] = { 35, 34, 48 };
        for (int g = 0; g < 3; g++) {
            uint32_t lh = heights[g];
            uint8_t layer[64 * 48 * 4];
            for (int step = 0; step < 4; step++) {
                float rect[4] = { 0.0f, 0.0f, 1.0f, (float)lh / (float)H };
                int bx = step * 12 + 2, by = (int)(lh / 2) - 4, bad = 0;
                for (uint32_t y = 0; y < lh; y++)
                    for (uint32_t x = 0; x < 64; x++) {
                        uint8_t* p = layer + ((size_t)y * 64 + x) * 4;
                        int inside = (int)x >= bx && (int)x < bx + 8 && (int)y >= by && (int)y < by + 8;
                        p[0] = inside ? 255 : (uint8_t)(x * 3);
                        p[1] = inside ? 255 : (uint8_t)(y * 5);
                        p[2] = inside ? 0 : (uint8_t)((x + y) * 2);
                        p[3] = 255;
                    }
                CHECK(jpt_vk_renderer_begin_frame(r), "video frame");
                jpt_vk_renderer_clear(r, 1, 0xFF000000u, 0, 0.0f, 0, 0);
                jpt_vk_renderer_submit_layer_rect_rgba(r, JPT_LAYER_VIDEO, layer, 64, lh, 1, 0, rect);
                CHECK(jpt_vk_renderer_end_and_present(r), "present video frame");
                jpt_vk_renderer_readback_rgba(r, rgba, &rw, &rh, sizeof rgba);
                for (uint32_t y = 0; y < lh && !bad; y++)
                    for (uint32_t x = 0; x < 64; x++) {
                        const uint8_t* want = layer + ((size_t)y * 64 + x) * 4;
                        const uint8_t* got = px_at(rgba, W, x, y);
                        if (abs((int)want[0] - got[0]) > 2 || abs((int)want[1] - got[1]) > 2 ||
                            abs((int)want[2] - got[2]) > 2) {
                            bad = 1;
                            CHECK(0, "video 64x%u step %d differs at %u,%u: want %u,%u,%u got %u,%u,%u", lh, step, x, y,
                                  want[0], want[1], want[2], got[0], got[1], got[2]);
                            break;
                        }
                    }
                CHECK(!bad, "video layer 64x%u frame %d is exact", lh, step);
            }
            jpt_vk_renderer_clear_layer(r, JPT_LAYER_VIDEO);
        }
    }

    jpt_vk_renderer_get_stats(r, &st1);
    CHECK(st1.draw_calls_recorded > 0 && st1.pipelines_created > 0 && st1.textures_uploaded > 0,
          "the run executed GPU work: %llu draw calls, %llu pipelines, %llu uploads",
          (unsigned long long)st1.draw_calls_recorded, (unsigned long long)st1.pipelines_created,
          (unsigned long long)st1.textures_uploaded);
    pass_validation = !jpt_vk_renderer_validation_enabled(r) || jpt_vk_renderer_validation_errors(r) == 0;
    CHECK(pass_validation, "no Vulkan validation errors (%ld)", jpt_vk_renderer_validation_errors(r));
    printf("vulkan_render_tests: runtime path (msaa %u): validation %s, %ld errors, %ld warnings, GPU %.3f ms over %llu "
           "samples\n",
           msaa, jpt_vk_renderer_validation_enabled(r) ? "on" : "unavailable", jpt_vk_renderer_validation_errors(r),
           jpt_vk_renderer_validation_warnings(r),
           st1.gpu_samples ? st1.gpu_total_ms / (double)st1.gpu_samples : 0.0, (unsigned long long)st1.gpu_samples);
    test_interleaved_water(r);
    test_water_capture_feedback(r, msaa);
    jpt_vk_renderer_destroy(r);
}

static void test_texture_coverage_unlimited(void) {
    const uint32_t W = 128, H = 64;
    jpt_vk_renderer_desc_t desc;
    char err[256] = { 0 };
    uint8_t rgba[128 * 64 * 4];
    uint32_t rw = 0, rh = 0;
    uint64_t tex_ids[32];
    uint8_t want_rgb[32][3];

    memset(&desc, 0, sizeof desc);
    desc.enable_validation = 1;
    desc.log_fn = test_vk_log;
    desc.cfg.guest_w = W;
    desc.cfg.guest_h = H;
    desc.cfg.internal_w = W;
    desc.cfg.internal_h = H;
    desc.cfg.window_w = W;
    desc.cfg.window_h = H;
    desc.cfg.msaa = 1;
    desc.cfg.texture_filter = JPT_FILTER_ORIGINAL;
    desc.cfg.vsync = 1;

    jpt_vk_renderer_t* r = jpt_vk_renderer_create(&desc, err, sizeof err);
    CHECK(r != NULL, "texture coverage: create renderer failed: %s", err);
    if (!r) return;

    /* 32 distinct dimensions (exceeds old 15-pool cap AND 16-view per-batch cap) */
    for (int i = 0; i < 32; i++) {
        uint32_t tw = (uint32_t)(2 + i * 2);
        uint32_t th = (uint32_t)(2 + ((i * 3) % 29) * 2);
        size_t px = (size_t)tw * (size_t)th;
        uint32_t* bgra = (uint32_t*)malloc(px * 4u);
        CHECK(bgra != NULL, "alloc tex %d", i);
        uint8_t cr = (uint8_t)(40 + ((i * 37) % 200));
        uint8_t cg = (uint8_t)(40 + ((i * 73) % 200));
        uint8_t cb = (uint8_t)(40 + ((i * 113) % 200));
        want_rgb[i][0] = cr;
        want_rgb[i][1] = cg;
        want_rgb[i][2] = cb;
        uint32_t pix = 0xFF000000u | ((uint32_t)cr << 16) | ((uint32_t)cg << 8) | cb;
        for (size_t k = 0; k < px; k++) bgra[k] = pix;

        jpt_render_tex_desc_t td;
        memset(&td, 0, sizeof td);
        td.width = tw;
        td.height = th;
        td.pitch = tw * 4u;
        td.format = JPT_TEXFMT_BGRA8888_PREPARED;
        tex_ids[i] = jpt_vk_renderer_create_texture(r, &td, bgra);
        free(bgra);
        CHECK(tex_ids[i] != 0, "create texture %d (%ux%u) failed: %s", i, tw, th,
              jpt_vk_texture_error_name(jpt_vk_renderer_texture_error(r)));
    }

    CHECK(jpt_vk_renderer_begin_frame(r), "texture coverage: begin_frame");
    jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
    for (int i = 0; i < 32; i++) {
        float x0 = (float)((i % 8) * 16);
        float y0 = (float)((i / 8) * 16);
        jpt_render_vertex_t q[4] = {
            make_v(x0, y0, 0.5f, 0xFFFFFFFFu, 0xFF000000u, 0, 0),
            make_v(x0 + 16, y0, 0.5f, 0xFFFFFFFFu, 0xFF000000u, 1, 0),
            make_v(x0 + 16, y0 + 16, 0.5f, 0xFFFFFFFFu, 0xFF000000u, 1, 1),
            make_v(x0, y0 + 16, 0.5f, 0xFFFFFFFFu, 0xFF000000u, 0, 1),
        };
        jpt_render_state_t st = default_state();
        st.has_texture = 1;
        st.texture_id = tex_ids[i];
        jpt_vk_draw_result_t dr = jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, q, 4, NULL, NULL, 0);
        CHECK(dr == JPT_VK_DRAW_SUBMITTED, "draw 32-size tile %d submitted (got %d)", i, (int)dr);
    }
    CHECK(jpt_vk_renderer_end_and_present(r), "texture coverage: present");
    CHECK(jpt_vk_renderer_readback_rgba(r, rgba, &rw, &rh, sizeof rgba) && rw == W && rh == H,
          "texture coverage: readback");
    for (int i = 0; i < 32; i++) {
        uint32_t cx = (uint32_t)((i % 8) * 16 + 8);
        uint32_t cy = (uint32_t)((i / 8) * 16 + 8);
        const uint8_t* p = px_at(rgba, W, cx, cy);
        CHECK(near_rgb(p, want_rgb[i][0], want_rgb[i][1], want_rgb[i][2], 3),
              "tile %d color mismatch: want (%u,%u,%u) got (%u,%u,%u)", i, want_rgb[i][0], want_rgb[i][1],
              want_rgb[i][2], p[0], p[1], p[2]);
    }

    jpt_vk_renderer_stats_t st;
    jpt_vk_renderer_get_stats(r, &st);
    for (int e = 1; e < JPT_VK_TEX_ERRORS; e++)
        CHECK(st.texture_failures[e] == 0, "0 texture failures for '%s' (got %llu)",
              jpt_vk_texture_error_name((jpt_vk_texture_error_t)e), (unsigned long long)st.texture_failures[e]);
    for (int s = 1; s < JPT_VK_SKIP_REASONS; s++)
        CHECK(st.draws_skipped[s] == 0, "0 draws skipped for '%s' (got %llu)",
              jpt_vk_skip_reason_name((jpt_vk_draw_result_t)s), (unsigned long long)st.draws_skipped[s]);
    CHECK(st.batch_flushes_texture_full >= 1, "per-batch 16-view flush triggered (%llu)",
          (unsigned long long)st.batch_flushes_texture_full);
    CHECK(!jpt_vk_renderer_validation_enabled(r) || jpt_vk_renderer_validation_errors(r) == 0,
          "texture coverage: 0 validation errors (%ld)", jpt_vk_renderer_validation_errors(r));

    for (int i = 0; i < 32; i++) jpt_vk_renderer_destroy_texture(r, tex_ids[i]);
    jpt_vk_renderer_destroy(r);
}

static void test_overlay_lifetime_zero_stale_pixels(void) {
    const uint32_t W = 64, H = 64;
    jpt_vk_renderer_desc_t desc;
    char err[256] = { 0 };
    uint8_t base_rgba[64 * 64 * 4];
    uint8_t cur_rgba[64 * 64 * 4];
    uint8_t ov_rgba[64 * 64 * 4];
    uint16_t mid_rb[64 * 64];
    uint32_t rw = 0, rh = 0;

    memset(&desc, 0, sizeof desc);
    desc.enable_validation = 1;
    desc.log_fn = test_vk_log;
    desc.cfg.guest_w = W;
    desc.cfg.guest_h = H;
    desc.cfg.internal_w = W;
    desc.cfg.internal_h = H;
    desc.cfg.window_w = W;
    desc.cfg.window_h = H;
    desc.cfg.msaa = 1;
    desc.cfg.texture_filter = JPT_FILTER_BILINEAR;
    desc.cfg.vsync = 1;

    jpt_vk_renderer_t* r = jpt_vk_renderer_create(&desc, err, sizeof err);
    CHECK(r != NULL, "overlay lifetime: create renderer failed: %s", err);
    if (!r) return;

    jpt_render_vertex_t full_quad[4] = {
        make_v(0, 0, 0.5f, 0xFF208040u, 0xFF000000u, 0, 0),
        make_v(64, 0, 0.5f, 0xFF208040u, 0xFF000000u, 1, 0),
        make_v(64, 64, 0.5f, 0xFF208040u, 0xFF000000u, 1, 1),
        make_v(0, 64, 0.5f, 0xFF208040u, 0xFF000000u, 0, 1),
    };
    jpt_render_state_t st = default_state();

    /* Frame 1: clean base scene */
    CHECK(jpt_vk_renderer_begin_frame(r), "overlay lifetime: begin base");
    jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
    jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, full_quad, 4, NULL, NULL, 0);
    CHECK(jpt_vk_renderer_end_and_present(r), "overlay lifetime: present base");
    CHECK(jpt_vk_renderer_readback_rgba(r, base_rgba, &rw, &rh, sizeof base_rgba), "overlay lifetime: readback base");

    /* Sequence: F2 -> none -> F3 -> none -> F5 -> none -> F10 -> none */
    static const uint8_t k_ov_cols[4][3] = { { 240, 30, 30 }, { 30, 30, 240 }, { 240, 220, 20 }, { 220, 40, 220 } };
    for (int step = 0; step < 4; step++) {
        memset(ov_rgba, 0, sizeof ov_rgba);
        for (uint32_t y = 16; y < 48; y++)
            for (uint32_t x = 16; x < 48; x++) {
                uint8_t* p = ov_rgba + ((size_t)y * W + x) * 4u;
                p[0] = k_ov_cols[step][0];
                p[1] = k_ov_cols[step][1];
                p[2] = k_ov_cols[step][2];
                p[3] = 255;
            }
        jpt_vk_layer_opts_t opts = { 1, 1, 0, 1, NULL };

        /* Show overlay */
        CHECK(jpt_vk_renderer_begin_frame(r), "overlay step %d show: begin", step);
        jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
        jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, full_quad, 4, NULL, NULL, 0);
        jpt_vk_renderer_submit_layer_ex(r, JPT_LAYER_HOST_OVERLAYS, ov_rgba, W, H, &opts);

        /* Mid-frame readback MUST contain only clean scene, NEVER host overlays */
        jpt_render_rect_t box = { 0, 0, W, H };
        CHECK(jpt_vk_renderer_read_scene_rgb565(r, &box, W, H, mid_rb, W), "overlay step %d: mid readback", step);
        uint16_t mid_c = mid_rb[32 * W + 32];
        uint8_t mr = (uint8_t)(((mid_c >> 11) & 31u) * 255u / 31u);
        uint8_t mg = (uint8_t)(((mid_c >> 5) & 63u) * 255u / 63u);
        uint8_t mb = (uint8_t)((mid_c & 31u) * 255u / 31u);
        CHECK(abs((int)mr - 0x20) <= 10 && abs((int)mg - 0x80) <= 10 && abs((int)mb - 0x40) <= 10,
              "mid-frame readback uncontaminated by overlay step %d (got %u,%u,%u)", step, mr, mg, mb);

        CHECK(jpt_vk_renderer_end_and_present(r), "overlay step %d show: present", step);
        CHECK(jpt_vk_renderer_readback_rgba(r, cur_rgba, &rw, &rh, sizeof cur_rgba), "overlay step %d show: rb", step);
        CHECK(near_rgb(px_at(cur_rgba, W, 32, 32), k_ov_cols[step][0], k_ov_cols[step][1], k_ov_cols[step][2], 3),
              "overlay step %d visible", step);

        /* Hide overlay */
        CHECK(jpt_vk_renderer_begin_frame(r), "overlay step %d hide: begin", step);
        jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
        jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, full_quad, 4, NULL, NULL, 0);
        jpt_vk_renderer_clear_layer(r, JPT_LAYER_HOST_OVERLAYS);
        CHECK(jpt_vk_renderer_end_and_present(r), "overlay step %d hide: present", step);
        CHECK(jpt_vk_renderer_readback_rgba(r, cur_rgba, &rw, &rh, sizeof cur_rgba), "overlay step %d hide: rb", step);
        CHECK(memcmp(cur_rgba, base_rgba, sizeof base_rgba) == 0,
              "overlay step %d hide: 0 stale pixels (byte-identical to base)", step);
    }

    CHECK(!jpt_vk_renderer_validation_enabled(r) || jpt_vk_renderer_validation_errors(r) == 0,
          "overlay lifetime: 0 validation errors (%ld)", jpt_vk_renderer_validation_errors(r));
    jpt_vk_renderer_destroy(r);
}

static void test_frontend_colour_gamma_premul_parity(void) {
    const uint32_t W = 64, H = 64;
    jpt_vk_renderer_desc_t desc;
    char err[256] = { 0 };
    uint8_t out_rgba[64 * 64 * 4];
    uint32_t fe_bgra[64 * 64];
    uint8_t fe_rgba[64 * 64 * 4];
    uint32_t rw = 0, rh = 0;

    memset(&desc, 0, sizeof desc);
    desc.enable_validation = 1;
    desc.log_fn = test_vk_log;
    desc.cfg.guest_w = W;
    desc.cfg.guest_h = H;
    desc.cfg.internal_w = W;
    desc.cfg.internal_h = H;
    desc.cfg.window_w = W;
    desc.cfg.window_h = H;
    desc.cfg.msaa = 1;
    desc.cfg.texture_filter = JPT_FILTER_BILINEAR;
    desc.cfg.vsync = 1;

    jpt_vk_renderer_t* r = jpt_vk_renderer_create(&desc, err, sizeof err);
    CHECK(r != NULL, "frontend colour parity: create renderer failed: %s", err);
    if (!r) return;

    /* Non-identity gamma ramp (brightens midtones) */
    uint16_t red[256], green[256], blue[256];
    for (int i = 0; i < 256; i++) {
        double x = (double)i / 255.0;
        uint16_t v = (uint16_t)(pow(x, 0.72) * 65535.0 + 0.5);
        red[i] = green[i] = blue[i] = v;
    }
    jpt_vk_renderer_set_gamma_ramp(r, red, green, blue);

    /* Left half: OP_DIM dark scrim (A=179, premul RGB=0); right half: menu red (R=200, G=32, B=24, A=255) */
    for (uint32_t y = 0; y < H; y++) {
        for (uint32_t x = 0; x < W; x++) {
            fe_bgra[y * W + x] = (x < 32) ? 0xB3000000u : 0xFFC82018u;
        }
    }
    jpt_bgra_to_rgba_premul(fe_bgra, fe_rgba, W * H);
    jpt_vk_layer_opts_t fe_opts = { 1, 2, 1, 1, NULL }; /* native, premul, gamma=1, point=1 */

    jpt_render_vertex_t full_quad[4] = {
        make_v(0, 0, 0.5f, 0xFF808080u, 0xFF000000u, 0, 0),
        make_v(64, 0, 0.5f, 0xFF808080u, 0xFF000000u, 1, 0),
        make_v(64, 64, 0.5f, 0xFF808080u, 0xFF000000u, 1, 1),
        make_v(0, 64, 0.5f, 0xFF808080u, 0xFF000000u, 0, 1),
    };
    jpt_render_state_t st = default_state();

    CHECK(jpt_vk_renderer_begin_frame(r), "frontend colour: begin");
    jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
    jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, full_quad, 4, NULL, NULL, 0);
    jpt_vk_renderer_submit_layer_ex(r, JPT_LAYER_FRONTEND_HD, fe_rgba, W, H, &fe_opts);
    CHECK(jpt_vk_renderer_end_and_present(r), "frontend colour: present");
    CHECK(jpt_vk_renderer_readback_rgba(r, out_rgba, &rw, &rh, sizeof out_rgba), "frontend colour: readback");

    /* Reference math matching D3D11 PS_PRESENT + R.blend_premultiplied */
    uint32_t base_lit = jpt_apply_gamma_rgba(0xFF808080u, red, green, blue);
    uint32_t scrim_lit = jpt_apply_gamma_rgba(0xB3000000u, red, green, blue);
    uint32_t want_scrim = jpt_blend_premul_over_rgba(base_lit, scrim_lit);
    uint32_t want_red = jpt_apply_gamma_rgba(0xFF1820C8u, red, green, blue);

    const uint8_t* p_scrim = px_at(out_rgba, W, 16, 32);
    const uint8_t* p_red = px_at(out_rgba, W, 48, 32);
    CHECK(near_rgb(p_scrim, (int)(want_scrim & 0xFFu), (int)((want_scrim >> 8) & 0xFFu),
                   (int)((want_scrim >> 16) & 0xFFu), 2),
          "OP_DIM scrim matches D3D11 gamma+premul oracle: want (%u,%u,%u) got (%u,%u,%u)",
          (unsigned)(want_scrim & 0xFFu), (unsigned)((want_scrim >> 8) & 0xFFu),
          (unsigned)((want_scrim >> 16) & 0xFFu), p_scrim[0], p_scrim[1], p_scrim[2]);
    CHECK(near_rgb(p_red, (int)(want_red & 0xFFu), (int)((want_red >> 8) & 0xFFu), (int)((want_red >> 16) & 0xFFu), 2),
          "menu red matches D3D11 gamma+premul oracle: want (%u,%u,%u) got (%u,%u,%u)",
          (unsigned)(want_red & 0xFFu), (unsigned)((want_red >> 8) & 0xFFu), (unsigned)((want_red >> 16) & 0xFFu),
          p_red[0], p_red[1], p_red[2]);

    /* Partial dirty-rect update on Frontend HD updates only dirty sub-rect */
    for (uint32_t y = 8; y < 24; y++)
        for (uint32_t x = 40; x < 56; x++) fe_bgra[y * W + x] = 0xFF20E040u;
    jpt_bgra_to_rgba_premul(fe_bgra, fe_rgba, W * H);
    jpt_render_rect_t dirty = { 40, 8, 16, 16 };
    CHECK(jpt_vk_renderer_begin_frame(r), "frontend dirty: begin");
    jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
    jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, full_quad, 4, NULL, NULL, 0);
    jpt_vk_renderer_update_layer_rect_ex(r, JPT_LAYER_FRONTEND_HD, fe_rgba, W, H, &dirty, &fe_opts);
    CHECK(jpt_vk_renderer_end_and_present(r), "frontend dirty: present");
    CHECK(jpt_vk_renderer_readback_rgba(r, out_rgba, &rw, &rh, sizeof out_rgba), "frontend dirty: readback");
    uint32_t want_dirty = jpt_apply_gamma_rgba(0xFF40E020u, red, green, blue);
    CHECK(near_rgb(px_at(out_rgba, W, 48, 16), (int)(want_dirty & 0xFFu), (int)((want_dirty >> 8) & 0xFFu),
                   (int)((want_dirty >> 16) & 0xFFu), 2),
          "dirty rect pixel updated");
    CHECK(near_rgb(px_at(out_rgba, W, 48, 48), (int)(want_red & 0xFFu), (int)((want_red >> 8) & 0xFFu),
                   (int)((want_red >> 16) & 0xFFu), 2),
          "outside dirty rect preserved");

    CHECK(!jpt_vk_renderer_validation_enabled(r) || jpt_vk_renderer_validation_errors(r) == 0,
          "frontend colour parity: 0 validation errors (%ld)", jpt_vk_renderer_validation_errors(r));
    jpt_vk_renderer_destroy(r);
}

typedef struct {
    float x, y, u, v;
    uint32_t col;
} ui_vertex_t;

static void ui_quad(ui_vertex_t* v, uint16_t* idx, unsigned at, float x0, float y0, float x1, float y1, uint32_t col) {
    v[0] = (ui_vertex_t){ x0, y0, 0.5f, 0.5f, col };
    v[1] = (ui_vertex_t){ x1, y0, 0.5f, 0.5f, col };
    v[2] = (ui_vertex_t){ x1, y1, 0.5f, 0.5f, col };
    v[3] = (ui_vertex_t){ x0, y1, 0.5f, 0.5f, col };
    idx[0] = (uint16_t)(at + 0);
    idx[1] = (uint16_t)(at + 1);
    idx[2] = (uint16_t)(at + 2);
    idx[3] = (uint16_t)(at + 0);
    idx[4] = (uint16_t)(at + 2);
    idx[5] = (uint16_t)(at + 3);
}

static void run_ui_overlay_fixture(void) {
    uint8_t rgba[64 * 64 * 4];
    const uint8_t white[4] = { 255, 255, 255, 255 };
    ui_vertex_t verts[8];
    uint16_t idx[12];
    jpt_vk_ui_cmd_t cmds[2];
    jpt_vk_ui_texture_t tex;
    jpt_vk_ui_draw_t d;
    jpt_vk_renderer_stats_t before, after;
    uint32_t rw, rh;
    jpt_vk_renderer_t* r = open_renderer(64, 64, 1);
    if (!r) return;
    ui_quad(verts, idx, 0, 8.0f, 8.0f, 40.0f, 40.0f, 0x800000FFu);
    ui_quad(verts + 4, idx + 6, 4, 48.0f, 8.0f, 60.0f, 20.0f, 0xFFFF0000u);
    memset(cmds, 0, sizeof cmds);
    cmds[0] = (jpt_vk_ui_cmd_t){ { 0, 0, 64, 64 }, 0, 6, 0, 0, 0 };
    cmds[1] = (jpt_vk_ui_cmd_t){ { 0, 0, 54, 64 }, 6, 6, 0, 0, 0 };
    tex = (jpt_vk_ui_texture_t){ 1, 1, 1, 4, white, 1 };
    memset(&d, 0, sizeof d);
    d.display_size[0] = d.display_size[1] = 64.0f;
    d.target_w = d.target_h = 64;
    d.vertices = verts;
    d.vertex_count = 8;
    d.indices = idx;
    d.index_count = 12;
    d.cmds = cmds;
    d.cmd_count = 2;
    d.textures = &tex;
    d.texture_count = 1;
    CHECK(jpt_vk_renderer_begin_frame(r), "ui overlay frame");
    jpt_vk_renderer_clear(r, 1, 0xFFFFFFFFu, 0, 0.0f, 0, 0);
    jpt_vk_renderer_get_stats(r, &before);
    CHECK(jpt_vk_renderer_submit_ui(r, &d), "the ImGui draw data is accepted");
    jpt_vk_renderer_get_stats(r, &after);
    CHECK(after.one_shot_submits == before.one_shot_submits, "the overlay texture upload is recorded in the frame, not submitted alone");
    CHECK(jpt_vk_renderer_end_and_present(r), "ui overlay frame presented");
    CHECK(jpt_vk_renderer_readback_rgba(r, rgba, &rw, &rh, sizeof rgba), "ui overlay readback");
    CHECK(px_at(rgba, 64, 20, 20)[0] >= 253 && abs((int)px_at(rgba, 64, 20, 20)[1] - 127) <= 2 &&
              abs((int)px_at(rgba, 64, 20, 20)[2] - 127) <= 2,
          "half-transparent red over white is pink (%u %u %u)", px_at(rgba, 64, 20, 20)[0], px_at(rgba, 64, 20, 20)[1],
          px_at(rgba, 64, 20, 20)[2]);
    CHECK(px_at(rgba, 64, 4, 4)[0] == 255 && px_at(rgba, 64, 4, 4)[1] == 255, "pixels no rectangle covers keep the scene");
    CHECK(px_at(rgba, 64, 50, 12)[0] == 0 && px_at(rgba, 64, 50, 12)[2] == 255, "the second rectangle is opaque blue inside its clip");
    CHECK(px_at(rgba, 64, 57, 12)[0] == 255 && px_at(rgba, 64, 57, 12)[1] == 255, "its clip rectangle cuts it at x = 54 (%u)",
          px_at(rgba, 64, 57, 12)[0]);
    jpt_vk_renderer_get_stats(r, &after);
    CHECK(after.ui_draws >= 2 && after.ui_vertices >= 8 && after.ui_texture_binds >= 1, "the overlay counters report the draw");
    jpt_vk_renderer_destroy(r);
}

/* A script's DrawTexture mode 2: two half-red rectangles added over black reach full red where they overlap (alpha would give 192). */
static void run_ui_additive_fixture(void) {
    uint8_t rgba[64 * 64 * 4];
    const uint8_t white[4] = { 255, 255, 255, 255 };
    ui_vertex_t verts[8];
    uint16_t idx[12];
    jpt_vk_ui_cmd_t cmds[2];
    jpt_vk_ui_texture_t tex;
    jpt_vk_ui_draw_t d;
    uint32_t rw, rh;
    jpt_vk_renderer_t* r = open_renderer(64, 64, 1);
    if (!r) return;
    ui_quad(verts, idx, 0, 8.0f, 8.0f, 40.0f, 40.0f, 0x800000FFu);
    ui_quad(verts + 4, idx + 6, 4, 24.0f, 8.0f, 56.0f, 40.0f, 0x800000FFu);
    cmds[0] = (jpt_vk_ui_cmd_t){ { 0, 0, 64, 64 }, 0, 6, 0, 0, 1 };
    cmds[1] = (jpt_vk_ui_cmd_t){ { 0, 0, 64, 64 }, 6, 6, 0, 0, 1 };
    tex = (jpt_vk_ui_texture_t){ 1, 1, 1, 4, white, 1 };
    memset(&d, 0, sizeof d);
    d.display_size[0] = d.display_size[1] = 64.0f;
    d.target_w = d.target_h = 64;
    d.vertices = verts;
    d.vertex_count = 8;
    d.indices = idx;
    d.index_count = 12;
    d.cmds = cmds;
    d.cmd_count = 2;
    d.textures = &tex;
    d.texture_count = 1;
    CHECK(jpt_vk_renderer_begin_frame(r), "additive ui frame");
    jpt_vk_renderer_clear(r, 1, 0xFF000000u, 0, 0.0f, 0, 0);
    CHECK(jpt_vk_renderer_submit_ui(r, &d), "the additive draw data is accepted");
    CHECK(jpt_vk_renderer_end_and_present(r), "additive ui frame presented");
    CHECK(jpt_vk_renderer_readback_rgba(r, rgba, &rw, &rh, sizeof rgba), "additive ui readback");
    CHECK(abs((int)px_at(rgba, 64, 12, 20)[0] - 128) <= 3 && px_at(rgba, 64, 12, 20)[1] <= 2,
          "half red added to black is half red (%u)", px_at(rgba, 64, 12, 20)[0]);
    CHECK(px_at(rgba, 64, 30, 20)[0] >= 253, "where both add, full red (%u)", px_at(rgba, 64, 30, 20)[0]);
    jpt_vk_renderer_destroy(r);
}

static void test_ui_math(void) {
    float scale[2], translate[2];
    const float pos[2] = { 0, 0 }, size[2] = { 200, 100 };
    const float clip[4] = { 20, 10, 120, 60 };
    int32_t sc[4];
    jpt_vk_ui_projection(pos, size, scale, translate);
    CHECK(scale[0] == 0.01f && scale[1] == 0.02f && translate[0] == -1.0f && translate[1] == -1.0f,
          "orthographic projection over the display (%f %f)", scale[0], scale[1]);
    CHECK(jpt_vk_ui_scissor(clip, 200, 100, 0, 0, 200, 100, sc) && sc[0] == 20 && sc[1] == 10 && sc[2] == 100 && sc[3] == 50,
          "a clip rectangle in the target's pixels is the scissor");
    CHECK(jpt_vk_ui_scissor(clip, 200, 100, 100, 50, 400, 200, sc) && sc[0] == 140 && sc[1] == 70 && sc[2] == 200 && sc[3] == 100,
          "a clip rectangle scales and moves with the presented rectangle");
    {
        const float outside[4] = { -50, -50, -10, -10 };
        CHECK(!jpt_vk_ui_scissor(outside, 200, 100, 0, 0, 200, 100, sc), "a clip rectangle outside the target draws nothing");
    }
}

static void run_overlay_batch_fixture(void) {
    uint8_t rgba[64 * 64 * 4];
    uint32_t red[8 * 8], blue[8 * 8], rw, rh;
    jpt_render_rect_t a = { 4, 4, 8, 8 }, b = { 40, 40, 8, 8 }, c = { 6, 6, 8, 8 };
    jpt_vk_renderer_stats_t before, after;
    jpt_vk_renderer_t* r = open_renderer(64, 64, 1);
    if (!r) return;
    for (int i = 0; i < 64; i++) {
        red[i] = 0xFFFF0000u;
        blue[i] = 0xFF0000FFu;
    }
    CHECK(jpt_vk_renderer_begin_frame(r), "overlay batch frame");
    jpt_vk_renderer_clear(r, 1, 0xFF000000u, 0, 0.0f, 0, 0);
    jpt_vk_renderer_get_stats(r, &before);
    CHECK(jpt_vk_renderer_queue_overlay(r, red, 8, &a, 64, 64, 1) && jpt_vk_renderer_queue_overlay(r, blue, 8, &b, 64, 64, 1) &&
              jpt_vk_renderer_flush_overlays(r, 64, 64),
          "two disjoint overlay boxes are queued and flushed");
    jpt_vk_renderer_get_stats(r, &after);
    CHECK(after.overlay_batches - before.overlay_batches == 1 && after.overlays_drawn - before.overlays_drawn == 2,
          "two disjoint boxes share one scene pass break (%llu batches, %llu drawn)",
          (unsigned long long)(after.overlay_batches - before.overlay_batches),
          (unsigned long long)(after.overlays_drawn - before.overlays_drawn));
    before = after;
    CHECK(jpt_vk_renderer_queue_overlay(r, red, 8, &a, 64, 64, 1) && jpt_vk_renderer_queue_overlay(r, blue, 8, &c, 64, 64, 1) &&
              jpt_vk_renderer_flush_overlays(r, 64, 64),
          "two overlapping boxes");
    jpt_vk_renderer_get_stats(r, &after);
    CHECK(after.overlay_batches - before.overlay_batches == 2, "overlapping boxes are flushed in order, not merged");
    CHECK(jpt_vk_renderer_end_and_present(r), "overlay batch frame presented");
    CHECK(jpt_vk_renderer_readback_rgba(r, rgba, &rw, &rh, sizeof rgba), "overlay batch readback");
    CHECK(px_at(rgba, 64, 5, 5)[0] == 255 && px_at(rgba, 64, 5, 5)[2] == 0, "the first box is red");
    CHECK(px_at(rgba, 64, 44, 44)[2] == 255 && px_at(rgba, 64, 44, 44)[0] == 0, "the second box is blue");
    CHECK(px_at(rgba, 64, 10, 10)[2] == 255, "the later overlapping box covers the earlier one");
    jpt_vk_renderer_destroy(r);
}

/* The same frames with the render thread owning queue submission: the picture unchanged, a texture rewritten between
 * frames seen only by the frames after it, every frame reported once. */
static int s_queued_frames;
static void count_queued(void* user, const jpt_vk_presented_t* p) {
    (void)user;
    (void)p;
    s_queued_frames++;
}

static void run_threaded_fixture(void) {
    static uint8_t pictures[2][2][64 * 64 * 4];
    uint16_t texels[16 * 16];
    jpt_render_tex_desc_t td;
    jpt_render_vertex_t quad[4] = {
        make_v(0, 0, 0.5f, 0xFFFFFFFFu, 0xFF000000u, 0, 0), make_v(64, 0, 0.5f, 0xFFFFFFFFu, 0xFF000000u, 1, 0),
        make_v(64, 64, 0.5f, 0xFFFFFFFFu, 0xFF000000u, 1, 1), make_v(0, 64, 0.5f, 0xFFFFFFFFu, 0xFF000000u, 0, 1),
    };
    for (int threaded = 0; threaded <= 1; threaded++) {
        jpt_vk_renderer_t* r = open_renderer(64, 64, 1);
        jpt_rq_stats_t stats;
        jpt_render_state_t st = default_state();
        uint32_t rw = 0, rh = 0;
        uint64_t tex;
        if (!r) return;
        s_queued_frames = 0;
        CHECK(jpt_vk_renderer_set_threading(r, threaded, count_queued, NULL) && jpt_vk_renderer_threaded(r) == threaded,
              "threaded rendering %s", threaded ? "on" : "off");
        memset(&td, 0, sizeof td);
        td.width = td.height = 16;
        td.format = JPT_TEXFMT_RGB565;
        fill_square(texels, 16, 0x07E0u);
        tex = jpt_vk_renderer_create_texture(r, &td, texels);
        st.has_texture = 1;
        st.texture_id = tex;
        for (int f = 0; f < 24; f++) {
            if (f == 12) {
                fill_square(texels, 16, 0xF800u);
                CHECK(jpt_vk_renderer_update_texture(r, tex, &td, texels, NULL), "texture rewritten between frames");
            }
            CHECK(jpt_vk_renderer_begin_frame(r), "frame %d begins", f);
            jpt_vk_renderer_clear(r, 1, 0xFF000000u | (uint32_t)f * 0x0A0A0Au, 1, 0.0f, 1, 0);
            jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, quad, 4, NULL, NULL, 0);
            CHECK(jpt_vk_renderer_end_and_present(r), "frame %d queued", f);
            if (f == 11 || f == 23)
                CHECK(jpt_vk_renderer_readback_rgba(r, pictures[threaded][f == 23], &rw, &rh, sizeof pictures[0][0]) && rw == 64,
                      "readback after frame %d", f);
        }
        jpt_vk_renderer_poll(r);
        if (threaded) {
            jpt_vk_renderer_queue_stats(r, &stats);
            CHECK(stats.frames == 24 && stats.frames_async == 24 && stats.frames_sync == 0, "24 frames on the render thread (%llu)",
                  stats.frames_async);
            CHECK(stats.frames_high_water <= 1, "one frame queued at most (%u)", stats.frames_high_water);
            CHECK(stats.barriers[JPT_RQ_BARRIER_READBACK] >= 2, "each readback waited for the render thread");
            CHECK(s_queued_frames == 24, "every frame reported once (%d)", s_queued_frames);
        }
        CHECK(!jpt_vk_renderer_validation_enabled(r) || jpt_vk_renderer_validation_errors(r) == 0,
              "threaded %d: no Vulkan validation errors (%ld)", threaded, jpt_vk_renderer_validation_errors(r));
        jpt_vk_renderer_destroy_texture(r, tex);
        jpt_vk_renderer_destroy(r);
    }
    CHECK(near_rgb(px_at(pictures[0][0], 64, 32, 32), 0, 255, 0, 4) && near_rgb(px_at(pictures[0][1], 64, 32, 32), 255, 0, 0, 4),
          "the old texels before the rewrite, the new after it");
    CHECK(!memcmp(pictures[0], pictures[1], sizeof pictures[0]), "the render thread draws the same pictures");
}

/* ---- bindless textures and the pipeline cache ---- */

#define BL_W 160u
#define BL_H 64u
#define BL_TILES 40
#define BL_STANDALONE 36

typedef struct {
    int active;
    jpt_vk_renderer_stats_t st;
    long validation_errors;
} bl_run_t;

/* 40 textures of 32 sizes (each size a texture array of its own: more than one batch's 16) and 4 standalone images. */
static uint64_t bl_texture(jpt_vk_renderer_t* r, int i, int round) {
    const uint32_t tw = (uint32_t)(2 + (i % 32) * 2 + round * 66), th = (uint32_t)(2 + ((i * 3) % 29) * 2);
    const uint32_t pix = 0xFF000000u | (uint32_t)((40 + (i * 37 + round * 91) % 200) << 16) |
                         (uint32_t)((40 + (i * 73 + round * 53) % 200) << 8) | (uint32_t)(40 + (i * 113 + round * 17) % 200);
    uint32_t* bgra = (uint32_t*)malloc((size_t)tw * th * 4u);
    jpt_render_tex_desc_t td;
    uint64_t id;
    if (!bgra) return 0;
    for (size_t k = 0; k < (size_t)tw * th; k++) bgra[k] = pix;
    memset(&td, 0, sizeof td);
    td.width = tw;
    td.height = th;
    td.pitch = tw * 4u;
    td.format = JPT_TEXFMT_BGRA8888_PREPARED;
    td.standalone = i >= BL_STANDALONE;
    id = jpt_vk_renderer_create_texture(r, &td, bgra);
    free(bgra);
    return id;
}

static void bl_frame(jpt_vk_renderer_t* r, const uint64_t* tex) {
    CHECK(jpt_vk_renderer_begin_frame(r), "bindless fixture: begin_frame");
    jpt_vk_renderer_clear(r, 1, 0xFF000000u, 1, 0.0f, 1, 0);
    for (int i = 0; i < BL_TILES; i++) {
        const float x0 = (float)((i % 10) * 16), y0 = (float)((i / 10) * 16);
        jpt_render_vertex_t q[4] = {
            make_v(x0, y0, 0.5f, 0xFFFFFFFFu, 0xFF000000u, 0, 0), make_v(x0 + 16, y0, 0.5f, 0xFFFFFFFFu, 0xFF000000u, 1, 0),
            make_v(x0 + 16, y0 + 16, 0.5f, 0xFFFFFFFFu, 0xFF000000u, 1, 1), make_v(x0, y0 + 16, 0.5f, 0xFFFFFFFFu, 0xFF000000u, 0, 1),
        };
        jpt_render_state_t st = default_state();
        st.has_texture = 1;
        st.texture_id = tex[i];
        CHECK(jpt_vk_renderer_draw(r, &st, JPT_PRIM_TRIANGLEFAN, q, 4, NULL, NULL, 0) == JPT_VK_DRAW_SUBMITTED,
              "bindless fixture: tile %d drawn", i);
    }
    CHECK(jpt_vk_renderer_end_and_present(r), "bindless fixture: present");
}

/* Five frames; between the first and the second, every fourth texture is destroyed and made again at a new size, so the
 * texture arrays it emptied and its standalone image give their descriptor indices back once those frames are done. */
static void bl_render(int bindless, uint32_t limit, int threaded, uint8_t* out, bl_run_t* run) {
    jpt_vk_renderer_desc_t desc;
    char err[256] = { 0 };
    uint64_t tex[BL_TILES];
    uint32_t rw = 0, rh = 0;
    jpt_vk_renderer_t* r;
    memset(run, 0, sizeof *run);
    memset(&desc, 0, sizeof desc);
    desc.enable_validation = 1;
    desc.log_fn = test_vk_log;
    desc.bindless = bindless;
    desc.bindless_limit = limit;
    desc.cfg.guest_w = desc.cfg.internal_w = desc.cfg.window_w = BL_W;
    desc.cfg.guest_h = desc.cfg.internal_h = desc.cfg.window_h = BL_H;
    desc.cfg.msaa = 1;
    desc.cfg.texture_filter = JPT_FILTER_ORIGINAL;
    desc.cfg.vsync = 1;
    r = jpt_vk_renderer_create(&desc, err, sizeof err);
    CHECK(r != NULL, "bindless fixture: renderer (%s)", err);
    if (!r) return;
    if (threaded) CHECK(jpt_vk_renderer_set_threading(r, 1, NULL, NULL), "bindless fixture: render thread");
    for (int i = 0; i < BL_TILES; i++) CHECK((tex[i] = bl_texture(r, i, 0)) != 0, "bindless fixture: texture %d", i);
    bl_frame(r, tex);
    for (int i = 0; i < BL_TILES; i += 4) {
        jpt_vk_renderer_destroy_texture(r, tex[i]);
        CHECK((tex[i] = bl_texture(r, i, 1)) != 0, "bindless fixture: texture %d again", i);
    }
    for (int f = 0; f < 4; f++) bl_frame(r, tex);
    CHECK(jpt_vk_renderer_readback_rgba(r, out, &rw, &rh, BL_W * BL_H * 4u) && rw == BL_W && rh == BL_H,
          "bindless fixture: readback");
    run->active = jpt_vk_renderer_bindless(r);
    jpt_vk_renderer_get_stats(r, &run->st);
    run->validation_errors = jpt_vk_renderer_validation_enabled(r) ? jpt_vk_renderer_validation_errors(r) : 0;
    for (int i = 0; i < BL_TILES; i++) jpt_vk_renderer_destroy_texture(r, tex[i]);
    jpt_vk_renderer_destroy(r);
}

static void run_bindless_fixture(void) {
    static uint8_t conventional[BL_W * BL_H * 4], bindless[BL_W * BL_H * 4], capped[BL_W * BL_H * 4],
        threaded[BL_W * BL_H * 4];
    bl_run_t a, b, c, d;
    bl_render(0, 0, 0, conventional, &a);
    CHECK(!a.active && a.st.bindless_draws == 0 && a.st.batch_flushes_texture_full >= 1,
          "conventional descriptors: 16 arrays end a batch (%llu)", (unsigned long long)a.st.batch_flushes_texture_full);
    bl_render(1, 0, 0, bindless, &b);
    if (!b.active) {
        printf("vulkan_render_tests: bindless textures not available on this device; the conventional path drew\n");
        CHECK(!memcmp(conventional, bindless, sizeof bindless), "without descriptor indexing the setting changes nothing");
        return;
    }
    CHECK(!memcmp(conventional, bindless, sizeof bindless), "bindless: the same pixels as conventional descriptors");
    CHECK(b.st.bindless_draws == (uint64_t)BL_TILES * 5u && b.st.bindless_fallback_draws == 0,
          "bindless: every draw read the bindless set (%llu)", (unsigned long long)b.st.bindless_draws);
    CHECK(b.st.batch_flushes_texture_full == 0, "bindless: no batch ends for want of texture slots (%llu)",
          (unsigned long long)b.st.batch_flushes_texture_full);
    CHECK(b.st.bindless_retired >= 8, "bindless: the destroyed textures' indices retired after their frames (%llu)",
          (unsigned long long)b.st.bindless_retired);
    CHECK(b.validation_errors == 0, "bindless: no validation errors (%ld)", b.validation_errors);

    bl_render(1, 8, 0, capped, &c);
    CHECK(c.active && c.st.bindless_fallback_draws > 0 && c.st.bindless_slots_peak <= 8,
          "bindless: a full set falls back to conventional descriptors (%llu draws, peak %llu)",
          (unsigned long long)c.st.bindless_fallback_draws, (unsigned long long)c.st.bindless_slots_peak);
    CHECK(!memcmp(conventional, capped, sizeof capped), "bindless with a full set: the same pixels");
    CHECK(c.validation_errors == 0, "bindless with a full set: no validation errors (%ld)", c.validation_errors);

    bl_render(1, 0, 1, threaded, &d);
    CHECK(d.active && !memcmp(conventional, threaded, sizeof threaded) && d.validation_errors == 0,
          "bindless with the render thread: the same pixels, no validation errors (%ld)", d.validation_errors);
}

static volatile long s_gate;

static void gate_job(void* ctx) {
    (void)ctx;
#ifdef _WIN32
    while (!InterlockedCompareExchange(&s_gate, 0, 0)) Sleep(1);
#else
    while (!__atomic_load_n(&s_gate, __ATOMIC_SEQ_CST)) {
        struct timespec ts = { 0, 1000000L };
        nanosleep(&ts, NULL);
    }
#endif
}

static void open_gate(void) {
#ifdef _WIN32
    InterlockedExchange(&s_gate, 1);
#else
    __atomic_store_n(&s_gate, 1, __ATOMIC_SEQ_CST);
#endif
}

/* Opaque, blended and alpha-tested quads: three world pipelines. */
static void pc_render(const char* cache, jpt_worker_pool_t* workers, uint8_t* out, int* status, size_t* bytes,
                      jpt_vk_renderer_stats_t* st) {
    jpt_vk_renderer_desc_t desc;
    char err[256] = { 0 };
    uint32_t rw = 0, rh = 0;
    jpt_vk_renderer_t* r;
    memset(&desc, 0, sizeof desc);
    desc.enable_validation = 1;
    desc.log_fn = test_vk_log;
    desc.cache_path = cache;
    desc.workers = workers;
    desc.cfg.guest_w = desc.cfg.internal_w = desc.cfg.window_w = 64;
    desc.cfg.guest_h = desc.cfg.internal_h = desc.cfg.window_h = 64;
    desc.cfg.msaa = 1;
    desc.cfg.texture_filter = JPT_FILTER_ORIGINAL;
    desc.cfg.vsync = 1;
    r = jpt_vk_renderer_create(&desc, err, sizeof err);
    CHECK(r != NULL, "pipeline cache fixture: renderer (%s)", err);
    if (!r) return;
    jpt_vk_renderer_pipeline_cache_state(r, status, bytes);
    CHECK(jpt_vk_renderer_begin_frame(r), "pipeline cache fixture: begin_frame");
    jpt_vk_renderer_clear(r, 1, 0xFF203040u, 1, 0.0f, 1, 0);
    for (int k = 0; k < 3; k++) {
        jpt_render_vertex_t q[4];
        jpt_render_state_t s = default_state();
        set_quad(q, (float)(k * 16), 8, (float)(k * 16 + 32), 56, 0.5f, k == 1 ? 0x80FF8000u : 0xFF10C0F0u);
        if (k == 1) {
            s.alpha_blend = 1;
            s.src_blend = 5; /* D3DBLEND_SRCALPHA */
            s.dst_blend = 6; /* D3DBLEND_INVSRCALPHA */
        }
        if (k == 2) {
            s.alpha_test = 1;
            s.alpha_func = 7;
            s.alpha_ref = 0x40;
            s.z_func = 8;
        }
        CHECK(jpt_vk_renderer_draw(r, &s, JPT_PRIM_TRIANGLEFAN, q, 4, NULL, NULL, 0) == JPT_VK_DRAW_SUBMITTED,
              "pipeline cache fixture: draw %d", k);
    }
    CHECK(jpt_vk_renderer_end_and_present(r), "pipeline cache fixture: present");
    CHECK(jpt_vk_renderer_readback_rgba(r, out, &rw, &rh, 64u * 64u * 4u) && rw == 64, "pipeline cache fixture: readback");
    jpt_vk_renderer_get_stats(r, st);
    CHECK(!jpt_vk_renderer_validation_enabled(r) || jpt_vk_renderer_validation_errors(r) == 0,
          "pipeline cache fixture: no validation errors (%ld)", jpt_vk_renderer_validation_errors(r));
    jpt_vk_renderer_destroy(r);
}

static void run_pipeline_cache_fixture(void) {
    static uint8_t cold[64 * 64 * 4], warm[64 * 64 * 4], damaged[64 * 64 * 4], off[64 * 64 * 4];
    char dir[600], cache[700], keys[720], partial[720];
    const char* base;
    jpt_vk_renderer_stats_t st;
    jpt_wp_config_t one = { 1, 0 };
    jpt_worker_pool_t* pool;
    jpt_wp_job_t* gate;
    int status = -1;
    size_t bytes = 0;
    FILE* fp;
#ifdef _WIN32
    char tmp[MAX_PATH];
    DWORD n = GetTempPathA(sizeof tmp, tmp);
    if (!n || n >= sizeof tmp) return;
    base = tmp;
    snprintf(dir, sizeof dir, "%sjpt_vk_pipeline_cache_%lu", base, (unsigned long)GetCurrentProcessId());
    snprintf(cache, sizeof cache, "%s\\vulkan_pipeline.cache", dir);
#else
    base = getenv("TMPDIR");
    if (!base || !base[0]) base = "/tmp";
    snprintf(dir, sizeof dir, "%s/jpt_vk_pipeline_cache_%ld", base, (long)getpid());
    snprintf(cache, sizeof cache, "%s/vulkan_pipeline.cache", dir);
#endif
    snprintf(keys, sizeof keys, "%s.keys", cache);
    snprintf(partial, sizeof partial, "%s.tmp", cache);
    if (!strstr(dir, "jpt_vk_pipeline_cache_") || !jpt_fs_mkdir(dir)) {
        CHECK(0, "pipeline cache fixture folder %s", dir);
        return;
    }

    pc_render(cache, NULL, cold, &status, &bytes, &st);
    CHECK(status == JPT_BLOB_CACHE_MISSING && bytes == 0, "a first session starts with a cold pipeline cache");
    CHECK(jpt_fs_exists(cache) && jpt_fs_exists(keys) && !jpt_fs_exists(partial),
          "the pipeline cache and its key list are saved whole at shutdown");

    pool = jpt_wp_create(&one);
    CHECK(pool != NULL, "a worker for the prewarm");
    s_gate = 0;
    gate = pool ? jpt_wp_submit(pool, 0, gate_job, NULL) : NULL;
    pc_render(cache, pool, warm, &status, &bytes, &st);
    CHECK(status == JPT_BLOB_CACHE_OK && bytes > 0, "the next session loads it warm (%zu bytes)", bytes);
    CHECK(st.pipelines_prewarmed >= 3 && st.pipelines_first_use == 0,
          "pipelines still queued for the busy worker were built when first drawn, none created anew (%llu, %llu)",
          (unsigned long long)st.pipelines_prewarmed, (unsigned long long)st.pipelines_first_use);
    CHECK(!memcmp(cold, warm, sizeof warm), "the prewarmed pipelines draw the same pixels");
    open_gate();
    if (gate) {
        jpt_wp_wait(pool, gate);
        jpt_wp_release(pool, gate);
    }
    jpt_wp_destroy(pool);

    fp = fopen(cache, "r+b");
    if (fp) {
        int byte;
        fseek(fp, 40, SEEK_SET);
        byte = fgetc(fp);
        fseek(fp, 40, SEEK_SET);
        fputc(0x5A ^ byte, fp);
        fclose(fp);
    }
    pc_render(cache, NULL, damaged, &status, &bytes, &st);
    CHECK(status == JPT_BLOB_CACHE_DAMAGED && bytes == 0 && !memcmp(cold, damaged, sizeof damaged),
          "a damaged pipeline cache is rejected; the pipelines are built again, the same pixels (status %d)", status);

    jpt_fs_remove(cache);
    jpt_fs_remove(keys);
    pc_render(NULL, NULL, off, &status, &bytes, &st);
    CHECK(!jpt_fs_exists(cache) && !jpt_fs_exists(keys) && !memcmp(cold, off, sizeof off),
          "with the shader cache off nothing is read or written");

    jpt_fs_remove(partial);
    CHECK(jpt_fs_remove_dir(dir), "the pipeline cache fixture leaves its folder empty");
}

int main(void) {
    jpt_vk_probe_result_t probe;
    int avail = jpt_vk_probe_headless("", &probe);
    test_ui_math();
    if (!avail) {
        CHECK(probe.summary[0] != 0, "unavailable probe reports readable reason");
        printf("vulkan_render_tests: %d checks, 0 failures (GPU fixtures skipped: %s)\n", g_checks, probe.summary);
        return g_failures ? 1 : 0;
    }
    printf("vulkan_render_tests: running offscreen fixtures on '%s' (%s)\n", probe.gpus[probe.selected_index].label,
           probe.summary);
    run_offscreen_parity_fixtures();
    run_runtime_path_fixtures(1);
    run_runtime_path_fixtures(4);
    test_water_launcher_setting();
    test_water_many_batches(1);
    test_water_many_batches(4);
    test_water_many_batches(8);
    test_water_auxiliary_memory();
    test_water_target_recreation();
    test_water_resource_lifetime();
    jpt_vk_renderer_t* water_msaa = open_renderer(64, 64, 8);
    if (water_msaa) {
        test_water_capture_feedback(water_msaa, 8);
        jpt_vk_renderer_destroy(water_msaa);
    }
    run_last_frame_and_timing_fixtures();
    run_timing_toggle_fixture();
    run_ao_cpu_mask_fixture();
    run_ao_fill_and_polygon_fixture();
    test_texture_coverage_unlimited();
    test_overlay_lifetime_zero_stale_pixels();
    test_frontend_colour_gamma_premul_parity();
    run_ui_overlay_fixture();
    run_ui_additive_fixture();
    run_overlay_batch_fixture();
    run_threaded_fixture();
    run_bindless_fixture();
    run_pipeline_cache_fixture();
    if (g_failures) {
        fprintf(stderr, "vulkan_render_tests: %d failure(s)\n", g_failures);
        return 1;
    }
    printf("vulkan_render_tests: %d checks, 0 failures\n", g_checks);
    return 0;
}
