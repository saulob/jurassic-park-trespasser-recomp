#ifndef JPT_POST_H
#define JPT_POST_H

#ifdef __cplusplus
extern "C" {
#endif

enum { JPT_POST_ORIGINAL, JPT_POST_SMAA, JPT_POST_CAS, JPT_POST_SMAA_CAS, JPT_POST_MODES };

/* The saved settings of the session. */
void jpt_post_configure(int smaa, int sharpening);
int jpt_post_smaa_configured(void);
int jpt_post_cas_configured(void);

/* The developer comparison (--perf-log, Shift+F12): -1 while the saved settings apply. */
int jpt_post_override(void);
int jpt_post_cycle(void);
void jpt_post_clear_override(void);
const char* jpt_post_mode_name(int mode);

/* The effects to run this frame: the comparison when active, the saved settings otherwise. */
int jpt_post_smaa_enabled(void);
int jpt_post_cas_enabled(void);

/* FidelityFX CAS sharpness, 0..1: the official setup maps it to -1 / lerp(8, 5, sharpness). */
#define JPT_POST_CAS_SHARPNESS 0.5f
float jpt_post_cas_peak(void);

#ifdef __cplusplus
}
#endif

#endif
