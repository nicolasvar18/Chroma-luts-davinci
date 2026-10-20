#include "ColorScience.h"
#include <cmath>
#include <algorithm>

namespace Chroma {

// ---------------------------------------------------------------------
// Camera Log Decoders (Log to Linear Scene Reflectance)
// ---------------------------------------------------------------------

float DecodeAppleLog(float P) {
    // Official Apple Log Profile White Paper constants
    const float R0 = -0.05641088f;
    const float Rt = 0.01f;
    const float c = 47.28711236f;
    const float beta = 0.00964052f;
    const float gamma = 0.08550479f;
    const float delta = 0.69336945f;
    const float Pt = c * ((Rt - R0) * (Rt - R0)); // ~0.208554f

    if (P >= Pt) {
        return std::pow(2.0f, (P - delta) / gamma) - beta;
    } else if (P >= 0.0f) {
        return std::sqrt(std::max(0.0f, P / c)) + R0;
    } else {
        return R0;
    }
}

float DecodeSonySLog3(float slog) {
    if (slog >= 171.2102946929f / 1023.0f) {
        return std::pow(10.0f, (slog * 1023.0f - 420.0f) / 261.5f) * (0.18f + 0.01f) - 0.01f;
    } else {
        return (slog * 1023.0f - 95.0f) * 0.18f / 87.25f / 1.12f;
    }
}

float DecodeSonySLog2(float slog) {
    if (slog <= 0.03000122f) {
        return std::max(0.0f, (slog - 0.03000122f) / 3.5388127f);
    }
    return (std::pow(10.0f, ((slog - 0.03000122f) / 0.4326962f)) - 1.0f) / 219.0f * 155.0f / 100.0f;
}

float DecodeCanonCLog(float clog) {
    if (clog > 0.0730597f) {
        return (std::pow(10.0f, (clog - 0.0730597f) / 0.529136f) - 1.0f) * 0.18f / 8.0f;
    }
    return (clog - 0.0730597f) * 0.18f / (8.0f * 0.529136f * 2.302585f);
}

float DecodeCanonCLog2(float clog) {
    if (clog >= 0.06286f) {
        return (std::pow(10.0f, (clog - 0.06286f) / 0.24136f) - 1.0f) * 0.18f / 87.0f;
    }
    return (clog - 0.06286f) * 0.18f / (87.0f * 0.24136f * 2.302585f);
}

float DecodeCanonCLog3(float clog) {
    if (clog >= 0.0730597f) {
        return (std::pow(10.0f, (clog - 0.0730597f) / 0.38048f) - 1.0f) * 0.18f / 31.0f;
    }
    return (clog - 0.0730597f) * 0.18f / (31.0f * 0.38048f * 2.302585f);
}

float DecodePanasonicVLog(float vlog) {
    const float b = 0.0075f;
    const float c = 0.241514f;
    const float d = 0.598206f;
    if (vlog < 0.181f) {
        return (vlog - 0.125f) / 5.6f;
    }
    return std::pow(10.0f, (vlog - d) / c) - b;
}

float DecodeBMDFilmGen5(float bmd) {
    if (bmd <= 0.0844f) {
        return std::max(0.0f, (bmd - 0.05f) / 4.5f);
    }
    return std::pow(2.0f, (bmd - 0.5f) / 0.09f) * 0.18f;
}

float DecodeFujiFLog(float flog) {
    const float a = 0.555556f;
    const float b = 0.009468f;
    const float c = 0.344676f;
    const float d = 0.790453f;
    const float e = 8.735631f;
    const float f = 0.092864f;
    if (flog >= 0.1005377f) {
        return std::pow(10.0f, (flog - d) / c) / a - b;
    }
    return (flog - f) / e;
}

float DecodeFujiFLog2(float flog) {
    const float a = 5.555556f;
    const float b = 0.064829f;
    const float c = 0.245281f;
    const float d = 0.384316f;
    const float e = 8.799461f;
    const float f = 0.092864f;
    if (flog >= 0.1006866f) {
        return std::pow(10.0f, (flog - d) / c) / a - b;
    }
    return (flog - f) / e;
}

float DecodeDJIDLog(float dlog) {
    if (dlog <= 0.14f) {
        return (dlog - 0.0929f) / 6.025f;
    }
    return (std::pow(10.0f, (dlog - 0.398764f) / 0.2263f) - 1.0f) / 15.0f;
}

float DecodeDJIDLogM(float dlog) {
    if (dlog <= 0.15f) {
        return std::max(0.0f, (dlog - 0.08f) / 5.5f);
    }
    return std::pow(10.0f, (dlog - 0.42f) / 0.26f) * 0.18f;
}

float DecodeArriLogC3(float logc) {
    const float cut = 0.010591f;
    const float c = 0.24719f;
    const float d = 0.385537f;
    const float e = 8.0f;
    const float f = 0.092809f;
    if (logc > e * cut + f) {
        return (std::pow(10.0f, (logc - d) / c) - 0.010591f) / 0.989409f;
    }
    return (logc - f) / e;
}

float DecodeArriLogC4(float logc) {
    const float b = (1023.0f - 95.0f) / 1023.0f;
    const float c = 95.0f / 1023.0f;
    float s = (logc - c) / b;
    if (s >= 0.0f) {
        return (std::pow(2.0f, s * 14.0f - 6.0f) - 0.015625f);
    }
    return s * 0.015625f;
}

float DecodeRedLog3G10(float red) {
    const float a = 0.224282f;
    const float b = 155.975327f;
    const float c = 0.01f;
    if (red < 0.0f) {
        return (red / 0.01f) * c;
    }
    return (std::pow(10.0f, red / a) - 1.0f) / b - c;
}

float DecodeNikonNLog(float nlog) {
    if (nlog < 0.328f) {
        return (nlog / 0.65f) * 0.018f;
    }
    return std::pow(10.0f, (nlog - 0.616f) / 0.15f) * 0.18f;
}

// ---------------------------------------------------------------------
// Gamut Matrix Transforms
// ---------------------------------------------------------------------

static void MultiplyMatrix3x3(const float m[3][3], float& r, float& g, float& b) {
    float nr = m[0][0]*r + m[0][1]*g + m[0][2]*b;
    float ng = m[1][0]*r + m[1][1]*g + m[1][2]*b;
    float nb = m[2][0]*r + m[2][1]*g + m[2][2]*b;
    r = nr; g = ng; b = nb;
}

void ApplyGamutMatrix(int cameraProfile, float& r, float& g, float& b) {
    // ITU-R BT.2020 to Rec.709 (Apple Log, DJI, Sony BT2020)
    static const float M_BT2020[3][3] = {
        { 1.6604910f, -0.5876411f, -0.0728499f},
        {-0.1245505f,  1.1328999f, -0.0083494f},
        {-0.0181508f, -0.1005789f,  1.1187297f}
    };

    // Sony S-Gamut3.Cine to Rec.709
    static const float M_SGAMUT3CINE[3][3] = {
        { 1.599434f, -0.521503f, -0.077931f},
        {-0.201484f,  1.305260f, -0.103776f},
        {-0.016616f, -0.154098f,  1.170714f}
    };

    // Canon Cinema Gamut to Rec.709
    static const float M_CANON[3][3] = {
        { 1.7058f, -0.6242f, -0.0816f},
        {-0.1197f,  1.1578f, -0.0381f},
        {-0.0234f, -0.1244f,  1.1478f}
    };

    // Panasonic V-Gamut to Rec.709
    static const float M_VGAMUT[3][3] = {
        { 1.806576f, -0.695697f, -0.110879f},
        {-0.170090f,  1.305954f, -0.135864f},
        {-0.025206f, -0.154465f,  1.179671f}
    };

    // BMD Gen 5 to Rec.709
    static const float M_BMD5[3][3] = {
        { 1.7124f, -0.6053f, -0.1071f},
        {-0.1448f,  1.2361f, -0.0913f},
        {-0.0199f, -0.1189f,  1.1388f}
    };

    // Fuji F-Gamut to Rec.709
    static const float M_FGAMUT[3][3] = {
        { 1.6508f, -0.5694f, -0.0814f},
        {-0.1352f,  1.1812f, -0.0460f},
        {-0.0215f, -0.1211f,  1.1426f}
    };

    // ARRI Wide Gamut to Rec.709
    static const float M_AWG[3][3] = {
        { 1.6175f, -0.5373f, -0.0802f},
        {-0.0706f,  1.1346f, -0.0640f},
        {-0.0211f, -0.1570f,  1.1781f}
    };

    // REDWideGamutRGB to Rec.709
    static const float M_RWG[3][3] = {
        { 1.6705f, -0.5401f, -0.1304f},
        {-0.0988f,  1.1895f, -0.0907f},
        {-0.0157f, -0.1114f,  1.1271f}
    };

    switch (cameraProfile) {
        case CAM_APPLE_LOG_IPHONE:
        case CAM_DJI_DLOG:
        case CAM_DJI_DLOG_M:
        case CAM_NIKON_NLOG:
            MultiplyMatrix3x3(M_BT2020, r, g, b);
            break;
        case CAM_SONY_SLOG3:
            MultiplyMatrix3x3(M_SGAMUT3CINE, r, g, b);
            break;
        case CAM_CANON_CLOG2:
        case CAM_CANON_CLOG3:
            MultiplyMatrix3x3(M_CANON, r, g, b);
            break;
        case CAM_PANASONIC_VLOG:
            MultiplyMatrix3x3(M_VGAMUT, r, g, b);
            break;
        case CAM_BMD_FILM_GEN5:
            MultiplyMatrix3x3(M_BMD5, r, g, b);
            break;
        case CAM_FUJI_FLOG:
        case CAM_FUJI_FLOG2:
            MultiplyMatrix3x3(M_FGAMUT, r, g, b);
            break;
        case CAM_ARRI_LOGC3:
        case CAM_ARRI_LOGC4:
            MultiplyMatrix3x3(M_AWG, r, g, b);
            break;
        case CAM_RED_LOG3G10:
            MultiplyMatrix3x3(M_RWG, r, g, b);
            break;
        default:
            break;
    }
}

void LinearToRec709OETF(int outGamma, float& r, float& g, float& b) {
    auto convertChannel = [outGamma](float v) -> float {
        if (v <= 0.0f) return 0.0f;
        if (outGamma == OUT_REC709_GAMMA_24) {
            return std::pow(clampf(v), 1.0f / 2.4f);
        } else if (outGamma == OUT_REC709_GAMMA_22) {
            return std::pow(clampf(v), 1.0f / 2.2f);
        } else if (outGamma == OUT_SRGB) {
            return (v <= 0.0031308f) ? (v * 12.92f) : (1.055f * std::pow(clampf(v), 1.0f / 2.4f) - 0.055f);
        } else {
            // Standard BT.709 OETF
            return (v < 0.018f) ? (v * 4.5f) : (1.099f * std::pow(clampf(v), 0.45f) - 0.099f);
        }
    };
    r = convertChannel(r);
    g = convertChannel(g);
    b = convertChannel(b);
}

// ---------------------------------------------------------------------
// FastLogConverter Implementation
// ---------------------------------------------------------------------

FastLogConverter::FastLogConverter() : cameraProfile(0), outGamma(0), active(false) {
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            m[i][j] = (i == j) ? 1.0f : 0.0f;
        }
    }
    for (int i = 0; i < 4096; ++i) {
        decode_lut[i] = static_cast<float>(i) / 4095.0f;
        gain_lut[i] = 1.0f;
        gamma_lut[i] = static_cast<float>(i) / 4095.0f;
    }
}

void FastLogConverter::Setup(int profile, int gamma) {
    cameraProfile = profile;
    outGamma = gamma;
    if (profile == CAM_NONE) {
        active = false;
        return;
    }
    active = true;

    // 1. Precalculate 1D decode table (0..1 encoded -> scene linear reflectance)
    for (int i = 0; i < 4096; ++i) {
        float p = static_cast<float>(i) / 4095.0f;
        float linearVal = 0.0f;
        switch (profile) {
            case CAM_APPLE_LOG_IPHONE: linearVal = DecodeAppleLog(p); break;
            case CAM_SONY_SLOG3: linearVal = DecodeSonySLog3(p); break;
            case CAM_SONY_SLOG2: linearVal = DecodeSonySLog2(p); break;
            case CAM_CANON_CLOG: linearVal = DecodeCanonCLog(p); break;
            case CAM_CANON_CLOG2: linearVal = DecodeCanonCLog2(p); break;
            case CAM_CANON_CLOG3: linearVal = DecodeCanonCLog3(p); break;
            case CAM_PANASONIC_VLOG: linearVal = DecodePanasonicVLog(p); break;
            case CAM_BMD_FILM_GEN5:
            case CAM_BMD_FILM_GEN4: linearVal = DecodeBMDFilmGen5(p); break;
            case CAM_FUJI_FLOG: linearVal = DecodeFujiFLog(p); break;
            case CAM_FUJI_FLOG2: linearVal = DecodeFujiFLog2(p); break;
            case CAM_DJI_DLOG: linearVal = DecodeDJIDLog(p); break;
            case CAM_DJI_DLOG_M: linearVal = DecodeDJIDLogM(p); break;
            case CAM_ARRI_LOGC3: linearVal = DecodeArriLogC3(p); break;
            case CAM_ARRI_LOGC4: linearVal = DecodeArriLogC4(p); break;
            case CAM_RED_LOG3G10: linearVal = DecodeRedLog3G10(p); break;
            case CAM_NIKON_NLOG: linearVal = DecodeNikonNLog(p); break;
            default: linearVal = p; break;
        }
        decode_lut[i] = linearVal;
    }

    // 2. Setup 3x3 Matrix
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            m[i][j] = (i == j) ? 1.0f : 0.0f;
        }
    }
    switch (profile) {
        case CAM_APPLE_LOG_IPHONE:
        case CAM_DJI_DLOG:
        case CAM_DJI_DLOG_M:
        case CAM_NIKON_NLOG:
            // BT.2020 to Rec.709
            m[0][0] = 1.6604910f; m[0][1] = -0.5876411f; m[0][2] = -0.0728499f;
            m[1][0] = -0.1245505f; m[1][1] = 1.1328999f; m[1][2] = -0.0083494f;
            m[2][0] = -0.0181508f; m[2][1] = -0.1005789f; m[2][2] = 1.1187297f;
            break;
        case CAM_SONY_SLOG3:
            m[0][0] = 1.599434f; m[0][1] = -0.521503f; m[0][2] = -0.077931f;
            m[1][0] = -0.201484f; m[1][1] = 1.305260f; m[1][2] = -0.103776f;
            m[2][0] = -0.016616f; m[2][1] = -0.154098f; m[2][2] = 1.170714f;
            break;
        case CAM_CANON_CLOG2:
        case CAM_CANON_CLOG3:
            m[0][0] = 1.7058f; m[0][1] = -0.6242f; m[0][2] = -0.0816f;
            m[1][0] = -0.1197f; m[1][1] = 1.1578f; m[1][2] = -0.0381f;
            m[2][0] = -0.0234f; m[2][1] = -0.1244f; m[2][2] = 1.1478f;
            break;
        case CAM_PANASONIC_VLOG:
            m[0][0] = 1.806576f; m[0][1] = -0.695697f; m[0][2] = -0.110879f;
            m[1][0] = -0.170090f; m[1][1] = 1.305954f; m[1][2] = -0.135864f;
            m[2][0] = -0.025206f; m[2][1] = -0.154465f; m[2][2] = 1.179671f;
            break;
        case CAM_BMD_FILM_GEN5:
        case CAM_BMD_FILM_GEN4:
            m[0][0] = 1.7124f; m[0][1] = -0.6053f; m[0][2] = -0.1071f;
            m[1][0] = -0.1448f; m[1][1] = 1.2361f; m[1][2] = -0.0913f;
            m[2][0] = -0.0199f; m[2][1] = -0.1189f; m[2][2] = 1.1388f;
            break;
        case CAM_FUJI_FLOG:
        case CAM_FUJI_FLOG2:
            m[0][0] = 1.6508f; m[0][1] = -0.5694f; m[0][2] = -0.0814f;
            m[1][0] = -0.1352f; m[1][1] = 1.1812f; m[1][2] = -0.0460f;
            m[2][0] = -0.0215f; m[2][1] = -0.1211f; m[2][2] = 1.1426f;
            break;
        case CAM_ARRI_LOGC3:
        case CAM_ARRI_LOGC4:
            m[0][0] = 1.6175f; m[0][1] = -0.5373f; m[0][2] = -0.0802f;
            m[1][0] = -0.0706f; m[1][1] = 1.1346f; m[1][2] = -0.0640f;
            m[2][0] = -0.0211f; m[2][1] = -0.1570f; m[2][2] = 1.1781f;
            break;
        case CAM_RED_LOG3G10:
            m[0][0] = 1.6705f; m[0][1] = -0.5401f; m[0][2] = -0.1304f;
            m[1][0] = -0.0988f; m[1][1] = 1.1895f; m[1][2] = -0.0907f;
            m[2][0] = -0.0157f; m[2][1] = -0.1114f; m[2][2] = 1.1271f;
            break;
        default:
            break;
    }

    // 3. Precalculate Filmic Shoulder Gain Table
    const float knee = 0.18f; // 18% middle gray anchor
    const float shoulder = 2.2f;
    for (int i = 0; i < 4096; ++i) {
        float luma = static_cast<float>(i) / 256.0f;
        if (luma <= 1e-6f) {
            gain_lut[i] = 1.0f;
        } else if (luma <= knee) {
            gain_lut[i] = 1.0f;
        } else {
            float delta = luma - knee;
            float targetTone = knee + (1.0f - knee) * (delta / (delta + (1.0f - knee) * shoulder));
            gain_lut[i] = targetTone / luma;
        }
    }

    // 4. Precalculate 1D Output Gamma Table
    for (int i = 0; i < 4096; ++i) {
        float v = static_cast<float>(i) / 4095.0f;
        float out = v;
        if (gamma == OUT_REC709_GAMMA_24) {
            out = std::pow(v, 1.0f / 2.4f);
        } else if (gamma == OUT_REC709_GAMMA_22) {
            out = std::pow(v, 1.0f / 2.2f);
        } else if (gamma == OUT_SRGB) {
            out = (v <= 0.0031308f) ? (v * 12.92f) : (1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f);
        } else {
            // Standard BT.709 OETF
            out = (v < 0.018f) ? (v * 4.5f) : (1.099f * std::pow(v, 0.45f) - 0.099f);
        }
        gamma_lut[i] = clampf(out);
    }
}

RGBColor ConvertCameraLogToRec709(const RGBColor& inPixel, int cameraProfile, int outGamma) {
    if (cameraProfile == CAM_NONE) return inPixel;

    static thread_local FastLogConverter s_cachedConverter;
    static thread_local int s_lastProfile = -1;
    static thread_local int s_lastGamma = -1;

    if (s_lastProfile != cameraProfile || s_lastGamma != outGamma) {
        s_cachedConverter.Setup(cameraProfile, outGamma);
        s_lastProfile = cameraProfile;
        s_lastGamma = outGamma;
    }

    return s_cachedConverter.Convert(inPixel.r, inPixel.g, inPixel.b, inPixel.a);
}

// ---------------------------------------------------------------------
// Color Space Conversions (HSL / RGB)
// ---------------------------------------------------------------------

void RGBtoHSL(float r, float g, float b, float& h, float& s, float& l) {
    float max_c = std::max(r, std::max(g, b));
    float min_c = std::min(r, std::min(g, b));
    float delta = max_c - min_c;
    l = (max_c + min_c) * 0.5f;

    if (delta <= 1e-5f) {
        h = 0.0f;
        s = 0.0f;
        return;
    }
    s = (l > 0.5f) ? (delta / (2.0f - max_c - min_c)) : (delta / (max_c + min_c));

    if (max_c == r) {
        h = std::fmod(((g - b) / delta), 6.0f);
    } else if (max_c == g) {
        h = ((b - r) / delta) + 2.0f;
    } else {
        h = ((r - g) / delta) + 4.0f;
    }
    h *= 60.0f;
    if (h < 0.0f) h += 360.0f;
}

void HSLtoRGB(float h, float s, float l, float& r, float& g, float& b) {
    float c = (1.0f - std::fabs(2.0f * l - 1.0f)) * s;
    float x = c * (1.0f - std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
    float m = l - c * 0.5f;

    if (h < 60.0f) {
        r = c; g = x; b = 0.0f;
    } else if (h < 120.0f) {
        r = x; g = c; b = 0.0f;
    } else if (h < 180.0f) {
        r = 0.0f; g = c; b = x;
    } else if (h < 240.0f) {
        r = 0.0f; g = x; b = c;
    } else if (h < 300.0f) {
        r = x; g = 0.0f; b = c;
    } else {
        r = c; g = 0.0f; b = x;
    }
    r += m; g += m; b += m;
}

// ---------------------------------------------------------------------
// Basic Adjustments Engine
// ---------------------------------------------------------------------

static float SCurve(float x, float contrast) {
    const float p = 0.45f;
    if (x <= p) {
        return p * std::pow(std::max(0.0f, x / p), contrast);
    } else {
        return 1.0f - (1.0f - p) * std::pow(std::max(0.0f, (1.0f - x) / (1.0f - p)), contrast);
    }
}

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
) {
    float r = in.r;
    float g = in.g;
    float b = in.b;

    // 1. Exposure (in EV stops: 2^EV)
    if (std::abs(exposure) > 1e-4f) {
        float gain = std::pow(2.0f, exposure);
        r *= gain;
        g *= gain;
        b *= gain;
    }

    // 2. Temperature & Tint
    if (std::abs(temperature) > 1e-4f || std::abs(tint) > 1e-4f) {
        float tempFactor = temperature * 0.003f;
        float tintFactor = tint * 0.003f;
        r += tempFactor * 1.2f;
        b -= tempFactor * 1.2f;
        g += tintFactor * 1.1f;
        r -= tintFactor * 0.5f;
        b -= tintFactor * 0.5f;
    }

    // 3. Contrast (S-Curve)
    if (std::abs(contrast - 1.0f) > 1e-4f) {
        r = SCurve(clampf(r), contrast);
        g = SCurve(clampf(g), contrast);
        b = SCurve(clampf(b), contrast);
    }

    // 4. Highlights recovery / compression
    if (std::abs(highlights) > 1e-4f) {
        float highFactor = highlights * 0.004f;
        float luma = 0.2126f * r + 0.7152f * g + 0.0722f * b;
        float hWeight = std::pow(clampf(luma), 2.0f);
        r += hWeight * highFactor;
        g += hWeight * highFactor;
        b += hWeight * highFactor;
    }

    // 5. Fade (Milky / Matte black lift)
    if (fade > 1e-4f) {
        float lift = (fade / 100.0f) * 0.15f;
        r = lift + (1.0f - lift) * r;
        g = lift + (1.0f - lift) * g;
        b = lift + (1.0f - lift) * b;
    }

    // 6. Colour Richness (Perceptual Vibrance)
    if (std::abs(colourRichness) > 1e-4f) {
        float h, s, l;
        RGBtoHSL(clampf(r), clampf(g), clampf(b), h, s, l);
        float vibranceAmount = (colourRichness / 100.0f);
        // Boost lower saturated colors more than high saturated ones
        s += (1.0f - s) * vibranceAmount * 0.6f;
        HSLtoRGB(h, clampf(s), l, r, g, b);
    }

    // 7. Bleach Bypass (Silver retention: high contrast + desaturation)
    if (bleachBypass > 1e-4f) {
        float bbWeight = bleachBypass / 100.0f;
        float luma = 0.2126f * r + 0.7152f * g + 0.0722f * b;
        // Hard light / overlay blend with luminance
        auto overlay = [](float base, float blend) -> float {
            return (base < 0.5f) ? (2.0f * base * blend) : (1.0f - 2.0f * (1.0f - base) * (1.0f - blend));
        };
        float bb_r = overlay(r, luma);
        float bb_g = overlay(g, luma);
        float bb_b = overlay(b, luma);
        r = (1.0f - bbWeight) * r + bbWeight * bb_r;
        g = (1.0f - bbWeight) * g + bbWeight * bb_g;
        b = (1.0f - bbWeight) * b + bbWeight * bb_b;
    }

    // 8. Global Saturation
    if (std::abs(saturation - 1.0f) > 1e-4f) {
        float luma = 0.2126f * r + 0.7152f * g + 0.0722f * b;
        r = luma + saturation * (r - luma);
        g = luma + saturation * (g - luma);
        b = luma + saturation * (b - luma);
    }

    // Blend by Module Intensity
    float mix = clampf(intensity / 100.0f);
    r = in.r + mix * (r - in.r);
    g = in.g + mix * (g - in.g);
    b = in.b + mix * (b - in.b);

    return RGBColor(clampf(r), clampf(g), clampf(b), in.a);
}

// ---------------------------------------------------------------------
// Black & White Point
// ---------------------------------------------------------------------

RGBColor ApplyBlackWhitePoint(
    const RGBColor& in,
    float blackPoint,
    float whitePoint,
    int colorMode,
    float intensity
) {
    float bp = (blackPoint / 100.0f) * 0.20f;
    float wp = 1.0f + (whitePoint / 100.0f) * 0.20f;
    float range = std::max(1e-4f, wp - bp);

    float r = in.r;
    float g = in.g;
    float b = in.b;

    if (colorMode == 1) {
        // Luma only
        float luma = 0.2126f * r + 0.7152f * g + 0.0722f * b;
        float newLuma = clampf((luma - bp) / range);
        float scale = (luma > 1e-5f) ? (newLuma / luma) : 1.0f;
        r *= scale;
        g *= scale;
        b *= scale;
    } else if (colorMode == 2) {
        // Hue Preserved (HSV)
        float h, s, v;
        RGBtoHSL(clampf(r), clampf(g), clampf(b), h, s, v);
        v = clampf((v - bp) / range);
        HSLtoRGB(h, s, v, r, g, b);
    } else {
        // Normal RGB scale
        r = (r - bp) / range;
        g = (g - bp) / range;
        b = (b - bp) / range;
    }

    float mix = clampf(intensity / 100.0f);
    r = in.r + mix * (r - in.r);
    g = in.g + mix * (g - in.g);
    b = in.b + mix * (b - in.b);

    return RGBColor(clampf(r), clampf(g), clampf(b), in.a);
}

// ---------------------------------------------------------------------
// Split Toning
// ---------------------------------------------------------------------

RGBColor ApplySplitToning(
    const RGBColor& in,
    float highHue, float highSat,
    float shadowHue, float shadowSat,
    float balance, float intensity
) {
    float luma = 0.2126f * in.r + 0.7152f * in.g + 0.0722f * in.b;
    float pivot = 0.5f + (balance / 100.0f) * 0.35f;

    // Weights
    float shadowWeight = std::pow(std::max(0.0f, (pivot - luma) / pivot), 1.5f);
    float highWeight = std::pow(std::max(0.0f, (luma - pivot) / (1.0f - pivot)), 1.5f);

    float hr, hg, hb;
    HSLtoRGB(highHue, clampf(highSat / 100.0f), 0.5f, hr, hg, hb);

    float sr, sg, sb;
    HSLtoRGB(shadowHue, clampf(shadowSat / 100.0f), 0.5f, sr, sg, sb);

    float r = in.r + (highWeight * (hr - 0.5f) + shadowWeight * (sr - 0.5f)) * 0.4f;
    float g = in.g + (highWeight * (hg - 0.5f) + shadowWeight * (sg - 0.5f)) * 0.4f;
    float b = in.b + (highWeight * (hb - 0.5f) + shadowWeight * (sb - 0.5f)) * 0.4f;

    float mix = clampf(intensity / 100.0f);
    r = in.r + mix * (r - in.r);
    g = in.g + mix * (g - in.g);
    b = in.b + mix * (b - in.b);

    return RGBColor(clampf(r), clampf(g), clampf(b), in.a);
}

// ---------------------------------------------------------------------
// Skin Tone Protection & Vector Correction
// ---------------------------------------------------------------------

RGBColor ApplySkinToneProtection(
    const RGBColor& original,
    const RGBColor& graded,
    float skinProtection,
    float skinHueShift,
    float skinSmoothness,
    float intensity
) {
    float h, s, l;
    RGBtoHSL(original.r, original.g, original.b, h, s, l);

    // Standard human skin hue vector: 15° to 45° in HSL
    float targetHue = 26.0f;
    float hueDist = std::fabs(h - targetHue);
    if (hueDist > 180.0f) hueDist = 360.0f - hueDist;

    // Skin mask confidence
    float hueConfidence = std::max(0.0f, 1.0f - hueDist / 30.0f);
    float satConfidence = (s >= 0.12f && s <= 0.75f) ? 1.0f : 0.0f;
    float lumaConfidence = (l >= 0.18f && l <= 0.88f) ? 1.0f : 0.0f;

    float skinMask = hueConfidence * satConfidence * lumaConfidence;
    if (skinMask <= 0.0f) return graded;

    // Protect original skin from aggressive grading
    float protectMix = skinMask * (skinProtection / 100.0f) * (intensity / 100.0f);
    float r = (1.0f - protectMix) * graded.r + protectMix * original.r;
    float g = (1.0f - protectMix) * graded.g + protectMix * original.g;
    float b = (1.0f - protectMix) * graded.b + protectMix * original.b;

    // Optional Hue shift toward golden/healthy line
    if (std::abs(skinHueShift) > 1e-4f) {
        float gh, gs, gl;
        RGBtoHSL(r, g, b, gh, gs, gl);
        gh += skinHueShift * 0.2f * skinMask;
        HSLtoRGB(gh, gs, gl, r, g, b);
    }

    return RGBColor(clampf(r), clampf(g), clampf(b), graded.a);
}

// ---------------------------------------------------------------------
// Color Punch (Selective Hue Boosting)
// ---------------------------------------------------------------------

RGBColor ApplyColorPunch(
    const RGBColor& in,
    int preset,
    float redBoost, float greenBoost, float blueBoost,
    float cyanBoost, float magentaBoost, float yellowBoost,
    float intensity
) {
    float h, s, l;
    RGBtoHSL(in.r, in.g, in.b, h, s, l);

    // Preset offsets
    if (preset == 1) { // Vivid Punch
        s *= 1.25f;
    } else if (preset == 2) { // Deep Reds
        redBoost += 30.0f;
    } else if (preset == 3) { // Ocean Pop
        blueBoost += 35.0f; cyanBoost += 25.0f;
    } else if (preset == 4) { // Foliage Boost
        greenBoost += 30.0f; yellowBoost += 15.0f;
    } else if (preset == 5) { // Sunset Glow
        redBoost += 25.0f; yellowBoost += 35.0f;
    }

    auto getBoostForHue = [&](float hue) -> float {
        // Red: 345°..15°, Yellow: 45°..75°, Green: 105°..135°
        // Cyan: 165°..195°, Blue: 225°..255°, Magenta: 285°..315°
        if (hue >= 330.0f || hue <= 30.0f) return redBoost;
        if (hue > 30.0f && hue <= 90.0f) return yellowBoost;
        if (hue > 90.0f && hue <= 150.0f) return greenBoost;
        if (hue > 150.0f && hue <= 210.0f) return cyanBoost;
        if (hue > 210.0f && hue <= 270.0f) return blueBoost;
        return magentaBoost;
    };

    float boost = getBoostForHue(h) / 100.0f;
    s = clampf(s * (1.0f + boost));

    float r, g, b;
    HSLtoRGB(h, s, l, r, g, b);

    float mix = clampf(intensity / 100.0f);
    r = in.r + mix * (r - in.r);
    g = in.g + mix * (g - in.g);
    b = in.b + mix * (b - in.b);

    return RGBColor(clampf(r), clampf(g), clampf(b), in.a);
}

// ---------------------------------------------------------------------
// Advanced Vignette
// ---------------------------------------------------------------------

RGBColor ApplyAdvancedVignette(
    const RGBColor& in,
    float x_norm, float y_norm,
    float amount, float size, float feather, float roundness,
    float centerX, float centerY
) {
    if (std::abs(amount) < 1e-4f) return in;

    float dx = (x_norm - centerX);
    float dy = (y_norm - centerY) / std::max(0.1f, roundness);
    float dist = std::sqrt(dx * dx + dy * dy);

    float innerR = size * 0.5f;
    float outerR = innerR + std::max(0.01f, feather * 0.7f);

    float vigFactor = 0.0f;
    if (dist > innerR) {
        vigFactor = clampf((dist - innerR) / (outerR - innerR));
        vigFactor = vigFactor * vigFactor * (3.0f - 2.0f * vigFactor); // Smoothstep
    }

    float falloff = 1.0f + (amount / 100.0f) * vigFactor;
    return RGBColor(clampf(in.r * falloff), clampf(in.g * falloff), clampf(in.b * falloff), in.a);
}

// ---------------------------------------------------------------------
// Procedural Film Grain (Zone-weighted)
// ---------------------------------------------------------------------

static float FastHash(int x, int y, int frame) {
    int n = x * 374761393 + y * 668265263 + frame * 3628273;
    n = (n ^ (n >> 13)) * 1274126177;
    return ((n * (n * n * 15731 + 789221) + 1376312589) & 0x7fffffff) / float(0x7fffffff);
}

RGBColor ApplyFilmGrain(
    const RGBColor& in,
    int pixelX, int pixelY, int frameNumber,
    int preset, float grainSize, float roughness,
    float shadowWeight, float midWeight, float highWeight,
    float intensity
) {
    float luma = 0.2126f * in.r + 0.7152f * in.g + 0.0722f * in.b;

    // Real film response: heavy in midtones, reduced in deep shadows & highlights
    float midZone = 4.0f * luma * (1.0f - luma);
    float shadowZone = std::pow(1.0f - luma, 2.0f);
    float highZone = std::pow(luma, 2.0f);

    float response = (shadowZone * shadowWeight + midZone * midWeight + highZone * highWeight) / 100.0f;

    // Granularity hash
    int sx = static_cast<int>(pixelX / std::max(1.0f, grainSize));
    int sy = static_cast<int>(pixelY / std::max(1.0f, grainSize));
    float noise = (FastHash(sx, sy, frameNumber) - 0.5f) * 2.0f;

    float grainDelta = noise * response * (intensity / 100.0f) * 0.12f;

    return RGBColor(
        clampf(in.r + grainDelta),
        clampf(in.g + grainDelta),
        clampf(in.b + grainDelta),
        in.a
    );
}

// ---------------------------------------------------------------------
// Optical Halation
// ---------------------------------------------------------------------

RGBColor ApplyHalation(
    const RGBColor& in,
    const RGBColor& blurredHighs,
    float threshold, float spread, float smoothness,
    float innerGlow, float redTint, float intensity
) {
    float luma = 0.2126f * in.r + 0.7152f * in.g + 0.0722f * in.b;
    float threshNorm = threshold / 100.0f;

    if (luma < threshNorm) return in;

    float excess = (luma - threshNorm) / (1.0f - threshNorm + 1e-4f);
    excess = std::pow(clampf(excess), 1.5f);

    float haloR = blurredHighs.r * (1.0f + redTint * 0.5f);
    float haloG = blurredHighs.g * 0.35f;
    float haloB = blurredHighs.b * 0.10f;

    float mix = clampf(intensity / 100.0f) * excess * (innerGlow / 100.0f);

    return RGBColor(
        clampf(in.r + haloR * mix),
        clampf(in.g + haloG * mix),
        clampf(in.b + haloB * mix),
        in.a
    );
}

} // namespace Chroma
