#include "guest_abi.h"
#include "guest_features.h"
#include "host_policy.h"
#include "jpt_game_version.h"
#include "jpt_geometry_bridge.h"
#include "jpt_groff.h"
#include "jpt_level_session.h"
#include "jpt_szdd.h"
#include "override_registry.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned checks, failures;
#define CHECK(ok) do { ++checks; if (!(ok)) { ++failures; fprintf(stderr, "line %u: %s\n", __LINE__, #ok); } } while (0)

enum { MESH = 0x40, POLYGON = 0x100, POINTS = 0x200, RING = 0x280, CORNERS = 0x300, SURFACE = 0x400, TEXTURE = 0x440 };
typedef struct {
    uint32_t base;
    uint8_t bytes[0x900];
} fixture_t;

uint32_t g_eax, g_ebx, g_ecx, g_edx, g_esi, g_edi, g_ebp, g_esp, g_cur_func;
ptrdiff_t g_mem_base;
static fixture_t s_guest;
static recomp_func_t s_hook;
static override_entry_t s_entry;
static override_registry_t s_registry;
static unsigned s_calls, s_hook_logs;
static uint32_t s_stack, s_mesh, s_renderer;
void host_log(const char* tag, const char* format, ...) {
    if (!strcmp(tag, "geometry") && strstr(format, "CMesh::Render invoked")) ++s_hook_logs;
}

static uint32_t s_now;
static void press(int gameplay, int hardware) { geometry_guest_hotkey("Ctrl+F12", gameplay, hardware, s_now += 1000u); }

static void put(fixture_t* memory, uint32_t at, uint32_t value) { memcpy(memory->bytes + at, &value, 4); }

static int read_memory(void* ctx, uint32_t address, void* out, uint32_t size) {
    fixture_t* memory = (fixture_t*)ctx;
    if (address < memory->base || size > sizeof memory->bytes || address - memory->base > sizeof memory->bytes - size) return 0;
    memcpy(out, memory->bytes + (address - memory->base), size);
    return 1;
}

int guest_readable(uint32_t address, uint32_t size) {
    return address >= s_guest.base && size <= sizeof s_guest.bytes &&
           address - s_guest.base <= sizeof s_guest.bytes - size;
}

int guest_read32(uint32_t address, uint32_t* value) {
    if (address == GVA(0x006D2224)) {
        *value = s_renderer;
        return 1;
    }
    if (address == GVA(0x006648F4)) {
        *value = 9;
        return 1;
    }
    return read_memory(&s_guest, address, value, sizeof *value);
}

static void original_mesh_render(void) {
    ++s_calls;
    CHECK(g_esp == s_stack && g_ecx == s_mesh);
    CHECK(g_eax == 1 && g_ebx == 2 && g_edx == 3 && g_esi == 4 && g_edi == 5 && g_ebp == 6);
    CHECK(g_flag_k == 2 && g_flag_a == 13 && g_flag_b == 23 && g_flag_cf == 1);
    g_esp += 28;
    g_eax = 0xFACEu;
}

int guest_override_install(uint32_t address, recomp_func_t replacement, recomp_func_t* original) {
    return override_registry_install(&s_registry, address, replacement, original);
}

static void stable_entry(void) { s_hook(); }
recomp_func_t recomp_lookup(uint32_t va) { return va == s_entry.va ? stable_entry : NULL; }
recomp_func_t recomp_lookup_manual(uint32_t va) { (void)va; return NULL; }
recomp_func_t recomp_lookup_import(uint32_t va) { (void)va; return NULL; }

static fixture_t fixture(uint32_t base) {
    static const float points[][3] = { { -1, 4, 1 }, { 1, 4, 1 }, { 1, 4, -1 }, { -1, 4, -1 } };
    fixture_t f = { 0 };
    f.base = base;
    put(&f, MESH + 0x18, 1);
    put(&f, MESH + 0x1C, base + POLYGON);
    put(&f, MESH + 0x30, 4);
    put(&f, MESH + 0x34, base + POINTS);
    memcpy(f.bytes + POINTS, points, sizeof points);
    put(&f, POLYGON, 4);
    put(&f, POLYGON + 4, base + RING);
    put(&f, POLYGON + 0x18, base + SURFACE);
    put(&f, SURFACE, base + TEXTURE);
    for (unsigned i = 0; i < 4; ++i) {
        put(&f, RING + i * 4, base + CORNERS + i * 32);
        put(&f, CORNERS + i * 32, base + POINTS + i * 12);
        put(&f, CORNERS + i * 32 + 0x1C, i);
    }
    return f;
}

static void decode_layout(const jpt_geometry_layout_t* layout, uint32_t base) {
    static const uint16_t expected[][3] = { { 0, 1, 2 }, { 0, 2, 3 } };
    fixture_t f = fixture(base);
    jpt_geometry_packet_t p = { 0 };
    p.mesh = base + MESH;
    CHECK(jpt_geometry_decode(&p, layout, read_memory, &f));
    CHECK(p.point_count == 4 && p.triangle_count == 2 && !memcmp(p.triangles, expected, sizeof expected));
    put(&f, TEXTURE + 0x28, 0x8);
    CHECK(!jpt_geometry_decode(&p, layout, read_memory, &f) && !p.triangle_count);
    f = fixture(base);
    put(&f, CORNERS + 0x1C, 4);
    CHECK(!jpt_geometry_decode(&p, layout, read_memory, &f));
    f = fixture(base);
    put(&f, MESH + 0x30, UINT32_MAX);
    CHECK(!jpt_geometry_decode(&p, layout, read_memory, &f));
    f = fixture(base);
    put(&f, MESH + 0x34, UINT32_MAX - 12u);
    CHECK(!jpt_geometry_decode(&p, layout, read_memory, &f));
    f = fixture(base);
    put(&f, RING + 4, base + CORNERS + 2 * 32);
    put(&f, RING + 8, base + CORNERS + 32);
    CHECK(!jpt_geometry_decode(&p, layout, read_memory, &f));
    f = fixture(base);
    put(&f, POINTS, 0x7FC00000u);
    CHECK(!jpt_geometry_decode(&p, layout, read_memory, &f));
}

static void test_projection(float width) {
    const float pose[] = { 0.25f, 0.5f, -0.25f, 1, 0, 0, 0, 1 };
    const float points[][3] = { { -1, 2, -1 }, { 1, 2, -1 }, { -1, 2, 1 }, { 1, 2, 1 }, { -2, 4, -1 }, { 1, 4, 0 } };
    jpt_geometry_packet_t p = { 0 };
    float m[4][4];
    p.viewport[2] = width;
    p.viewport[3] = 480;
    p.scale[0] = width / 2.0f;
    p.scale[1] = -240;
    p.origin[0] = width / 2.0f;
    p.origin[1] = 240;
    p.near_clip = 0.25f;
    p.far_clip = 1;
    CHECK(jpt_geometry_presence(pose, p.object_to_camera));
    for (unsigned i = 0; i < 12; ++i) p.object_to_camera[i] *= 0.2f;
    CHECK(jpt_geometry_clip_matrix(&p, width, 480, m));
    for (unsigned i = 0; i < 6; ++i) {
        const float* v = points[i];
        float clip[4];
        for (unsigned j = 0; j < 4; ++j) clip[j] = m[j][0]*v[0] + m[j][1]*v[1] + m[j][2]*v[2] + m[j][3];
        float x = p.origin[0] + p.scale[0] * (v[0] + pose[0]) / (v[1] + pose[1]);
        float y = p.origin[1] + p.scale[1] * (v[2] + pose[2]) / (v[1] + pose[1]);
        CHECK(fabsf((clip[0] / clip[3] + 1) * width / 2 - x) <= 2.0f);
        CHECK(fabsf((1 - clip[1] / clip[3]) * 240 - y) <= 2.0f);
        CHECK(clip[2] >= 0 && clip[2] <= clip[3]);
    }
    CHECK(m[2][3] < 0.0f);
}

static void test_lifetime(void) {
    CHECK(!jpt_geometry_enabled() && !jpt_geometry_consume(1, 1));
    jpt_geometry_toggle();
    jpt_geometry_packet_t* p = jpt_geometry_capture();
    p->world = 1;
    jpt_geometry_publish(1);
    CHECK(!jpt_geometry_consume(2, 1));
    p->world = 2;
    jpt_geometry_publish(1);
    CHECK(jpt_geometry_consume(2, 1) && !jpt_geometry_consume(2, 1));
    jpt_geometry_publish(1);
    jpt_geometry_invalidate();
    CHECK(!jpt_geometry_consume(2, 1));
    jpt_geometry_publish(1);
    CHECK(jpt_geometry_consume(2, 7) && p->device == 7);
    jpt_geometry_publish(1);
    jpt_geometry_toggle();
    CHECK(!jpt_geometry_enabled() && !jpt_geometry_consume(2, 7));
}

static void invoke_mesh(uint32_t caller, int captured) {
    s_calls = 0;
    g_cur_func = caller;
    g_esp = s_stack;
    g_ecx = s_mesh;
    g_eax = 1; g_ebx = 2; g_edx = 3; g_esi = 4; g_edi = 5; g_ebp = 6;
    g_flag_k = 2; g_flag_a = 13; g_flag_b = 23; g_flag_cf = 1;
    recomp_func_t render = recomp_resolve(s_entry.va);
    CHECK(render == stable_entry);
    if (render) render();
    CHECK(s_calls == 1 && g_eax == 0xFACEu && g_esp == s_stack + 28u);
    const jpt_geometry_packet_t* packet = jpt_geometry_consume(jpt_session_world_generation(), 3);
    CHECK(!!packet == captured);
    if (packet) CHECK(packet->mesh == s_mesh && packet->lod == s_mesh && packet->frame == 9 && packet->triangle_count == 2);
}

static void test_guest_hook(const jpt_game_version_t* version, unsigned lift) {
    static const uint32_t mesh_types[] = { 0x0064C540u, 0x0064D7A8u, 0x0064F7A8u };
    static const uint32_t instance_types[] = { 0x0064B22Cu, 0x0064C490u, 0x0064E490u };
    static const uint32_t callers[] = { 0x00519B20u, 0x004FFAB0u, 0x00500FA0u };
    static const float viewport[2] = { 640, 480 };
    static const float projection[8] = { 320, 320, -240, 240, .1f, 1, 0, .01f };
    static const float presence[8] = { 6, 20, 9, 1, 0, 0, 0, 1 };
    static const float transform[12] = { .1f, 0, 0, 0, .1f, 0, 0, 0, .1f, 0, .5f, 0 };
    char error[250];
    jpt_profile_reset();
    CHECK(jpt_profile_activate(version, error, sizeof error));
    if (!jpt_active_profile()) return;
    const uint32_t base = sizeof(void*) == 4 ? (uint32_t)(uintptr_t)s_guest.bytes : 0x72220000u;
    s_guest = fixture(base);
    g_mem_base = (ptrdiff_t)((uintptr_t)s_guest.bytes - (uintptr_t)s_guest.base);
    s_mesh = base + MESH;
    s_renderer = base + 0x150u;
    s_stack = base + 0x770u;
    put(&s_guest, MESH, mesh_types[lift]);
    put(&s_guest, 0x80, instance_types[lift]);
    put(&s_guest, 0xA8, base + 0x800u);
    put(&s_guest, 0x80C, base + 0x830u);
    put(&s_guest, 0xAC, 0x246810ACu);
    put(&s_guest, 0xB0, s_renderer);
    put(&s_guest, 0xB8, base + 0x540u);
    float view[12];
    memcpy(view, transform, sizeof view);
    for (unsigned i = 0; i < 3; ++i) view[9u + i] -= .1f * presence[i];
    memcpy(s_guest.bytes + 0xBC, view, sizeof view);
    s_guest.bytes[0xF0] = 1;
    put(&s_guest, 0x150, base + 0x680u);
    put(&s_guest, 0x114, base + 0x120u);
    memcpy(s_guest.bytes + 0x120, presence, sizeof presence);
    memcpy(s_guest.bytes + 0x540 + 0x74, viewport, sizeof viewport);
    s_guest.bytes[0x540 + 0xA8] = 1;
    memcpy(s_guest.bytes + 0x540 + 0x104, projection, sizeof projection);
    memcpy(s_guest.bytes + 0x710, transform, sizeof transform);
    put(&s_guest, 0x774, base + 0x80u);
    put(&s_guest, 0x778, base + 0xB0u);
    put(&s_guest, 0x77C, base + 0xD0u);
    put(&s_guest, 0x780, base + 0x710u);
    jpt_session_level_begin(JPT_REASON_NEW_GAME, "be.scn", JPT_SOURCE_RETAIL);
    jpt_session_level_end(1, 0);
    s_hook_logs = 0;
    s_hook = original_mesh_render;
    s_entry = (override_entry_t){ GVA(0x005194F0), &s_hook, original_mesh_render, OVERRIDE_OPTIONAL, OVERRIDE_UNUSED };
    s_registry = (override_registry_t){ .entries = &s_entry, .count = 1, .target_verified = 1 };
    geometry_guest_install();
    CHECK(s_entry.state == OVERRIDE_INSTALLED && s_hook_logs == 0);
    invoke_mesh(callers[lift], 0);
    CHECK(s_hook_logs == 1);
    CHECK(key_policy(0x100, 0x7B, 0, 1, 0) == KEY_HOST_GEOMETRY && key_policy(0x100, 0x7A, 0, 1, 0) == KEY_TO_GAME);
    press(0, 1);
    press(1, 0);
    CHECK(!jpt_geometry_enabled());
    press(1, 1);
    char status[250];
    CHECK(jpt_geometry_status(status, sizeof status, "test") && strstr(status, "Aim the center"));
    invoke_mesh(callers[lift] + 4u, 0);
    s_guest.bytes[0x680 + 0x39] = 1;
    invoke_mesh(callers[lift], 0);
    s_guest.bytes[0x680 + 0x39] = 0;
    put(&s_guest, MESH, mesh_types[lift] + 4u);
    invoke_mesh(callers[lift], 0);
    put(&s_guest, MESH, mesh_types[lift]);
    s_guest.bytes[0x838] = 2;
    invoke_mesh(callers[lift], 0);
    s_guest.bytes[0x838] = 0;
    invoke_mesh(callers[lift], 1);
    CHECK(jpt_geometry_status(status, sizeof status, "test") && strstr(status, "246810AC"));
    {
        const jpt_geometry_stats_t* stats = jpt_geometry_stats();
        CHECK(stats->hooks == 5 && stats->scene_hooks == 4 && stats->candidates == 3 && stats->offered == 1);
        CHECK(stats->rejected[JPT_GEOMETRY_REJECT_PASS] == 2 && stats->rejected[JPT_GEOMETRY_REJECT_TYPE] == 1 &&
              stats->rejected[JPT_GEOMETRY_REJECT_MOVABLE] == 1);
        CHECK(strstr(status, "mesh calls 5 (scene 4) | candidates 3"));
    }
    CHECK(jpt_geometry_target(jpt_session_world_generation()) == base + 0x80u);
    press(1, 1);
    CHECK(!jpt_geometry_status(status, sizeof status, "test"));
}

static void test_aim(void) {
    static const float ring[][3] = { { -1, 4, 1 }, { 1, 4, 1 }, { 0, 4, .5f }, { 0, 4, -1 } };
    jpt_geometry_packet_t near_miss = { 0 }, exact = { 0 };
    near_miss.point_count = 4;
    near_miss.triangle_count = 1;
    memcpy(near_miss.points, ring, sizeof ring);
    near_miss.triangles[0][0] = 0;
    near_miss.triangles[0][1] = 1;
    near_miss.triangles[0][2] = 2;
    near_miss.object_to_camera[0] = near_miss.object_to_camera[4] = near_miss.object_to_camera[8] = .1f;
    near_miss.viewport[2] = 640;
    near_miss.viewport[3] = 480;
    near_miss.scale[0] = near_miss.origin[0] = 320;
    near_miss.scale[1] = -240;
    near_miss.origin[1] = 240;
    near_miss.near_clip = .1f;
    near_miss.far_clip = 1;
    near_miss.world = jpt_session_world_generation();
    near_miss.instance = 1;
    float gap = 1, depth = 0;
    CHECK(jpt_geometry_hit(&near_miss) == 0 && jpt_geometry_aim(&near_miss, &gap, &depth) && gap == 0 && depth > 0);
    exact = near_miss;
    exact.instance = 2;
    exact.triangles[0][2] = 3;
    exact.object_to_camera[10] = .3f;
    CHECK(jpt_geometry_hit(&exact) > 0);
    near_miss.object_to_camera[9] = 10;
    CHECK(jpt_geometry_aim(&near_miss, &gap, &depth) && gap > 1.0f);
    near_miss.object_to_camera[9] = 0;
    press(1, 1);
    CHECK(jpt_geometry_offer(&near_miss) && !jpt_geometry_offer(&near_miss));
    CHECK(jpt_geometry_offer(&exact));
    const jpt_geometry_packet_t* chosen = jpt_geometry_consume(near_miss.world, 1);
    CHECK(chosen && chosen->instance == 2);
    press(1, 1);
    CHECK(!jpt_geometry_enabled());
    geometry_guest_hotkey("Ctrl+F12", 1, 1, s_now + 1000u);
    geometry_guest_hotkey("Ctrl+F12", 1, 1, s_now + 1100u);
    CHECK(jpt_geometry_enabled());
    geometry_guest_hotkey("Ctrl+F12", 1, 1, s_now + 2000u);
    CHECK(!jpt_geometry_enabled());
    s_now += 2000u;
}

static void test_retail_picker(const jpt_game_version_t* version) {
    char path[180];
    snprintf(path, sizeof path, "game/versions/%s/data/be.GRF", version->id);
    FILE* fp = fopen(path, "rb");
    if (!fp) {
        printf("Retail geometry fixture unavailable for %s\n", version->id);
        return;
    }
    CHECK(fseek(fp, 0, SEEK_END) == 0);
    const long length = ftell(fp);
    uint8_t* bytes = length > 0 && length < 64 * 1024 * 1024 ? malloc((size_t)length) : NULL;
    const int loaded = bytes && fseek(fp, 0, SEEK_SET) == 0 && fread(bytes, 1, (size_t)length, fp) == (size_t)length;
    fclose(fp);
    CHECK(loaded);
    if (!loaded) {
        free(bytes);
        return;
    }
    size_t size = (size_t)length;
    if (jpt_szdd_is(bytes, size)) {
        uint8_t* expanded = jpt_szdd_expand(bytes, size, &size);
        free(bytes);
        bytes = expanded;
    }
    char reason[200];
    jpt_groff_t* grf = bytes ? jpt_groff_open("be.GRF", bytes, size, reason, sizeof reason) : NULL;
    CHECK(grf != NULL);
    int found = 0;
    if (grf) {
        for (unsigned index = 0; index < jpt_groff_object_count(grf); ++index) {
            jpt_groff_object_t object;
            jpt_groff_object(grf, index, &object);
            if (!object.name || strcmp(object.name, "TRckPlainsA-01")) continue;
            float* points = NULL;
            uint32_t* indices = NULL;
            unsigned n_points = 0, n_triangles = 0;
            found = 1;
            const int loaded_mesh = jpt_groff_object_mesh(grf, index, &points, &n_points, &indices, &n_triangles);
            CHECK(loaded_mesh && n_points <= JPT_GEOMETRY_POINTS && n_triangles <= JPT_GEOMETRY_TRIANGLES);
            if (loaded_mesh && n_triangles && n_points <= JPT_GEOMETRY_POINTS && n_triangles <= JPT_GEOMETRY_TRIANGLES) {
                jpt_geometry_packet_t p = { 0 };
                p.instance = index + 1;
                p.world = jpt_session_world_generation();
                p.point_count = n_points;
                p.triangle_count = n_triangles;
                p.object_to_camera[0] = p.object_to_camera[4] = p.object_to_camera[8] = .01f;
                p.viewport[2] = 640; p.viewport[3] = 480;
                p.scale[0] = p.origin[0] = 320;
                p.scale[1] = -240; p.origin[1] = 240;
                p.near_clip = .01f; p.far_clip = 1;
                memcpy(p.points, points, n_points * sizeof p.points[0]);
                for (unsigned i = 0; i < n_triangles; ++i)
                    for (unsigned j = 0; j < 3; ++j) p.triangles[i][j] = (uint16_t)indices[i * 3 + j];
                for (unsigned i = 0; i < 3; ++i)
                    p.object_to_camera[9 + i] = -.01f * (p.points[indices[0]][i] + p.points[indices[1]][i] + p.points[indices[2]][i]) / 3;
                p.object_to_camera[10] += .6f;
                press(1, 1);
                CHECK(jpt_geometry_offer(&p));
                p.instance++;
                p.object_to_camera[10] -= .2f;
                CHECK(jpt_geometry_offer(&p));
                p.instance++;
                p.object_to_camera[9] += 1;
                CHECK(!jpt_geometry_offer(&p));
                const jpt_geometry_packet_t* chosen = jpt_geometry_consume(p.world, 1);
                CHECK(chosen && chosen->instance == p.instance - 1);
                press(1, 1);
            }
            free(points);
            free(indices);
            break;
        }
        jpt_groff_close(grf);
    }
    CHECK(found);
    free(bytes);
}

static void test_player_build_keeps_lifted_render(const jpt_game_version_t* version) {
    char error[250];
    jpt_profile_reset();
    CHECK(jpt_profile_activate(version, error, sizeof error));
    if (!jpt_active_profile()) return;
    s_hook = original_mesh_render;
    s_entry = (override_entry_t){ GVA(0x005194F0), &s_hook, original_mesh_render, OVERRIDE_OPTIONAL, OVERRIDE_UNUSED };
    s_registry = (override_registry_t){ .entries = &s_entry, .count = 1, .target_verified = 1 };
    geometry_guest_install();
    CHECK(s_entry.state == OVERRIDE_UNUSED && s_hook == original_mesh_render);
}

int main(void) {
    press(1, 1);
    CHECK(!jpt_geometry_allowed() && !jpt_geometry_enabled());
    for (unsigned i = 0; i < JPT_GAME_VERSION_COUNT; ++i) test_player_build_keeps_lifted_render(&jpt_game_versions[i]);
    jpt_geometry_allow(1);
    for (unsigned i = 0; i < JPT_GAME_VERSION_COUNT; ++i) {
        const char* lift = jpt_game_versions[i].lift;
        unsigned profile = !strcmp(lift, "lift116") ? 0u : !strcmp(lift, "lift_es117") ? 1u : 2u;
        const jpt_geometry_layout_t* layout = jpt_geometry_layout(profile);
        CHECK(layout && jpt_game_version_playable(&jpt_game_versions[i]));
        decode_layout(layout, 0x00400000u);
        decode_layout(layout, 0x72340000u);
        test_guest_hook(&jpt_game_versions[i], profile);
        test_retail_picker(&jpt_game_versions[i]);
    }
    CHECK(!jpt_geometry_layout(3));
    test_projection(640);
    test_projection(854);
    test_lifetime();
    test_aim();
    printf("%u checks, %u failures\n", checks, failures);
    return failures != 0;
}
