#ifndef JPT_SMAA_DATA_H
#define JPT_SMAA_DATA_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define JPT_SMAA_AREA_WIDTH 160u
#define JPT_SMAA_AREA_HEIGHT 560u
#define JPT_SMAA_SEARCH_WIDTH 64u
#define JPT_SMAA_SEARCH_HEIGHT 16u

/* The official SMAA 1x lookup tables (iryoku/smaa, MIT), as R8G8 and R8. */
const uint8_t* jpt_smaa_area_texels(void);
const uint8_t* jpt_smaa_search_texels(void);

/* The same tables expanded to RGBA8, ready for a sampler that reads .rg / .r. */
int jpt_smaa_lookup_rgba(uint8_t** area, size_t* area_bytes, uint8_t** search, size_t* search_bytes);

#ifdef __cplusplus
}
#endif

#endif
