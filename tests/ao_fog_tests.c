/*
 * Ambient occlusion against the game's fog, through the real Direct3D 11 renderer on a WARP device: Direct3D 6 draws,
 * stencil marks, fog visibility, Intel ASSAO and the composition, from attach to the presented picture. The back buffer
 * is an offscreen texture: no window, no swapchain.
 */
#define COBJMACROS
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include <d3d11.h>

#include "ddraw/d3d11_render_thread.h"
#include "ddraw/d3d11_shaders.h"
#include "ddraw/d3d_legacy.h"
#include "ddraw/d3d_translate.h"
#include "ddraw/renderer_backend.h"
#include "ddraw/sky_draw.h"
#include "frame_metrics.h"
#include "guest_ui_model.h"
#include "jpt_blob_cache.h"
#include "jpt_config.h"
#include "jpt_fs.h"
#include "jpt_lit.h"
#include "jpt_level_session.h"
#include "jpt_texhw.h"
#include "resource_workers.h"
#include "texhw_fixture.h"

#define W 320
#define H 240
#define FVF (D3DT_FVF_XYZRHW | D3DT_FVF_DIFFUSE | D3DT_FVF_SPECULAR | (1u << D3DT_FVF_TEXCOUNT_SHIFT))
#define TAN_HALF 0.57735f
#define WALL_Z 6.0f
#define WALL_BOTTOM 172.0f
#define FLOOR_Z (1.5f / TAN_HALF)
#define FOG_COLOR 0xFFC8D2DCu
#define DARK 0xFF203018u
#define LEAF_TEXELS 16

extern int g_stub_frames_allowed;
extern guest_ui_t g_stub_ui;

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

/* ---- the presentation the renderer draws to ---- */

static struct {
    ID3D11Device* dev;
    ID3D11DeviceContext* ctx;
    unsigned generation;
    ID3D11Texture2D* back;
    ID3D11RenderTargetView* rtv;
    UINT w, h;
    unsigned long submits;
} P;

static void release_back(void) {
    if (P.rtv) ID3D11RenderTargetView_Release(P.rtv);
    if (P.back) ID3D11Texture2D_Release(P.back);
    P.rtv = NULL;
    P.back = NULL;
    P.w = P.h = 0;
}

static int make_device(void) {
    const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    P.generation++;
    return SUCCEEDED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, &level, 1, D3D11_SDK_VERSION, &P.dev, NULL, &P.ctx));
}

static void release_device(void) {
    release_back();
    if (P.ctx) ID3D11DeviceContext_Release(P.ctx);
    if (P.dev) ID3D11Device_Release(P.dev);
    P.ctx = NULL;
    P.dev = NULL;
}

int present_device(ID3D11Device** device, ID3D11DeviceContext** context) {
    *device = P.dev;
    *context = P.ctx;
    return P.dev != NULL;
}

unsigned present_device_generation(void) { return P.generation; }

ID3D11RenderTargetView* present_target(HWND window, UINT width, UINT height) {
    D3D11_TEXTURE2D_DESC d;
    (void)window;
    if (P.rtv && P.w == width && P.h == height) return P.rtv;
    release_back();
    memset(&d, 0, sizeof d);
    d.Width = width;
    d.Height = height;
    d.MipLevels = d.ArraySize = 1;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BindFlags = D3D11_BIND_RENDER_TARGET;
    if (FAILED(ID3D11Device_CreateTexture2D(P.dev, &d, NULL, &P.back)) ||
        FAILED(ID3D11Device_CreateRenderTargetView(P.dev, (ID3D11Resource*)P.back, NULL, &P.rtv)))
        return NULL;
    P.w = width;
    P.h = height;
    return P.rtv;
}

int present_submit(int vsync, unsigned generation) {
    (void)vsync;
    (void)generation;
    P.submits++;
    d3d11rt_present(NULL, 0, 0);
    return 1;
}

int present_take_text_layer(void** texture, int* lw, int* lh, int* l, int* t, int* r, int* b) {
    (void)texture; (void)lw; (void)lh; (void)l; (void)t; (void)r; (void)b;
    return 0;
}

void d3d11_present_set_vsync(int on) { (void)on; }
void d3d11_present_set_low_latency(int on) { (void)on; }
void d3d11_present_set_graphics_card(const char* name) { (void)name; }
int d3d11_present_adapter(dd_adapter_t* out) { (void)out; return 0; }
void d3d11_present_frame(HWND window, const BYTE* bits, LONG pitch, const RECT* source, const DDPIXELFORMAT* format,
                         const DDGAMMARAMP* gamma, int gamma_changed, int vsync, unsigned generation) {
    (void)window; (void)bits; (void)pitch; (void)source; (void)format; (void)gamma; (void)gamma_changed; (void)vsync;
    (void)generation;
}
void d3d11_present_release(void) {}
dd_surface_t* dd_surface_from(void* iface) { (void)iface; return NULL; }

/* ---- the game's side ---- */

typedef struct {
    float x, y, z, rhw;
    DWORD color, specular;
    float u, v;
} vertex_t;

static const jpt_win_backend_ops_t* ops = &jpt_d3d11_backend_ops;
static struct {
    dd_device_t dd;
    dd_surface_t front, target, zbuffer, leaf;
    d3d_device_t dev;
    uint16_t leaf_texels[LEAF_TEXELS * LEAF_TEXELS];
} G;

static void configure(unsigned box_w, unsigned box_h, unsigned msaa) {
    jpt_win_renderer_cfg_t cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.requested = JPT_RENDERER_D3D11;
    cfg.filter = D3DR_FILTER_POINT;
    cfg.box_w = box_w;
    cfg.box_h = box_h;
    cfg.msaa = msaa;
    ops->configure(&cfg);
}

static void gamma_ramp(double exponent) {
    for (int i = 0; i < 256; i++)
        G.dd.gamma.red[i] = G.dd.gamma.green[i] = G.dd.gamma.blue[i] = (WORD)(pow(i / 255.0, exponent) * 255.0 + 0.5) * 257;
}

/* Binary leaves in stripes (ARGB1555): opaque green, transparent gaps. */
static void make_leaf(void) {
    for (int y = 0; y < LEAF_TEXELS; y++)
        for (int x = 0; x < LEAF_TEXELS; x++)
            G.leaf_texels[y * LEAF_TEXELS + x] = ((x / 2 + y / 2) & 1) ? 0x8000u | (4 << 10) | (8 << 5) | 3 : 0u;
    G.leaf.width = G.leaf.height = LEAF_TEXELS;
    G.leaf.caps = DDSCAPS_TEXTURE;
    G.leaf.format.dwFlags = DDPF_RGB | DDPF_ALPHAPIXELS;
    G.leaf.format.dwRGBBitCount = 16;
    G.leaf.format.dwRBitMask = 0x7C00;
    G.leaf.format.dwGBitMask = 0x03E0;
    G.leaf.format.dwBBitMask = 0x001F;
    G.leaf.format.dwRGBAlphaBitMask = 0x8000;
    G.leaf.pitch = LEAF_TEXELS * 2;
    G.leaf.bits = (BYTE*)G.leaf_texels;
    G.leaf.device = &G.dd;
}

static void set(DWORD state, DWORD value) {
    if (G.dev.render[state] == value) return;
    if (d3dt_render_change_flushes(state, G.dev.render[state], value)) ops->state_will_change(&G.dev, D3DR_CHANGE_RENDER, state, value);
    else ops->state_kept_batch(&G.dev);
    G.dev.render[state] = value;
}

static void default_states(void) {
    G.dev.texture = NULL;
    set(D3DRENDERSTATE_ZENABLE, 1);
    set(D3DRENDERSTATE_ZWRITEENABLE, 1);
    set(D3DRENDERSTATE_ZFUNC, 7);
    set(D3DRENDERSTATE_CULLMODE, 1);
    set(D3DRENDERSTATE_FILLMODE, 3);
    set(D3DRENDERSTATE_SHADEMODE, 2);
    set(D3DRENDERSTATE_TEXTUREMAPBLEND, 2);
    set(D3DRENDERSTATE_SRCBLEND, 5);
    set(D3DRENDERSTATE_DESTBLEND, 6);
    set(D3DRENDERSTATE_ALPHABLENDENABLE, 0);
    set(D3DRENDERSTATE_ALPHATESTENABLE, 0);
    set(D3DRENDERSTATE_ALPHAFUNC, 5);
    set(D3DRENDERSTATE_ALPHAREF, 0x1000);
    set(D3DRENDERSTATE_FOGENABLE, 1);
    set(D3DRENDERSTATE_FOGCOLOR, FOG_COLOR);
    G.dev.stage[0][D3DTSS_MAGFILTER] = G.dev.stage[0][D3DTSS_MINFILTER] = 1;
    G.dev.stage[0][D3DTSS_ADDRESSU] = G.dev.stage[0][D3DTSS_ADDRESSV] = 1;
}

static int open_game(void) {
    memset(&G.dev, 0, sizeof G.dev);
    memset(&G.target, 0, sizeof G.target);
    G.target.device = G.front.device = &G.dd;
    G.target.width = G.front.width = W;
    G.target.height = G.front.height = H;
    G.target.pitch = W * 2;
    G.target.bits = (BYTE*)calloc(W * H, 2);
    G.target.lock_rect.right = W;
    G.target.lock_rect.bottom = H;
    G.target.format.dwFlags = DDPF_RGB;
    G.target.format.dwRGBBitCount = 16;
    G.target.format.dwRBitMask = 0xF800;
    G.target.format.dwGBitMask = 0x07E0;
    G.target.format.dwBBitMask = 0x001F;
    G.target.zbuffer = &G.zbuffer;
    G.target.next = &G.front;
    G.front.next = &G.target;
    G.dd.window = (HWND)(UINT_PTR)1;
    G.dev.dd = &G.dd;
    G.dev.target = &G.target;
    return SUCCEEDED(ops->attach(&G.dev));
}

static void close_game(void) {
    ops->detach(&G.dev);
    free(G.target.bits);
    G.target.bits = NULL;
}

/* A quad of depths z_top (its upper edge) to z_bottom metres, its vertices stored as the game stores them. */
static void quad(float x0, float y0, float x1, float y1, float z_top, float z_bottom, DWORD color, unsigned top, unsigned bottom) {
    static const WORD indices[6] = { 0, 1, 2, 0, 2, 3 };
    const float s0 = 0.1f / z_top, s1 = 0.1f / z_bottom;
    vertex_t v[4] = { { x0, y0, s0, s0, color, top << 24, 0, 0 },
                      { x1, y0, s0, s0, color, top << 24, 8, 0 },
                      { x1, y1, s1, s1, color, bottom << 24, 8, 8 },
                      { x0, y1, s1, s1, color, bottom << 24, 0, 8 } };
    ops->draw(&G.dev, D3DT_PT_TRIANGLELIST, FVF, v, 4, indices, 6);
}

static void room(DWORD color, unsigned visible) {
    quad(0, 0, W, WALL_BOTTOM, WALL_Z, WALL_Z, color, visible, visible);
    quad(0, WALL_BOTTOM, W, H, WALL_Z, FLOOR_Z, color, visible, visible);
}

typedef void (*scene_fn)(unsigned parameter);
static uint32_t* g_picture[2];
static size_t g_picture_pixels;

static void frame(scene_fn scene, unsigned parameter) {
    D3DRECT full = { 0, 0, W, H };
    G.dev.in_scene = 1;
    default_states();
    ops->begin_scene(&G.dev);
    ops->clear(&G.dev, 1, &full, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, FOG_COLOR, 0.0f);
    scene(parameter);
    ops->end_scene(&G.dev);
    G.dev.in_scene = 0;
    ops->flip(&G.front, 0);
}

static int read_back(int slot) {
    ID3D11Texture2D* staging = NULL;
    D3D11_TEXTURE2D_DESC d;
    D3D11_MAPPED_SUBRESOURCE m;
    if (!P.back) return 0;
    d3d11rt_acquire(JPT_RQ_BARRIER_READBACK);
    ID3D11Texture2D_GetDesc(P.back, &d);
    if (g_picture_pixels != (size_t)d.Width * d.Height) {
        g_picture_pixels = (size_t)d.Width * d.Height;
        for (int i = 0; i < 2; i++) g_picture[i] = (uint32_t*)realloc(g_picture[i], g_picture_pixels * 4);
    }
    d.Usage = D3D11_USAGE_STAGING;
    d.BindFlags = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(ID3D11Device_CreateTexture2D(P.dev, &d, NULL, &staging))) return 0;
    ID3D11DeviceContext_CopyResource(P.ctx, (ID3D11Resource*)staging, (ID3D11Resource*)P.back);
    if (SUCCEEDED(ID3D11DeviceContext_Map(P.ctx, (ID3D11Resource*)staging, 0, D3D11_MAP_READ, 0, &m))) {
        for (UINT y = 0; y < d.Height; y++)
            memcpy(g_picture[slot] + (size_t)y * d.Width, (const BYTE*)m.pData + (size_t)y * m.RowPitch, (size_t)d.Width * 4);
        ID3D11DeviceContext_Unmap(P.ctx, (ID3D11Resource*)staging, 0);
    }
    ID3D11Texture2D_Release(staging);
    return 1;
}

/* The scene's second frame at an AO level: a level only applies to a frame drawn wholly with it. */
static int render(int slot, int level, scene_fn scene, unsigned parameter) {
    ops->configure_ao(level);
    frame(scene, parameter);
    frame(scene, parameter);
    return read_back(slot);
}

static int channel(uint32_t p, int shift) { return (int)((p >> shift) & 0xFF); }

/* The largest difference between the two pictures inside a box given in the game's pixels. */
static int difference(int x0, int y0, int x1, int y1) {
    const int sx = (int)(P.w / W), sy = (int)(P.h / H);
    int worst = 0;
    for (int y = y0 * sy; y < y1 * sy; y++)
        for (int x = x0 * sx; x < x1 * sx; x++)
            for (int c = 0; c < 24; c += 8) {
                int d = abs(channel(g_picture[0][y * P.w + x], c) - channel(g_picture[1][y * P.w + x], c));
                if (d > worst) worst = d;
            }
    return worst;
}

static int darkening(void) { return difference(W / 3, (int)WALL_BOTTOM - 6, W * 2 / 3, (int)WALL_BOTTOM + 6); }
static int anywhere(void) { return difference(0, 0, W, H); }

static void pair(int level, scene_fn scene, unsigned parameter) {
    CHECK(render(0, JPT_AO_OFF, scene, parameter) && render(1, level, scene, parameter), "both frames were presented");
}

/* ---- scenes ---- */

static DWORD s_room_color = DARK;

static void scene_room(unsigned visible) { room(s_room_color, visible); }

static void scene_room_no_fog(unsigned visible) {
    set(D3DRENDERSTATE_FOGENABLE, 0);
    room(s_room_color, visible);
}

/* The room half near and clear, half behind the fog. */
static void scene_halves(unsigned unused) {
    (void)unused;
    quad(0, 0, W / 2, WALL_BOTTOM, WALL_Z, WALL_Z, DARK, 255, 255);
    quad(0, WALL_BOTTOM, W / 2, H, WALL_Z, FLOOR_Z, DARK, 255, 255);
    quad(W / 2, 0, W, WALL_BOTTOM, WALL_Z, WALL_Z, DARK, 0, 0);
    quad(W / 2, WALL_BOTTOM, W, H, WALL_Z, FLOOR_Z, DARK, 0, 0);
}

enum { LEAVES_VISIBLE = 0xFF, LEAVES_BLEND = 0x100, LEAVES_OVER_ROOM = 0x200 };

static void scene_leaves(unsigned parameter) {
    unsigned visible = parameter & LEAVES_VISIBLE;
    if (parameter & LEAVES_OVER_ROOM) room(DARK, visible);
    set(D3DRENDERSTATE_ALPHATESTENABLE, 1);
    set(D3DRENDERSTATE_ALPHABLENDENABLE, (parameter & LEAVES_BLEND) != 0);
    G.dev.texture = &G.leaf;
    quad(60, 40, 260, 200, 3.0f, 3.0f, 0xFFFFFFFFu, visible, visible);
    quad(80, 30, 240, 190, 2.7f, 3.3f, 0xFFFFFFFFu, visible, visible);
}

/* A depth-writing translucent pane (water, glass) in front of a room. */
static void scene_pane(unsigned visible) {
    room(DARK, visible);
    set(D3DRENDERSTATE_ALPHABLENDENABLE, 1);
    quad(40, 60, 280, WALL_BOTTOM, 5.8f, 5.8f, 0x80406080u, visible, visible);
    quad(40, WALL_BOTTOM, 280, 220, 5.8f, 3.0f, 0x80406080u, visible, visible);
}

/* The sky and other draws without depth writes over the whole room, opaque then translucent. */
static void scene_closed(unsigned blend) {
    room(DARK, 255);
    set(D3DRENDERSTATE_ZWRITEENABLE, 0);
    set(D3DRENDERSTATE_ZFUNC, 8);
    set(D3DRENDERSTATE_ALPHABLENDENABLE, blend != 0);
    quad(0, 0, W, H, 4.0f, 4.0f, blend ? 0x60FF8020u : 0xFF6080FFu, 200, 90);
}

/* Slanted posts of a fully fogged colour before a sky that is not the fog's colour: only their edges could show. */
static void scene_posts(unsigned visible) {
    static const WORD indices[6] = { 0, 1, 2, 0, 2, 3 };
    set(D3DRENDERSTATE_ZWRITEENABLE, 0);
    quad(0, 0, W, H, 900.0f, 900.0f, 0xFF3060A0u, 255, 255);
    set(D3DRENDERSTATE_ZWRITEENABLE, 1);
    for (int i = 0; i < 6; i++) {
        const float x = 20.0f + 48.0f * (float)i, s = 0.1f / (4.0f + 0.2f * (float)(i & 1));
        vertex_t v[4] = { { x, 10, s, s, DARK, visible << 24, 0, 0 }, { x + 22, 10, s, s, DARK, visible << 24, 0, 0 },
                          { x + 45, 230, s, s, DARK, visible << 24, 0, 0 }, { x + 23, 230, s, s, DARK, visible << 24, 0, 0 } };
        ops->draw(&G.dev, D3DT_PT_TRIANGLELIST, FVF, v, 4, indices, 6);
    }
}

static void scene_crossing_posts(unsigned visible) {
    scene_posts(visible);
    quad(0, 100, W, 140, 3.9f, 3.9f, DARK, visible, visible);
}

static void scene_clear_only(unsigned unused) { (void)unused; }

/* ---- tests ---- */

static void test_fog_levels(void) {
    for (int level = JPT_AO_LOW; level <= JPT_AO_ULTRA; level++) {
        int last = 256, full = 0;
        pair(level, scene_room_no_fog, 255);
        full = darkening();
        CHECK(full >= 4, "%s, fog off: the corner darkens (%d)", jpt_ao_names[level], full);
        for (int visible = 255; visible >= 0; visible -= 51) {
            int d;
            pair(level, scene_room, (unsigned)visible);
            d = darkening();
            CHECK(d <= last, "%s: darkening fades with the visibility (%d after %d at %d)", jpt_ao_names[level], d, last, visible);
            if (visible == 255) CHECK(d == full, "%s: unfogged geometry keeps its whole occlusion (%d, %d)", jpt_ao_names[level], d, full);
            if (visible == 0) CHECK(anywhere() == 0, "%s: full fog is left as it is (%d)", jpt_ao_names[level], anywhere());
            last = d;
        }
    }
}

/* The picture AO before the fog would give: the object's light occluded, the fog's light whole. */
static void test_fog_exact(void) {
    static double ao[W * H][3];
    static const DWORD colors[] = { DARK, 0xFFFFFFFFu, 0xFF806040u };
    for (int k = 0; k < 3; k++) {
        s_room_color = colors[k];
        pair(JPT_AO_HIGH, scene_room, 255);
        for (int i = 0; i < W * H; i++)
            for (int c = 0; c < 3; c++) {
                double off = channel(g_picture[0][i], c * 8);
                ao[i][c] = off > 0 ? channel(g_picture[1][i], c * 8) / off : 1.0;
            }
        for (unsigned visible = 32; visible <= 224; visible += 64) {
            double over = 0, under = 0;
            pair(JPT_AO_HIGH, scene_room, visible);
            for (int i = 0; i < W * H; i++)
                for (int c = 0; c < 3; c++) {
                    double object = channel(colors[k], c * 8) * visible / 255.0, v = visible / 255.0;
                    double off = channel(g_picture[0][i], c * 8), on = channel(g_picture[1][i], c * 8);
                    double exact = object * (1.0 - ao[i][c]), bounded = fmin(exact, off * v * (1.0 - ao[i][c]));
                    over = fmax(over, (off - on) - exact);
                    under = fmax(under, bounded - (off - on));
                }
            CHECK(over <= 4.0, "colour %06lX, visibility %u: the fog itself is never darkened (%.1f too dark)",
                  (unsigned long)(colors[k] & 0xFFFFFFu), visible, over);
            CHECK(under <= 4.0, "colour %06lX, visibility %u: the visible part keeps its occlusion (%.1f missing)",
                  (unsigned long)(colors[k] & 0xFFFFFFu), visible, under);
        }
    }
    s_room_color = DARK;
}

static void test_near_and_far(void) {
    pair(JPT_AO_MEDIUM, scene_halves, 0);
    CHECK(difference(40, (int)WALL_BOTTOM - 6, 120, (int)WALL_BOTTOM + 6) >= 4, "the near half keeps its occlusion");
    CHECK(difference(W / 2 + 1, 0, W, H) == 0, "the fogged half shows none: %d", difference(W / 2 + 1, 0, W, H));
}

static void test_vegetation(void) {
    for (unsigned blend = 0; blend <= LEAVES_BLEND; blend += LEAVES_BLEND)
        for (unsigned over = 0; over <= LEAVES_OVER_ROOM; over += LEAVES_OVER_ROOM) {
            const char* what = blend ? "blended leaves" : "alpha-tested leaves";
            int clear, half;
            pair(JPT_AO_MEDIUM, scene_leaves, 255 | blend | over);
            clear = difference(70, 50, 250, 180);
            CHECK(clear >= 3, "%s: occluded where they are visible (%d)", what, clear);
            pair(JPT_AO_MEDIUM, scene_leaves, 128 | blend | over);
            half = difference(70, 50, 250, 180);
            CHECK(half <= clear, "%s: less in fog (%d, %d)", what, half, clear);
            pair(JPT_AO_MEDIUM, scene_leaves, 0 | blend | over);
            CHECK(anywhere() == 0, "%s: none in full fog (%d)", what, anywhere());
        }
}

static void test_translucent(void) {
    int clear;
    pair(JPT_AO_HIGH, scene_pane, 255);
    clear = darkening();
    CHECK(clear >= 3, "a translucent pane that writes depth keeps its occlusion (%d)", clear);
    pair(JPT_AO_HIGH, scene_pane, 100);
    CHECK(darkening() < clear, "and less of it in fog (%d, %d)", darkening(), clear);
    pair(JPT_AO_HIGH, scene_pane, 0);
    CHECK(anywhere() == 0, "and none in full fog (%d)", anywhere());
}

/* A custom level's picture in place of a texture: told for the surface, gone when it is written, and kept to its format's alpha. */
static dd_surface_t s_crate;
static uint16_t s_crate_texels[16 * 16];

static void scene_crate(unsigned alpha) {
    set(D3DRENDERSTATE_ALPHATESTENABLE, alpha);
    set(D3DRENDERSTATE_ALPHAFUNC, 5);
    set(D3DRENDERSTATE_ALPHAREF, 0);
    G.dev.texture = &s_crate;
    quad(0, 0, W, H, WALL_Z, WALL_Z, 0xFFFFFFFFu, 255, 255);
}

static uint32_t centre(void) { return g_picture[0][(size_t)(P.h / 2) * P.w + P.w / 2] & 0xFFFFFFu; }
static int near_colour(uint32_t colour) {
    for (int c = 0; c < 24; c += 8)
        if (abs(channel(centre(), c) - channel(colour, c)) > 8) return 0;
    return 1;
}

/* Upright, so u goes right and v down; the light's direction differs from corner to corner. */
static jpt_lit_vertex_t s_lit[4];
static jpt_lit_draw_t s_lit_draw = { 0, 4, 0x00101820u, 0x00F0E0D0u, s_lit };
static int s_lit_on;

static void scene_lit(unsigned fog) {
    const float s = 0.1f / WALL_Z;
    const vertex_t v[4] = { { 0, 0, s, s, 0xFF808080u, fog << 24, 0, 0 }, { W, 0, s, s, 0xFF808080u, fog << 24, 8, 0 }, { W, H, s, s, 0xFF808080u, fog << 24, 8, 8 }, { 0, H, s, s, 0xFF808080u, fog << 24, 0, 8 } };
    set(D3DRENDERSTATE_ALPHATESTENABLE, 0);
    G.dev.texture = &s_crate;
    jpt_lit_set_draw(s_lit_on ? &s_lit_draw : NULL);
    ops->draw(&G.dev, D3DT_PT_TRIANGLEFAN, FVF, v, 4, NULL, 0);
    jpt_lit_set_draw(NULL);
}

static int lit_like(const float texture[4], const float normal[4], unsigned fog) {
    const uint32_t seen = centre();
    float want[3], dark[3], full[3];
    for (int k = 0; k < 3; k++) dark[k] = (float)channel(s_lit_draw.dark, 16 - 8 * k) / 255.0f, full[k] = (float)channel(s_lit_draw.full, 16 - 8 * k) / 255.0f;
    jpt_lit_pixel(&s_lit[0], dark, full, texture, normal, want);
    for (int k = 0; k < 3; k++) {
        const float at = want[k] < 1.0f ? want[k] : 1.0f, there = (float)fog / 255.0f;
        const float shown = at * 255.0f * there + (float)channel(FOG_COLOR, 16 - 8 * k) * (1.0f - there);
        if (fabsf(shown - (float)channel(seen, 16 - 8 * k)) > 4.0f) return 0;
    }
    return 1;
}

/* crate has the normal map (1, 0, 0) with half the highlight, large one straight out. */
static void test_lit(int crate, int large) {
    static const float k_lights[4][4] = { { 0, 0, 1, 0.7f }, { 0.8f, 0, 0.6f, 0.9f }, { -0.8f, 0, 0.6f, 0.9f }, { 0.6f, 0.8f, 0, 0.5f } };
    static const float k_materials[2][4] = { { 0.9f, 0, 0, 0.2f }, { 0.8f, 1.6f, 0.5f, 0.3f } };
    const float blue[4] = { 0, 0, 1, 1 }, green[4] = { 32 / 255.0f, 192 / 255.0f, 64 / 255.0f, 1 }, right[4] = { 1, 128 / 255.0f, 128 / 255.0f, 128 / 255.0f }, out[4] = { 128 / 255.0f, 128 / 255.0f, 1, 1 };
    s_lit_on = 1;
    for (int m = 0; m < 2; m++)
        for (int l = 0; l < 4; l++) {
            for (int i = 0; i < 4; i++) {
                memcpy(s_lit[i].light, k_lights[l], sizeof s_lit[i].light);
                memcpy(s_lit[i].material, k_materials[m], sizeof s_lit[i].material);
                s_lit[i].shade[0] = 0.7f, s_lit[i].shade[1] = 0.15f;
            }
            s_crate.override_id = crate, s_lit_draw.normal = jpt_texhw_normal(1);
            CHECK(render(0, JPT_AO_OFF, scene_lit, 255) && lit_like(blue, right, 255), "light %d, material %d: %06X", l, m, centre());
            s_crate.override_id = large, s_lit_draw.normal = jpt_texhw_normal(3);
            CHECK(render(0, JPT_AO_OFF, scene_lit, 100) && lit_like(green, out, 100), "in fog, light %d, material %d: %06X", l, m, centre());
            CHECK(render(0, JPT_AO_HIGH, scene_lit, 255) && lit_like(green, out, 255), "with Ambient Occlusion, light %d, material %d: %06X", l, m, centre());
        }
    s_lit_draw.normal = 0;
    CHECK(render(0, JPT_AO_OFF, scene_lit, 255) && near_colour(0x106020), "no normal map: the vertices' colours: %06X", centre());
    s_lit_draw.normal = jpt_texhw_normal(3), s_crate.override_id = 0;
    CHECK(render(0, JPT_AO_OFF, scene_lit, 255) && near_colour(0x800000), "the game's own texture: %06X", centre());
    s_lit_on = 0, s_crate.override_id = large;
    CHECK(render(0, JPT_AO_OFF, scene_lit, 255) && near_colour(0x106020), "lit by the engine: %06X", centre());
}

static void test_override(void) {
    static const char* const k_files[] = { "data/texhw/Map/w/crate.dds", "data/texhw/Map/leaf.tga", "data/texhw/Map/large.tga", "data/texhw/Map/w/crate.norm.tga", "data/texhw/Map/large.norm.tga" };
    static uint8_t file[4 * 512 * 512 + 64];
    char user[512], dir[600];
    const char* temp = getenv("TEMP");
    size_t size;
    int crate, leaf, large;
    snprintf(user, sizeof user, "%s/jpt_texhw_warp", temp ? temp : ".");
    snprintf(dir, sizeof dir, "%s/custom_levels/Tex", user);
    size = fx_dds_head(file, 8, 8, 0, "DXT1");
    for (int i = 0; i < 4; i++, size += 8) memset(file + size, 0, 8), fx_put(file + size, 0x001F, 2);
    CHECK(fx_file(dir, "texhw/Map/w/crate.dds", file, size), "a DXT1 picture");
    size = fx_tga(file, 32, 32, 0x2000FF00u);
    CHECK(fx_file(dir, "texhw/Map/leaf.tga", file, size), "a picture that is mostly clear");
    size = fx_tga(file, 512, 512, 0xFF20C040u);
    CHECK(fx_file(dir, "texhw/Map/large.tga", file, size), "a large picture");
    size = fx_tga(file, 16, 16, 0x80FF8080u);
    CHECK(fx_file(dir, "texhw/Map/w/crate.norm.tga", file, size), "a normal map");
    size = fx_tga(file, 512, 512, 0xFF8080FFu);
    CHECK(fx_file(dir, "texhw/Map/large.norm.tga", file, size), "a large one");
    CHECK(fx_activate(user, k_files, 5), "the package");
    jpt_texhw_name(1, "Map\\w\\crate.bmp");
    jpt_texhw_name(2, "Map\\w\\leaf.bmp");
    jpt_texhw_name(3, "Map\\w\\large.bmp");
    crate = jpt_texhw_find(1), leaf = jpt_texhw_find(2), large = jpt_texhw_find(3);
    CHECK(crate && leaf && large, "each has its override");
    jpt_texhw_frame();

    s_crate = G.leaf;
    s_crate.gpu_texture = NULL;
    s_crate.format.dwFlags = DDPF_RGB;
    s_crate.format.dwRBitMask = 0xF800;
    s_crate.format.dwGBitMask = 0x07E0;
    s_crate.format.dwBBitMask = 0x001F;
    s_crate.format.dwRGBAlphaBitMask = 0;
    s_crate.bits = (BYTE*)s_crate_texels;
    for (int i = 0; i < 16 * 16; i++) s_crate_texels[i] = 0xF800;
    CHECK(render(0, JPT_AO_OFF, scene_crate, 0) && near_colour(0xFF0000), "the game's own texture: %06X", centre());
    s_crate.override_id = crate;
    CHECK(render(0, JPT_AO_OFF, scene_crate, 0) && near_colour(0x0000FF), "the picture in its place: %06X", centre());
    s_crate.override_id = large;
    CHECK(render(0, JPT_AO_OFF, scene_crate, 0) && near_colour(0x20C040), "one larger than the shared arrays take: %06X", centre());
    s_crate.override_id = leaf;
    CHECK(render(0, JPT_AO_OFF, scene_crate, 1) && near_colour(0x00FF00), "alpha is nothing to an opaque texture: %06X", centre());
    test_lit(crate, large);
    ops->texture_loaded(&s_crate, &s_crate);
    s_crate.override_id = 0;
    CHECK(render(0, JPT_AO_OFF, scene_crate, 0) && near_colour(0xFF0000), "the game's own again: %06X", centre());

    s_crate.override_id = 0;
    ops->surface_freed(&s_crate);
    s_crate = G.leaf;
    s_crate.gpu_texture = NULL;
    s_crate.override_id = leaf;
    CHECK(render(0, JPT_AO_OFF, scene_crate, 1) && near_colour(FOG_COLOR & 0xFFFFFF), "below half, a cutout is not there: %06X", centre());
    s_crate.override_id = crate;
    CHECK(render(0, JPT_AO_OFF, scene_crate, 1) && near_colour(0x0000FF), "a picture without alpha is solid: %06X", centre());

    close_game();
    ops->device_lost();
    release_device();
    CHECK(make_device() && ops->startup() && open_game(), "another device");
    s_crate.gpu_texture = NULL;
    CHECK(render(0, JPT_AO_OFF, scene_crate, 1) && near_colour(0x0000FF), "the picture on the new device: %06X", centre());
    jpt_custom_level_deactivate();
    CHECK(render(0, JPT_AO_OFF, scene_crate, 0) && !near_colour(0x0000FF), "nothing of it after the session: %06X", centre());
    G.dev.texture = NULL;
    ops->surface_freed(&s_crate);
}

static void test_never_darkened(void) {
    pair(JPT_AO_ULTRA, scene_closed, 0);
    CHECK(anywhere() == 0, "the sky (no depth writes) is identical with AO on: %d", anywhere());
    pair(JPT_AO_ULTRA, scene_closed, 1);
    CHECK(anywhere() == 0, "a blended draw gives the same colours through the second source: %d", anywhere());
    pair(JPT_AO_ULTRA, scene_clear_only, 0);
    CHECK(anywhere() == 0, "a frame without 3D is untouched: %d", anywhere());
    g_stub_ui = GUEST_UI_MENU;
    pair(JPT_AO_ULTRA, scene_room, 255);
    CHECK(anywhere() == 0, "a menu's frame is untouched: %d", anywhere());
    g_stub_ui = GUEST_UI_GAMEPLAY;
}

static void test_off_and_toggles(void) {
    pair(JPT_AO_OFF, scene_room, 160);
    CHECK(anywhere() == 0, "Off is the same picture before and after");
    render(0, JPT_AO_OFF, scene_room, 160);
    render(1, JPT_AO_ULTRA, scene_room, 160);
    render(1, JPT_AO_OFF, scene_room, 160);
    CHECK(anywhere() == 0, "Off after Ultra is Off again: %d", anywhere());
    render(0, JPT_AO_HIGH, scene_room, 160);
    render(1, JPT_AO_HIGH, scene_room, 160);
    CHECK(anywhere() == 0, "the same frame twice is the same picture: %d", anywhere());
}

static void test_gamma(void) {
    gamma_ramp(0.6);
    pair(JPT_AO_MEDIUM, scene_room, 255);
    CHECK(darkening() >= 4, "with a gamma ramp the corner darkens");
    pair(JPT_AO_MEDIUM, scene_room, 0);
    CHECK(anywhere() == 0, "with a gamma ramp full fog is left as it is: %d", anywhere());
    gamma_ramp(1.0);
}

static void test_msaa(void) {
    for (unsigned samples = 1; samples <= 8; samples *= 2) {
        UINT quality = 0;
        int clear;
        if (samples > 1 &&
            (FAILED(ID3D11Device_CheckMultisampleQualityLevels(P.dev, DXGI_FORMAT_B8G8R8A8_UNORM, samples, &quality)) || !quality)) {
            printf("WARP has no %ux MSAA: skipped\n", samples);
            continue;
        }
        close_game();
        configure(W, H, samples);
        CHECK(open_game(), "%ux target", samples);
        pair(JPT_AO_MEDIUM, scene_room, 255);
        CHECK(darkening() >= 4, "%ux: the corner darkens", samples);
        pair(JPT_AO_MEDIUM, scene_room, 0);
        CHECK(anywhere() == 0, "%ux: full fog is left as it is (%d)", samples, anywhere());
        pair(JPT_AO_HIGH, scene_crossing_posts, 255);
        clear = anywhere();
        CHECK(clear >= 1, "%ux: crossing posts occlude each other (%d)", samples, clear);
        pair(JPT_AO_HIGH, scene_crossing_posts, 0);
        CHECK(anywhere() == 0, "%ux: no silhouette edge returns in full fog (%d)", samples, anywhere());
        pair(JPT_AO_HIGH, scene_leaves, 0 | LEAVES_BLEND | LEAVES_OVER_ROOM);
        CHECK(anywhere() == 0, "%ux: leaves stay in full fog (%d)", samples, anywhere());
    }
    close_game();
    configure(W, H, 1);
    CHECK(open_game(), "1x target again");
}

static void test_resize_and_device(void) {
    static const unsigned boxes[][2] = { { 640, 480 }, { 960, 720 }, { 320, 240 } };
    for (int i = 0; i < 3; i++) {
        close_game();
        configure(boxes[i][0], boxes[i][1], 1);
        CHECK(open_game(), "%ux%u target", boxes[i][0], boxes[i][1]);
        pair(JPT_AO_MEDIUM, scene_room, 255);
        CHECK(P.w == boxes[i][0] && darkening() >= 4, "%ux%u: the corner darkens", boxes[i][0], boxes[i][1]);
        pair(JPT_AO_MEDIUM, scene_room, 0);
        CHECK(anywhere() == 0, "%ux%u: full fog is left as it is", boxes[i][0], boxes[i][1]);
    }
    ops->device_lost();
    release_device();
    CHECK(make_device(), "a second device");
    CHECK(render(1, JPT_AO_MEDIUM, scene_room, 255), "frames on the new device");
    pair(JPT_AO_MEDIUM, scene_room, 255);
    CHECK(darkening() >= 4, "the corner darkens on the new device");
    pair(JPT_AO_MEDIUM, scene_leaves, 0 | LEAVES_BLEND);
    CHECK(anywhere() == 0, "full fog is left as it is on the new device");
}

/* The layers of a custom sky, as sky_draw.c gives them to the renderer. */
HRESULT d3dr_draw(d3d_device_t* dev, int type, DWORD fvf, const void* vertices, DWORD count, const WORD* indices, DWORD index_count) {
    return ops->draw(dev, type, fvf, vertices, count, indices, index_count);
}
void d3dr_state_will_change(d3d_device_t* dev, int change, DWORD state, DWORD value) { ops->state_will_change(dev, change, state, value); }
void d3dr_surface_freed(dd_surface_t* s) { ops->surface_freed(s); }
int sky_layers_rect(const void* vertices, unsigned count, float rect[4]) {
    (void)vertices;
    rect[0] = rect[1] = 0.0f, rect[2] = W, rect[3] = H;
    return count == 4;
}

static void* g_sky_gpu;

static void sky_quad(sky_emit_fn emit, void* user, jpt_sky_blend_t blend, int fog, const jpt_picture_t* picture, float x0, float x1, uint32_t diffuse, uint32_t clear) {
    const int twice = blend == JPT_SKY_ALPHA_2X;
    const jpt_sky_pass_t pass = { twice ? JPT_SKY_ALPHA : blend, fog, 0, 0, twice };
    const float x[6] = { x0, x1, x1, x0, x1, x0 }, y[6] = { 0, 0, H, 0, H, H };
    jpt_sky_screen_vertex_t v[6];
    sky_draw_t draw;
    for (int i = 0; i < 6; i++) {
        const jpt_sky_screen_vertex_t at = { x[i], y[i], 0.5f, 0.001f, diffuse, clear << 24, 0.5f, 0.5f };
        v[i] = at;
    }
    draw.pass = &pass;
    draw.picture = picture;
    draw.gpu = &g_sky_gpu;
    draw.vertices = v;
    draw.count = 6;
    emit(user, &draw);
}

void sky_layers_emit(const float rect[4], sky_emit_fn emit, void* user) {
    static uint8_t texels[4] = { 0, 128, 0, 128 }; /* half green, half there */
    const jpt_picture_t picture = { 1, 1, 1, 1, texels, sizeof texels };
    (void)rect;
    sky_quad(emit, user, JPT_SKY_OPAQUE, 0, NULL, 0, W, 0xFF404040u, 255);
    sky_quad(emit, user, JPT_SKY_ALPHA, 0, &picture, 0, W / 8, 0xFFFFFFFFu, 255);
    sky_quad(emit, user, JPT_SKY_ALPHA_2X, 0, &picture, W / 8, W / 4, 0xFFFFC0FFu, 255);
    sky_quad(emit, user, JPT_SKY_BURN, 0, &picture, W / 4, W / 2, 0xFFFFFFFFu, 255);
    sky_quad(emit, user, JPT_SKY_OPAQUE, 1, NULL, W / 2, W * 3 / 4, 0xFFFFFFFFu, 0);
}

static int s_sky_kept;

static void scene_sky(unsigned vertices) {
    DWORD render[D3D_RENDER_STATES];
    G.dev.texture = &G.leaf;
    memcpy(render, G.dev.render, sizeof render);
    sky_draw_layers(&G.dev, NULL, vertices);
    s_sky_kept = !memcmp(render, G.dev.render, sizeof render) && G.dev.texture == &G.leaf && G.dev.stage[0][D3DTSS_ADDRESSU] == 1 && G.dev.stage[0][D3DTSS_ADDRESSV] == 1;
}

static uint32_t sky_pixel(int eighth) { return g_picture[0][(size_t)(P.h / 2) * P.w + (size_t)P.w * (unsigned)(2 * eighth + 1) / 16u]; }

static int like(uint32_t pixel, int r, int g, int b) { return abs(channel(pixel, 16) - r) <= 9 && abs(channel(pixel, 8) - g) <= 9 && abs(channel(pixel, 0) - b) <= 9; }

static void test_sky_layers(void) {
    const int f[3] = { (FOG_COLOR >> 16) & 255, (FOG_COLOR >> 8) & 255, FOG_COLOR & 255 };
    CHECK(render(0, JPT_AO_OFF, scene_sky, 4) && s_sky_kept, "the sky's layers leave the device as it was");
    CHECK(like(sky_pixel(0), 0x20, 0x60, 0x20), "alpha: %06X", sky_pixel(0) & 0xFFFFFF);
    CHECK(like(sky_pixel(1), 0x20, 0x80, 0x20), "twice the colour: %06X", sky_pixel(1) & 0xFFFFFF);
    CHECK(like(sky_pixel(3), 0x40, 0x80, 0x40), "burn: %06X", sky_pixel(3) & 0xFFFFFF);
    CHECK(like(sky_pixel(5), f[0], f[1], f[2]), "fog: %06X", sky_pixel(5) & 0xFFFFFF);
    CHECK(like(sky_pixel(7), 0x40, 0x40, 0x40), "opaque: %06X", sky_pixel(7) & 0xFFFFFF);
    CHECK(render(0, JPT_AO_HIGH, scene_sky, 4) && like(sky_pixel(0), 0x20, 0x60, 0x20) && like(sky_pixel(7), 0x40, 0x40, 0x40), "the same with Ambient Occlusion");
    CHECK(render(0, JPT_AO_OFF, scene_sky, 3) && like(sky_pixel(7), f[0], f[1], f[2]), "nothing without the view's corners");
    CHECK(g_sky_gpu != NULL, "the layer's texture is kept");
    sky_draw_free(g_sky_gpu);
    g_sky_gpu = NULL;
    CHECK(render(0, JPT_AO_OFF, scene_sky, 4) && like(sky_pixel(0), 0x20, 0x60, 0x20), "and made again");
    sky_draw_free(g_sky_gpu);
    g_sky_gpu = NULL;
}

static unsigned long long elapsed_samples(void) {
    fm_summary_t s;
    fm_summary(FM_SCOPE_SESSION, &s);
    return s.gpu_elapsed_samples;
}

/* frames until a timestamp result has been collected; Flush stands in for the Present the stubs do not make */
static unsigned long long timed_frames(int frames) {
    for (int i = 0; i < frames; i++) {
        frame(scene_room, 255);
        d3d11rt_acquire(JPT_RQ_BARRIER_QUERY);
        ID3D11DeviceContext_Flush(P.ctx);
        Sleep(2);
    }
    return elapsed_samples();
}

/* GPU elapsed time is collected only while the overlay or --perf-log wants it, from results that are already there. */
static void test_gpu_timing(void) {
    unsigned long long settled;
    ops->configure_ao(JPT_AO_OFF);
    fm_reset();
    fm_set_detail(0);
    CHECK(timed_frames(8) == 0, "detail off: no timestamp queries, no GPU samples");
    fm_set_detail(1);
    CHECK(timed_frames(40) > 0, "detail on: GPU elapsed samples arrive (%llu)", elapsed_samples());
    CHECK(fm_detail() && elapsed_samples() <= 40, "at most one sample per frame");
    fm_set_detail(0);
    settled = timed_frames(8);
    CHECK(timed_frames(8) == settled, "detail off again: the frames in flight are collected, then nothing more");
    fm_set_detail(1);
    timed_frames(2);
    ops->device_lost();
    release_device();
    CHECK(make_device(), "a device after a loss with a timed frame open");
    settled = elapsed_samples();
    CHECK(timed_frames(40) > settled, "timestamps resume on the new device (%llu)", elapsed_samples());
    fm_set_detail(0);
    ops->configure_ao(JPT_AO_MEDIUM);
}

/* ---- threaded rendering: the same pictures through a deferred context and the render thread ---- */

static void use_threading(int on, unsigned frames) {
    jpt_win_renderer_cfg_t cfg;
    close_game();
    memset(&cfg, 0, sizeof cfg);
    cfg.requested = JPT_RENDERER_D3D11;
    cfg.filter = D3DR_FILTER_POINT;
    cfg.box_w = W;
    cfg.box_h = H;
    cfg.msaa = 1;
    cfg.threaded = on;
    cfg.frame_queue = frames;
    ops->configure(&cfg);
    ops->device_lost();
    release_device();
    CHECK(make_device() && open_game(), "a device with threaded rendering %s", on ? "on" : "off");
}

static dd_surface_t s_paint;
static uint16_t s_paint_texels[16 * 16];

static void paint(uint16_t colour) {
    ops->surface_cpu_access(&s_paint, 1, CPU_ACCESS_LOCK);
    for (int i = 0; i < 16 * 16; i++) s_paint_texels[i] = colour;
    ops->surface_cpu_written(&s_paint, NULL);
}

/* A texture rewritten between two draws of one frame: the first draw keeps the texels it was recorded with. */
static void scene_repainted(unsigned unused) {
    (void)unused;
    set(D3DRENDERSTATE_FOGENABLE, 0);
    G.dev.texture = &s_paint;
    paint(0xF800);
    quad(0, 0, W / 2, H, WALL_Z, WALL_Z, 0xFFFFFFFFu, 255, 255);
    paint(0x001F);
    quad(W / 2, 0, W, H, WALL_Z, WALL_Z, 0xFFFFFFFFu, 255, 255);
}

static uint16_t s_read[W * H];

/* The game reads its target in the middle of a frame (GetDC), then draws on over it. */
static void scene_read_midway(unsigned visible) {
    room(DARK, visible);
    ops->surface_cpu_access(&G.target, 0, CPU_ACCESS_GETDC);
    memcpy(s_read, G.target.bits, sizeof s_read);
    set(D3DRENDERSTATE_ALPHABLENDENABLE, 1);
    quad(40, 60, 280, WALL_BOTTOM, 5.8f, 5.8f, 0x80406080u, visible, visible);
}

#define THREAD_SCENES 6
static const struct {
    scene_fn scene;
    unsigned parameter;
    int level;
} k_thread_scenes[THREAD_SCENES] = {
    { scene_room, 255, JPT_AO_OFF },          { scene_halves, 0, JPT_AO_MEDIUM },
    { scene_leaves, 255 | LEAVES_BLEND | LEAVES_OVER_ROOM, JPT_AO_HIGH },
    { scene_pane, 180, JPT_AO_OFF },          { scene_repainted, 0, JPT_AO_OFF },
    { scene_read_midway, 200, JPT_AO_OFF },
};

static uint32_t pixel_at(int x, int y) { return g_picture[0][(size_t)y * P.w + (size_t)x] & 0xFFFFFFu; }

static void test_threaded_rendering(void) {
    static uint32_t expected[THREAD_SCENES][W * H];
    static uint16_t expected_read[W * H];
    jpt_rq_stats_t stats;
    unsigned long long before;
    s_paint = G.leaf;
    s_paint.gpu_texture = NULL;
    s_paint.override_id = 0;
    s_paint.format.dwFlags = DDPF_RGB;
    s_paint.format.dwRBitMask = 0xF800;
    s_paint.format.dwGBitMask = 0x07E0;
    s_paint.format.dwBBitMask = 0x001F;
    s_paint.format.dwRGBAlphaBitMask = 0;
    s_paint.bits = (BYTE*)s_paint_texels;

    use_threading(0, 1);
    CHECK(!d3d11rt_active(), "off: every command goes to the immediate context");
    for (int i = 0; i < THREAD_SCENES; i++) {
        CHECK(render(0, k_thread_scenes[i].level, k_thread_scenes[i].scene, k_thread_scenes[i].parameter) &&
                  g_picture_pixels == (size_t)W * H,
              "scene %d on the guest thread", i);
        memcpy(expected[i], g_picture[0], sizeof expected[i]);
        if (k_thread_scenes[i].scene == scene_repainted)
            CHECK((pixel_at(W / 4, H / 2) & 0xFF0000u) > 0xC00000u && (pixel_at(W * 3 / 4, H / 2) & 0x0000FFu) > 0xC0u,
                  "rewritten texture: red before, blue after (%06X, %06X)", pixel_at(W / 4, H / 2), pixel_at(W * 3 / 4, H / 2));
    }
    memcpy(expected_read, s_read, sizeof expected_read);

    for (unsigned frames = 1; frames <= 2; frames++) {
        use_threading(1, frames);
        CHECK(d3d11rt_active() && d3d11rt_threaded(), "queue %u: commands recorded for a running render thread", frames);
        for (int i = 0; i < THREAD_SCENES; i++) {
            memset(s_read, 0, sizeof s_read);
            CHECK(render(0, k_thread_scenes[i].level, k_thread_scenes[i].scene, k_thread_scenes[i].parameter), "scene %d", i);
            CHECK(g_picture_pixels == (size_t)W * H && !memcmp(g_picture[0], expected[i], sizeof expected[i]),
                  "queue %u, scene %d: the picture the guest thread drew, pixel for pixel", frames, i);
        }
        CHECK(!memcmp(s_read, expected_read, sizeof s_read), "queue %u: a read in the middle of a frame sees every draw before it", frames);
        d3d11rt_get_stats(&stats);
        CHECK(stats.frames_async >= 2u * THREAD_SCENES && stats.frames_sync == 0,
              "queue %u: the frames ran on the render thread (%llu)", frames, stats.frames_async);
        CHECK(stats.barriers[JPT_RQ_BARRIER_READBACK] > 0, "queue %u: reads waited for the render thread", frames);
        CHECK(stats.frames_high_water >= 1 && stats.frames_high_water <= frames,
              "queue %u: never more frames queued than asked (%u)", frames, stats.frames_high_water);
    }

    fm_reset();
    fm_set_detail(1);
    before = elapsed_samples();
    CHECK(timed_frames(40) > before, "GPU elapsed samples arrive from the render thread (%llu)", elapsed_samples());
    fm_set_detail(0);

    ops->device_lost();
    CHECK(!d3d11rt_active(), "a device loss stops the render thread");
    release_device();
    CHECK(make_device(), "a new device");
    CHECK(render(0, k_thread_scenes[0].level, k_thread_scenes[0].scene, k_thread_scenes[0].parameter) && d3d11rt_threaded() &&
              !memcmp(g_picture[0], expected[0], sizeof expected[0]),
          "the render thread starts again on the new device and draws the same picture");

    G.dev.texture = NULL;
    ops->surface_freed(&s_paint);
    use_threading(0, 1);
}

#define ASYNC_TEXELS 64

static dd_surface_t s_async;
static uint16_t s_async_texels[ASYNC_TEXELS * ASYNC_TEXELS];

static void use_filter(int filter) {
    jpt_win_renderer_cfg_t cfg;
    close_game();
    memset(&cfg, 0, sizeof cfg);
    cfg.requested = JPT_RENDERER_D3D11;
    cfg.filter = filter;
    cfg.box_w = W;
    cfg.box_h = H;
    cfg.msaa = 1;
    ops->configure(&cfg);
    ops->device_lost();
    release_device();
    CHECK(make_device() && open_game(), "a device with texture filter %d", filter);
}

/* ARGB1555 with transparent cells, different in each round: mipmaps of binary alpha and colour. */
static void write_async_texture(unsigned round) {
    ops->surface_cpu_access(&s_async, 1, CPU_ACCESS_LOCK);
    for (int y = 0; y < ASYNC_TEXELS; y++)
        for (int x = 0; x < ASYNC_TEXELS; x++)
            s_async_texels[y * ASYNC_TEXELS + x] =
                (uint16_t)((((x / (3 + round)) + y / 5) & 1) ? 0x8000u | ((x + round * 7) & 31) << 10 | (y & 31) << 5 |
                                                                ((x * y + round) & 31)
                                                          : 0u);
    ops->surface_cpu_written(&s_async, NULL);
}

static void scene_async(unsigned unused) {
    (void)unused;
    set(D3DRENDERSTATE_FOGENABLE, 0);
    set(D3DRENDERSTATE_ALPHATESTENABLE, 1);
    G.dev.texture = &s_async;
    quad(0, 0, W, H, WALL_Z, FLOOR_Z, 0xFFFFFFFFu, 255, 255);
}

/* Textures are prepared at upload on the game thread whether or not the worker pool runs (it serves shader
 * compilation only): the same pixels, and no texture job reaches the pool, for a texture written twice between draws
 * too. */
static void test_textures_beside_workers(void) {
    static uint32_t on_guest[3][W * H * 16];
    jpt_wp_stats_t ws;
    size_t pixels = 0;
    s_async = G.leaf;
    s_async.gpu_texture = NULL;
    s_async.override_id = 0;
    s_async.width = s_async.height = ASYNC_TEXELS;
    s_async.pitch = ASYNC_TEXELS * 2;
    s_async.bits = (BYTE*)s_async_texels;
    use_filter(D3DR_FILTER_TRILINEAR);
    for (unsigned round = 0; round < 3; round++) {
        write_async_texture(round);
        CHECK(render(0, JPT_AO_OFF, scene_async, 0), "on the game thread: round %u", round);
        pixels = g_picture_pixels < W * H * 16 ? g_picture_pixels : W * H * 16;
        memcpy(on_guest[round], g_picture[0], pixels * 4);
    }
    ops->surface_freed(&s_async);
    s_async.gpu_texture = NULL;

    CHECK(rw_start(2), "resource workers");
    for (unsigned round = 0; round < 3; round++) {
        if (round == 2) write_async_texture(0);
        write_async_texture(round);
        CHECK(render(0, JPT_AO_OFF, scene_async, 0), "with the worker pool running: round %u", round);
        CHECK(!memcmp(on_guest[round], g_picture[0], pixels * 4), "round %u: the same pixels", round);
    }
    jpt_wp_get_stats(rw_pool(), &ws);
    CHECK(ws.submitted == 0, "no texture job reached the worker pool (%llu submitted)", ws.submitted);
    ops->surface_freed(&s_async);
    s_async.gpu_texture = NULL;
    rw_stop();
    use_filter(D3DR_FILTER_POINT);
}

/* ---- level transitions: world ownership of the texture cache ---- */

static dd_surface_t s_world;
static uint16_t s_world_texels[16 * 16];

static uint32_t texel_bgra(uint16_t c) {
    const unsigned r = (((c >> 11) & 31) << 3) | ((c >> 11) & 3);
    const unsigned g = (((c >> 5) & 63) << 2) | (((c >> 5) & 63) >> 4);
    const unsigned b = ((c & 31) << 3) | ((c & 31) >> 2);
    return r << 16 | g << 8 | b;
}

static void world_make(uint16_t colour) {
    memset(&s_world, 0, sizeof s_world);
    for (int i = 0; i < 16 * 16; i++) s_world_texels[i] = colour;
    s_world.width = s_world.height = 16;
    s_world.caps = DDSCAPS_TEXTURE;
    s_world.format.dwFlags = DDPF_RGB;
    s_world.format.dwRGBBitCount = 16;
    s_world.format.dwRBitMask = 0xF800;
    s_world.format.dwGBitMask = 0x07E0;
    s_world.format.dwBBitMask = 0x001F;
    s_world.pitch = 16 * 2;
    s_world.bits = (BYTE*)s_world_texels;
    s_world.device = &G.dd;
}

static void scene_world(unsigned unused) {
    (void)unused;
    set(D3DRENDERSTATE_FOGENABLE, 0);
    set(D3DRENDERSTATE_ALPHATESTENABLE, 0);
    set(D3DRENDERSTATE_ALPHABLENDENABLE, 0);
    G.dev.texture = &s_world;
    quad(0, 0, W, H, 4.0f, 4.0f, 0xFFFFFFFFu, 0, 0);
    G.dev.texture = NULL;
}

static int world_draw(uint16_t colour) {
    if (!render(0, JPT_AO_OFF, scene_world, 0)) return 0;
    return near_colour(texel_bgra(colour));
}

static void world_session_start(void) {
    jpt_session_info_t info;
    memset(&info, 0, sizeof info);
    info.kind = JPT_SESSION_CAMPAIGN;
    info.build = "en-116";
    info.renderer = "d3d11";
    jpt_session_begin(&info);
}

static unsigned world_level(const char* scene) {
    jpt_session_level_begin(jpt_session_reason(0, 0), scene, JPT_SOURCE_RETAIL);
    jpt_session_level_end(1, 0);
    if (ops->level_loaded) ops->level_loaded(jpt_session_world_generation());
    return jpt_session_world_generation();
}

static unsigned world_saved_level(const char* scene) {
    jpt_session_level_begin(JPT_REASON_LOAD_SAVE, scene, JPT_SOURCE_RETAIL);
    jpt_session_level_end(1, 0);
    if (ops->level_loaded) ops->level_loaded(jpt_session_world_generation());
    return jpt_session_world_generation();
}

static void test_level_transitions(void) {
    unsigned parked, reused, rejected_world, rejected_device;
    unsigned world, reused_before, rejected_before;
    static const uint16_t be = 0x7C00u, it = 0x03E0u, third = 0x001Fu;

    world_session_start();
    world = world_level("be.scn");
    CHECK(world == 1, "the first level opens world 1");
    world_make(be);
    CHECK(world_draw(be), "BE's texture draws (%06X)", texel_bgra(be));

    /* BE -> IT: the texture parked by the old world must not be adopted by the new one. */
    ops->surface_freed(&s_world);
    d3d11_be_test_texture_cache(&parked, &reused, &rejected_world, &rejected_device);
    CHECK(parked >= 1, "BE's texture was parked (%u)", parked);
    CHECK(world_saved_level("it.scn") == world + 1, "Quick Load opens a new world");
    d3d11_be_test_texture_cache(&parked, &reused, &rejected_world, &rejected_device);
    world = jpt_session_world_generation();
    CHECK(rejected_world >= 1, "BE's cached texture was rejected for IT (%u)", rejected_world);
    world_make(it);
    CHECK(world_draw(it), "IT's texture draws (%06X)", texel_bgra(it));

    /* IT -> BE through Level Select. */
    ops->surface_freed(&s_world);
    CHECK(world_level("be.scn") == world + 1, "Level Select opens another world");
    world = jpt_session_world_generation();
    world_make(be);
    CHECK(world_draw(be), "BE's texture draws again (%06X)", texel_bgra(be));

    /* Reloading the same level keeps the world: the cached texture is still valid and reused. */
    ops->surface_freed(&s_world);
    d3d11_be_test_texture_cache(&parked, &reused_before, NULL, NULL);
    CHECK(jpt_session_restart_begin("be.scn", JPT_SOURCE_RETAIL) == JPT_RESTART_SCENE_RELOAD,
          "the campaign's restart reloads the scene");
    jpt_session_level_begin(JPT_REASON_RESTART, "be.scn", JPT_SOURCE_RETAIL);
    jpt_session_level_end(1, 0);
    jpt_session_restart_end(1);
    if (ops->level_loaded) ops->level_loaded(jpt_session_world_generation());
    CHECK(jpt_session_world_generation() == world, "a scene reload keeps the world");
    CHECK(world_draw(be), "the reloaded level draws its texture (%06X)", texel_bgra(be));
    d3d11_be_test_texture_cache(&parked, &reused, NULL, NULL);
    CHECK(reused > reused_before, "a cached texture is reused inside one world (%u -> %u)", reused_before, reused);

    /* Device recreation: the cached texture belongs to the old device and must be rejected. */
    ops->surface_freed(&s_world);
    d3d11_be_test_texture_cache(&parked, NULL, NULL, &rejected_before);
    ops->device_lost();
    release_device();
    CHECK(make_device(), "a rebuilt Direct3D 11 device");
    d3d11_be_test_texture_cache(&parked, NULL, NULL, &rejected_device);
    CHECK(rejected_device > rejected_before, "the old device's cached textures were rejected (%u -> %u)",
          rejected_before, rejected_device);
    CHECK(world_draw(be), "the picture survives device recreation (%06X)", texel_bgra(be));

    /* Focus loss while the level loads: the game drops and rebuilds its own device around the same world. */
    ops->surface_freed(&s_world);
    world = world_level("it.scn");
    close_game();
    CHECK(open_game(), "a game device rebuilt during the load");
    world_make(it);
    CHECK(world_draw(it), "the picture survives the deferred focus deactivation (%06X)", texel_bgra(it));

    /* 8x MSAA at the same resolution. */
    close_game();
    configure(W, H, 8);
    {
        UINT quality = 0;
        if (S_OK == ID3D11Device_CheckMultisampleQualityLevels(P.dev, DXGI_FORMAT_B8G8R8A8_UNORM, 8, &quality) && quality) {
            CHECK(open_game(), "an 8x target for the transition");
            ops->surface_freed(&s_world);
            world = world_level("be.scn");
            world_make(third);
            CHECK(world_draw(third), "a level transition draws on 8x MSAA (%06X)", texel_bgra(third));
            close_game();
        } else {
            printf("WARP has no 8x MSAA: the 8x transition case is skipped\n");
        }
    }
    configure(W, H, 1);
    CHECK(open_game(), "the 1x target for the remaining transition checks");

    /* The same transitions with the render thread recording the frame. */
    use_threading(1, 2);
    ops->surface_freed(&s_world);
    world = world_level("it.scn");
    world_make(it);
    CHECK(world_draw(it), "a transition draws through the render thread (%06X)", texel_bgra(it));
    use_threading(0, 2);
    CHECK(world_draw(it), "the picture is unchanged with threading off (%06X)", texel_bgra(it));
    jpt_session_end();
}

static int file_exists(const char* path) { return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES; }

static void flip_byte(const char* path, long at) {
    FILE* fp = fopen(path, "r+b");
    int c;
    if (!fp) return;
    fseek(fp, at, SEEK_SET);
    c = fgetc(fp);
    fseek(fp, at, SEEK_SET);
    fputc(c ^ 0x5A, fp);
    fclose(fp);
}

/* The D3D11 shader cache as a device start uses it: cold, warm, damaged, made for other shaders, off, a source that
 * does not compile, and compilation spread over the resource workers. */
static void test_shader_cache(void) {
    char tmp[MAX_PATH], dir[MAX_PATH], path[MAX_PATH + 32], other[MAX_PATH + 32], partial[MAX_PATH + 40];
    d3d11_shader_set_result_t cold, warm, damaged, foreign, off, spread;
    static char variant[200000];
    DWORD n = GetTempPathA(sizeof tmp, tmp);
    if (!n || n >= sizeof tmp) {
        CHECK(0, "temporary folder");
        return;
    }
    snprintf(dir, sizeof dir, "%sjpt_ao_fog_shader_cache_%lu", tmp, (unsigned long)GetCurrentProcessId());
    if (!strstr(dir, "jpt_ao_fog_shader_cache_") || !jpt_fs_mkdir(dir)) {
        CHECK(0, "shader cache test folder %s", dir);
        return;
    }
    snprintf(path, sizeof path, "%s\\d3d11_shaders.cache", dir);
    snprintf(other, sizeof other, "%s\\not_compiled.cache", dir);
    snprintf(partial, sizeof partial, "%s.tmp", path);

    CHECK(d3d11_shader_set_probe(path, NULL, &cold) && !cold.from_cache && cold.status == JPT_BLOB_CACHE_MISSING &&
              cold.bytes > 0,
          "a cold cache compiles every shader (%zu bytes, %.1f ms)", cold.bytes, cold.ms);
    CHECK(file_exists(path) && !file_exists(partial), "the cache is written whole, through a renamed temporary file");
    CHECK(d3d11_shader_set_probe(path, NULL, &warm) && warm.from_cache && warm.hash == cold.hash && warm.bytes == cold.bytes,
          "a warm cache returns the compiled bytecode unchanged (%.1f ms against %.1f)", warm.ms, cold.ms);

    flip_byte(path, 200);
    CHECK(d3d11_shader_set_probe(path, NULL, &damaged) && !damaged.from_cache && damaged.status == JPT_BLOB_CACHE_DAMAGED &&
              damaged.hash == cold.hash,
          "a damaged cache is rejected and the shaders compiled again (status %d)", damaged.status);
    CHECK(d3d11_shader_set_probe(path, NULL, &warm) && warm.from_cache, "the rejected cache was replaced");

    snprintf(variant, sizeof variant, "%s\n// another shader set\n", d3d11_shader_source);
    CHECK(d3d11_shader_set_probe(path, variant, &foreign) && !foreign.from_cache &&
              foreign.status == JPT_BLOB_CACHE_OTHER_FINGERPRINT,
          "a cache made for other shaders is rejected (status %d)", foreign.status);

    CHECK(d3d11_shader_set_probe(NULL, NULL, &off) && !off.from_cache && off.hash == cold.hash && !file_exists(other),
          "with the cache off the shaders compile and nothing is written");
    CHECK(!d3d11_shader_set_probe(other, "this is not HLSL", &off) && !file_exists(other),
          "a source that does not compile fails the start and leaves no cache");

    CHECK(rw_start(3), "resource workers");
    CHECK(d3d11_shader_set_probe(NULL, NULL, &spread) && spread.threads == rw_threads() + 1u && spread.hash == cold.hash,
          "compiled side by side on %u threads, the same bytecode", spread.threads);
    rw_stop();

    jpt_fs_remove(path);
    jpt_fs_remove(partial);
    jpt_fs_remove(other);
    CHECK(jpt_fs_remove_dir(dir), "the test folder is left empty and removed");
}

int main(void) {
    g_stub_frames_allowed = 1;
    g_stub_ui = GUEST_UI_GAMEPLAY;
    gamma_ramp(1.0);
    make_leaf();
    if (!make_device()) {
        printf("FAIL ao_fog_tests: no WARP device at feature level 11.0\n");
        return 1;
    }
    configure(W, H, 1);
    ops->configure_ao(JPT_AO_MEDIUM);
    ops->configure_effects(0, 0);
    if (!ops->startup() || !open_game()) {
        printf("FAIL ao_fog_tests: the renderer did not start\n");
        return 1;
    }
    test_fog_levels();
    test_fog_exact();
    test_near_and_far();
    test_vegetation();
    test_translucent();
    test_never_darkened();
    test_off_and_toggles();
    test_gamma();
    test_msaa();
    test_level_transitions();
    test_resize_and_device();
    test_override();
    test_sky_layers();
    test_threaded_rendering();
    test_gpu_timing();
    test_shader_cache();
    test_textures_beside_workers();
    CHECK(P.submits > 0, "frames were presented");
    close_game();
    ops->device_lost();
    release_device();
    printf("ao_fog_tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
