#ifndef MINIMAP_TERRAIN_H
#define MINIMAP_TERRAIN_H

#include <stddef.h>
#include <stdint.h>

#include "jpt_groff.h"
#include "minimap.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MM_TERRAIN_VERSION 4
#define MM_TERRAIN_ROWS_MAX 2048
#define MM_TERRAIN_COLS_MAX 2048
#define MM_TERRAIN_CELLS_MAX (MM_TERRAIN_ROWS_MAX * MM_TERRAIN_COLS_MAX)
#define MM_TERRAIN_METERS_PER_CELL 0.75f

typedef int (*minimap_terrain_texhw_fn)(void* user, const char* texture, char* path, size_t cap);

typedef struct {
    int has_root; /* the world's terrain square, which the base texture covers */
    float root_min_x, root_min_y, root_max_x, root_max_y;
    int max_side, review;
} minimap_terrain_source_t;

typedef struct {
    char name[JPT_GROFF_TEXT_MAX];
    double cells;
    int base;
} minimap_terrain_contribution_t;

typedef struct {
    int cols, rows;
    float min_x, min_y, max_x, max_y;
    uint32_t* cells; /* 0xAARRGGBB, rows from north; alpha 0 outside the land */
    int materials;   /* terrain textures resolved */
    int missing;     /* terrain textures that could not be resolved */
    int triangles;   /* textured terrain triangles drawn */
    int cache;       /* 0: none, 1: read from the cache, 2: written to the cache */
    size_t cache_bytes;
    char source[24]; /* "package", "game", "the level" */
    char note[128];  /* why it is absent, or how it was made */
    unsigned serial; /* changes with the raster */
    uint16_t* contributors;
    minimap_terrain_contribution_t* contributions;
    unsigned contribution_count;
} minimap_terrain_t;

/* The cache folder, <user data>/cache; generation and the cache are off until it is set. */
void minimap_terrain_set_cache_dir(const char* dir);
void minimap_terrain_configure(int enabled);
int minimap_terrain_enabled(void);
/* Forgets the level's raster and its key (session end, or a new game). */
void minimap_terrain_reset(void);

/* The level whose world was loaded: its key (the scene or world name), the world's own name, the world bytes as the game
 * reads them, and the files beside it. Only the world and the level's map are needed for a raster; without any texture
 * source it is absent and the geometric map holds. */
void minimap_terrain_level(const char* level_key, const char* world_key, const char* world_path, const jpt_groff_t* world,
                           const uint8_t* world_bytes, size_t world_size);
void minimap_terrain_world_loaded(const char* path, const jpt_groff_t* world, const uint8_t* bytes, size_t size);
void minimap_terrain_level_ready(const char* scene, unsigned generation, int ok);
void minimap_terrain_set_review(int enabled, int max_side);

const minimap_terrain_t* minimap_terrain_get(const char* level_id);

/* The colour of a world position in the raster; 0 outside it or where it is transparent. */
int minimap_terrain_cell(const minimap_terrain_t* terrain, float x, float y, uint32_t* argb);
int minimap_terrain_polygon(const minimap_frame_t* frame, const minimap_terrain_t* terrain, minimap_point_t out[MM_CLIP_MAX]);

/* The raster itself, apart for the tests: the level's map gives the grid, the world's textures its colours. pid or swp may
 * be NULL: texhw pictures then stand for the textures. */
int minimap_terrain_build(const jpt_groff_t* world, const uint8_t* pid, size_t pid_size, const uint8_t* swp, size_t swp_size,
                          const minimap_bounds_t* bounds, const minimap_level_map_t* map, const minimap_terrain_source_t* source,
                          minimap_terrain_texhw_fn texhw, void* user, minimap_terrain_t* out);
void minimap_terrain_free(minimap_terrain_t* terrain);

#ifdef __cplusplus
}
#endif

#endif
