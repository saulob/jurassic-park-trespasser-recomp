/* DEBUG_SAULO: temporary render census, automatic and bounded. A few short windows after each level is ready (flips counted from
 * the guest's own Flip) it joins every texture the game drew (accumulated over the window, not one flip) with what texhw made of
 * its polygons when the game uploaded them, and says what the draws asked of the backend. */
#include "render_census.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ao_policy.h"
#include "ddraw/d3d_legacy.h"
#include "ddraw/d3d_translate.h"
#include "ddraw/renderer_backend.h"
#include "host.h"
#include "jpt_level_session.h"
#include "jpt_texhw.h"
#include "texhw_guest.h"

#define ENTRIES 256
#define LEDGER 1024
#define LINES_MOST 120
#define WINDOW_FLIPS 30u
#define WINDOWS_PER_LEVEL 6u
#define WINDOWS_MOST 16u
#define HASH_BYTES_MOST (256u * 1024u)

static const unsigned long long k_window_start_ms[WINDOWS_PER_LEVEL] = { 1000, 4000, 8000, 11000, 14000, 30000 };

static const DWORD k_states[16] = {
    D3DRENDERSTATE_ALPHABLENDENABLE, D3DRENDERSTATE_SRCBLEND,   D3DRENDERSTATE_DESTBLEND,      D3DRENDERSTATE_ZENABLE,
    D3DRENDERSTATE_ZWRITEENABLE,     D3DRENDERSTATE_ZFUNC,      D3DRENDERSTATE_ALPHATESTENABLE, D3DRENDERSTATE_ALPHAFUNC,
    D3DRENDERSTATE_ALPHAREF,         D3DRENDERSTATE_TEXTUREMAPBLEND, D3DRENDERSTATE_FOGENABLE, D3DRENDERSTATE_COLORKEYENABLE,
    D3DRENDERSTATE_CULLMODE,         D3DRENDERSTATE_SHADEMODE,  D3DRENDERSTATE_SPECULARENABLE, D3DRENDERSTATE_ZBIAS,
};

typedef struct {
    const dd_surface_t* surface;
    uint32_t content_hash, texels[4];
    unsigned draws, overlay_draws, vertices, flips_seen, last_flip;
    int graded;
    DWORD state[16];
    float alpha_lo, alpha_hi, u_lo, u_hi, v_lo, v_hi, z_lo, z_hi;
} entry_t;

typedef struct {
    uint32_t hash, iface, draw;
    unsigned polygons, outcome[TEXHW_TAG_OUTCOMES];
    int id;
} ledger_t;

static struct {
    entry_t* entries;
    ledger_t* ledger;
    unsigned count, dropped, ledger_count, ledger_dropped, ledger_world;
    int armed, active;
    unsigned flips, window_flips, next_window, windows_done, untextured, untextured_blended;
    float untextured_alpha_lo, untextured_alpha_hi;
    unsigned long long armed_ms;
} C;

static const char* const k_outcome_names[TEXHW_TAG_OUTCOMES] = { "tagged", "no texture", "draw class not hardware", "no override file for its key",
                                                                  "key owned by another texture", "no raster", "not linked to Direct3D", "size differs from the card's" };

static uint32_t fnv(const uint8_t* bytes, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ bytes[i]) * 16777619u;
    return h;
}

static int surface_graded(const dd_surface_t* s) {
    const size_t texels = (size_t)s->width * s->height;
    if (!s->bits || !(s->format.dwFlags & DDPF_ALPHAPIXELS) || !texels || texels * 4u > HASH_BYTES_MOST) return 0;
    if (s->format.dwRGBBitCount == 16) {
        const uint16_t mask = (uint16_t)s->format.dwRGBAlphaBitMask;
        const uint16_t* p = (const uint16_t*)s->bits;
        if (!mask || s->pitch != (LONG)(s->width * 2)) return 0;
        for (size_t i = 0; i < texels; i++)
            if ((p[i] & mask) != 0 && (p[i] & mask) != mask) return 1;
        return 0;
    }
    if (s->format.dwRGBBitCount == 32 && s->pitch == (LONG)(s->width * 4)) return ao_texels_graded((const uint32_t*)s->bits, texels);
    return 0;
}

static entry_t* entry_for(const dd_surface_t* surface) {
    for (unsigned i = 0; i < C.count; i++)
        if (C.entries[i].surface == surface) return &C.entries[i];
    if (C.count == ENTRIES) {
        C.dropped++;
        return NULL;
    }
    {
        entry_t* e = &C.entries[C.count++];
        const size_t bytes = surface->bits && surface->pitch > 0 ? (size_t)surface->pitch * surface->height : 0;
        memset(e, 0, sizeof *e);
        e->surface = surface;
        e->alpha_lo = e->u_lo = e->v_lo = e->z_lo = 1e30f;
        e->alpha_hi = e->u_hi = e->v_hi = e->z_hi = -1e30f;
        if (bytes && bytes <= HASH_BYTES_MOST) {
            e->content_hash = fnv(surface->bits, bytes);
            memcpy(e->texels, surface->bits, bytes < sizeof e->texels ? bytes : sizeof e->texels);
        }
        e->graded = surface_graded(surface);
        return e;
    }
}

static ledger_t* ledger_for(uint32_t hash) {
    for (unsigned i = 0; i < C.ledger_count; i++)
        if (C.ledger[i].hash == hash) return &C.ledger[i];
    if (C.ledger_count == LEDGER) {
        C.ledger_dropped++;
        return NULL;
    }
    memset(&C.ledger[C.ledger_count], 0, sizeof C.ledger[0]);
    C.ledger[C.ledger_count].hash = hash;
    return &C.ledger[C.ledger_count++];
}

static void census_tag(uint32_t hash, uint32_t iface, uint32_t draw, int outcome, int id) {
    ledger_t* l;
    if (!C.ledger || outcome < 0 || outcome >= TEXHW_TAG_OUTCOMES) return;
    if (C.ledger_world != jpt_session_world_generation()) {
        C.ledger_world = jpt_session_world_generation();
        C.ledger_count = C.ledger_dropped = 0;
    }
    if ((l = ledger_for(hash)) == NULL) return;
    if (iface) l->iface = iface;
    l->draw = draw;
    l->id = id;
    l->polygons++;
    l->outcome[outcome]++;
}

static void range(float v, float* lo, float* hi) {
    if (v < *lo) *lo = v;
    if (v > *hi) *hi = v;
}

static void census_draw(const d3d_device_t* dev, DWORD fvf, const void* vertices, DWORD count) {
    const uint8_t* v = (const uint8_t*)vertices;
    const unsigned position = (fvf & D3DT_FVF_POSITION_MASK) == D3DT_FVF_XYZRHW ? 16u : 12u;
    const unsigned diffuse = position, specular = diffuse + ((fvf & D3DT_FVF_DIFFUSE) ? 4u : 0u);
    const unsigned uv = specular + ((fvf & D3DT_FVF_SPECULAR) ? 4u : 0u);
    const unsigned texcount = (fvf & D3DT_FVF_TEXCOUNT_MASK) >> D3DT_FVF_TEXCOUNT_SHIFT, stride = uv + 8u * texcount;
    const int zwrite = dev->target && dev->target->zbuffer && dev->render[D3DRENDERSTATE_ZENABLE] && dev->render[D3DRENDERSTATE_ZWRITEENABLE];
    entry_t* e = NULL;
    if (!C.active || !v || (fvf & D3DT_FVF_POSITION_MASK) != D3DT_FVF_XYZRHW) return;
    if (dev->texture) {
        if ((e = entry_for(dev->texture)) == NULL) return;
        if (!e->draws)
            for (int i = 0; i < 16; i++) e->state[i] = dev->render[k_states[i]];
        if (e->last_flip != C.window_flips || !e->flips_seen) e->flips_seen++;
        e->last_flip = C.window_flips;
        e->draws++;
        e->vertices += count;
        e->overlay_draws += ao_overlay_draw(zwrite, (int)dev->render[D3DRENDERSTATE_ALPHABLENDENABLE], dev->render[D3DRENDERSTATE_SRCBLEND],
                                            dev->render[D3DRENDERSTATE_DESTBLEND], 1, e->graded);
    } else {
        C.untextured++;
        C.untextured_blended += dev->render[D3DRENDERSTATE_ALPHABLENDENABLE] != 0;
    }
    for (DWORD i = 0; i < count && i < 4096; i++) {
        const uint8_t* at = v + (size_t)i * stride;
        float z;
        memcpy(&z, at + 8, 4);
        if (fvf & D3DT_FVF_DIFFUSE) {
            if (e) range((float)at[diffuse + 3], &e->alpha_lo, &e->alpha_hi);
            else range((float)at[diffuse + 3], &C.untextured_alpha_lo, &C.untextured_alpha_hi);
        }
        if (!e) continue;
        range(z, &e->z_lo, &e->z_hi);
        if (texcount) {
            float u, w;
            memcpy(&u, at + uv, 4);
            memcpy(&w, at + uv + 4, 4);
            range(u, &e->u_lo, &e->u_hi);
            range(w, &e->v_lo, &e->v_hi);
        }
    }
}

static const ledger_t* ledger_of(const entry_t* e) {
    const uint32_t iface = e->surface ? (uint32_t)(uintptr_t)&e->surface->tex2 : 0;
    for (unsigned i = 0; i < C.ledger_count; i++)
        if (C.ledger[i].iface && C.ledger[i].iface == iface) return &C.ledger[i];
    return NULL;
}

static int by_use(const void* a, const void* b) {
    const entry_t *x = (const entry_t*)a, *y = (const entry_t*)b;
    return (int)(y->draws) - (int)(x->draws);
}

static void emit(void) {
    unsigned lines = 0, overlay = 0, drawn = 0;
    qsort(C.entries, C.count, sizeof C.entries[0], by_use);
    for (unsigned i = 0; i < C.count; i++) {
        overlay += C.entries[i].overlay_draws;
        drawn += C.entries[i].draws;
    }
    host_log("census", "DEBUG_SAULO %s window %u of the level (%llu ms after ready, %u flips): %u textures in %u draws, %u of them overlays kept out of occlusion "
             "(policy %s), %u untextured draws (%u blended, alpha %.0f..%.0f), %u entries dropped",
             d3dr_name(), C.next_window + 1, (unsigned long long)(GetTickCount64() - C.armed_ms), C.window_flips, C.count, drawn, overlay,
             ao_overlay_policy() ? "on" : "off", C.untextured, C.untextured_blended, C.untextured ? C.untextured_alpha_lo : 0.0f,
             C.untextured ? C.untextured_alpha_hi : 0.0f, C.dropped);
    for (unsigned i = 0; i < C.count && lines < LINES_MOST; i++, lines++) {
        const entry_t* e = &C.entries[i];
        const dd_surface_t* s = e->surface;
        const ledger_t* l = ledger_of(e);
        const char* name = l ? jpt_texhw_texture_name(l->hash) : NULL;
        char tagged[200] = "no polygon of it was handed to texhw at upload";
        if (l) {
            int n = snprintf(tagged, sizeof tagged, "key %08X%s%s, %u polygons, draw class %u:", l->hash, name ? " " : "", name ? name : "", l->polygons, l->draw);
            for (int k = 0; k < TEXHW_TAG_OUTCOMES && n > 0 && n < (int)sizeof tagged; k++)
                if (l->outcome[k]) n += snprintf(tagged + n, sizeof tagged - (size_t)n, " %ux %s;", l->outcome[k], k_outcome_names[k]);
        }
        host_log("census", "  %ux%u %lubpp R%04lX A%04lX pixels %08X [%08X %08X %08X %08X]: %u draws in %u flips, %u vertices, %u overlay; override %d (tagged %u, cleared %u); %s; "
                 "blend %lu %lu/%lu z %lu/%lu func %lu alphatest %lu func %lu ref %lu tmblend %lu fog %lu ckey %lu cull %lu shade %lu spec %lu zbias %lu; "
                 "vertex alpha %.0f..%.0f uv %.2f..%.2f %.2f..%.2f sz %.4f..%.4f%s",
                 (unsigned)s->width, (unsigned)s->height, (unsigned long)s->format.dwRGBBitCount, (unsigned long)s->format.dwRBitMask,
                 (unsigned long)s->format.dwRGBAlphaBitMask, e->content_hash, e->texels[0], e->texels[1], e->texels[2], e->texels[3], e->draws, e->flips_seen,
                 e->vertices, e->overlay_draws, s->override_id, s->override_tagged, s->override_cleared, tagged, (unsigned long)e->state[0],
                 (unsigned long)e->state[1], (unsigned long)e->state[2], (unsigned long)e->state[3], (unsigned long)e->state[4], (unsigned long)e->state[5],
                 (unsigned long)e->state[6], (unsigned long)e->state[7], (unsigned long)e->state[8], (unsigned long)e->state[9],
                 (unsigned long)e->state[10], (unsigned long)e->state[11], (unsigned long)e->state[12], (unsigned long)e->state[13],
                 (unsigned long)e->state[14], (unsigned long)e->state[15], e->alpha_lo, e->alpha_hi, e->u_lo, e->u_hi, e->v_lo, e->v_hi, e->z_lo, e->z_hi,
                 e->graded ? "; graded alpha" : "");
    }
    if (C.count > lines) host_log("census", "  ... %u more textures, each with fewer draws", C.count - lines);
}

static void census_flip(void) {
    if (!C.armed) return;
    C.flips++;
    if (C.active) {
        if (++C.window_flips < WINDOW_FLIPS) return;
        C.active = 0;
        emit();
        C.windows_done++;
        if (++C.next_window >= WINDOWS_PER_LEVEL || C.windows_done >= WINDOWS_MOST) C.armed = 0;
        return;
    }
    if (C.next_window < WINDOWS_PER_LEVEL && GetTickCount64() - C.armed_ms >= k_window_start_ms[C.next_window]) {
        C.active = 1;
        C.count = C.dropped = C.untextured = C.untextured_blended = C.window_flips = 0;
        C.untextured_alpha_lo = 1e30f;
        C.untextured_alpha_hi = -1e30f;
    }
}

static void census_level(void) {
    if (C.windows_done >= WINDOWS_MOST || !C.entries) return;
    C.armed = 1;
    C.active = 0;
    C.flips = C.next_window = 0;
    C.armed_ms = GetTickCount64();
}

void render_census_install(void) {
    if (!C.entries && ((C.entries = (entry_t*)calloc(ENTRIES, sizeof *C.entries)) == NULL || (C.ledger = (ledger_t*)calloc(LEDGER, sizeof *C.ledger)) == NULL)) return;
    renderer_backend_set_census(census_draw, census_flip, census_level);
    texhw_set_tag_report(census_tag);
}
