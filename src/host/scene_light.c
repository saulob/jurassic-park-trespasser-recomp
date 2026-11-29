#include "scene_light.h"

#include <string.h>

#include "guest_abi.h"
#include "jpt_lighting.h"

#define ACTIVE_LIGHTS GVA(0x00740718)
#define NODE_VALUE 0x08u
#define LIGHTS_WALKED_MAX 256u
#define INSTANCE_RENDER 0x28u
#define RENDER_LIGHT 0x08u
#define LIGHT_PRESENCE 0x08u
#define LIGHT_INTENSITY 0x10u
#define PRESENCE_TURN 0x0Cu
#define VT_DIRECTIONAL GVA(0x0064EBA8)
#define VT_AMBIENT GVA(0x0064EB60)
#define LIGHT_LENGTH 0.999f
#define VIEW_CORNERS GVA(0x007328E0)
#define CORNER_BYTES 12u
#define WORD ((uint32_t)sizeof(uint32_t))

static scene_light_t S;
static int s_logged_valid, s_logged_invalid;

static float rdf(uint32_t va) { return *(const float*)ADDR(va); }

int scene_light_engine_lights(jpt_lit_lights_t* out) {
    const uint32_t head = MEM32(ACTIVE_LIGHTS);
    uint32_t node, instance, render, light, presence, vtable;
    memset(out, 0, sizeof *out);
    if (!head || !guest_read32(head, &node)) return 0;
    for (unsigned n = 0; node != head && n < LIGHTS_WALKED_MAX; n++) {
        if (!node || !guest_readable(node, NODE_VALUE + WORD) || !(instance = MEM32(node + NODE_VALUE)) ||
            !guest_read32(instance + INSTANCE_RENDER, &render) || !render)
            return 0;
        if (!guest_read32(render + RENDER_LIGHT, &light) || !light || !guest_readable(light, LIGHT_INTENSITY + WORD))
            return 0;
        vtable = MEM32(light);
        if (vtable == VT_AMBIENT) out->ambient += rdf(light + LIGHT_INTENSITY) * (1.0f - out->ambient);
        presence = MEM32(light + LIGHT_PRESENCE);
        if (vtable == VT_DIRECTIONAL && out->count < JPT_LIT_LIGHTS_MAX && presence &&
            guest_readable(presence, PRESENCE_TURN + (uint32_t)sizeof(float[4]))) {
            const float* turn = (const float*)ADDR(presence + PRESENCE_TURN);
            const float c = turn[0], x = turn[1], y = turn[2], z = turn[3];
            float* towards = out->light[out->count].towards;
            towards[0] = -2.0f * (x * z + c * y) * LIGHT_LENGTH;
            towards[1] = -2.0f * (y * z - c * x) * LIGHT_LENGTH;
            towards[2] = -2.0f * (c * c - 0.5f + z * z) * LIGHT_LENGTH;
            out->light[out->count++].strength = rdf(light + LIGHT_INTENSITY);
        }
        node = MEM32(node);
    }
    return node == head;
}

int scene_light_engine_view(float right[3], float up[3], float forward[3]) {
    float corner[4][3], length[3] = { 0 };
    for (uint32_t c = 0; c < 4; c++)
        for (uint32_t i = 0; i < 3; i++) corner[c][i] = rdf(VIEW_CORNERS + CORNER_BYTES * c + 4u * i);
    for (int i = 0; i < 3; i++) {
        forward[i] = (corner[0][i] + corner[3][i]) * 0.5f;
        right[i] = (corner[1][i] - corner[0][i]) * 0.5f;
        up[i] = (corner[0][i] - corner[2][i]) * 0.5f;
        length[0] += forward[i] * forward[i], length[1] += right[i] * right[i], length[2] += up[i] * up[i];
    }
    return length[0] > 0.0f && length[1] > 0.0f && length[2] > 0.0f;
}

int scene_light_read(scene_light_t* out) {
    jpt_lit_lights_t lights;
    jpt_lit_bump_t bump;
    memset(out, 0, sizeof *out);
    if (!scene_light_engine_lights(&lights) || !scene_light_engine_view(out->right, out->up, out->forward)) return 0;
    if (!jpt_lit_combine(&lights, &bump)) return 0;
    memcpy(out->world, bump.towards, sizeof out->world);
    if (!jpt_lighting_view_direction(out->world, out->right, out->up, out->forward, out->view)) return 0;
    out->ambient = bump.ambient;
    out->intensity = bump.strength;
    out->valid = 1;
    return 1;
}

void scene_light_refresh(void) {
    scene_light_t next;
    if (scene_light_read(&next)) {
        if (!s_logged_valid) {
            s_logged_valid = 1;
            host_log("lighting", "sun towards %.2f, %.2f, %.2f in view space, strength %.2f, ambient %.2f",
                     next.view[0], next.view[1], next.view[2], next.intensity, next.ambient);
        }
        S = next;
    } else {
        S.valid = 0;
        if (!s_logged_invalid) {
            s_logged_invalid = 1;
            host_log("lighting", "no composite directional light; Enhanced keeps the original picture");
        }
    }
}

const scene_light_t* scene_light_current(void) { return &S; }
