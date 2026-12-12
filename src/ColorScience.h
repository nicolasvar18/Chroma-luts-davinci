#ifndef _COLOR_SCIENCE_H_
#define _COLOR_SCIENCE_H_

#include <cmath>
#include <algorithm>

namespace Chroma {

// ---------------------------------------------------------------------
// Basic types & helpers
// ---------------------------------------------------------------------
struct RGBColor {
    float r, g, b, a;
    RGBColor() : r(0.f), g(0.f), b(0.f), a(1.f) {}
    RGBColor(float _r, float _g, float _b, float _a = 1.0f) : r(_r), g(_g), b(_b), a(_a) {}
};

inline float clampf(float v, float min_v = 0.0f, float max_v = 1.0f) {
    return std::max(min_v, std::min(max_v, v));
}
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
inline float smoothstepf(float e0, float e1, float x) {
    float t = clampf((x - e0) / (e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}
inline float Luma709(float r, float g, float b) {
    return 0.2126f * r + 0.7152f * g + 0.0722f * b;
}
inline float Luma709(const RGBColor& c) { return Luma709(c.r, c.g, c.b); }

// Gamma-encoded Rec.709 helpers (BT.1886 display gamma 2.4)
inline float EncodeGamma24(float lin) { return (lin <= 0.0f) ? 0.0f : std::pow(lin, 1.0f / 2.4f); }
inline float DecodeGamma24(float enc) { return (enc <= 0.0f) ? 0.0f : std::pow(enc, 2.4f); }

// ---------------------------------------------------------------------
// Camera profiles
// ---------------------------------------------------------------------
enum CameraProfile {
    CAM_NONE = 0,
    CAM_APPLE_LOG_IPHONE = 1,
    CAM_SONY_SLOG3 = 2,
    CAM_SONY_SLOG2 = 3,
    CAM_CANON_CLOG = 4,
    CAM_CANON_CLOG2 = 5,
    CAM_CANON_CLOG3 = 6,
    CAM_PANASONIC_VLOG = 7,
    CAM_BMD_FILM_GEN5 = 8,
    CAM_BMD_FILM_GEN4 = 9,
    CAM_FUJI_FLOG = 10,
    CAM_FUJI_FLOG2 = 11,
    CAM_DJI_DLOG = 12,
    CAM_DJI_DLOG_M = 13,
    CAM_ARRI_LOGC3 = 14,
    CAM_ARRI_LOGC4 = 15,
    CAM_RED_LOG3G10 = 16,
    CAM_NIKON_NLOG = 17,
    CAM_COUNT = 18
};

enum OutputGamma {
    OUT_REC709_GAMMA_24 = 0,   // BT.1886 (DaVinci Rec.709 default)
    OUT_REC709_GAMMA_22 = 1,
    OUT_REC709_SCENE_OETF = 2, // BT.709 camera OETF (scene referred, system gamma 1.2)
    OUT_SRGB = 3
};

const char* CameraProfileName(int profile);
const char* CameraConversionFileName(int profile);  // e.g. "Apple_iPhone_Log_to_Rec709"

// Log decoders: normalised code value (0..1) -> scene linear reflectance (0.18 = mid grey)
float DecodeAppleLog(float v);
float DecodeSonySLog3(float v);
float DecodeSonySLog2(float v);
float DecodeCanonCLog(float v);
float DecodeCanonCLog2(float v);
float DecodeCanonCLog3(float v);
float DecodePanasonicVLog(float v);
float DecodeBMDFilmGen5(float v);
float DecodeBMDFilmGen4(float v);
float DecodeFujiFLog(float v);
float DecodeFujiFLog2(float v);
float DecodeDJIDLog(float v);
float DecodeDJIDLogM(float v);
float DecodeArriLogC3(float v);
float DecodeArriLogC4(float v);
float DecodeRedLog3G10(float v);
float DecodeNikonNLog(float v);
float DecodeCameraLog(int profile, float v);

// Gamut matrices (camera RGB linear -> Rec.709 linear), derived from the published
// chromaticity primaries (all D65, no chromatic adaptation needed).
struct Mat3 {
    float m[3][3];
};
const Mat3& CameraToRec709Matrix(int profile);
inline void MulMat3(const Mat3& M, float& r, float& g, float& b) {
    float nr = M.m[0][0] * r + M.m[0][1] * g + M.m[0][2] * b;
    float ng = M.m[1][0] * r + M.m[1][1] * g + M.m[1][2] * b;
    float nb = M.m[2][0] * r + M.m[2][1] * g + M.m[2][2] * b;
    r = nr; g = ng; b = nb;
}

// Display tone mapping (scene linear -> display linear, BT.1886 domain)
// Mid grey 0.18 -> ~0.122 (42% Rec.709 code value), 90% white -> ~76%, smooth film shoulder.
float ToneMapSceneToDisplay(float sceneLinear);
// Display linear -> encoded output code value for the selected output gamma
float EncodeDisplayLinear(int outGamma, float displayLinear);

// Full camera log -> Rec.709 conversion (used to bake conversion LUTs)
RGBColor ConvertCameraLogToRec709(const RGBColor& inPixel, int cameraProfile, int outGamma);

// ---------------------------------------------------------------------
// Colour model helpers
// ---------------------------------------------------------------------
void RGBtoHSV(float r, float g, float b, float& h, float& s, float& v);  // h in degrees
void HSVtoRGB(float h, float s, float v, float& r, float& g, float& b);
void RGBtoHSL(float r, float g, float b, float& h, float& s, float& l);
void HSLtoRGB(float h, float s, float l, float& r, float& g, float& b);
inline float HueDistance(float a, float b) {
    float d = std::fabs(a - b);
    while (d > 360.0f) d -= 360.0f;
    return (d > 180.0f) ? (360.0f - d) : d;
}
// Gaussian hue window weight: 1 at centre, ~0.5 at +-width*0.6, ~0 beyond width.
inline float HueWindowWeight(float hue, float center, float width) {
    float d = HueDistance(hue, center) / std::max(1.0f, width);
    return std::exp(-2.8f * d * d);
}
// Luma preserving saturation scale
inline void ScaleChroma(float& r, float& g, float& b, float k) {
    float y = Luma709(r, g, b);
    r = y + k * (r - y);
    g = y + k * (g - y);
    b = y + k * (b - y);
}
// Smooth pivoted contrast S-curve (C1 continuous at pivot)
inline float SCurve(float x, float contrast, float pivot = 0.435f) {
    x = clampf(x);
    if (std::fabs(contrast - 1.0f) < 1e-5f) return x;
    if (x <= pivot) {
        return pivot * std::pow(x / pivot, contrast);
    }
    return 1.0f - (1.0f - pivot) * std::pow((1.0f - x) / (1.0f - pivot), contrast);
}

// ---------------------------------------------------------------------
// Grading modules (all operate on display-referred Rec.709 values 0..1)
// ---------------------------------------------------------------------
struct BasicAdjustParams {
    float exposure = 0.0f;       // EV
    float temperature = 0.0f;    // -100..100 (warm +)
    float tint = 0.0f;           // -100..100 (green +, magenta -)
    float saturation = 1.0f;     // 0..2
    float contrast = 1.0f;       // 0..2
    float highlights = 0.0f;     // -100..100
    float shadows = 0.0f;        // -100..100 (lift + / deepen -)
    float midtones = 0.0f;       // -100..100 (brighten + / deepen -)
    float fade = 0.0f;           // 0..100 (matte blacks)
    float colourRichness = 0.0f; // 0..100 (vibrance)
    float bleachBypass = 0.0f;   // 0..100
    float intensity = 100.0f;    // 0..100
};
RGBColor ApplyBasicAdjustments(const RGBColor& in, const BasicAdjustParams& p);

RGBColor ApplyBlackWhitePoint(const RGBColor& in, float blackPoint, float whitePoint, int colorMode, float intensity);

// 3-way colour layering + subtractive film density
RGBColor ApplySplitToning(const RGBColor& in, float highHue, float highSat, float shadowHue, float shadowSat,
                          float balance, float intensity,
                          float midHue = 35.0f, float midSat = 0.0f, float filmDensity = 0.0f);

// Skin mask (0..1) from a display-referred pixel
float SkinMask(float r, float g, float b);
RGBColor ApplySkinTones(const RGBColor& base, const RGBColor& graded, float skinProtection, float skinHueShift,
                        float skinSmoothness, float intensity);

RGBColor ApplyColorPunch(const RGBColor& in, float redBoost, float greenBoost, float blueBoost, float cyanBoost,
                         float magentaBoost, float yellowBoost, float intensity);

// Spatial modules
RGBColor ApplyAdvancedVignette(const RGBColor& in, float x_norm, float y_norm, float aspect, float amount, float size,
                               float feather, float roundness, float centerX, float centerY);

struct GrainParams {
    float size = 1.5f;        // 1..5 (grain diameter in pixels at 1080p)
    float roughness = 50.0f;  // 0..100
    float shadows = 25.0f;    // 0..100
    float midtones = 80.0f;   // 0..100
    float highlights = 30.0f; // 0..100
    float intensity = 0.0f;   // 0..100
    bool monochrome = true;
};
// Returns zero-mean grain delta (r,g,b) for a pixel; scale = pixel scale factor (height/1080 * renderScale)
void FilmGrainNoise(int px, int py, int frame, const GrainParams& gp, float scale, float& nr, float& ng, float& nb);
RGBColor ApplyFilmGrain(const RGBColor& in, int px, int py, int frame, const GrainParams& gp, float scale);
// Same result as ApplyFilmGrain for a whole row of interleaved pixels (rgb at p[0..2], 'stride' floats
// apart), several times faster: the row part of every hash and the noise lattice are reused between pixels.
void ApplyFilmGrainRow(float* rgb, int stride, int count, int px0, int py, int frame, const GrainParams& gp, float scale);

} // namespace Chroma

#endif
