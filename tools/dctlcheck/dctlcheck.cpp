// =============================================================================
// chroma_dctlcheck - compiles dctl/Chroma_Pro.dctl as C++ through a small shim
// and compares its transform() against the C++ colour engine numerically.
// =============================================================================
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <algorithm>

// ---- DCTL shim --------------------------------------------------------------
struct float3 { float x, y, z; };
static inline float3 make_float3(float x, float y, float z) { float3 f; f.x = x; f.y = y; f.z = z; return f; }
#define __DEVICE__ static inline
static inline float _fmaxf(float a, float b) { return std::max(a, b); }
static inline float _fminf(float a, float b) { return std::min(a, b); }
static inline float _fabs(float a) { return std::fabs(a); }
static inline float _powf(float a, float b) { return std::pow(a, b); }
static inline float _expf(float a) { return std::exp(a); }
static inline float _sqrtf(float a) { return std::sqrt(a); }
static inline float _floorf(float a) { return std::floor(a); }
static inline float _log2f(float a) { return std::log2(a); }
static inline float _cosf(float a) { return std::cos(a); }

#define DCTLUI_COMBO_BOX 0
#define DCTLUI_SLIDER_FLOAT 1
#define DCTLUI_CHECK_BOX 2
#define DCTLUI_SLIDER_INT 3
#ifndef TIMELINE_FRAME_INDEX
#define TIMELINE_FRAME_INDEX 0
#endif
// Every UI parameter becomes a mutable global we can set from the test
#define DEFINE_UI_PARAMS(name, label, type, def, ...) static float name = (float)(def);

#include "../../dctl/Chroma_Pro.dctl"

// ---- C++ engine ---------------------------------------------------------------
#include "ColorScience.h"
#include "Looks.h"
#include "ColorPipeline.h"
using namespace Chroma;

static float gMax = 0.0f;
static int gFail = 0;

static void Compare(const char* name, const ColorPipelineParams& cp, float tol = 2e-3f) {
    ColorPipeline pipe(cp);
    float maxd = 0.0f;
    float wr = 0, wg = 0, wb = 0;
    for (int i = 0; i < 6000; ++i) {
        float r = (i * 0.618f) - std::floor(i * 0.618f);
        float g = (i * 0.414f) - std::floor(i * 0.414f);
        float b = (i * 0.732f) - std::floor(i * 0.732f);
        RGBColor a = pipe.Evaluate(RGBColor(r, g, b));
        float3 d = transform(1920, 1080, 960, 540, r, g, b);
        float e = std::max(std::fabs(a.r - d.x), std::max(std::fabs(a.g - d.y), std::fabs(a.b - d.z)));
        if (e > maxd) { maxd = e; wr = r; wg = g; wb = b; }
    }
    gMax = std::max(gMax, maxd);
    bool ok = maxd <= tol;
    if (!ok) ++gFail;
    std::printf("  %-34s max diff %.5f %s (worst at %.3f %.3f %.3f)\n", name, maxd, ok ? "ok" : "FAIL", wr, wg, wb);
}

static void ResetParams() {
    p_cam_conv = 0; p_output_gamma = 0; p_creative_look = 0; p_look_intensity = 100;
    p_movie_enable = 1; p_movie_ref = 0; p_movie_intensity = 100; p_movie_warmth = 0;
    p_movie_skin_protect = 75; p_movie_hi_roll = 30; p_movie_shadow_lift = 0;
    p_basic_enable = 1; p_exposure = 0; p_temp = 0; p_tint = 0; p_saturation = 1; p_contrast = 1;
    p_highlights = 0; p_shadows = 0; p_midtones = 0; p_fade = 0;
    p_colour_richness = 0; p_bleach_bypass = 0; p_basic_intensity = 100;
    p_bw_enable = 1; p_black_point = 0; p_white_point = 0; p_color_mode = 0; p_bw_intensity = 100;
    p_fin_enable = 1; p_fin_profile = 0; p_fin_intensity = 100;
    p_split_enable = 1; p_split_high_hue = 40; p_split_high_sat = 0; p_split_mid_hue = 35; p_split_mid_sat = 0;
    p_split_shadow_hue = 210; p_split_shadow_sat = 0; p_split_balance = 0; p_film_density = 0; p_split_intensity = 100;
    p_skin_enable = 1; p_skin_protect = 0; p_skin_shift = 0; p_skin_smooth = 0; p_skin_intensity = 100;
    p_punch_enable = 1; p_red_boost = 0; p_green_boost = 0; p_blue_boost = 0; p_cyan_boost = 0; p_mag_boost = 0; p_yel_boost = 0; p_punch_intensity = 100;
    p_vig_enable = 1; p_vig_amount = 0; p_grain_enable = 1; p_grain_animate = 0; p_grain_amount = 0;
    p_halo_enable = 1; p_halo_diff = 0; p_halo_amount = 0;
}

int main() {
    std::printf("DCTL vs C++ engine:\n");
    for (int cam = 1; cam < CAM_COUNT; ++cam) {
        for (int gamma = 0; gamma < 4; ++gamma) {
            ResetParams();
            p_cam_conv = (float)cam; p_output_gamma = (float)gamma;
            ColorPipelineParams cp; cp.cameraProfile = cam; cp.outputGamma = gamma;
            char name[128];
            std::snprintf(name, sizeof(name), "conv %d gamma %d", cam, gamma);
            Compare(name, cp, 0.012f); // float ordering differences only show up on extreme out-of-gamut log values
        }
    }
    for (int look = 1; look <= 65; ++look) {
        ResetParams();
        p_creative_look = (float)look; p_look_intensity = 140;
        ColorPipelineParams cp; cp.creativeLook = look; cp.creativeIntensity = 140;
        char name[128];
        std::snprintf(name, sizeof(name), "creative %d @140%%", look);
        Compare(name, cp);
    }
    for (int fin = 1; fin <= 13; ++fin) {
        ResetParams();
        p_fin_profile = (float)fin; p_fin_intensity = 80;
        ColorPipelineParams cp; cp.finishingProfile = fin; cp.finishingIntensity = 80;
        char name[128];
        std::snprintf(name, sizeof(name), "finishing %d @80%%", fin);
        Compare(name, cp);
    }
    for (int mov = 1; mov <= 16; ++mov) {
        ResetParams();
        p_movie_ref = (float)mov; p_movie_intensity = 110; p_movie_warmth = 10; p_movie_skin_protect = 70;
        p_movie_hi_roll = 35; p_movie_shadow_lift = -5;
        ColorPipelineParams cp;
        cp.movieEnable = true; cp.movieReference = mov; cp.movieIntensity = 110;
        cp.movieWarmth = 10; cp.movieSkinProtect = 70; cp.movieHighlightRoll = 35; cp.movieShadowLift = -5;
        char name[128];
        std::snprintf(name, sizeof(name), "movie %d @110%%", mov);
        Compare(name, cp);
    }
    {
        ResetParams();
        p_exposure = 0.7f; p_temp = 35; p_tint = -20; p_saturation = 1.3f; p_contrast = 1.25f;
        p_highlights = -40; p_shadows = 25; p_midtones = -15; p_fade = 30;
        p_colour_richness = 40; p_bleach_bypass = 25; p_basic_intensity = 85;
        ColorPipelineParams cp;
        cp.basic.exposure = 0.7f; cp.basic.temperature = 35; cp.basic.tint = -20; cp.basic.saturation = 1.3f; cp.basic.contrast = 1.25f;
        cp.basic.highlights = -40; cp.basic.shadows = 25; cp.basic.midtones = -15; cp.basic.fade = 30;
        cp.basic.colourRichness = 40; cp.basic.bleachBypass = 25; cp.basic.intensity = 85;
        Compare("basic adjustments", cp);
    }
    for (int mode = 0; mode < 3; ++mode) {
        ResetParams();
        p_black_point = 12; p_white_point = -8; p_color_mode = (float)mode; p_bw_intensity = 120;
        ColorPipelineParams cp; cp.blackPoint = 12; cp.whitePoint = -8; cp.colorMode = mode; cp.bwIntensity = 120;
        char name[64]; std::snprintf(name, sizeof(name), "black/white point mode %d", mode);
        Compare(name, cp);
    }
    {
        ResetParams();
        p_split_high_sat = 40; p_split_mid_hue = 30; p_split_mid_sat = 25; p_split_shadow_sat = 50;
        p_split_balance = 20; p_split_high_hue = 50; p_split_shadow_hue = 200; p_film_density = 35;
        ColorPipelineParams cp;
        cp.splitHighSat = 40; cp.splitMidHue = 30; cp.splitMidSat = 25; cp.splitShadowSat = 50;
        cp.splitBalance = 20; cp.splitHighHue = 50; cp.splitShadowHue = 200; cp.filmDensity = 35;
        Compare("split toning + density", cp);
    }
    {
        ResetParams();
        p_cam_conv = 1; p_creative_look = 30; p_skin_protect = 60; p_skin_shift = 10; p_skin_smooth = 40;
        ColorPipelineParams cp; cp.cameraProfile = 1; cp.creativeLook = 30; cp.skinProtection = 60; cp.skinHueShift = 10; cp.skinSmoothness = 40;
        Compare("skin tones after conversion", cp, 3e-3f);
    }
    {
        ResetParams();
        p_red_boost = 30; p_green_boost = -20; p_blue_boost = 15; p_cyan_boost = 25; p_mag_boost = -10; p_yel_boost = 20; p_punch_intensity = 90;
        ColorPipelineParams cp; cp.redBoost = 30; cp.greenBoost = -20; cp.blueBoost = 15; cp.cyanBoost = 25; cp.magentaBoost = -10; cp.yellowBoost = 20; cp.punchIntensity = 90;
        Compare("colour punch", cp);
    }
    {
        ResetParams();
        p_cam_conv = 2; p_creative_look = 60; p_look_intensity = 120; p_fin_profile = 3; p_fin_intensity = 70; p_contrast = 1.1f;
        p_split_high_sat = 20; p_skin_protect = 40; p_red_boost = 10; p_black_point = 5;
        ColorPipelineParams cp; cp.cameraProfile = 2; cp.creativeLook = 60; cp.creativeIntensity = 120; cp.finishingProfile = 3;
        cp.finishingIntensity = 70; cp.basic.contrast = 1.1f; cp.splitHighSat = 20; cp.skinProtection = 40; cp.redBoost = 10; cp.blackPoint = 5;
        Compare("full chain", cp, 3e-3f);
    }
    std::printf("overall max diff %.5f, %d failure(s)\n", gMax, gFail);
    return gFail ? 1 : 0;
}
