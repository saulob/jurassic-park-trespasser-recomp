#include "jpt_post.h"

static struct {
    int smaa, cas;
    int override;
} P = { 0, 0, -1 };

void jpt_post_configure(int smaa, int sharpening) {
    P.smaa = smaa != 0;
    P.cas = sharpening != 0;
}

int jpt_post_smaa_configured(void) { return P.smaa; }
int jpt_post_cas_configured(void) { return P.cas; }

int jpt_post_override(void) { return P.override; }

int jpt_post_cycle(void) {
    P.override = P.override < 0 ? JPT_POST_ORIGINAL : (P.override + 1) % JPT_POST_MODES;
    return P.override;
}

void jpt_post_clear_override(void) { P.override = -1; }

const char* jpt_post_mode_name(int mode) {
    static const char* const names[JPT_POST_MODES] = { "Post-processing: Original", "Post-processing: SMAA",
                                                       "Post-processing: CAS", "Post-processing: SMAA + CAS" };
    return mode >= 0 && mode < JPT_POST_MODES ? names[mode] : names[0];
}

int jpt_post_smaa_enabled(void) {
    if (P.override >= 0) return P.override == JPT_POST_SMAA || P.override == JPT_POST_SMAA_CAS;
    return P.smaa;
}

int jpt_post_cas_enabled(void) {
    if (P.override >= 0) return P.override == JPT_POST_CAS || P.override == JPT_POST_SMAA_CAS;
    return P.cas;
}

float jpt_post_cas_peak(void) { return -1.0f / (8.0f + (5.0f - 8.0f) * JPT_POST_CAS_SHARPNESS); }
