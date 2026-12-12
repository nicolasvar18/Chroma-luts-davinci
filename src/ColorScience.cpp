#include "ColorScience.h"
#include <cmath>
#include <algorithm>
#include <mutex>

namespace Chroma {

// ---------------------------------------------------------------------
// Names
// ---------------------------------------------------------------------
const char* CameraProfileName(int profile) {
    static const char* names[CAM_COUNT] = {
        "None",
        "Apple iPhone Log (ProRes)",
        "Sony S-Log3 (S-Gamut3.Cine)",
        "Sony S-Log2 (S-Gamut)",
        "Canon C-Log (Rec.709 gamut)",
        "Canon C-Log2 (Cinema Gamut)",
        "Canon C-Log3 (Cinema Gamut)",
        "Panasonic V-Log (V-Gamut)",
        "Blackmagic Film Gen 5",
        "Blackmagic Film Gen 4",
        "Fujifilm F-Log (F-Gamut)",
        "Fujifilm F-Log2 (F-Gamut)",
        "DJI D-Log (D-Gamut)",
        "DJI D-Log M",
        "ARRI LogC3 EI800 (AWG3)",
        "ARRI LogC4 (AWG4)",
        "RED Log3G10 (RWG)",
        "Nikon N-Log (N-Gamut)"
    };
    if (profile < 0 || profile >= CAM_COUNT) return "None";
    return names[profile];
}

const char* CameraConversionFileName(int profile) {
    static const char* names[CAM_COUNT] = {
        "",
        "Apple_iPhone_Log_to_Rec709",
        "Sony_SLog3_SGamut3Cine_to_Rec709",
        "Sony_SLog2_SGamut_to_Rec709",
        "Canon_CLog_to_Rec709",
        "Canon_CLog2_CinemaGamut_to_Rec709",
        "Canon_CLog3_CinemaGamut_to_Rec709",
        "Panasonic_VLog_VGamut_to_Rec709",
        "BMD_Film_Gen5_to_Rec709",
        "BMD_Film_Gen4_to_Rec709",
        "Fujifilm_FLog_to_Rec709",
        "Fujifilm_FLog2_to_Rec709",
        "DJI_DLog_to_Rec709",
        "DJI_DLog_M_to_Rec709",
        "ARRI_LogC3_to_Rec709",
        "ARRI_LogC4_to_Rec709",
        "RED_Log3G10_RWG_to_Rec709",
        "Nikon_NLog_to_Rec709"
    };
    if (profile < 0 || profile >= CAM_COUNT) return "";
    return names[profile];
}

// ---------------------------------------------------------------------
// Camera Log Decoders (code value 0..1 -> scene linear, 0.18 = mid grey)
// Formulas follow the manufacturers' published transfer characteristics.
// ---------------------------------------------------------------------

// Apple Log Profile White Paper (2023)
float DecodeAppleLog(float P) {
    const float R0 = -0.05641088f;
    const float Rt = 0.01f;
    const float c = 47.28711236f;
    const float beta = 0.00964052f;
    const float gamma = 0.08550479f;
    const float delta = 0.69336945f;
    const float Pt = c * ((Rt - R0) * (Rt - R0)); // 0.20856
    if (P >= Pt) {
        return std::pow(2.0f, (P - delta) / gamma) - beta;
    } else if (P >= 0.0f) {
        return std::sqrt(std::max(0.0f, P / c)) + R0;
    }
    return R0;
}

// Sony S-Log3 (Technical Summary for S-Gamut3.Cine/S-Log3)
float DecodeSonySLog3(float v) {
    const float cut = 171.2102946929f / 1023.0f;
    if (v >= cut) {
        return std::pow(10.0f, (v * 1023.0f - 420.0f) / 261.5f) * (0.18f + 0.01f) - 0.01f;
    }
    return (v * 1023.0f - 95.0f) * 0.01125000f / (171.2102946929f - 95.0f);
}

// Sony S-Log2 (x = reflectance / 0.9, i.e. 90% white = 1.0)
float DecodeSonySLog2(float v) {
    const float cut = 0.030001222851889303f; // encoding of x = 0
    const float k = 0.9f * (219.0f / 155.0f);
    if (v >= cut) {
        return k * (std::pow(10.0f, (v - 0.616596f - 0.03f) / 0.432699f) - 0.037584f);
    }
    return 0.9f * (v - cut) / 3.53881278538813f;
}

// Canon Log (x = reflectance / 0.9)
float DecodeCanonCLog(float v) {
    const float off = 0.0730597f;
    const float a = 0.529136f;
    const float m = 10.1596f;
    float x;
    if (v >= off) {
        x = (std::pow(10.0f, (v - off) / a) - 1.0f) / m;
    } else {
        x = -(std::pow(10.0f, (off - v) / a) - 1.0f) / m;
    }
    return 0.9f * x;
}

// Canon Log 2
float DecodeCanonCLog2(float v) {
    const float off = 0.092864125f;
    const float a = 0.24136077f;
    const float m = 87.099375f;
    float x;
    if (v >= off) {
        x = (std::pow(10.0f, (v - off) / a) - 1.0f) / m;
    } else {
        x = -(std::pow(10.0f, (off - v) / a) - 1.0f) / m;
    }
    return 0.9f * x;
}

// Canon Log 3
float DecodeCanonCLog3(float v) {
    const float a = 0.36726845f;
    const float m = 14.98325f;
    float x;
    if (v < 0.097465473f) {
        x = -(std::pow(10.0f, (0.12783901f - v) / a) - 1.0f) / m;
    } else if (v <= 0.15277891f) {
        x = (v - 0.12512219f) / 1.9754798f;
    } else {
        x = (std::pow(10.0f, (v - 0.12240537f) / a) - 1.0f) / m;
    }
    return 0.9f * x;
}

// Panasonic V-Log (V-Log/V-Gamut reference manual)
float DecodePanasonicVLog(float v) {
    const float cut = 0.181f;
    const float b = 0.00873f;
    const float c = 0.241514f;
    const float d = 0.598206f;
    if (v < cut) {
        return (v - 0.125f) / 5.6f;
    }
    return std::pow(10.0f, (v - d) / c) - b;
}

// Blackmagic Film Generation 5
float DecodeBMDFilmGen5(float v) {
    const float A = 0.08692876065491224f;
    const float B = 0.005494072432257808f;
    const float C = 0.5300133392291939f;
    const float D = 8.283605932402494f;
    const float E = 0.09246575342465753f;
    const float logCut = D * 0.005f + E;
    if (v < logCut) {
        return (v - E) / D;
    }
    return std::exp((v - C) / A) - B;
}

// Blackmagic Film Generation 4 (Pocket 4K / URSA Gen 4: shallower highlight slope, 0.384 -> 0.18)
float DecodeBMDFilmGen4(float v) {
    const float A = 0.108f;
    const float B = 0.0085f;
    const float C = 0.564215f;
    const float D = 8.0f;
    const float E = 0.05926f;
    const float logCut = D * 0.005f + E;
    if (v < logCut) {
        return (v - E) / D;
    }
    return std::exp((v - C) / A) - B;
}

// Fujifilm F-Log
float DecodeFujiFLog(float v) {
    const float a = 0.555556f;
    const float b = 0.009468f;
    const float c = 0.344676f;
    const float d = 0.790453f;
    const float e = 8.735631f;
    const float f = 0.092864f;
    if (v >= 0.100537775223865f) {
        return (std::pow(10.0f, (v - d) / c) - b) / a;
    }
    return (v - f) / e;
}

// Fujifilm F-Log2
float DecodeFujiFLog2(float v) {
    const float a = 5.555556f;
    const float b = 0.064829f;
    const float c = 0.245281f;
    const float d = 0.384316f;
    const float e = 8.799461f;
    const float f = 0.092864f;
    if (v >= 0.100686685370811f) {
        return (std::pow(10.0f, (v - d) / c) - b) / a;
    }
    return (v - f) / e;
}

// DJI D-Log (DJI D-Log white paper)
float DecodeDJIDLog(float v) {
    if (v <= 0.14f) {
        return (v - 0.0929f) / 6.025f;
    }
    return (std::pow(10.0f, (v - 0.584555f) / 0.256663f) - 0.0108f) / 0.9892f;
}

// DJI D-Log M: DJI has not published the curve. Smooth approximation matched to the
// published D-Log M to Rec.709 LUT (mid grey ~42%, reduced highlight headroom).
float DecodeDJIDLogM(float v) {
    const float cut = 0.15f;
    const float base = std::pow(10.0f, (cut - 0.42f) / 0.26f) * 0.18f; // value at cut
    if (v <= cut) {
        float slope = base * 2.302585f / 0.26f;
        return std::max(0.0f, base + (v - cut) * slope);
    }
    return std::pow(10.0f, (v - 0.42f) / 0.26f) * 0.18f;
}

// ARRI LogC3 (EI 800)
float DecodeArriLogC3(float v) {
    const float cut = 0.010591f;
    const float a = 5.555556f;
    const float b = 0.052272f;
    const float c = 0.247190f;
    const float d = 0.385537f;
    const float e = 5.367655f;
    const float f = 0.092809f;
    if (v > e * cut + f) {
        return (std::pow(10.0f, (v - d) / c) - b) / a;
    }
    return (v - f) / e;
}

// ARRI LogC4
float DecodeArriLogC4(float v) {
    const float a = (262144.0f - 16.0f) / 117.45f;
    const float b = (1023.0f - 95.0f) / 1023.0f;
    const float c = 95.0f / 1023.0f;
    const float s = (7.0f * 0.69314718f * std::pow(2.0f, 7.0f - 14.0f * c / b)) / (a * b);
    const float t = (std::pow(2.0f, 14.0f * (-c / b) + 6.0f) - 64.0f) / a;
    if (v < 0.0f) {
        return v * s + t;
    }
    return (std::pow(2.0f, 14.0f * ((v - c) / b) + 6.0f) - 64.0f) / a;
}

// RED Log3G10 (v3)
float DecodeRedLog3G10(float v) {
    const float a = 0.224282f;
    const float b = 155.975327f;
    const float c = 0.01f;
    const float g = 15.1927f;
    float x;
    if (v < 0.0f) {
        x = v / g;
    } else {
        x = (std::pow(10.0f, v / a) - 1.0f) / b;
    }
    return x - c;
}

// Nikon N-Log
float DecodeNikonNLog(float v) {
    float cv = v * 1023.0f;
    if (cv < 452.0f) {
        float t = cv / 650.0f;
        return t * t * t - 0.0075f;
    }
    return std::exp((cv - 619.0f) / 150.0f);
}

float DecodeCameraLog(int profile, float v) {
    switch (profile) {
        case CAM_APPLE_LOG_IPHONE: return DecodeAppleLog(v);
        case CAM_SONY_SLOG3:       return DecodeSonySLog3(v);
        case CAM_SONY_SLOG2:       return DecodeSonySLog2(v);
        case CAM_CANON_CLOG:       return DecodeCanonCLog(v);
        case CAM_CANON_CLOG2:      return DecodeCanonCLog2(v);
        case CAM_CANON_CLOG3:      return DecodeCanonCLog3(v);
        case CAM_PANASONIC_VLOG:   return DecodePanasonicVLog(v);
        case CAM_BMD_FILM_GEN5:    return DecodeBMDFilmGen5(v);
        case CAM_BMD_FILM_GEN4:    return DecodeBMDFilmGen4(v);
        case CAM_FUJI_FLOG:        return DecodeFujiFLog(v);
        case CAM_FUJI_FLOG2:       return DecodeFujiFLog2(v);
        case CAM_DJI_DLOG:         return DecodeDJIDLog(v);
        case CAM_DJI_DLOG_M:       return DecodeDJIDLogM(v);
        case CAM_ARRI_LOGC3:       return DecodeArriLogC3(v);
        case CAM_ARRI_LOGC4:       return DecodeArriLogC4(v);
        case CAM_RED_LOG3G10:      return DecodeRedLog3G10(v);
        case CAM_NIKON_NLOG:       return DecodeNikonNLog(v);
        default:                   return v;
    }
}

// ---------------------------------------------------------------------
// Gamut matrices derived from chromaticity primaries
// ---------------------------------------------------------------------
namespace {

struct Primaries { float rx, ry, gx, gy, bx, by, wx, wy; };

const Primaries kRec709   = {0.640f, 0.330f, 0.300f, 0.600f, 0.150f, 0.060f, 0.3127f, 0.3290f};
const Primaries kBT2020   = {0.708f, 0.292f, 0.170f, 0.797f, 0.131f, 0.046f, 0.3127f, 0.3290f};
const Primaries kSGamut3C = {0.766f, 0.275f, 0.225f, 0.800f, 0.089f, -0.087f, 0.3127f, 0.3290f};
const Primaries kSGamut3  = {0.730f, 0.280f, 0.140f, 0.855f, 0.100f, -0.050f, 0.3127f, 0.3290f};
const Primaries kCanonCG  = {0.740f, 0.270f, 0.170f, 1.140f, 0.080f, -0.100f, 0.3127f, 0.3290f};
const Primaries kVGamut   = {0.730f, 0.280f, 0.165f, 0.840f, 0.100f, -0.030f, 0.3127f, 0.3290f};
const Primaries kAWG3     = {0.6840f, 0.3130f, 0.2210f, 0.8480f, 0.0861f, -0.1020f, 0.3127f, 0.3290f};
const Primaries kAWG4     = {0.7347f, 0.2653f, 0.1424f, 0.8576f, 0.0991f, -0.0308f, 0.3127f, 0.3290f};
const Primaries kRWG      = {0.780308f, 0.304253f, 0.121595f, 1.493994f, 0.095612f, -0.084589f, 0.3127f, 0.3290f};
const Primaries kBMDWG5   = {0.7177215f, 0.3171181f, 0.2280410f, 0.8615690f, 0.1005841f, -0.0820452f, 0.3127f, 0.3290f};
const Primaries kDGamut   = {0.710f, 0.310f, 0.210f, 0.880f, 0.090f, -0.080f, 0.3127f, 0.3290f};

Mat3 Identity() {
    Mat3 I;
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) I.m[i][j] = (i == j) ? 1.0f : 0.0f;
    return I;
}

Mat3 Mul(const Mat3& A, const Mat3& B) {
    Mat3 C;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            C.m[i][j] = A.m[i][0] * B.m[0][j] + A.m[i][1] * B.m[1][j] + A.m[i][2] * B.m[2][j];
    return C;
}

Mat3 Inverse(const Mat3& A) {
    const float (*m)[3] = A.m;
    double det = (double)m[0][0] * ((double)m[1][1] * m[2][2] - (double)m[1][2] * m[2][1])
               - (double)m[0][1] * ((double)m[1][0] * m[2][2] - (double)m[1][2] * m[2][0])
               + (double)m[0][2] * ((double)m[1][0] * m[2][1] - (double)m[1][1] * m[2][0]);
    Mat3 R = Identity();
    if (std::fabs(det) < 1e-12) return R;
    double inv = 1.0 / det;
    R.m[0][0] = (float)(((double)m[1][1] * m[2][2] - (double)m[1][2] * m[2][1]) * inv);
    R.m[0][1] = (float)(((double)m[0][2] * m[2][1] - (double)m[0][1] * m[2][2]) * inv);
    R.m[0][2] = (float)(((double)m[0][1] * m[1][2] - (double)m[0][2] * m[1][1]) * inv);
    R.m[1][0] = (float)(((double)m[1][2] * m[2][0] - (double)m[1][0] * m[2][2]) * inv);
    R.m[1][1] = (float)(((double)m[0][0] * m[2][2] - (double)m[0][2] * m[2][0]) * inv);
    R.m[1][2] = (float)(((double)m[0][2] * m[1][0] - (double)m[0][0] * m[1][2]) * inv);
    R.m[2][0] = (float)(((double)m[1][0] * m[2][1] - (double)m[1][1] * m[2][0]) * inv);
    R.m[2][1] = (float)(((double)m[0][1] * m[2][0] - (double)m[0][0] * m[2][1]) * inv);
    R.m[2][2] = (float)(((double)m[0][0] * m[1][1] - (double)m[0][1] * m[1][0]) * inv);
    return R;
}

// RGB (linear, given primaries) -> XYZ
Mat3 RGBtoXYZ(const Primaries& p) {
    float Xr = p.rx / p.ry, Yr = 1.0f, Zr = (1.0f - p.rx - p.ry) / p.ry;
    float Xg = p.gx / p.gy, Yg = 1.0f, Zg = (1.0f - p.gx - p.gy) / p.gy;
    float Xb = p.bx / p.by, Yb = 1.0f, Zb = (1.0f - p.bx - p.by) / p.by;
    float Xw = p.wx / p.wy, Yw = 1.0f, Zw = (1.0f - p.wx - p.wy) / p.wy;

    Mat3 P;
    P.m[0][0] = Xr; P.m[0][1] = Xg; P.m[0][2] = Xb;
    P.m[1][0] = Yr; P.m[1][1] = Yg; P.m[1][2] = Yb;
    P.m[2][0] = Zr; P.m[2][1] = Zg; P.m[2][2] = Zb;
    Mat3 Pi = Inverse(P);
    float Sr = Pi.m[0][0] * Xw + Pi.m[0][1] * Yw + Pi.m[0][2] * Zw;
    float Sg = Pi.m[1][0] * Xw + Pi.m[1][1] * Yw + Pi.m[1][2] * Zw;
    float Sb = Pi.m[2][0] * Xw + Pi.m[2][1] * Yw + Pi.m[2][2] * Zw;

    Mat3 M;
    M.m[0][0] = Sr * Xr; M.m[0][1] = Sg * Xg; M.m[0][2] = Sb * Xb;
    M.m[1][0] = Sr * Yr; M.m[1][1] = Sg * Yg; M.m[1][2] = Sb * Yb;
    M.m[2][0] = Sr * Zr; M.m[2][1] = Sg * Zg; M.m[2][2] = Sb * Zb;
    return M;
}

Mat3 CameraTo709(const Primaries& cam) {
    Mat3 camToXYZ = RGBtoXYZ(cam);
    Mat3 xyzTo709 = Inverse(RGBtoXYZ(kRec709));
    return Mul(xyzTo709, camToXYZ);
}

const Primaries* PrimariesFor(int profile) {
    switch (profile) {
        case CAM_APPLE_LOG_IPHONE: return &kBT2020;
        case CAM_SONY_SLOG3:       return &kSGamut3C;
        case CAM_SONY_SLOG2:       return &kSGamut3;
        case CAM_CANON_CLOG:       return nullptr;      // Canon Log is commonly recorded in Rec.709 gamut
        case CAM_CANON_CLOG2:      return &kCanonCG;
        case CAM_CANON_CLOG3:      return &kCanonCG;
        case CAM_PANASONIC_VLOG:   return &kVGamut;
        case CAM_BMD_FILM_GEN5:    return &kBMDWG5;
        case CAM_BMD_FILM_GEN4:    return &kBMDWG5;
        case CAM_FUJI_FLOG:        return &kBT2020;     // F-Gamut == BT.2020
        case CAM_FUJI_FLOG2:       return &kBT2020;
        case CAM_DJI_DLOG:         return &kDGamut;
        case CAM_DJI_DLOG_M:       return nullptr;      // DJI D-Log M is documented in Rec.709 gamut
        case CAM_ARRI_LOGC3:       return &kAWG3;
        case CAM_ARRI_LOGC4:       return &kAWG4;
        case CAM_RED_LOG3G10:      return &kRWG;
        case CAM_NIKON_NLOG:       return &kBT2020;     // N-Gamut == BT.2020
        default:                   return nullptr;
    }
}

struct MatrixTable {
    Mat3 mats[CAM_COUNT];
    MatrixTable() {
        for (int i = 0; i < CAM_COUNT; ++i) {
            const Primaries* p = PrimariesFor(i);
            mats[i] = p ? CameraTo709(*p) : Identity();
        }
    }
};

} // namespace

const Mat3& CameraToRec709Matrix(int profile) {
    static const MatrixTable table;
    if (profile < 0 || profile >= CAM_COUNT) return table.mats[0];
    return table.mats[profile];
}

// ---------------------------------------------------------------------
// Tone mapping & output encoding
// ---------------------------------------------------------------------
// Display tone curve calibrated against professional camera-to-Rec.709 LUTs (Sony LC-709 TypeA,
// BMD Gen 5 Extended Video, ARRI/Panasonic transforms): open shadows, mid grey at 42.0%, 90% white
// at ~76.8%, smooth highlight shoulder up to +8 stops via Fritsch-Carlson monotone cubic.
static const float kToneStops[]  = {-9.0f, -7.0f, -6.0f, -5.0f, -4.0f, -3.0f, -2.0f, -1.0f, 0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 8.0f};
static const float kToneValues[] = { 0.000f, 0.008f, 0.018f, 0.036f, 0.068f, 0.115f, 0.182f, 0.285f, 0.420f, 0.585f, 0.730f, 0.840f, 0.915f, 0.962f, 0.988f, 1.000f};
static const int kToneCount = 16;

static float ToneCurveEncoded(float stops) {
    if (stops <= kToneStops[0]) return kToneValues[0];
    if (stops >= kToneStops[kToneCount - 1]) return kToneValues[kToneCount - 1];
    // slopes (Fritsch-Carlson monotone)
    static float m[kToneCount];
    static bool init = false;
    if (!init) {
        float d[kToneCount - 1];
        for (int i = 0; i < kToneCount - 1; ++i) d[i] = (kToneValues[i + 1] - kToneValues[i]) / (kToneStops[i + 1] - kToneStops[i]);
        m[0] = d[0]; m[kToneCount - 1] = d[kToneCount - 2];
        for (int i = 1; i < kToneCount - 1; ++i) m[i] = (d[i - 1] * d[i] <= 0.0f) ? 0.0f : 0.5f * (d[i - 1] + d[i]);
        for (int i = 0; i < kToneCount - 1; ++i) {
            if (d[i] == 0.0f) { m[i] = 0.0f; m[i + 1] = 0.0f; continue; }
            float a = m[i] / d[i], b = m[i + 1] / d[i];
            float h = a * a + b * b;
            if (h > 9.0f) { float t = 3.0f / std::sqrt(h); m[i] = t * a * d[i]; m[i + 1] = t * b * d[i]; }
        }
        init = true;
    }
    int i = 0;
    while (i < kToneCount - 2 && stops > kToneStops[i + 1]) ++i;
    float h = kToneStops[i + 1] - kToneStops[i];
    float t = (stops - kToneStops[i]) / h;
    float t2 = t * t, t3 = t2 * t;
    float h00 = 2 * t3 - 3 * t2 + 1, h10 = t3 - 2 * t2 + t, h01 = -2 * t3 + 3 * t2, h11 = t3 - t2;
    return clampf(h00 * kToneValues[i] + h10 * h * m[i] + h01 * kToneValues[i + 1] + h11 * h * m[i + 1]);
}

float ToneMapSceneToDisplay(float x) {
    if (x <= 1e-7f) return 0.0f;
    float stops = std::log2(x / 0.18f);
    float enc = ToneCurveEncoded(stops);
    return std::pow(enc, 2.4f); // display linear (BT.1886)
}

float EncodeDisplayLinear(int outGamma, float d) {
    d = clampf(d);
    switch (outGamma) {
        case OUT_REC709_GAMMA_22:
            return std::pow(d, 1.0f / 2.2f);
        case OUT_REC709_SCENE_OETF: {
            // BT.1886 display -> scene via end-to-end system gamma 1.2, then BT.709 OETF
            float s = std::pow(d, 1.0f / 1.2f);
            return (s < 0.018f) ? (s * 4.5f) : (1.099f * std::pow(s, 0.45f) - 0.099f);
        }
        case OUT_SRGB:
            return (d <= 0.0031308f) ? (d * 12.92f) : (1.055f * std::pow(d, 1.0f / 2.4f) - 0.055f);
        case OUT_REC709_GAMMA_24:
        default:
            return std::pow(d, 1.0f / 2.4f);
    }
}

RGBColor ConvertCameraLogToRec709(const RGBColor& in, int cameraProfile, int outGamma) {
    if (cameraProfile <= CAM_NONE || cameraProfile >= CAM_COUNT) return in;

    float r = DecodeCameraLog(cameraProfile, in.r);
    float g = DecodeCameraLog(cameraProfile, in.g);
    float b = DecodeCameraLog(cameraProfile, in.b);

    MulMat3(CameraToRec709Matrix(cameraProfile), r, g, b);

    // ACES-style smooth gamut compression in achromatic metric: wide-gamut colors within 80% of
    // the Rec.709 boundary remain completely untouched, while out-of-gamut extremes roll gently
    // onto [0, ach] with C1 continuity so skies, neons, and LEDs never clip or band.
    {
        float ach = std::max(r, std::max(g, b));
        if (ach > 1e-6f) {
            const float thr = 0.80f;
            const float span = 1.0f - thr;
            auto compChan = [&](float c) -> float {
                float d = (ach - c) / ach;
                if (d <= thr) return c;
                float t = (d - thr) / span;
                float cd = thr + span * (1.0f - std::exp(-t));
                return ach * (1.0f - cd);
            };
            r = compChan(r);
            g = compChan(g);
            b = compChan(b);
        }
        r = std::max(0.0f, r); g = std::max(0.0f, g); b = std::max(0.0f, b);
    }

    // Scene-linear filmic path-to-white + hybrid luminance/channel tone mapping:
    // high-intensity saturated colors roll smoothly toward natural white without Abney hue skew.
    {
        float y = std::max(0.0f, Luma709(r, g, b));
        if (y > 0.55f) {
            float desat = 0.35f * smoothstepf(0.55f, 4.50f, y);
            r = lerpf(r, y, desat);
            g = lerpf(g, y, desat);
            b = lerpf(b, y, desat);
            y = std::max(0.0f, Luma709(r, g, b));
        }
        float tmR = ToneMapSceneToDisplay(r);
        float tmG = ToneMapSceneToDisplay(g);
        float tmB = ToneMapSceneToDisplay(b);
        if (y > 1e-6f) {
            float tmY = ToneMapSceneToDisplay(y);
            float scaleY = tmY / y;
            r = lerpf(tmR, clampf(r * scaleY), 0.65f);
            g = lerpf(tmG, clampf(g * scaleY), 0.65f);
            b = lerpf(tmB, clampf(b * scaleY), 0.65f);
        } else {
            r = tmR; g = tmG; b = tmB;
        }
    }

    return RGBColor(EncodeDisplayLinear(outGamma, r), EncodeDisplayLinear(outGamma, g),
                    EncodeDisplayLinear(outGamma, b), in.a);
}

// ---------------------------------------------------------------------
// Colour model conversions
// ---------------------------------------------------------------------
void RGBtoHSV(float r, float g, float b, float& h, float& s, float& v) {
    float max_c = std::max(r, std::max(g, b));
    float min_c = std::min(r, std::min(g, b));
    float delta = max_c - min_c;
    v = max_c;
    s = (max_c > 1e-6f) ? (delta / max_c) : 0.0f;
    if (delta <= 1e-6f) { h = 0.0f; return; }
    if (max_c == r) {
        h = std::fmod((g - b) / delta, 6.0f);
    } else if (max_c == g) {
        h = ((b - r) / delta) + 2.0f;
    } else {
        h = ((r - g) / delta) + 4.0f;
    }
    h *= 60.0f;
    if (h < 0.0f) h += 360.0f;
}

void HSVtoRGB(float h, float s, float v, float& r, float& g, float& b) {
    h = std::fmod(h, 360.0f);
    if (h < 0.0f) h += 360.0f;
    float c = v * s;
    float x = c * (1.0f - std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
    float m = v - c;
    if (h < 60.0f)       { r = c; g = x; b = 0.0f; }
    else if (h < 120.0f) { r = x; g = c; b = 0.0f; }
    else if (h < 180.0f) { r = 0.0f; g = c; b = x; }
    else if (h < 240.0f) { r = 0.0f; g = x; b = c; }
    else if (h < 300.0f) { r = x; g = 0.0f; b = c; }
    else                 { r = c; g = 0.0f; b = x; }
    r += m; g += m; b += m;
}

void RGBtoHSL(float r, float g, float b, float& h, float& s, float& l) {
    float max_c = std::max(r, std::max(g, b));
    float min_c = std::min(r, std::min(g, b));
    float delta = max_c - min_c;
    l = (max_c + min_c) * 0.5f;
    if (delta <= 1e-6f) { h = 0.0f; s = 0.0f; return; }
    s = (l > 0.5f) ? (delta / std::max(1e-6f, 2.0f - max_c - min_c)) : (delta / std::max(1e-6f, max_c + min_c));
    if (max_c == r) {
        h = std::fmod((g - b) / delta, 6.0f);
    } else if (max_c == g) {
        h = ((b - r) / delta) + 2.0f;
    } else {
        h = ((r - g) / delta) + 4.0f;
    }
    h *= 60.0f;
    if (h < 0.0f) h += 360.0f;
}

void HSLtoRGB(float h, float s, float l, float& r, float& g, float& b) {
    h = std::fmod(h, 360.0f);
    if (h < 0.0f) h += 360.0f;
    float c = (1.0f - std::fabs(2.0f * l - 1.0f)) * s;
    float x = c * (1.0f - std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
    float m = l - c * 0.5f;
    if (h < 60.0f)       { r = c; g = x; b = 0.0f; }
    else if (h < 120.0f) { r = x; g = c; b = 0.0f; }
    else if (h < 180.0f) { r = 0.0f; g = c; b = x; }
    else if (h < 240.0f) { r = 0.0f; g = x; b = c; }
    else if (h < 300.0f) { r = x; g = 0.0f; b = c; }
    else                 { r = c; g = 0.0f; b = x; }
    r += m; g += m; b += m;
}

// ---------------------------------------------------------------------
// Basic Adjustments
// ---------------------------------------------------------------------
RGBColor ApplyBasicAdjustments(const RGBColor& in, const BasicAdjustParams& p) {
    float r = clampf(in.r), g = clampf(in.g), b = clampf(in.b);

    // 1. Exposure + white balance in linear light
    bool doExp = std::fabs(p.exposure) > 1e-4f;
    bool doWB = std::fabs(p.temperature) > 1e-4f || std::fabs(p.tint) > 1e-4f;
    if (doExp || doWB) {
        float lr = DecodeGamma24(r), lg = DecodeGamma24(g), lb = DecodeGamma24(b);
        if (doExp) {
            float gain = std::pow(2.0f, p.exposure);
            lr *= gain; lg *= gain; lb *= gain;
        }
        if (doWB) {
            float t = p.temperature / 100.0f;
            float q = p.tint / 100.0f;
            // Smooth Planckian white balance + green-magenta tint (luminance-normalized)
            float rG = std::exp(0.28f * t - 0.12f * q);
            float gG = std::exp(-0.03f * t - 0.02f * t * t + 0.25f * q);
            float bG = std::exp(-0.34f * t - 0.12f * q);
            float norm = 1.0f / (0.2126f * rG + 0.7152f * gG + 0.0722f * bG);
            lr *= rG * norm; lg *= gG * norm; lb *= bG * norm;
        }
        r = EncodeGamma24(clampf(lr, 0.0f, 64.0f));
        g = EncodeGamma24(clampf(lg, 0.0f, 64.0f));
        b = EncodeGamma24(clampf(lb, 0.0f, 64.0f));
    }

    // 2. Contrast (pivoted S-curve)
    if (std::fabs(p.contrast - 1.0f) > 1e-4f) {
        r = SCurve(r, p.contrast);
        g = SCurve(g, p.contrast);
        b = SCurve(b, p.contrast);
    }

    // 2b. Shadows & Midtones (strictly monotonic, zero/one anchored)
    if (std::fabs(p.shadows) > 1e-4f) {
        float s = clampf(p.shadows / 100.0f, -1.0f, 1.0f) * 0.65f;
        auto shCurve = [&](float c) { return clampf(c + s * c * (1.0f - c) * (1.0f - c)); };
        r = shCurve(r); g = shCurve(g); b = shCurve(b);
    }
    if (std::fabs(p.midtones) > 1e-4f) {
        float m = clampf(p.midtones / 100.0f, -1.0f, 1.0f) * 0.38f;
        auto midCurve = [&](float c) { return clampf(c + m * c * (1.0f - c)); };
        r = midCurve(r); g = midCurve(g); b = midCurve(b);
    }

    // 3. Highlights (strictly monotonic luminance-scaled recovery / boost)
    if (std::fabs(p.highlights) > 1e-4f) {
        float h = clampf(p.highlights / 100.0f, -1.0f, 1.0f);
        float y = clampf(Luma709(r, g, b));
        if (y > 1e-6f) {
            float ny = clampf(y + h * 0.22f * y * y * (1.5f - 0.5f * y));
            float k = ny / y;
            r = clampf(r * k); g = clampf(g * k); b = clampf(b * k);
        }
    }

    // 4. Fade (matte blacks)
    if (p.fade > 1e-4f) {
        float lift = (p.fade / 100.0f) * 0.15f;
        r = lift + (1.0f - lift) * r;
        g = lift + (1.0f - lift) * g;
        b = lift + (1.0f - lift) * b;
    }

    // 5. Colour Richness (vibrance: boosts muted colours more than saturated ones)
    if (std::fabs(p.colourRichness) > 1e-4f) {
        float hh, ss, vv;
        RGBtoHSV(r, g, b, hh, ss, vv);
        float amt = p.colourRichness / 100.0f;
        float k = 1.0f + amt * 0.9f * (1.0f - ss) + amt * 0.1f;
        ScaleChroma(r, g, b, std::max(0.0f, k));
    }

    // 6. Bleach Bypass (silver retention: overlay with luminance + desaturation)
    if (p.bleachBypass > 1e-4f) {
        float bb = p.bleachBypass / 100.0f;
        float y = Luma709(r, g, b);
        auto overlay = [](float base, float blend) -> float {
            return (base < 0.5f) ? (2.0f * base * blend) : (1.0f - 2.0f * (1.0f - base) * (1.0f - blend));
        };
        r = lerpf(r, overlay(r, y), bb);
        g = lerpf(g, overlay(g, y), bb);
        b = lerpf(b, overlay(b, y), bb);
        ScaleChroma(r, g, b, 1.0f - 0.55f * bb);
    }

    // 7. Saturation
    if (std::fabs(p.saturation - 1.0f) > 1e-4f) {
        ScaleChroma(r, g, b, std::max(0.0f, p.saturation));
    }

    float mix = clampf(p.intensity / 100.0f);
    return RGBColor(clampf(lerpf(in.r, r, mix)), clampf(lerpf(in.g, g, mix)), clampf(lerpf(in.b, b, mix)), in.a);
}

// ---------------------------------------------------------------------
// Black & White Point
// ---------------------------------------------------------------------
RGBColor ApplyBlackWhitePoint(const RGBColor& in, float blackPoint, float whitePoint, int colorMode, float intensity) {
    float bp = (blackPoint / 100.0f) * 0.20f;
    float wp = 1.0f + (whitePoint / 100.0f) * 0.20f;
    float range = std::max(1e-3f, wp - bp);

    float r = in.r, g = in.g, b = in.b;
    if (colorMode == 1) {
        // Luma only
        float y = Luma709(r, g, b);
        float ny = clampf((y - bp) / range);
        float scale = (y > 1e-5f) ? (ny / y) : 1.0f;
        r *= scale; g *= scale; b *= scale;
    } else if (colorMode == 2) {
        // Hue preserved (scale HSV value, keep hue & saturation)
        float h, s, v;
        RGBtoHSV(clampf(r), clampf(g), clampf(b), h, s, v);
        v = clampf((v - bp) / range);
        HSVtoRGB(h, s, v, r, g, b);
    } else {
        r = (r - bp) / range;
        g = (g - bp) / range;
        b = (b - bp) / range;
    }

    float mix = clampf(intensity / 100.0f, 0.0f, 2.0f); // up to 200% extrapolates
    r = lerpf(in.r, r, mix); g = lerpf(in.g, g, mix); b = lerpf(in.b, b, mix);
    return RGBColor(clampf(r), clampf(g), clampf(b), in.a);
}

// ---------------------------------------------------------------------
// Split Toning (luminance preserving)
// ---------------------------------------------------------------------
RGBColor ApplySplitToning(const RGBColor& in, float highHue, float highSat, float shadowHue, float shadowSat,
                          float balance, float intensity, float midHue, float midSat, float filmDensity) {
    float y = clampf(Luma709(in.r, in.g, in.b));
    float pivot = clampf(0.5f + (balance / 100.0f) * 0.35f, 0.1f, 0.9f);

    float ws = std::pow(std::max(0.0f, (pivot - y) / pivot), 1.5f);
    float wh = std::pow(std::max(0.0f, (y - pivot) / (1.0f - pivot)), 1.5f);
    float md = clampf((y - pivot) / 0.45f, -1.0f, 1.0f);
    float wm = 0.5f * (1.0f + std::cos(3.14159265f * md));
    // keep absolute black and white clean
    ws *= 0.35f + 0.65f * smoothstepf(0.0f, 0.12f, y);
    wh *= 1.0f - 0.6f * smoothstepf(0.9f, 1.0f, y);

    float hr, hg, hb, sr, sg, sb, mr, mg, mb;
    HSVtoRGB(highHue, 1.0f, 1.0f, hr, hg, hb);
    HSVtoRGB(shadowHue, 1.0f, 1.0f, sr, sg, sb);
    HSVtoRGB(midHue, 1.0f, 1.0f, mr, mg, mb);
    float hy = Luma709(hr, hg, hb), sy = Luma709(sr, sg, sb), my = Luma709(mr, mg, mb);

    float aH = wh * (highSat / 100.0f) * 0.35f;
    float aS = ws * (shadowSat / 100.0f) * 0.35f;
    float aM = wm * (midSat / 100.0f) * 0.28f;

    float r = clampf(in.r + aH * (hr - hy) + aS * (sr - sy) + aM * (mr - my));
    float g = clampf(in.g + aH * (hg - hy) + aS * (sg - sy) + aM * (mg - my));
    float b = clampf(in.b + aH * (hb - hy) + aS * (sb - sy) + aM * (mb - my));

    // Subtractive film density: darkens saturated colors richly while keeping greys invariant
    if (filmDensity > 1e-4f) {
        float h, s, v;
        RGBtoHSV(r, g, b, h, s, v);
        float fd = clampf(filmDensity / 100.0f) * 0.45f * s * (0.35f + 0.65f * v);
        float k = 1.0f - fd;
        r *= k; g *= k; b *= k;
    }

    float mix = clampf(intensity / 100.0f);
    r = lerpf(in.r, r, mix); g = lerpf(in.g, g, mix); b = lerpf(in.b, b, mix);
    return RGBColor(clampf(r), clampf(g), clampf(b), in.a);
}

// ---------------------------------------------------------------------
// Skin Tones
// ---------------------------------------------------------------------
float SkinMask(float r, float g, float b) {
    float h, s, v;
    RGBtoHSV(clampf(r), clampf(g), clampf(b), h, s, v);
    float wHue = HueWindowWeight(h, 22.0f, 26.0f);
    // Wide saturation / value ramps: a steep key flickers with sensor noise on low-chroma skin
    // shadows, which shows up as blotchy patches wherever skin protection is strong.
    float wSat = smoothstepf(0.08f, 0.32f, s) * (1.0f - smoothstepf(0.62f, 0.90f, s));
    float wVal = smoothstepf(0.08f, 0.35f, v) * (1.0f - smoothstepf(0.95f, 1.0f, v));
    return wHue * wSat * wVal;
}

RGBColor ApplySkinTones(const RGBColor& base, const RGBColor& graded, float skinProtection, float skinHueShift,
                        float skinSmoothness, float intensity) {
    float mask = SkinMask(base.r, base.g, base.b);
    if (mask <= 1e-4f) return graded;

    float r = graded.r, g = graded.g, b = graded.b;

    // 1. Protection: bring skin back towards the normalised base
    float protect = mask * clampf(skinProtection / 100.0f);
    r = lerpf(r, base.r, protect);
    g = lerpf(g, base.g, protect);
    b = lerpf(b, base.b, protect);

    // 2. Hue shift / smoothness in HSV
    bool doShift = std::fabs(skinHueShift) > 1e-4f;
    bool doSmooth = skinSmoothness > 1e-4f;
    if (doShift || doSmooth) {
        float h, s, v;
        RGBtoHSV(clampf(r), clampf(g), clampf(b), h, s, v);
        if (doShift) {
            h += skinHueShift * 0.25f * mask;   // +-12.5 degrees max
        }
        if (doSmooth) {
            float k = clampf(skinSmoothness / 100.0f) * mask;
            s = lerpf(s, 0.38f, 0.5f * k);              // even out blotchy saturation
            v = lerpf(v, 0.62f + 0.38f * v, 0.35f * k); // gently compress tonal contrast
        }
        HSVtoRGB(h, s, v, r, g, b);
    }

    float mix = clampf(intensity / 100.0f);
    r = lerpf(graded.r, r, mix); g = lerpf(graded.g, g, mix); b = lerpf(graded.b, b, mix);
    return RGBColor(clampf(r), clampf(g), clampf(b), graded.a);
}

// ---------------------------------------------------------------------
// Colour Punch (six-vector, smooth hue windows)
// ---------------------------------------------------------------------
RGBColor ApplyColorPunch(const RGBColor& in, float redBoost, float greenBoost, float blueBoost, float cyanBoost,
                         float magentaBoost, float yellowBoost, float intensity) {
    float h, s, v;
    RGBtoHSV(clampf(in.r), clampf(in.g), clampf(in.b), h, s, v);
    if (s < 1e-4f) return in;

    const float centers[6] = {0.0f, 60.0f, 120.0f, 180.0f, 240.0f, 300.0f};
    const float boosts[6] = {redBoost, yellowBoost, greenBoost, cyanBoost, blueBoost, magentaBoost};
    float wsum = 0.0f, boost = 0.0f;
    for (int i = 0; i < 6; ++i) {
        float w = HueWindowWeight(h, centers[i], 42.0f);
        wsum += w;
        boost += w * boosts[i];
    }
    if (wsum > 1e-6f) boost /= wsum;
    boost /= 100.0f;

    float r = in.r, g = in.g, b = in.b;
    float k = std::max(0.0f, 1.0f + boost);
    ScaleChroma(r, g, b, k);
    // Tiny luminance "punch" for positive boosts (saturated colours get denser)
    if (boost > 0.0f) {
        float dark = 1.0f - 0.08f * boost * s;
        r *= dark; g *= dark; b *= dark;
    }

    float mix = clampf(intensity / 100.0f);
    r = lerpf(in.r, r, mix); g = lerpf(in.g, g, mix); b = lerpf(in.b, b, mix);
    return RGBColor(clampf(r), clampf(g), clampf(b), in.a);
}

// ---------------------------------------------------------------------
// Advanced Vignette
// ---------------------------------------------------------------------
RGBColor ApplyAdvancedVignette(const RGBColor& in, float x_norm, float y_norm, float aspect, float amount, float size,
                               float feather, float roundness, float centerX, float centerY) {
    if (std::fabs(amount) < 1e-4f) return in;

    float dx = (x_norm - centerX) * aspect;
    float dy = (y_norm - centerY) / std::max(0.1f, roundness);
    float dist = std::sqrt(dx * dx + dy * dy);

    float innerR = std::max(0.0f, size) * 0.5f;
    float outerR = innerR + std::max(0.02f, feather * 0.7f);

    float vig = 0.0f;
    if (dist > innerR) {
        vig = clampf((dist - innerR) / (outerR - innerR));
        vig = vig * vig * (3.0f - 2.0f * vig);
    }

    float a = amount / 100.0f;
    float falloff = (a < 0.0f) ? (1.0f + a * vig) : (1.0f + a * 0.6f * vig);
    if (a < 0.0f) {
        // darkening in linear-ish fashion keeps colour
        return RGBColor(clampf(in.r * falloff), clampf(in.g * falloff), clampf(in.b * falloff), in.a);
    }
    // brightening: lift towards white softly
    return RGBColor(clampf(lerpf(in.r, 1.0f, a * 0.5f * vig)), clampf(lerpf(in.g, 1.0f, a * 0.5f * vig)),
                    clampf(lerpf(in.b, 1.0f, a * 0.5f * vig)), in.a);
}

// ---------------------------------------------------------------------
// Film Grain
// ---------------------------------------------------------------------
static inline unsigned int HashU(unsigned int x) {
    x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
    return x;
}
static inline float Hash3(int x, int y, int z) {
    unsigned int h = HashU((unsigned int)x * 0x9E3779B1U ^ HashU((unsigned int)y * 0x85EBCA77U ^ HashU((unsigned int)z * 0xC2B2AE3DU)));
    return (float)(h & 0x00FFFFFFU) / (float)0x00FFFFFFU; // 0..1
}
static inline float ValueNoise(float fx, float fy, int frame, int seed) {
    int ix = (int)std::floor(fx), iy = (int)std::floor(fy);
    float tx = fx - ix, ty = fy - iy;
    tx = tx * tx * (3.0f - 2.0f * tx);
    ty = ty * ty * (3.0f - 2.0f * ty);
    int z = frame * 131 + seed;
    float n00 = Hash3(ix, iy, z),     n10 = Hash3(ix + 1, iy, z);
    float n01 = Hash3(ix, iy + 1, z), n11 = Hash3(ix + 1, iy + 1, z);
    float nx0 = lerpf(n00, n10, tx), nx1 = lerpf(n01, n11, tx);
    return lerpf(nx0, nx1, ty) - 0.5f; // ~ -0.5..0.5
}

void FilmGrainNoise(int px, int py, int frame, const GrainParams& gp, float scale, float& nr, float& ng, float& nb) {
    float cell = std::max(0.75f, gp.size * scale);
    float fx = (float)px / cell, fy = (float)py / cell;
    // Two octaves of smooth value noise (soft, organic clumps) ...
    float soft = ValueNoise(fx, fy, frame, 11) * 1.9f + ValueNoise(fx * 2.1f + 7.3f, fy * 2.1f + 3.1f, frame, 29) * 0.9f;
    // ... mixed with hard per-cell noise (sharp silver halide crystals)
    int cx = (int)std::floor(fx), cy = (int)std::floor(fy);
    float hard = (Hash3(cx, cy, frame * 131 + 5) - 0.5f) * 1.6f;
    float rough = clampf(gp.roughness / 100.0f);
    float n = lerpf(soft, hard, rough);
    nr = ng = nb = n;
    if (!gp.monochrome) {
        float cr = (Hash3(cx, cy, frame * 131 + 71) - 0.5f) * 0.35f;
        float cb = (Hash3(cx, cy, frame * 131 + 97) - 0.5f) * 0.35f;
        nr += cr; nb += cb; ng -= 0.5f * (cr + cb);
    }
}

RGBColor ApplyFilmGrain(const RGBColor& in, int px, int py, int frame, const GrainParams& gp, float scale) {
    if (gp.intensity <= 1e-4f) return in;
    float y = clampf(Luma709(in.r, in.g, in.b));
    float midZone = 4.0f * y * (1.0f - y);
    float shadowZone = (1.0f - y) * (1.0f - y);
    float highZone = y * y;
    float response = (shadowZone * gp.shadows + midZone * gp.midtones + highZone * gp.highlights) / 100.0f;

    float nr, ng, nb;
    FilmGrainNoise(px, py, frame, gp, scale, nr, ng, nb);
    float amp = response * (gp.intensity / 100.0f) * 0.10f;
    return RGBColor(clampf(in.r + nr * amp), clampf(in.g + ng * amp), clampf(in.b + nb * amp), in.a);
}

// ---- Row version -----------------------------------------------------------
// Hash3(x, y, z) = HashU(x*K ^ HashU(y*K2 ^ HashU(z*K3))): everything but the outer round is constant
// along a row, and lattice values only change when the pixel crosses into the next noise cell.
namespace {
inline unsigned int RowSeed(int y, int z) {
    return HashU((unsigned int)y * 0x85EBCA77U ^ HashU((unsigned int)z * 0xC2B2AE3DU));
}
inline float HashRow(int x, unsigned int rowSeed) {
    unsigned int h = HashU((unsigned int)x * 0x9E3779B1U ^ rowSeed);
    return (float)(h & 0x00FFFFFFU) / (float)0x00FFFFFFU;
}
// One octave of value noise evaluated along a row
struct NoiseRow {
    unsigned int s0, s1; // row seeds for iy and iy + 1
    float ty;            // smoothed vertical fraction
    int ix = 0;
    bool valid = false;
    float n00 = 0, n10 = 0, n01 = 0, n11 = 0;
    NoiseRow(float fy, int frame, int seed) {
        int iy = (int)std::floor(fy);
        float t = fy - iy;
        ty = t * t * (3.0f - 2.0f * t);
        int z = frame * 131 + seed;
        s0 = RowSeed(iy, z); s1 = RowSeed(iy + 1, z);
    }
    inline float At(float fx) {
        int x = (int)std::floor(fx);
        if (!valid || x != ix) {
            if (valid && x == ix + 1) { n00 = n10; n01 = n11; }
            else { n00 = HashRow(x, s0); n01 = HashRow(x, s1); }
            n10 = HashRow(x + 1, s0); n11 = HashRow(x + 1, s1);
            ix = x; valid = true;
        }
        float tx = fx - x;
        tx = tx * tx * (3.0f - 2.0f * tx);
        float nx0 = lerpf(n00, n10, tx), nx1 = lerpf(n01, n11, tx);
        return lerpf(nx0, nx1, ty) - 0.5f;
    }
};
}

void ApplyFilmGrainRow(float* p, int stride, int count, int px0, int py, int frame, const GrainParams& gp, float scale) {
    if (gp.intensity <= 1e-4f || count <= 0) return;
    const float cell = std::max(0.75f, gp.size * scale);
    const float fy = (float)py / cell;
    NoiseRow o1(fy, frame, 11), o2(fy * 2.1f + 3.1f, frame, 29);
    const int cy = (int)std::floor(fy);
    const unsigned int sHard = RowSeed(cy, frame * 131 + 5);
    const unsigned int sCr = RowSeed(cy, frame * 131 + 71), sCb = RowSeed(cy, frame * 131 + 97);
    const float rough = clampf(gp.roughness / 100.0f);
    const float gain = (gp.intensity / 100.0f) * 0.10f;
    int lastCx = 0; bool haveCell = false;
    float hard = 0.0f, cr = 0.0f, cb = 0.0f;
    for (int i = 0; i < count; ++i, p += stride) {
        const float fx = (float)(px0 + i) / cell;
        float soft = o1.At(fx) * 1.9f + o2.At(fx * 2.1f + 7.3f) * 0.9f;
        int cx = (int)std::floor(fx);
        if (!haveCell || cx != lastCx) {
            hard = (HashRow(cx, sHard) - 0.5f) * 1.6f;
            if (!gp.monochrome) {
                cr = (HashRow(cx, sCr) - 0.5f) * 0.35f;
                cb = (HashRow(cx, sCb) - 0.5f) * 0.35f;
            }
            lastCx = cx; haveCell = true;
        }
        float n = lerpf(soft, hard, rough);
        float nr = n, ng = n, nb = n;
        if (!gp.monochrome) { nr += cr; nb += cb; ng -= 0.5f * (cr + cb); }

        float y = clampf(Luma709(p[0], p[1], p[2]));
        float midZone = 4.0f * y * (1.0f - y);
        float shadowZone = (1.0f - y) * (1.0f - y);
        float highZone = y * y;
        float response = (shadowZone * gp.shadows + midZone * gp.midtones + highZone * gp.highlights) / 100.0f;
        float amp = response * gain;
        p[0] = clampf(p[0] + nr * amp); p[1] = clampf(p[1] + ng * amp); p[2] = clampf(p[2] + nb * amp);
    }
}

} // namespace Chroma
