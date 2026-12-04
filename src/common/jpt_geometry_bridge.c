#include "jpt_geometry_bridge.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct { uint32_t count, data; } guest_array_t;

const jpt_geometry_layout_t* jpt_geometry_layout(unsigned lift) {
    static const jpt_geometry_layout_t layouts[] = {
        { 0x18, 0x30, 0x28, 0, 0x1C, 0x18, 0, 0x1C, 0, 0x28, 1, 0x48 },
        { 0x18, 0x30, 0x28, 0, 0x1C, 0x18, 0, 0x1C, 0, 0x28, 1, 0x48 },
        { 0x18, 0x30, 0x28, 0, 0x1C, 0x18, 0, 0x1C, 0, 0x28, 1, 0x48 },
    };
    return lift < sizeof layouts / sizeof layouts[0] ? &layouts[lift] : NULL;
}

int jpt_geometry_read(jpt_geometry_read_fn read, void* ctx, uint32_t base, uint32_t offset, void* out, uint32_t size) {
    return base && offset <= UINT32_MAX - base && size && size - 1u <= UINT32_MAX - base - offset &&
           read(ctx, base + offset, out, size);
}

static int finite_values(const float* v, unsigned count) {
    for (unsigned i = 0; i < count; ++i)
        if (!isfinite(v[i]) || fabsf(v[i]) > 1.0e8f) return 0;
    return 1;
}

static double turn(const float a[3], const float b[3], const float c[3], unsigned x, unsigned y) {
    return ((double)b[x] - a[x]) * ((double)c[y] - a[y]) - ((double)b[y] - a[y]) * ((double)c[x] - a[x]);
}

static int convex_ring(const jpt_geometry_packet_t* packet, const uint16_t* corners, uint32_t count) {
    const float* first = packet->points[corners[0]];
    const float* second = packet->points[corners[1]];
    const float* third = packet->points[corners[2]];
    double normal[3];
    unsigned axis = 0;
    for (unsigned i = 0; i < 3; ++i) {
        normal[i] = turn(first, second, third, (i + 1u) % 3u, (i + 2u) % 3u);
        if (fabs(normal[i]) > fabs(normal[axis])) axis = i;
    }
    const double area = normal[axis];
    if (fabs(area) < 1.0e-9) return 0;
    const unsigned x = (axis + 1u) % 3u, y = (axis + 2u) % 3u;
    for (uint32_t i = 0; i < count; ++i) {
        const float* point = packet->points[corners[i]];
        const float* next = packet->points[corners[(i + 1u) % count]];
        double plane = 0.0;
        for (unsigned j = 0; j < 3; ++j) plane += normal[j] * ((double)point[j] - first[j]);
        if (fabs(plane) > fabs(area) * 1.0e-4) return 0;
        for (uint32_t j = 2; j < count; ++j)
            if (turn(point, next, packet->points[corners[(i + j) % count]], x, y) / area <= 1.0e-9) return 0;
    }
    return 1;
}

static int read_polygon(jpt_geometry_packet_t* out, const jpt_geometry_layout_t* layout, jpt_geometry_read_fn read, void* ctx,
                        uint32_t base, uint32_t offset, guest_array_t points) {
    uint32_t flags, surface, texture, texture_flags;
    guest_array_t ring;
    uint16_t corners[JPT_GEOMETRY_CORNERS];
    if (!jpt_geometry_read(read, ctx, base, offset + layout->polygon_flags, &flags, sizeof flags)) return 0;
    if (flags & layout->occluder_mask) return 1;
    if (!jpt_geometry_read(read, ctx, base, offset + layout->polygon_corners, &ring, sizeof ring) ||
        ring.count < 3u || ring.count > JPT_GEOMETRY_CORNERS || ring.count - 2u > JPT_GEOMETRY_TRIANGLES - out->triangle_count ||
        !jpt_geometry_read(read, ctx, base, offset + layout->polygon_surface, &surface, sizeof surface) ||
        !jpt_geometry_read(read, ctx, surface, layout->surface_texture, &texture, sizeof texture) ||
        !jpt_geometry_read(read, ctx, texture, layout->texture_flags, &texture_flags, sizeof texture_flags)) return 0;
    if (texture_flags & layout->transparency_mask) return 1;
    for (uint32_t i = 0; i < ring.count; ++i) {
        uint32_t corner, point, index;
        if (!jpt_geometry_read(read, ctx, ring.data, i * 4u, &corner, sizeof corner) ||
            !jpt_geometry_read(read, ctx, corner, layout->corner_point, &point, sizeof point) ||
            !jpt_geometry_read(read, ctx, corner, layout->corner_index, &index, sizeof index) ||
            index >= points.count || point != points.data + index * 12u) return 0;
        corners[i] = (uint16_t)index;
    }
    if (!convex_ring(out, corners, ring.count)) return 1;
    for (uint32_t i = 2; i < ring.count; ++i) {
        uint16_t* triangle = out->triangles[out->triangle_count++];
        triangle[0] = corners[0];
        triangle[1] = corners[i - 1u];
        triangle[2] = corners[i];
    }
    return 1;
}

int jpt_geometry_decode(jpt_geometry_packet_t* out, const jpt_geometry_layout_t* layout, jpt_geometry_read_fn read, void* ctx) {
    guest_array_t points, polygons;
    out->point_count = 0;
    out->triangle_count = 0;
    if (!jpt_geometry_read(read, ctx, out->mesh, layout->mesh_points, &points, sizeof points) ||
        !jpt_geometry_read(read, ctx, out->mesh, layout->mesh_polygons, &polygons, sizeof polygons) ||
        points.count < 3u || points.count > JPT_GEOMETRY_POINTS || !polygons.count || polygons.count > JPT_GEOMETRY_TRIANGLES ||
        !jpt_geometry_read(read, ctx, points.data, 0, out->points, points.count * 12u)) return 0;
    for (uint32_t i = 0; i < points.count; ++i)
        if (!finite_values(out->points[i], 3)) return 0;
    for (uint32_t i = 0; i < polygons.count; ++i) {
        if (!read_polygon(out, layout, read, ctx, polygons.data, i * layout->polygon_stride, points)) {
            out->triangle_count = 0;
            return 0;
        }
    }
    out->point_count = out->triangle_count ? points.count : 0u;
    return out->point_count != 0;
}

int jpt_geometry_presence(const float p[8], float m[12]) {
    float w = p[3], x = p[4], y = p[5], z = p[6], s = p[7];
    if (!finite_values(p, 8) || s <= 0.0f || fabsf(w*w + x*x + y*y + z*z - 1.0f) > 0.005f) return 0;
    m[0] = s * (1.0f - 2.0f * (y*y + z*z));
    m[1] = s * (2.0f * (x*y + w*z));
    m[2] = s * (2.0f * (x*z - w*y));
    m[3] = s * (2.0f * (x*y - w*z));
    m[4] = s * (1.0f - 2.0f * (x*x + z*z));
    m[5] = s * (2.0f * (y*z + w*x));
    m[6] = s * (2.0f * (x*z + w*y));
    m[7] = s * (2.0f * (y*z - w*x));
    m[8] = s * (1.0f - 2.0f * (x*x + y*y));
    memcpy(m + 9, p, 3u * sizeof(float));
    return 1;
}

int jpt_geometry_clip_matrix(const jpt_geometry_packet_t* p, float width, float height, float out[4][4]) {
    if (!finite_values(p->object_to_camera, 12) || !finite_values(p->scale, 2) || !finite_values(p->origin, 2) ||
        !finite_values(p->viewport, 4) || p->viewport[2] < 1 || p->viewport[3] < 1 ||
        !isfinite(width) || !isfinite(height) || width < 1.0f || height < 1.0f ||
        !(p->near_clip > 0.0f && p->near_clip < p->far_clip && p->far_clip <= 1.0f)) return 0;
    const float x_scale = 2.0f / p->viewport[2], y_scale = 2.0f / p->viewport[3];
    const float center_x = x_scale * (p->origin[0] + p->viewport[0]) + 1.0f / width - 1.0f;
    const float center_y = 1.0f - y_scale * (p->origin[1] + p->viewport[1]) - 1.0f / height;
    /* Depth is for homogeneous clipping only. The diagnostic binds no depth attachment. */
    const float z_scale = p->far_clip / (p->far_clip - p->near_clip);
    for (unsigned i = 0; i < 4; ++i) {
        const float* m = p->object_to_camera + 3u * i;
        out[0][i] = x_scale * p->scale[0] * m[0] + center_x * m[1];
        out[1][i] = -y_scale * p->scale[1] * m[2] + center_y * m[1];
        out[2][i] = z_scale * (m[1] - (i == 3u ? p->near_clip : 0.0f));
        out[3][i] = m[1];
    }
    return 1;
}

void jpt_geometry_edges(const jpt_geometry_packet_t* p, uint16_t edges[JPT_GEOMETRY_EDGE_INDICES]) {
    for (uint32_t i = 0; i < p->triangle_count; ++i) {
        const uint16_t* tri = p->triangles[i];
        for (unsigned j = 0; j < 3; ++j) {
            *edges++ = tri[j];
            *edges++ = tri[(j + 1u) % 3u];
        }
    }
}

int jpt_geometry_same_mesh(const jpt_geometry_packet_t* a, const jpt_geometry_packet_t* b) {
    return a->point_count <= JPT_GEOMETRY_POINTS && a->triangle_count <= JPT_GEOMETRY_TRIANGLES &&
           a->mesh == b->mesh && a->instance == b->instance && a->lod == b->lod && a->world == b->world &&
           a->device == b->device && a->revision == b->revision && a->point_count == b->point_count && a->triangle_count == b->triangle_count &&
           !memcmp(a->points, b->points, a->point_count * sizeof a->points[0]) &&
           !memcmp(a->triangles, b->triangles, a->triangle_count * sizeof a->triangles[0]);
}

float jpt_geometry_hit(const jpt_geometry_packet_t* p) {
    float projected[JPT_GEOMETRY_POINTS][3], nearest = 0;
    const float* m = p->object_to_camera;
    if (p->point_count > JPT_GEOMETRY_POINTS || p->triangle_count > JPT_GEOMETRY_TRIANGLES ||
        p->scale[0] == 0 || p->scale[1] == 0) return 0;
    const float sx = (p->viewport[2] * .5f - p->origin[0]) / p->scale[0];
    const float sz = (p->viewport[3] * .5f - p->origin[1]) / p->scale[1];
    /* Shear the center ray onto +Y so the triangle test can use X/Z barycentrics. */
    for (uint32_t i = 0; i < p->point_count; ++i) {
        const float* v = p->points[i];
        const float y = v[0]*m[1] + v[1]*m[4] + v[2]*m[7] + m[10];
        projected[i][0] = v[0]*m[0] + v[1]*m[3] + v[2]*m[6] + m[9] - sx*y;
        projected[i][1] = v[0]*m[2] + v[1]*m[5] + v[2]*m[8] + m[11] - sz*y;
        projected[i][2] = y;
    }
    for (uint32_t i = 0; i < p->triangle_count; ++i) {
        const uint16_t* t = p->triangles[i];
        if (t[0] >= p->point_count || t[1] >= p->point_count || t[2] >= p->point_count) return 0;
        const float *a = projected[t[0]], *b = projected[t[1]], *c = projected[t[2]];
        const float wa = b[0]*c[1] - b[1]*c[0];
        const float wb = c[0]*a[1] - c[1]*a[0];
        const float wc = a[0]*b[1] - a[1]*b[0];
        const float sum = wa + wb + wc;
        if (sum == 0 || ((wa < 0 || wb < 0 || wc < 0) && (wa > 0 || wb > 0 || wc > 0))) continue;
        const float depth = (wa*a[2] + wb*b[2] + wc*c[2]) / sum;
        if (depth >= p->near_clip && depth <= p->far_clip && (!nearest || depth < nearest)) nearest = depth;
    }
    return nearest;
}

int jpt_geometry_aim(const jpt_geometry_packet_t* p, float* gap, float* depth) {
    const float* m = p->object_to_camera;
    float low[2] = { 1.0e30f, 1.0e30f }, high[2] = { -1.0e30f, -1.0e30f };
    *depth = 0;
    if (p->point_count > JPT_GEOMETRY_POINTS || p->scale[0] == 0 || p->scale[1] == 0) return 0;
    const float sx = (p->viewport[2] * .5f - p->origin[0]) / p->scale[0];
    const float sz = (p->viewport[3] * .5f - p->origin[1]) / p->scale[1];
    for (uint32_t i = 0; i < p->point_count; ++i) {
        const float* v = p->points[i];
        const float y = v[0]*m[1] + v[1]*m[4] + v[2]*m[7] + m[10];
        if (y < p->near_clip || y > p->far_clip) continue;
        const float a = (v[0]*m[0] + v[1]*m[3] + v[2]*m[6] + m[9]) / y - sx;
        const float b = (v[0]*m[2] + v[1]*m[5] + v[2]*m[8] + m[11]) / y - sz;
        if (a < low[0]) low[0] = a;
        if (a > high[0]) high[0] = a;
        if (b < low[1]) low[1] = b;
        if (b > high[1]) high[1] = b;
        if (!*depth || y < *depth) *depth = y;
    }
    if (!*depth) return 0;
    const float gx = low[0] > 0 ? low[0] : high[0] < 0 ? -high[0] : 0;
    const float gz = low[1] > 0 ? low[1] : high[1] < 0 ? -high[1] : 0;
    *gap = sqrtf(gx * gx + gz * gz);
    return 1;
}

static struct {
    jpt_geometry_packet_t packet;
    jpt_geometry_stats_t stats;
    float hit;
    int allowed, enabled, pending, accepted, submitted, chord_seen;
    unsigned uploads, draw_notices, generation, age;
    uint32_t selected, chord_ms;
} s_geometry;

int jpt_geometry_enabled(void) { return s_geometry.enabled; }

void jpt_geometry_allow(int allowed) {
    s_geometry.allowed = allowed != 0;
    if (!s_geometry.allowed && s_geometry.enabled) jpt_geometry_toggle();
}

int jpt_geometry_allowed(void) { return s_geometry.allowed; }

int jpt_geometry_toggle(void) {
    s_geometry.enabled = !s_geometry.enabled;
    jpt_geometry_invalidate();
    s_geometry.uploads = s_geometry.draw_notices = 0;
    memset(&s_geometry.stats, 0, sizeof s_geometry.stats);
    return s_geometry.enabled;
}

int jpt_geometry_debounce(uint32_t now_ms) {
    if (s_geometry.chord_seen && now_ms - s_geometry.chord_ms < 250u) return 1;
    s_geometry.chord_seen = 1;
    s_geometry.chord_ms = now_ms;
    return 0;
}

const jpt_geometry_stats_t* jpt_geometry_stats(void) { return &s_geometry.stats; }
void jpt_geometry_count_hook(int scene) {
    ++s_geometry.stats.hooks;
    s_geometry.stats.scene_hooks += scene != 0;
}
void jpt_geometry_count_candidate(void) { ++s_geometry.stats.candidates; }
void jpt_geometry_count_reject(jpt_geometry_reject_t reason) {
    if ((unsigned)reason < JPT_GEOMETRY_REJECT_COUNT) ++s_geometry.stats.rejected[reason];
}

void jpt_geometry_invalidate(void) {
    s_geometry.pending = 0;
    s_geometry.accepted = 0;
    s_geometry.packet.point_count = 0;
    s_geometry.selected = 0;
    s_geometry.submitted = 0;
    s_geometry.age = 0;
    if (s_geometry.enabled) ++s_geometry.generation;
}

uint32_t jpt_geometry_revision(void) { return s_geometry.generation; }
jpt_geometry_packet_t* jpt_geometry_capture(void) { return &s_geometry.packet; }

void jpt_geometry_publish(int accepted) {
    if (!s_geometry.pending || accepted > 0) {
        s_geometry.accepted = accepted;
        s_geometry.pending = accepted > 0;
    }
}

uint32_t jpt_geometry_target(uint32_t world) {
    return s_geometry.packet.world == world ? s_geometry.selected : 0;
}

int jpt_geometry_offer(const jpt_geometry_packet_t* p) {
    if (!s_geometry.enabled) return 0;
    const uint32_t target = jpt_geometry_target(p->world);
    if (target && target != p->instance) return 0;
    float score = 0;
    if (!target) {
        score = jpt_geometry_hit(p);
        if (!score) {
            float gap, depth;
            if (jpt_geometry_aim(p, &gap, &depth)) score = (gap > 0 ? 4.0f + gap : 2.0f) + depth;
        }
    }
    if (!target && (!score || (s_geometry.pending && p->world == s_geometry.packet.world && score >= s_geometry.hit))) return 0;
    s_geometry.hit = score;
    s_geometry.packet = *p;
    ++s_geometry.stats.offered;
    jpt_geometry_publish(1);
    return 1;
}

const jpt_geometry_packet_t* jpt_geometry_consume(uint32_t world, uint32_t device) {
    if (!s_geometry.enabled) return NULL;
    int ready = s_geometry.pending && s_geometry.packet.world == world;
    s_geometry.pending = 0;
    if (!ready) {
        s_geometry.selected = 0;
        if (s_geometry.packet.world != world || s_geometry.accepted > 0) s_geometry.accepted = 0;
        return NULL;
    }
    if (s_geometry.selected != s_geometry.packet.instance) {
        s_geometry.submitted = 0;
        s_geometry.age = 0;
    }
    s_geometry.selected = ++s_geometry.age < JPT_GEOMETRY_RESELECT_FRAMES ? s_geometry.packet.instance : 0;
    s_geometry.packet.device = device;
    s_geometry.packet.revision = s_geometry.generation;
    return &s_geometry.packet;
}

int jpt_geometry_uploaded(void) { return ++s_geometry.uploads <= 12u; }
int jpt_geometry_submitted(void) {
    if (!s_geometry.enabled || s_geometry.submitted) return 0;
    s_geometry.submitted = 1;
    if (s_geometry.draw_notices >= 12u) return 0;
    ++s_geometry.draw_notices;
    return 1;
}

int jpt_geometry_status(char* text, size_t size, const char* renderer) {
    if (!s_geometry.enabled) return 0;
    const jpt_geometry_packet_t* p = &s_geometry.packet;
    const jpt_geometry_stats_t* t = &s_geometry.stats;
    const int ready = s_geometry.accepted > 0;
    int used = snprintf(text, size, "Geometry ON | %s | %s\n", renderer,
                        ready ? (s_geometry.submitted ? "drawing" : "captured") : "no object aimed yet");
    if (used < 0 || (size_t)used >= size) return 1;
    if (ready)
        used += snprintf(text + used, size - (size_t)used, "Object %08X | mesh %08X | %u vertices | %u triangles | %u uploads\n",
                         p->name ? p->name : p->instance, p->mesh, p->point_count, p->triangle_count, s_geometry.uploads);
    else
        used += snprintf(text + used, size - (size_t)used, "Aim the center of the screen at a solid, stationary object\n");
    if (used > 0 && (size_t)used < size)
        snprintf(text + used, size - (size_t)used,
                 "mesh calls %u (scene %u) | candidates %u | skipped: pass %u, type %u, moving %u, camera %u, decode %u",
                 t->hooks, t->scene_hooks, t->candidates, t->rejected[JPT_GEOMETRY_REJECT_PASS],
                 t->rejected[JPT_GEOMETRY_REJECT_TYPE], t->rejected[JPT_GEOMETRY_REJECT_MOVABLE],
                 t->rejected[JPT_GEOMETRY_REJECT_CAMERA], t->rejected[JPT_GEOMETRY_REJECT_DECODE]);
    return 1;
}
