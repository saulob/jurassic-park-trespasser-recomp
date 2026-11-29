/*
 * Lighting: the setting's keys, defaults and persistence, the developer override, and the maths the Direct3D 11 and
 * Vulkan shaders share (view-space reconstruction, normals, relief and contact shadows). No window, no device.
 * Build: CMake target lighting_tests.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>

#include "jpt_config.h"
#include "jpt_lighting.h"

static int s_failures, s_checks;

#define CHECK(cond, ...)                                                                                               \
    do {                                                                                                               \
        s_checks++;                                                                                                    \
        if (!(cond)) {                                                                                                 \
            s_failures++;                                                                                              \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                                \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
        }                                                                                                              \
    } while (0)

static int almost(float a, float b, float eps) { return fabsf(a - b) <= eps; }

static void test_settings(void) {
    jpt_config_t c;
    jpt_config_defaults(&c);
    CHECK(c.lighting == JPT_LIGHTING_ENHANCED, "Lighting starts Enhanced");
    CHECK(!strcmp(jpt_default_value(JPT_KEY_LIGHTING), "enhanced"), "the default value is enhanced");
    CHECK(jpt_config_apply(&c, JPT_KEY_LIGHTING, "original") && c.lighting == JPT_LIGHTING_ORIGINAL, "original applies");
    CHECK(jpt_config_apply(&c, JPT_KEY_LIGHTING, "Enhanced") && c.lighting == JPT_LIGHTING_ENHANCED, "case-insensitive");
    CHECK(!jpt_config_apply(&c, JPT_KEY_LIGHTING, "modern") && c.lighting == JPT_LIGHTING_ENHANCED, "unknown refused");
    CHECK(!jpt_config_apply(&c, JPT_KEY_LIGHTING, ""), "empty refused");
    jpt_config_defaults(&c);
    CHECK(c.lighting == JPT_LIGHTING_ENHANCED, "Reset to Default is Enhanced");
    CHECK(jpt_config_valid(JPT_KEY_LIGHTING, "enhanced") && !jpt_config_valid(JPT_KEY_LIGHTING, "off"),
          "the settings file accepts only the two choices");
    CHECK(jpt_config_valid(JPT_KEY_LIGHTING, "original"), "and Original");
}

static void test_persistence(void) {
    char dir[MAX_PATH], path[MAX_PATH], missing[MAX_PATH];
    const char* keys[2] = { JPT_KEY_LIGHTING, JPT_KEY_SHADOWS_ENABLED };
    const char* values[2] = { "original", "0" };
    const char* shadow_key[1] = { JPT_KEY_SHADOWS_ENABLED };
    const char* shadow_value[1] = { "0" };
    jpt_config_t c;
    CHECK(GetTempPathA(MAX_PATH, dir) > 0 && GetTempFileNameA(dir, "jpt", 0, path), "a scratch settings file");
    CHECK(GetTempFileNameA(dir, "jpt", 0, missing), "a scratch settings file without Lighting");
    DeleteFileA(path);
    DeleteFileA(missing);
    CHECK(jpt_ini_set(path, keys, values, 2), "the settings are written");
    jpt_config_defaults(&c);
    CHECK(jpt_config_load(path, &c), "the settings file is read");
    CHECK(c.lighting == JPT_LIGHTING_ORIGINAL && !c.shadows_enabled, "an explicit Original survives a restart");
    CHECK(jpt_ini_set(missing, shadow_key, shadow_value, 1), "a settings file without Lighting is written");
    jpt_config_defaults(&c);
    CHECK(jpt_config_load(missing, &c), "the settings file without Lighting is read");
    CHECK(c.lighting == JPT_LIGHTING_ENHANCED, "a missing Lighting key uses Enhanced");
    DeleteFileA(path);
    DeleteFileA(missing);
    jpt_config_defaults(&c);
    CHECK(c.lighting == JPT_LIGHTING_ENHANCED, "Reset to Default puts Lighting back to Enhanced");
}

static void test_override(void) {
    jpt_lighting_configure(JPT_LIGHTING_ORIGINAL);
    CHECK(jpt_lighting_configured() == JPT_LIGHTING_ORIGINAL && !jpt_lighting_enhanced(), "configured Original");
    CHECK(jpt_lighting_toggle() == JPT_LIGHTING_ENHANCED && jpt_lighting_enhanced(), "F12 turns Enhanced on");
    CHECK(jpt_lighting_toggle() == JPT_LIGHTING_ORIGINAL && !jpt_lighting_enhanced(), "and back to Original");
    jpt_lighting_configure(JPT_LIGHTING_ENHANCED);
    CHECK(jpt_lighting_enhanced(), "configured Enhanced");
    CHECK(jpt_lighting_toggle() == JPT_LIGHTING_ORIGINAL, "the toggle can compare against Enhanced too");
    jpt_lighting_clear_override();
    CHECK(jpt_lighting_enhanced(), "clearing the override returns to the saved choice");
    jpt_lighting_configure(JPT_LIGHTING_ORIGINAL);
    CHECK(jpt_lighting_toggle() == JPT_LIGHTING_ENHANCED, "the developer toggle can brighten a saved Original");
    jpt_lighting_clear_override();
    CHECK(!jpt_lighting_enhanced() && jpt_lighting_configured() == JPT_LIGHTING_ORIGINAL,
          "and the saved Original comes back");
    jpt_lighting_configure(JPT_LIGHTING_ENHANCED);
}

static void test_params(void) {
    jpt_lighting_params_t p;
    float dir[3];
    CHECK(!strcmp(jpt_lighting_keys[JPT_LIGHTING_ORIGINAL], "original") &&
              !strcmp(jpt_lighting_keys[JPT_LIGHTING_ENHANCED], "enhanced"),
          "the settings file keys");
    CHECK(!strcmp(jpt_lighting_names[JPT_LIGHTING_ORIGINAL], "Original") &&
              !strcmp(jpt_lighting_names[JPT_LIGHTING_ENHANCED], "Enhanced"),
          "the launcher names");
    jpt_lighting_params_init(&p, 0.75f, 0.5625f);
    CHECK(p.tan_half_x == 0.75f && p.tan_half_y == 0.5625f, "the view tangents");
    CHECK(p.contact > 0.0f && p.relief > 0.0f && p.strength == 0.0f, "the defaults keep Original valid");
    CHECK(!jpt_lighting_params_valid(&p), "no sun, no Enhanced path");
    p.light[0] = 0.0f, p.light[1] = 0.0f, p.light[2] = -1.0f, p.strength = 1.0f;
    CHECK(jpt_lighting_params_valid(&p), "a sun and a view make the path valid");
    p.tan_half_x = 0.0f;
    CHECK(!jpt_lighting_params_valid(&p), "a missing view tangent is refused");
    dir[0] = dir[1] = dir[2] = 0.0f;
    CHECK(!jpt_lighting_view_direction(dir, dir, dir, dir, dir), "a zero direction is refused");
}

static void test_reconstruction(void) {
    float p[3], dx[3], dy[3], n[3];
    CHECK(almost(jpt_lighting_view_z(0.1f), 1.0f, 1e-5f), "depth 0.1 is 1 m");
    CHECK(almost(jpt_lighting_view_z(0.01f), 10.0f, 1e-4f), "depth 0.01 is 10 m");
    CHECK(jpt_lighting_view_z(0.0f) == JPT_LIGHTING_FAR, "the background is the far limit");
    CHECK(jpt_lighting_view_z(JPT_LIGHTING_DEPTH_FLOOR) == JPT_LIGHTING_FAR, "the floor depth is the far limit");
    CHECK(almost(jpt_lighting_screen_u(0.0f, 6.0f, 0.75f), 0.5f, 1e-6f) &&
              almost(jpt_lighting_screen_v(0.0f, 6.0f, 0.75f), 0.5f, 1e-6f),
          "the view centre projects to the centre");
    CHECK(jpt_lighting_view_position(0.5f, 0.5f, 0.1f, 0.75f, 0.5625f, p) && almost(p[0], 0.0f, 1e-6f) &&
              almost(p[1], 0.0f, 1e-6f) && almost(p[2], 1.0f, 1e-5f),
          "the centre at 1 m");
    CHECK(jpt_lighting_view_position(1.0f, 0.0f, 0.1f, 0.75f, 0.5625f, p) && almost(p[0], 0.75f, 1e-6f) &&
              almost(p[1], 0.5625f, 1e-6f),
          "the top right corner follows the tangents");
    /* A floor through the origin, towards the camera at -z. */
    dx[0] = 1.0f, dx[1] = 0.0f, dx[2] = 0.0f;
    dy[0] = 0.0f, dy[1] = 0.0f, dy[2] = 1.0f;
    p[0] = 0.0f, p[1] = 0.0f, p[2] = 2.0f;
    CHECK(jpt_lighting_normal(p, dx, dy, n) && almost(n[1], 1.0f, 1e-6f), "a floor faces up: %.2f, %.2f, %.2f",
          n[0], n[1], n[2]);
    CHECK(!jpt_lighting_normal(p, dx, dx, n), "a degenerate frame has no normal");
}

static void test_light_direction(void) {
    float world[3] = { 0.0f, 0.0f, 1.0f }, right[3] = { 1.0f, 0.0f, 0.0f }, up[3] = { 0.0f, 1.0f, 0.0f },
          forward[3] = { 0.0f, 0.0f, 2.0f }, out[3];
    CHECK(jpt_lighting_view_direction(world, right, up, forward, out) && almost(out[0], 0.0f, 1e-6f) &&
              almost(out[2], 1.0f, 1e-6f),
          "a sun along the view stays along it");
    world[0] = 1.0f, world[2] = 0.0f;
    CHECK(jpt_lighting_view_direction(world, right, up, forward, out) && almost(out[0], 1.0f, 1e-6f) &&
              almost(out[2], 0.0f, 1e-6f),
          "a side sun turns into view x");
    right[0] = 0.0f;
    CHECK(!jpt_lighting_view_direction(world, right, up, forward, out), "a degenerate basis is refused");
}

static void test_relief(void) {
    const float s = 0.13f;
    CHECK(almost(jpt_lighting_relief_gain(1.0f, s), 1.13f, 1e-5f), "facing the sun is brighter");
    CHECK(almost(jpt_lighting_relief_gain(-1.0f, s), 0.87f, 1e-5f), "facing away is darker");
    CHECK(almost(jpt_lighting_relief_gain(0.0f, 0.0f), 1.0f, 1e-6f), "no strength, no change");
    CHECK(jpt_lighting_relief_gain(1.0f, 10.0f) <= 1.35f, "the gain is bounded");
    CHECK(jpt_lighting_relief_gain(-1.0f, 10.0f) >= 0.55f, "and bounded below");
}

typedef struct {
    float receiver_z;
    float blocker_u, blocker_v, blocker_z;
} shadow_scene_t;

static float shadow_depth(void* user, float u, float v) {
    const shadow_scene_t* s = (const shadow_scene_t*)user;
    if (fabsf(u - s->blocker_u) < 0.08f && fabsf(v - s->blocker_v) < 0.08f) return JPT_LIGHTING_DEPTH_SCALE / s->blocker_z;
    return JPT_LIGHTING_DEPTH_SCALE / s->receiver_z;
}

static void test_contact(void) {
    jpt_lighting_params_t p;
    shadow_scene_t scene;
    float pos[3];
    jpt_lighting_params_init(&p, 1.0f, 1.0f);
    p.contact = 0.34f;
    /* A light from the left and behind the camera: the ray goes up-left in view space. */
    p.light[0] = -0.7f, p.light[1] = 0.0f, p.light[2] = 0.7f;
    scene.receiver_z = 6.0f;
    scene.blocker_u = 0.42f, scene.blocker_v = 0.5f, scene.blocker_z = 4.0f;
    pos[0] = 0.0f, pos[1] = 0.0f, pos[2] = 6.0f;
    CHECK(almost(jpt_lighting_contact_shadow(&p, pos, shadow_depth, &scene, 8), 1.0f, 1e-6f),
          "an empty ray leaves the surface lit");
    /* A blocker between the receiver and the light's screen direction, at the second step the shader takes. */
    {
        const float t = 2.0f * (0.45f + 0.06f * 6.0f);
        scene.blocker_u = jpt_lighting_screen_u(pos[0] + p.light[0] * t, pos[2] + p.light[2] * t, 1.0f);
        scene.blocker_v = jpt_lighting_screen_v(pos[1], pos[2] + p.light[2] * t, 1.0f);
        scene.blocker_z = 6.8f;
    }
    CHECK(jpt_lighting_contact_shadow(&p, pos, shadow_depth, &scene, 8) < 0.999f,
          "a blocker along the ray darkens the receiver");
    p.contact = 0.0f;
    CHECK(almost(jpt_lighting_contact_shadow(&p, pos, shadow_depth, &scene, 8), 1.0f, 1e-6f),
          "contact shadows off leaves the surface lit");
    p.contact = 0.34f;
    CHECK(almost(jpt_lighting_contact_shadow(&p, pos, NULL, NULL, 8), 1.0f, 1e-6f),
          "no depth buffer leaves the surface lit");
    CHECK(almost(jpt_lighting_contact_shadow(&p, pos, shadow_depth, &scene, 0), 1.0f, 1e-6f),
          "no ray steps leave the surface lit");
}

int main(void) {
    test_settings();
    test_persistence();
    test_override();
    test_params();
    test_reconstruction();
    test_light_direction();
    test_relief();
    test_contact();
    jpt_lighting_configure(JPT_LIGHTING_ENHANCED);
    printf("lighting_tests: %d checks, %d failures\n", s_checks, s_failures);
    return s_failures ? 1 : 0;
}
