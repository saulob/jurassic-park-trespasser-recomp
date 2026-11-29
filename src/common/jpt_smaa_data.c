#include "jpt_smaa_data.h"

#include <stdlib.h>
#include <string.h>

#include "AreaTex.h"
#include "SearchTex.h"

const uint8_t* jpt_smaa_area_texels(void) { return areaTexBytes; }
const uint8_t* jpt_smaa_search_texels(void) { return searchTexBytes; }

int jpt_smaa_lookup_rgba(uint8_t** area, size_t* area_bytes, uint8_t** search, size_t* search_bytes) {
    size_t n = (size_t)JPT_SMAA_AREA_WIDTH * JPT_SMAA_AREA_HEIGHT * 4u;
    uint8_t* a = (uint8_t*)malloc(n);
    uint8_t* s = (uint8_t*)malloc((size_t)JPT_SMAA_SEARCH_WIDTH * JPT_SMAA_SEARCH_HEIGHT * 4u);
    size_t i;
    if (!a || !s) {
        free(a);
        free(s);
        return 0;
    }
    for (i = 0; i < (size_t)JPT_SMAA_AREA_WIDTH * JPT_SMAA_AREA_HEIGHT; i++) {
        a[i * 4 + 0] = areaTexBytes[i * 2 + 0];
        a[i * 4 + 1] = areaTexBytes[i * 2 + 1];
        a[i * 4 + 2] = 0;
        a[i * 4 + 3] = 255;
    }
    for (i = 0; i < (size_t)JPT_SMAA_SEARCH_WIDTH * JPT_SMAA_SEARCH_HEIGHT; i++) {
        s[i * 4 + 0] = searchTexBytes[i];
        s[i * 4 + 1] = 0;
        s[i * 4 + 2] = 0;
        s[i * 4 + 3] = 255;
    }
    *area = a;
    *area_bytes = n;
    *search = s;
    *search_bytes = (size_t)JPT_SMAA_SEARCH_WIDTH * JPT_SMAA_SEARCH_HEIGHT * 4u;
    return 1;
}
