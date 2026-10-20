#ifndef _COLOR_SCIENCE_H_
#define _COLOR_SCIENCE_H_

#include <cmath>
#include <algorithm>

namespace Chroma {

struct RGBColor {
    float r, g, b, a;
    RGBColor() : r(0.f), g(0.f), b(0.f), a(1.f) {}
    RGBColor(float _r, float _g, float _b, float _a = 1.0f) : r(_r), g(_g), b(_b), a(_a) {}
};

inline float clampf(float v, float min_v = 0.0f, float max_v = 1.0f) {
    return std::max(min_v, std::min(max_v, v));
}

// ---------------------------------------------------------------------
// Conversion Models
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
    CAM_NIKON_NLOG = 17
};

enum OutputGamma {
    OUT_REC709_GAMMA_24 = 0,
    OUT_REC709_GAMMA_22 = 1,
    OUT_REC709_STANDARD = 2,
    OUT_SRGB = 3
};

// Log Decoders
float DecodeAppleLog(float P);
float DecodeSonySLog3(float v);
float DecodeSonySLog2(float v);
float DecodeCanonCLog(float v);
float DecodeCanonCLog2(float v);
float DecodeCanonCLog3(float v);
float DecodePanasonicVLog(float v);
float DecodeBMDFilmGen5(float v);
float DecodeFujiFLog(float v);
float DecodeFujiFLog2(float v);
float DecodeDJIDLog(float v);
float DecodeDJIDLogM(float v);
float DecodeArriLogC3(float v);
float DecodeArriLogC4(float v);
float DecodeRedLog3G10(float v);
float DecodeNikonNLog(float v);

// Gamut Matrix Transforms
void ApplyGamutMatrix(int cameraProfile, float& r, float& g, float& b);
void LinearToRec709OETF(int outGamma, float& r, float& g, float& b);

// Fast Precomputed Real-Time Log Converter for 60+ FPS Video Preview
struct FastLogConverter {
    float decode_lut[4096];
    float gain_lut[4096];
    float gamma_lut[4096];
    float m[3][3];
    int cameraProfile;
    int outGamma;
    bool active;

    FastLogConverter();
    void Setup(int profile, int gamma);

    inline RGBColor Convert(float in_r, float in_g, float in_b, float in_a) const {
        if (!active) return RGBColor(in_r, in_g, in_b, in_a);

        // 1. Fast 1D table decode (Log -> Linear Scene Reflectance)
        int ir = std::max(0, std::min(4095, static_cast<int>(in_r * 4095.0f + 0.5f)));
        int ig = std::max(0, std::min(4095, static_cast<int>(in_g * 4095.0f + 0.5f)));
        int ib = std::max(0, std::min(4095, static_cast<int>(in_b * 4095.0f + 0.5f)));

        float lr = decode_lut[ir];
        float lg = decode_lut[ig];
        float lb = decode_lut[ib];

        // 2. 3x3 Color Matrix (Camera Gamut to Rec.709 Linear)
        float r709 = m[0][0]*lr + m[0][1]*lg + m[0][2]*lb;
        float g709 = m[1][0]*lr + m[1][1]*lg + m[1][2]*lb;
        float b709 = m[2][0]*lr + m[2][1]*lg + m[2][2]*lb;

        // 3. Luminance-Preserving Filmic Shoulder Tone Mapping
        // Prevents color/hue shifting on skin tones and highlights
        float luma = 0.2126f * r709 + 0.7152f * g709 + 0.0722f * b709;
        if (luma <= 1e-6f) {
            return RGBColor(0.0f, 0.0f, 0.0f, in_a);
        }

        int iluma = std::max(0, std::min(4095, static_cast<int>(luma * 256.0f + 0.5f)));
        float toneGain = gain_lut[iluma];

        float mapped_r = r709 * toneGain;
        float mapped_g = g709 * toneGain;
        float mapped_b = b709 * toneGain;

        // Specular highlight desaturation (smooth analog film roll-off)
        float mapped_luma = luma * toneGain;
        if (mapped_luma > 0.82f) {
            float desat = std::min(1.0f, (mapped_luma - 0.82f) / 0.18f) * 0.45f;
            mapped_r = (1.0f - desat) * mapped_r + desat * mapped_luma;
            mapped_g = (1.0f - desat) * mapped_g + desat * mapped_luma;
            mapped_b = (1.0f - desat) * mapped_b + desat * mapped_luma;
        }

        // 4. Fast 1D Output Gamma Table (Linear -> Rec.709 Gamma 2.4/2.2/sRGB)
        int gr = std::max(0, std::min(4095, static_cast<int>(clampf(mapped_r) * 4095.0f + 0.5f)));
        int gg = std::max(0, std::min(4095, static_cast<int>(clampf(mapped_g) * 4095.0f + 0.5f)));
        int gb = std::max(0, std::min(4095, static_cast<int>(clampf(mapped_b) * 4095.0f + 0.5f)));

        return RGBColor(gamma_lut[gr], gamma_lut[gg], gamma_lut[gb], in_a);
    }
};

// Camera Log to Rec.709 Master Conversion
RGBColor ConvertCameraLogToRec709(const RGBColor& inPixel, int cameraProfile, int outGamma);

// ---------------------------------------------------------------------
// Color Grading Algorithms
// ---------------------------------------------------------------------
void RGBtoHSL(float r, float g, float b, float& h, float& s, float& l);
void HSLtoRGB(float h, float s, float l, float& r, float& g, float& b);

// Basic Adjustments
RGBColor ApplyBasicAdjustments(
    const RGBColor& in,
    float exposure,
    float temperature,
    float tint,
    float saturation,
    float contrast,
    float highlights,
    float fade,
    float colourRichness,
    float bleachBypass,
    float intensity
);

// Black & White Point
RGBColor ApplyBlackWhitePoint(
    const RGBColor& in,
    float blackPoint,
    float whitePoint,
    int colorMode,
    float intensity
);

// Split Toning
RGBColor ApplySplitToning(
    const RGBColor& in,
    float highHue, float highSat,
    float shadowHue, float shadowSat,
    float balance, float intensity
);

// Skin Tones (Protection & Vector Correction)
RGBColor ApplySkinToneProtection(
    const RGBColor& original,
    const RGBColor& graded,
    float skinProtection,
    float skinHueShift,
    float skinSmoothness,
    float intensity
);

// Color Punch (Selective Hue Boosting)
RGBColor ApplyColorPunch(
    const RGBColor& in,
    int preset,
    float redBoost, float greenBoost, float blueBoost,
    float cyanBoost, float magentaBoost, float yellowBoost,
    float intensity
);

// Advanced Vignette
RGBColor ApplyAdvancedVignette(
    const RGBColor& in,
    float x_norm, float y_norm,
    float amount, float size, float feather, float roundness,
    float centerX, float centerY
);

// Procedural Film Grain
RGBColor ApplyFilmGrain(
    const RGBColor& in,
    int pixelX, int pixelY, int frameNumber,
    int preset, float grainSize, float roughness,
    float shadowWeight, float midWeight, float highWeight,
    float intensity
);

// Optical Halation
RGBColor ApplyHalation(
    const RGBColor& in,
    const RGBColor& blurredHighs,
    float threshold, float spread, float smoothness,
    float innerGlow, float redTint, float intensity
);

} // namespace Chroma

#endif
