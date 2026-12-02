/* The opening fade of Cloning Facility as the engine draws it: an inward-facing cube of 48 triangles, 1.53 m from the camera on each
 * side, the camera inside it looking at one corner. Triangles are clipped at the near plane and projected to screen vertices with
 * sz = rhw = 0.1 / metres, as the game stores them. */
#ifndef FADE_CUBE_GEOMETRY_H
#define FADE_CUBE_GEOMETRY_H

#include <math.h>
#include <string.h>

#define FADE_CUBE_HALF 1.53f
#define FADE_CUBE_NEAR 0.1f
#define FADE_CUBE_TRIANGLES 96

typedef struct {
    float x, y, z, rhw, u, v;
} fade_vertex_t;

typedef struct {
    fade_vertex_t v[3];
} fade_triangle_t;

typedef struct {
    float x, y, z;
} fade_vec_t;

static fade_vec_t fade_rotate(fade_vec_t p, fade_vec_t axis, float angle) {
    const float c = cosf(angle), s = sinf(angle), d = axis.x * p.x + axis.y * p.y + axis.z * p.z;
    const fade_vec_t k = { axis.y * p.z - axis.z * p.y, axis.z * p.x - axis.x * p.z, axis.x * p.y - axis.y * p.x };
    fade_vec_t r = { p.x * c + k.x * s + axis.x * d * (1 - c), p.y * c + k.y * s + axis.y * d * (1 - c), p.z * c + k.z * s + axis.z * d * (1 - c) };
    return r;
}

static fade_vec_t fade_view(fade_vec_t p, float roll) {
    /* The corner (1, 1, 1) onto the view axis, then a roll about it. */
    static const float k_corner = 0.57735027f;
    const fade_vec_t axis = { 0.70710678f, -0.70710678f, 0.0f }; /* (1,1,1) x (0,0,1), normalised */
    const float angle = acosf(k_corner);
    const fade_vec_t z = { 0, 0, 1 };
    return fade_rotate(fade_rotate(p, axis, angle), z, roll);
}

static float fade_lerp(float a, float b, float t) { return a + (b - a) * t; }

/* Whatever is left of a camera-space triangle in front of the near plane, as up to two triangles. */
static int fade_clip(const fade_vec_t in[3], float uv[3][2], fade_vec_t out[6], float out_uv[6][2]) {
    fade_vec_t poly[4];
    float puv[4][2];
    int n = 0;
    for (int i = 0; i < 3; i++) {
        const int j = (i + 1) % 3;
        const int a_in = in[i].z >= FADE_CUBE_NEAR, b_in = in[j].z >= FADE_CUBE_NEAR;
        if (a_in) {
            poly[n] = in[i];
            puv[n][0] = uv[i][0], puv[n][1] = uv[i][1];
            n++;
        }
        if (a_in != b_in) {
            const float t = (FADE_CUBE_NEAR - in[i].z) / (in[j].z - in[i].z);
            poly[n].x = fade_lerp(in[i].x, in[j].x, t);
            poly[n].y = fade_lerp(in[i].y, in[j].y, t);
            poly[n].z = FADE_CUBE_NEAR;
            puv[n][0] = fade_lerp(uv[i][0], uv[j][0], t);
            puv[n][1] = fade_lerp(uv[i][1], uv[j][1], t);
            n++;
        }
    }
    if (n < 3) return 0;
    for (int t = 0; t + 2 < n; t++) {
        out[3 * t] = poly[0], out[3 * t + 1] = poly[t + 1], out[3 * t + 2] = poly[t + 2];
        memcpy(out_uv[3 * t], puv[0], sizeof puv[0]);
        memcpy(out_uv[3 * t + 1], puv[t + 1], sizeof puv[0]);
        memcpy(out_uv[3 * t + 2], puv[t + 2], sizeof puv[0]);
    }
    return n - 2;
}

/* The cube's triangles on a w x h screen whose vertical half-angle has this tangent. Returns how many. */
static int fade_cube(unsigned w, unsigned h, float tan_half, float roll, fade_triangle_t* out, int max) {
    static const fade_vec_t k_origin[6] = { { 1, -1, -1 }, { -1, -1, -1 }, { -1, 1, -1 }, { -1, -1, -1 }, { -1, -1, 1 }, { -1, -1, -1 } };
    static const fade_vec_t k_u[6] = { { 0, 2, 0 }, { 0, 2, 0 }, { 2, 0, 0 }, { 2, 0, 0 }, { 2, 0, 0 }, { 2, 0, 0 } };
    static const fade_vec_t k_v[6] = { { 0, 0, 2 }, { 0, 0, 2 }, { 0, 0, 2 }, { 0, 0, 2 }, { 0, 2, 0 }, { 0, 2, 0 } };
    const float focal = (float)h / 2.0f / tan_half;
    int count = 0;
    for (int face = 0; face < 6; face++)
        for (int i = 0; i < 2; i++)
            for (int j = 0; j < 2; j++) {
                fade_vec_t corner[4];
                float uv[4][2];
                const int di[4] = { 0, 1, 1, 0 }, dj[4] = { 0, 0, 1, 1 };
                for (int c = 0; c < 4; c++) {
                    const float a = (float)(i + di[c]) * 0.5f, b = (float)(j + dj[c]) * 0.5f;
                    fade_vec_t p = { (k_origin[face].x + k_u[face].x * a + k_v[face].x * b) * FADE_CUBE_HALF,
                                     (k_origin[face].y + k_u[face].y * a + k_v[face].y * b) * FADE_CUBE_HALF,
                                     (k_origin[face].z + k_u[face].z * a + k_v[face].z * b) * FADE_CUBE_HALF };
                    corner[c] = fade_view(p, roll);
                    uv[c][0] = a, uv[c][1] = b;
                }
                for (int half = 0; half < 2; half++) {
                    const int pick[3] = { 0, half ? 2 : 1, half ? 3 : 2 };
                    fade_vec_t tri[3], clipped[6];
                    float tuv[3][2], cuv[6][2];
                    int made;
                    for (int c = 0; c < 3; c++) {
                        tri[c] = corner[pick[c]];
                        tuv[c][0] = uv[pick[c]][0], tuv[c][1] = uv[pick[c]][1];
                    }
                    made = fade_clip(tri, tuv, clipped, cuv);
                    for (int t = 0; t < made && count < max; t++, count++)
                        for (int c = 0; c < 3; c++) {
                            const fade_vec_t* p = &clipped[3 * t + c];
                            fade_vertex_t* v = &out[count].v[c];
                            v->x = (float)w / 2.0f + focal * p->x / p->z;
                            v->y = (float)h / 2.0f - focal * p->y / p->z;
                            v->z = v->rhw = FADE_CUBE_NEAR / p->z;
                            v->u = cuv[3 * t + c][0];
                            v->v = cuv[3 * t + c][1];
                        }
                }
            }
    return count;
}

#endif
