/* The engine's own sun and ambient, recovered from its active light list and view corners. */
#ifndef SCENE_LIGHT_H
#define SCENE_LIGHT_H

#include "jpt_lit.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int valid;
    float world[3];   /* towards the light, world space */
    float view[3];    /* towards the light, view space */
    float ambient;    /* 0..1 */
    float intensity;  /* the composite directional strength, 0..1 */
    float right[3], up[3], forward[3];
} scene_light_t;

/* The engine's active light list, as the custom-level normal map path reads it. */
int scene_light_engine_lights(jpt_lit_lights_t* out);
/* The camera's world-space right, up and forward from the view corners. */
int scene_light_engine_view(float right[3], float up[3], float forward[3]);

/* Reads the engine now. 0 when no directional light or no view is available. */
int scene_light_read(scene_light_t* out);
/* Called on the guest thread once per presented frame; render code reads the copy afterwards. */
void scene_light_refresh(void);
const scene_light_t* scene_light_current(void);

#ifdef __cplusplus
}
#endif

#endif
