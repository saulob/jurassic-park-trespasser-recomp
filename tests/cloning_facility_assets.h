/* Cloning Facility's own textures from its texture set (.pid/.swp), found by name as the engine finds them, for renderer tests.
 * The package is not part of the repository: build/user_data/custom_levels/Cloning-Facility when installed, or
 * TRESPASSER_TEST_CLONING_FACILITY_DATA naming its data folder. */
#ifndef CLONING_FACILITY_ASSETS_H
#define CLONING_FACILITY_ASSETS_H

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "jpt_groff.h"

typedef struct {
    uint32_t width, height;
    int alpha; /* ARGB4444 when set, else RGB565 */
    uint16_t* texels;
} cf_texture_t;

static const char* cf_data_folder(void) {
    const char* folder = getenv("TRESPASSER_TEST_CLONING_FACILITY_DATA");
    return folder && folder[0] ? folder : "build/user_data/custom_levels/Cloning-Facility/TI~levels/data";
}

static uint8_t* cf_read(const char* folder, const char* name, size_t* size) {
    char path[1024];
    FILE* f;
    uint8_t* bytes = NULL;
    long n = 0;
    snprintf(path, sizeof path, "%s/%s", folder, name);
    if ((f = fopen(path, "rb")) == NULL) return NULL;
    if (fseek(f, 0, SEEK_END) == 0 && (n = ftell(f)) > 0 && fseek(f, 0, SEEK_SET) == 0 && (bytes = (uint8_t*)malloc((size_t)n)) != NULL &&
        fread(bytes, 1, (size_t)n, f) != (size_t)n) {
        free(bytes);
        bytes = NULL;
    }
    fclose(f);
    if (bytes) *size = (size_t)n;
    return bytes;
}

static int cf_name_ends(const char* name, const char* tail) {
    size_t n = strlen(name), t = strlen(tail);
    if (t > n) return 0;
    for (size_t i = 0; i < t; i++)
        if (tolower((unsigned char)name[n - t + i]) != tolower((unsigned char)tail[i])) return 0;
    return 1;
}

static int cf_pixels(const char* folder, const jpt_texture_set_t* set, const jpt_texture_entry_t* e, cf_texture_t* out) {
    char path[1024];
    const uint32_t bpp = e->depth / 8u;
    uint8_t* rows = (uint8_t*)malloc((size_t)e->pitch * e->height);
    uint32_t palette[256];
    unsigned colours = 0;
    FILE* f;
    int ok = 0;
    snprintf(path, sizeof path, "%s/TI~ClnFcty-130.swp", folder);
    if (!rows || (bpp != 1 && !(bpp == 2 && e->transparent == 8)) || e->width * bpp > e->pitch) goto done;
    if (bpp == 1 && !jpt_texture_set_palette(set, e->palette, palette, 256, &colours)) goto done;
    if ((f = fopen(path, "rb")) == NULL) goto done;
    ok = fseek(f, (long)e->offset, SEEK_SET) == 0 && fread(rows, 1, (size_t)e->pitch * e->height, f) == (size_t)e->pitch * e->height;
    fclose(f);
    if (!ok || (out->texels = (uint16_t*)malloc((size_t)e->width * e->height * 2u)) == NULL) {
        ok = 0;
        goto done;
    }
    out->width = e->width;
    out->height = e->height;
    out->alpha = bpp == 2;
    for (uint32_t y = 0; y < e->height; y++)
        for (uint32_t x = 0; x < e->width; x++) {
            const uint8_t* p = rows + (size_t)y * e->pitch + x * bpp;
            uint16_t texel = (uint16_t)(p[0] | (bpp == 2 ? p[1] << 8 : 0));
            if (bpp == 1) {
                const uint32_t c = p[0] < colours ? palette[p[0]] : 0;
                texel = (uint16_t)(((c >> 19) & 0x1Fu) << 11 | ((c >> 10) & 0x3Fu) << 5 | ((c >> 3) & 0x1Fu));
            }
            out->texels[(size_t)y * e->width + x] = texel;
        }
done:
    free(rows);
    return ok;
}

/* The texture of the level whose file name ends with name (Map\ti~clnfcty\<name>). 0: the package or the texture is not there. */
static int cf_texture(const char* name, cf_texture_t* out) {
    const char* folder = cf_data_folder();
    size_t grf_size = 0, pid_size = 0;
    uint8_t* grf = cf_read(folder, "TI~ClnFcty.grf", &grf_size);
    uint8_t* pid = cf_read(folder, "TI~ClnFcty-130.pid", &pid_size);
    char problem[256];
    jpt_groff_t* world = grf ? jpt_groff_open("TI~ClnFcty.grf", grf, grf_size, problem, sizeof problem) : NULL;
    jpt_texture_set_t* set = pid ? jpt_texture_set_open(pid, pid_size) : NULL;
    jpt_groff_textures_t textures;
    int found = 0;
    memset(out, 0, sizeof *out);
    memset(&textures, 0, sizeof textures);
    if (world && set && jpt_groff_textures(world, set, &textures)) {
        for (unsigned i = 0; i < textures.count && !found; i++) {
            jpt_texture_entry_t e;
            if (textures.items[i].in_set && cf_name_ends(textures.items[i].name, name) && jpt_texture_set_entry(set, textures.items[i].hash, &e))
                found = cf_pixels(folder, set, &e, out);
        }
        jpt_groff_textures_free(&textures);
    }
    if (set) jpt_texture_set_close(set);
    if (world) jpt_groff_close(world);
    free(pid);
    free(grf);
    return found;
}

static void cf_texture_free(cf_texture_t* t) {
    free(t->texels);
    t->texels = NULL;
}

#endif
