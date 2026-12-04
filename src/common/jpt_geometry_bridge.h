#ifndef JPT_GEOMETRY_BRIDGE_H
#define JPT_GEOMETRY_BRIDGE_H

#include <stdint.h>
#include <stddef.h>

#define JPT_GEOMETRY_POINTS 1024u
#define JPT_GEOMETRY_TRIANGLES 2048u
#define JPT_GEOMETRY_CORNERS 32u
#define JPT_GEOMETRY_RESELECT_FRAMES 45u
#define JPT_GEOMETRY_EDGE_INDICES (6u * JPT_GEOMETRY_TRIANGLES)

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t mesh, instance, name, lod, world, frame, device, revision;
    float object_to_world[12], world_to_camera[12], object_to_camera[12];
    float viewport[4], scale[2], origin[2], near_clip, far_clip, inv_z;
    uint32_t point_count, triangle_count;
    float points[JPT_GEOMETRY_POINTS][3];
    uint16_t triangles[JPT_GEOMETRY_TRIANGLES][3];
} jpt_geometry_packet_t;

typedef struct {
    uint8_t mesh_polygons, mesh_points, polygon_stride, polygon_corners;
    uint8_t polygon_flags, polygon_surface, corner_point, corner_index;
    uint8_t surface_texture, texture_flags;
    uint32_t occluder_mask, transparency_mask;
} jpt_geometry_layout_t;

typedef int (*jpt_geometry_read_fn)(void*, uint32_t, void*, uint32_t);

typedef enum {
    JPT_GEOMETRY_REJECT_PASS,
    JPT_GEOMETRY_REJECT_TYPE,
    JPT_GEOMETRY_REJECT_MOVABLE,
    JPT_GEOMETRY_REJECT_CAMERA,
    JPT_GEOMETRY_REJECT_DECODE,
    JPT_GEOMETRY_REJECT_COUNT
} jpt_geometry_reject_t;

typedef struct {
    unsigned hooks, scene_hooks, candidates, offered, rejected[JPT_GEOMETRY_REJECT_COUNT];
} jpt_geometry_stats_t;

const jpt_geometry_layout_t* jpt_geometry_layout(unsigned lift);

int jpt_geometry_read(jpt_geometry_read_fn read, void* ctx, uint32_t base, uint32_t offset, void* out, uint32_t size);
int jpt_geometry_decode(jpt_geometry_packet_t* out, const jpt_geometry_layout_t* layout, jpt_geometry_read_fn read, void* ctx);
int jpt_geometry_presence(const float presence[8], float matrix[12]);
int jpt_geometry_clip_matrix(const jpt_geometry_packet_t* packet, float target_w, float target_h, float out[4][4]);
void jpt_geometry_edges(const jpt_geometry_packet_t* packet, uint16_t indices[JPT_GEOMETRY_EDGE_INDICES]);
int jpt_geometry_same_mesh(const jpt_geometry_packet_t* a, const jpt_geometry_packet_t* b);
float jpt_geometry_hit(const jpt_geometry_packet_t* packet);
int jpt_geometry_aim(const jpt_geometry_packet_t* packet, float* gap, float* depth);
int jpt_geometry_enabled(void);
/* The geometry view is a development diagnostic: no player build allows it; only tests do. */
void jpt_geometry_allow(int allowed);
int jpt_geometry_allowed(void);
int jpt_geometry_toggle(void);
int jpt_geometry_debounce(uint32_t now_ms);
const jpt_geometry_stats_t* jpt_geometry_stats(void);
void jpt_geometry_count_hook(int scene);
void jpt_geometry_count_candidate(void);
void jpt_geometry_count_reject(jpt_geometry_reject_t reason);
void jpt_geometry_invalidate(void);
uint32_t jpt_geometry_revision(void);
jpt_geometry_packet_t* jpt_geometry_capture(void);
void jpt_geometry_publish(int accepted);
uint32_t jpt_geometry_target(uint32_t world);
int jpt_geometry_offer(const jpt_geometry_packet_t* packet);
const jpt_geometry_packet_t* jpt_geometry_consume(uint32_t world, uint32_t device);
int jpt_geometry_uploaded(void);
int jpt_geometry_submitted(void);
int jpt_geometry_status(char* text, size_t size, const char* renderer);

#ifdef __cplusplus
}
#endif

#endif
