/* Synthetic pictures and geometry for the overlay suites (sea foam over a sea, a screen fade over a world): ao_fog_tests and
 * vulkan_render_tests. Everything is generated here; nothing is read from a package. */
#ifndef OVERLAY_FIXTURE_H
#define OVERLAY_FIXTURE_H

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    unsigned width, height;
    int alpha;
    uint16_t* texels;
} overlay_texture_t;

#define OVERLAY_FADE_FRAMES 6
#define OVERLAY_FADE_TEXELS 8
#define OVERLAY_FADE_GREEN_TEXEL 5

static int overlay_texture_make(overlay_texture_t* t, unsigned size, int alpha) {
    memset(t, 0, sizeof *t);
    t->texels = (uint16_t*)calloc((size_t)size * size, sizeof(uint16_t));
    t->width = t->height = size;
    t->alpha = alpha;
    return t->texels != NULL;
}

static void overlay_texture_free(overlay_texture_t* t) {
    free(t->texels);
    memset(t, 0, sizeof *t);
}

/* An opaque RGB565 sea with almost no red. */
static int overlay_sea_picture(overlay_texture_t* t) {
    if (!overlay_texture_make(t, 16, 0)) return 0;
    for (unsigned i = 0; i < 16u * 16u; i++) t->texels[i] = (uint16_t)((2u << 11) | (24u << 5) | 14u);
    return 1;
}

/* ARGB4444 foam in 4 x 4 blocks: fully transparent white beside white at alpha 4 of 15. */
static int overlay_foam_picture(overlay_texture_t* t) {
    if (!overlay_texture_make(t, 16, 1)) return 0;
    for (unsigned y = 0; y < 16; y++)
        for (unsigned x = 0; x < 16; x++) t->texels[y * 16 + x] = (uint16_t)((((x / 4u + y / 4u) & 1u) ? 0x4000u : 0u) | 0x0FFFu);
    return 1;
}

/* ARGB4444 black at alpha 15, 12, 9, 6, 3 and 0, with one green texel that a black override picture hides. */
static int overlay_fade_picture(int frame, overlay_texture_t* t) {
    const uint16_t alpha = (uint16_t)((15 - 3 * frame) << 12);
    if (!overlay_texture_make(t, OVERLAY_FADE_TEXELS, 1)) return 0;
    for (unsigned i = 0; i < OVERLAY_FADE_TEXELS * OVERLAY_FADE_TEXELS; i++) t->texels[i] = alpha;
    t->texels[OVERLAY_FADE_GREEN_TEXEL * OVERLAY_FADE_TEXELS + OVERLAY_FADE_GREEN_TEXEL] = (uint16_t)(alpha | 0x00F0u);
    return 1;
}

typedef struct {
    float x, y, z, rhw, u, v;
} fade_vertex_t;
typedef struct {
    fade_vertex_t v[3];
} fade_triangle_t;
#define FADE_CUBE_TRIANGLES 48

typedef struct {
    float p[3], u, v;
} fade_point_t;

static fade_point_t fade_mix(fade_point_t a, fade_point_t b, float t) {
    fade_point_t r;
    for (int k = 0; k < 3; k++) r.p[k] = a.p[k] + (b.p[k] - a.p[k]) * t;
    r.u = a.u + (b.u - a.u) * t;
    r.v = a.v + (b.v - a.v) * t;
    return r;
}

/* The faces of a cube around the camera, 1.53 m from it, turned by a fixed yaw and pitch and by roll: clipped at the near plane and
 * projected as the game's vertices are (z and rhw 0.1 / depth). Returns the triangle count. */
static int fade_cube(unsigned width, unsigned height, float tan_half, float roll, fade_triangle_t* out, int capacity) {
    static const float k_corner[8][3] = {{-1, -1, -1}, {1, -1, -1}, {1, 1, -1}, {-1, 1, -1}, {-1, -1, 1}, {1, -1, 1}, {1, 1, 1}, {-1, 1, 1}};
    static const int k_face[6][4] = {{0, 1, 2, 3}, {5, 4, 7, 6}, {4, 0, 3, 7}, {1, 5, 6, 2}, {3, 2, 6, 7}, {4, 5, 1, 0}};
    static const float k_uv[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    const float half = 1.53f, near_plane = 0.2f, yaw = 0.6f, pitch = 0.35f;
    const float focal = (float)height / 2.0f / tan_half;
    int count = 0;
    for (int f = 0; f < 6; f++) {
        fade_point_t in[8], clipped[8];
        int n = 4, m = 0;
        for (int c = 0; c < 4; c++) {
            const float* k = k_corner[k_face[f][c]];
            const float x = k[0] * half, y = k[1] * half, z = k[2] * half;
            const float x1 = cosf(yaw) * x + sinf(yaw) * z, z1 = -sinf(yaw) * x + cosf(yaw) * z;
            const float y2 = cosf(pitch) * y - sinf(pitch) * z1, z2 = sinf(pitch) * y + cosf(pitch) * z1;
            in[c].p[0] = cosf(roll) * x1 - sinf(roll) * y2;
            in[c].p[1] = sinf(roll) * x1 + cosf(roll) * y2;
            in[c].p[2] = z2;
            in[c].u = k_uv[c][0];
            in[c].v = k_uv[c][1];
        }
        for (int i = 0; i < n; i++) {
            const fade_point_t a = in[i], b = in[(i + 1) % n];
            const int a_in = a.p[2] >= near_plane, b_in = b.p[2] >= near_plane;
            if (a_in) clipped[m++] = a;
            if (a_in != b_in) clipped[m++] = fade_mix(a, b, (near_plane - a.p[2]) / (b.p[2] - a.p[2]));
        }
        for (int i = 1; i + 1 < m && count < capacity; i++) {
            const fade_point_t* corner[3] = {&clipped[0], &clipped[i], &clipped[i + 1]};
            fade_triangle_t t;
            float cross;
            for (int k = 0; k < 3; k++) {
                const float depth = corner[k]->p[2];
                t.v[k].x = (float)width / 2.0f + corner[k]->p[0] / depth * focal;
                t.v[k].y = (float)height / 2.0f - corner[k]->p[1] / depth * focal;
                t.v[k].z = t.v[k].rhw = 0.1f / depth;
                t.v[k].u = corner[k]->u;
                t.v[k].v = corner[k]->v;
            }
            cross = (t.v[1].x - t.v[0].x) * (t.v[2].y - t.v[0].y) - (t.v[2].x - t.v[0].x) * (t.v[1].y - t.v[0].y);
            if (cross < 0.0f) {
                const fade_vertex_t swapped = t.v[1];
                t.v[1] = t.v[2];
                t.v[2] = swapped;
            }
            out[count++] = t;
        }
    }
    return count;
}

#endif
