#ifndef TEXHW_GUEST_H
#define TEXHW_GUEST_H

#include <stdint.h>

/* id: of jpt_texhw.h, 0 for none. */
typedef void (*texhw_tag_fn)(uint32_t texture_interface, int id);
/* DEBUG_SAULO: what texhw made of each polygon it was handed, for the render census. */
enum {
    TEXHW_TAG_OK,
    TEXHW_TAG_NO_TEXTURE,
    TEXHW_TAG_CLASS,
    TEXHW_TAG_NO_OVERRIDE,
    TEXHW_TAG_NOT_OWNER,
    TEXHW_TAG_NO_RASTER,
    TEXHW_TAG_NOT_LINKED,
    TEXHW_TAG_SIZE,
    TEXHW_TAG_OUTCOMES
};
typedef void (*texhw_tag_report_fn)(uint32_t hash, uint32_t iface, uint32_t draw, int outcome, int id);
void texhw_set_tag_report(texhw_tag_report_fn report);
/* After the game linked the polygons' textures to Direct3D: tells the renderer which of them a custom level overrides. */
void texhw_tag_polygons(uint32_t count, uint32_t polygons, texhw_tag_fn tag);
/* Around the game's drawing of one of them: how the renderer lights it, when its override has a normal map. */
void texhw_lit_begin(uint32_t polygon);
void texhw_lit_end(void);

#endif
