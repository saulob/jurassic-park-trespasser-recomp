#include "jpt_lighting.h"

#include <math.h>
#include <string.h>

const char* const jpt_lighting_keys[JPT_LIGHTING_COUNT] = { "original", "enhanced" };
const char* const jpt_lighting_names[JPT_LIGHTING_COUNT] = { "Original", "Enhanced" };

static struct {
    int configured;
    int override;
} L = { JPT_LIGHTING_ENHANCED, -1 };

void jpt_lighting_configure(int mode) {
    L.configured = mode == JPT_LIGHTING_ENHANCED ? JPT_LIGHTING_ENHANCED : JPT_LIGHTING_ORIGINAL;
    L.override = -1;
}

int jpt_lighting_configured(void) { return L.configured; }

int jpt_lighting_enhanced(void) { return L.override >= 0 ? L.override : L.configured; }

int jpt_lighting_toggle(void) {
    L.override = jpt_lighting_enhanced() ? JPT_LIGHTING_ORIGINAL : JPT_LIGHTING_ENHANCED;
    return L.override;
}

void jpt_lighting_clear_override(void) { L.override = -1; }

void jpt_lighting_params_init(jpt_lighting_params_t* p, float tan_half_x, float tan_half_y) {
    memset(p, 0, sizeof *p);
    p->tan_half_x = tan_half_x;
    p->tan_half_y = tan_half_y;
    p->strength = 0.0f;
    p->contact = 0.34f;
    p->relief = 0.13f;
}

int jpt_lighting_params_valid(const jpt_lighting_params_t* p) {
    return p && p->strength > 0.0f && p->tan_half_x > 0.0f && p->tan_half_y > 0.0f;
}

int jpt_lighting_view_direction(const float world[3], const float right[3], const float up[3], const float forward[3],
                                float out[3]) {
    float r2 = 0.0f, u2 = 0.0f, f2 = 0.0f, length;
    for (int i = 0; i < 3; i++) r2 += right[i] * right[i], u2 += up[i] * up[i], f2 += forward[i] * forward[i];
    if (!(r2 > 1e-12f) || !(u2 > 1e-12f) || !(f2 > 1e-12f)) return 0;
    out[0] = (world[0] * right[0] + world[1] * right[1] + world[2] * right[2]) / sqrtf(r2);
    out[1] = (world[0] * up[0] + world[1] * up[1] + world[2] * up[2]) / sqrtf(u2);
    out[2] = (world[0] * forward[0] + world[1] * forward[1] + world[2] * forward[2]) / sqrtf(f2);
    length = sqrtf(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
    if (!(length > 1e-12f)) return 0;
    for (int i = 0; i < 3; i++) out[i] /= length;
    return 1;
}

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

float jpt_lighting_view_z(float depth) {
    if (!(depth > JPT_LIGHTING_DEPTH_FLOOR)) return JPT_LIGHTING_FAR;
    return clampf(JPT_LIGHTING_DEPTH_SCALE / depth, 0.0f, JPT_LIGHTING_FAR);
}

int jpt_lighting_view_position(float u, float v, float depth, float tan_half_x, float tan_half_y, float out[3]) {
    const float z = jpt_lighting_view_z(depth);
    if (!(tan_half_x > 0.0f) || !(tan_half_y > 0.0f) || !isfinite(z)) return 0;
    out[0] = (u * 2.0f - 1.0f) * tan_half_x * z;
    out[1] = (1.0f - v * 2.0f) * tan_half_y * z;
    out[2] = z;
    return 1;
}

int jpt_lighting_normal(const float pos[3], const float dx[3], const float dy[3], float out[3]) {
    float n[3], length;
    n[0] = dy[1] * dx[2] - dy[2] * dx[1];
    n[1] = dy[2] * dx[0] - dy[0] * dx[2];
    n[2] = dy[0] * dx[1] - dy[1] * dx[0];
    length = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (!(length > 1e-12f) || !isfinite(length)) return 0;
    for (int i = 0; i < 3; i++) n[i] /= length;
    if (n[0] * pos[0] + n[1] * pos[1] + n[2] * pos[2] > 0.0f)
        for (int i = 0; i < 3; i++) n[i] = -n[i];
    memcpy(out, n, sizeof n);
    return 1;
}

float jpt_lighting_relief_gain(float ndl, float strength) {
    const float wrap = clampf((ndl + 0.35f) / 1.35f, 0.0f, 1.0f);
    return clampf(1.0f + (wrap - 0.5f) * 2.0f * strength, 0.55f, 1.35f);
}

float jpt_lighting_screen_u(float x, float z, float tan_half_x) {
    return z > 1e-6f ? x / (z * tan_half_x) * 0.5f + 0.5f : 0.5f;
}

float jpt_lighting_screen_v(float y, float z, float tan_half_y) {
    return z > 1e-6f ? 0.5f - y / (z * tan_half_y) * 0.5f : 0.5f;
}

float jpt_lighting_contact_shadow(const jpt_lighting_params_t* p, const float pos[3], jpt_lighting_depth_fn depth,
                                  void* user, int steps) {
    float occlusion = 0.0f, lit, distance;
    if (!p || !depth || steps <= 0 || !(p->contact > 0.0f)) return 1.0f;
    lit = p->light[0] * pos[0] + p->light[1] * pos[1] + p->light[2] * pos[2];
    (void)lit;
    distance = sqrtf(pos[0] * pos[0] + pos[1] * pos[1] + pos[2] * pos[2]);
    {
        const float fade = clampf(1.0f - (distance - 2.0f) / JPT_LIGHTING_CONTACT_DISTANCE, 0.0f, 1.0f);
        if (!(fade > 0.0f)) return 1.0f;
        for (int i = 1; i <= steps; i++) {
            const float t = (0.45f + 0.06f * distance) * (float)i;
            float q[3], u, v, d, scene_z, diff, thickness, weight;
            for (int k = 0; k < 3; k++) q[k] = pos[k] + p->light[k] * t;
            if (!(q[2] > 0.25f)) break;
            u = jpt_lighting_screen_u(q[0], q[2], p->tan_half_x);
            v = jpt_lighting_screen_v(q[1], q[2], p->tan_half_y);
            if (!(u > 0.002f && u < 0.998f && v > 0.002f && v < 0.998f)) break;
            d = depth(user, u, v);
            if (!(d > JPT_LIGHTING_DEPTH_FLOOR)) break;
            scene_z = jpt_lighting_view_z(d);
            diff = q[2] - scene_z;
            thickness = 0.35f + q[2] * 0.03f;
            if (!(diff > 0.015f + q[2] * 0.002f && diff < thickness)) continue;
            weight = 1.0f - (float)i / (float)(steps + 1);
            occlusion += weight * fade;
        }
    }
    return clampf(1.0f - occlusion * 0.22f * p->contact, 0.70f, 1.0f);
}
