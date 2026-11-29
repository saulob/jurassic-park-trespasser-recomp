/* The Lighting setting (Original / Enhanced) and the lighting math both GPU renderers share. */
#ifndef JPT_LIGHTING_H
#define JPT_LIGHTING_H

#ifdef __cplusplus
extern "C" {
#endif

enum { JPT_LIGHTING_ORIGINAL, JPT_LIGHTING_ENHANCED, JPT_LIGHTING_COUNT };

extern const char* const jpt_lighting_keys[JPT_LIGHTING_COUNT];
extern const char* const jpt_lighting_names[JPT_LIGHTING_COUNT];

/* The saved choice. */
void jpt_lighting_configure(int mode);
int jpt_lighting_configured(void);
/* The choice in effect; the developer toggle can change it for the running session only. */
int jpt_lighting_enhanced(void);
/* Switches between Original and Enhanced for this session; returns the mode now in effect. */
int jpt_lighting_toggle(void);
void jpt_lighting_clear_override(void);

/* The scene depth is 0.1 / metres (ao_policy.h). */
#define JPT_LIGHTING_DEPTH_SCALE 0.1f
#define JPT_LIGHTING_FAR 4000.0f
#define JPT_LIGHTING_DEPTH_FLOOR (JPT_LIGHTING_DEPTH_SCALE / JPT_LIGHTING_FAR)
#define JPT_LIGHTING_CONTACT_DISTANCE 28.0f

typedef struct {
    float light[3];      /* towards the light, in view space, normalised */
    float strength;      /* 0 when the engine's light is unknown */
    float tan_half_x, tan_half_y;
    float ambient;       /* the engine's ambient, 0..1 */
    float contact;       /* contact shadow strength, 0..1 */
    float relief;        /* directional relief strength, 0..1 */
} jpt_lighting_params_t;

void jpt_lighting_params_init(jpt_lighting_params_t* p, float tan_half_x, float tan_half_y);
int jpt_lighting_params_valid(const jpt_lighting_params_t* p);

/* A world direction towards the light in a camera whose right, up and forward are given (forward into the view). */
int jpt_lighting_view_direction(const float world[3], const float right[3], const float up[3], const float forward[3],
                                float out[3]);
float jpt_lighting_view_z(float depth);
int jpt_lighting_view_position(float u, float v, float depth, float tan_half_x, float tan_half_y, float out[3]);
/* The face normal of the surface through pos whose neighbours lie at pos + dx and pos + dy; always towards the eye. */
int jpt_lighting_normal(const float pos[3], const float dx[3], const float dy[3], float out[3]);
/* The directional gain the Enhanced lighting shader applies around 1.0 for a surface facing the light by ndl. */
float jpt_lighting_relief_gain(float ndl, float strength);
float jpt_lighting_screen_u(float x, float z, float tan_half_x);
float jpt_lighting_screen_v(float y, float z, float tan_half_y);

/* Screen-space contact shadows: a ray from pos towards the light, sampled against a depth buffer that returns 0.1 / z. */
typedef float (*jpt_lighting_depth_fn)(void* user, float u, float v);
float jpt_lighting_contact_shadow(const jpt_lighting_params_t* p, const float pos[3], jpt_lighting_depth_fn depth,
                                  void* user, int steps);

#ifdef __cplusplus
}
#endif

#endif
