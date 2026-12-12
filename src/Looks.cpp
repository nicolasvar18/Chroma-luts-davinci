#include "Looks.h"
#include <cmath>
#include <cstdio>
#include <cctype>
#include <string>

namespace Chroma {

// ---------------------------------------------------------------------
// Photochemical / DI Look evaluation
// ---------------------------------------------------------------------
static inline void SetTint(float* t, float r, float g, float b) { t[0] = r; t[1] = g; t[2] = b; }

static inline void SetMatrix(LookParams& p,
                             float r0, float r1, float r2,
                             float g0, float g1, float g2,
                             float b0, float b1, float b2) {
    auto normRow = [](float* row, float a, float b, float c) {
        float s = a + b + c;
        if (std::fabs(s) < 1e-6f) s = 1.0f;
        row[0] = a / s; row[1] = b / s; row[2] = c / s;
    };
    normRow(p.matrix[0], r0, r1, r2);
    normRow(p.matrix[1], g0, g1, g2);
    normRow(p.matrix[2], b0, b1, b2);
}

static inline void AddWindow(LookParams& p, float center, float width, float hueShift,
                             float satScale, float lumaScale = 1.0f) {
    if (p.numWindows >= 6) return;
    HueWindow& w = p.windows[p.numWindows++];
    w.center = center; w.width = width;
    w.hueShift = hueShift; w.satScale = satScale; w.lumaScale = lumaScale;
}

static RGBColor ApplyLookCore(const RGBColor& in, const LookParams& p) {
    float r = clampf(in.r), g = clampf(in.g), b = clampf(in.b);

    // --- 0a. 3x3 dye crosstalk / gamut sculpting in linear light ----
    bool hasMatrix =
        std::fabs(p.matrix[0][0] - 1.0f) > 1e-6f || std::fabs(p.matrix[0][1]) > 1e-6f || std::fabs(p.matrix[0][2]) > 1e-6f ||
        std::fabs(p.matrix[1][0]) > 1e-6f || std::fabs(p.matrix[1][1] - 1.0f) > 1e-6f || std::fabs(p.matrix[1][2]) > 1e-6f ||
        std::fabs(p.matrix[2][0]) > 1e-6f || std::fabs(p.matrix[2][1]) > 1e-6f || std::fabs(p.matrix[2][2] - 1.0f) > 1e-6f;
    if (hasMatrix) {
        float lr = std::pow(r, 2.4f);
        float lg = std::pow(g, 2.4f);
        float lb = std::pow(b, 2.4f);
        float mr = p.matrix[0][0] * lr + p.matrix[0][1] * lg + p.matrix[0][2] * lb;
        float mg = p.matrix[1][0] * lr + p.matrix[1][1] * lg + p.matrix[1][2] * lb;
        float mb = p.matrix[2][0] * lr + p.matrix[2][1] * lg + p.matrix[2][2] * lb;
        float ly = std::max(0.0f, Luma709(mr, mg, mb));
        float minc = std::min(mr, std::min(mg, mb));
        if (minc < 0.0f && ly > 1e-6f) {
            float t = ly / (ly - minc);
            mr = lerpf(ly, mr, t); mg = lerpf(ly, mg, t); mb = lerpf(ly, mb, t);
        }
        r = std::pow(clampf(mr), 1.0f / 2.4f);
        g = std::pow(clampf(mg), 1.0f / 2.4f);
        b = std::pow(clampf(mb), 1.0f / 2.4f);
    }

    // --- 0b. Per-channel primaries (slope / offset / power) ----------
    {
        float v[3] = {r, g, b};
        for (int i = 0; i < 3; ++i) {
            float x = v[i] * p.slope[i] + p.offset[i];
            x = std::max(0.0f, x);
            if (std::fabs(p.power[i] - 1.0f) > 1e-6f) x = std::pow(x, p.power[i]);
            v[i] = clampf(x);
        }
        r = v[0]; g = v[1]; b = v[2];
    }
    if (std::fabs(p.gammaMid - 1.0f) > 1e-6f) {
        r = std::pow(r, p.gammaMid); g = std::pow(g, p.gammaMid); b = std::pow(b, p.gammaMid);
    }

    // --- 1. Tone (zero-anchored smooth film toe + shoulder) ---------
    if (std::fabs(p.lift) > 1e-6f || std::fabs(p.gainWhite - 1.0f) > 1e-6f) {
        r = p.lift + (p.gainWhite - p.lift) * r;
        g = p.lift + (p.gainWhite - p.lift) * g;
        b = p.lift + (p.gainWhite - p.lift) * b;
        r = clampf(r); g = clampf(g); b = clampf(b);
    }
    if (std::fabs(p.contrast - 1.0f) > 1e-6f) {
        r = SCurve(r, p.contrast, p.pivot);
        g = SCurve(g, p.contrast, p.pivot);
        b = SCurve(b, p.contrast, p.pivot);
    }
    if (p.toe > 1e-6f) {
        // Zero-anchored photochemical toe: deepens rich shadow contrast without crushing blacks to 0
        float amt = clampf(p.toe, 0.0f, 1.0f) * 0.48f;
        auto toeFn = [&](float x) {
            float w = 1.0f - smoothstepf(0.0f, 0.38f, x);
            return clampf(x * (1.0f - amt * w));
        };
        r = toeFn(r); g = toeFn(g); b = toeFn(b);
    }
    if (p.shoulder > 1e-6f) {
        const float ks = 0.72f;
        auto shFn = [&](float x) {
            if (x <= ks) return x;
            float c = ks + (1.0f - ks) * (1.0f - std::exp(-(x - ks) / (1.0f - ks)));
            return lerpf(x, c, p.shoulder);
        };
        r = shFn(r); g = shFn(g); b = shFn(b);
    }

    // --- 2. Hue windows (Hue vs Hue / Sat / Luma) + global rotation -
    if (p.numWindows > 0 || std::fabs(p.hueRotate) > 1e-6f) {
        float h, s, v;
        RGBtoHSV(r, g, b, h, s, v);
        if (s > 1e-4f) {
            // Hue is meaningless on (near) neutral pixels: sensor noise there flips it at random, so the
            // hue windows fade in gently with saturation. A steep ramp here turns chroma noise into
            // visible luminance blotches on grey walls, skies and skin shadows.
            float chromaW = smoothstepf(0.02f, 0.30f, s);
            float hueDelta = p.hueRotate * chromaW;
            float satMul = 1.0f;
            float lumaMul = 1.0f;
            for (int i = 0; i < p.numWindows; ++i) {
                const HueWindow& w = p.windows[i];
                float wt = HueWindowWeight(h, w.center, w.width) * chromaW;
                hueDelta += w.hueShift * wt;
                satMul *= 1.0f + (w.satScale - 1.0f) * wt;
                lumaMul *= 1.0f + (w.lumaScale - 1.0f) * wt;
            }
            if (std::fabs(hueDelta) > 1e-5f) {
                HSVtoRGB(h + hueDelta, s, v, r, g, b);
            }
            if (std::fabs(lumaMul - 1.0f) > 1e-5f) {
                float lm = clampf(lumaMul, 0.35f, 1.65f);
                r *= lm; g *= lm; b *= lm;
            }
            if (std::fabs(satMul - 1.0f) > 1e-5f) {
                ScaleChroma(r, g, b, std::max(0.0f, satMul));
            }
            r = clampf(r); g = clampf(g); b = clampf(b);
        }
    }

    // --- 3. Zone tints (luminance preserving, whites & blacks clean)
    {
        float y = clampf(Luma709(r, g, b));
        float ws = (1.0f - y) * (1.0f - y) * (0.25f + 0.75f * smoothstepf(0.0f, 0.10f, y));
        float wh = y * y * (1.0f - smoothstepf(0.84f, 1.0f, y));
        float wm = 4.0f * y * (1.0f - y);
        float tr = ws * p.shadowTint[0] + wm * p.midTint[0] + wh * p.highTint[0];
        float tg = ws * p.shadowTint[1] + wm * p.midTint[1] + wh * p.highTint[1];
        float tb = ws * p.shadowTint[2] + wm * p.midTint[2] + wh * p.highTint[2];
        float ty = Luma709(tr, tg, tb);
        r += tr - ty; g += tg - ty; b += tb - ty;
        r = clampf(r); g = clampf(g); b = clampf(b);
    }

    // --- 4. Subtractive density / vibrance / saturation / mono -------
    if (p.density > 1e-6f || std::fabs(p.vibrance) > 1e-6f) {
        float h, s, v;
        RGBtoHSV(r, g, b, h, s, v);
        if (p.density > 1e-6f) {
            float d = 1.0f - p.density * 0.50f * s * (0.35f + 0.65f * v);
            r *= d; g *= d; b *= d;
        }
        if (std::fabs(p.vibrance) > 1e-6f) {
            ScaleChroma(r, g, b, std::max(0.0f, 1.0f + p.vibrance * (1.0f - s)));
        }
    }
    {
        float y = clampf(Luma709(r, g, b));
        float k = p.saturation;
        k *= lerpf(p.satShadows, 1.0f, smoothstepf(0.0f, 0.45f, y));
        k *= lerpf(1.0f, p.satHighs, smoothstepf(0.55f, 1.0f, y));
        if (std::fabs(k - 1.0f) > 1e-6f) ScaleChroma(r, g, b, std::max(0.0f, k));
    }
    if (p.highlightDesat > 1e-6f) {
        float y = Luma709(r, g, b);
        float w = smoothstepf(0.62f, 1.0f, y) * p.highlightDesat;
        r = lerpf(r, y, w); g = lerpf(g, y, w); b = lerpf(b, y, w);
    }
    if (p.mono > 1e-6f) {
        float y = Luma709(r, g, b);
        r = lerpf(r, y, p.mono); g = lerpf(g, y, p.mono); b = lerpf(b, y, p.mono);
    }

    return RGBColor(clampf(r), clampf(g), clampf(b), in.a);
}

RGBColor ApplyLook(const RGBColor& in, const LookParams& p) {
    RGBColor out = ApplyLookCore(in, p);
    if (p.neutralProtect <= 1e-6f || p.mono > 0.5f) return out;
    // Gently pull only neutral pixels where configured (e.g. clean commercial studio grades),
    // while keeping stylized split-tones & print dye casts intact in cinema grades.
    float h, s, v;
    RGBtoHSV(clampf(in.r), clampf(in.g), clampf(in.b), h, s, v);
    float k = p.neutralProtect * (1.0f - smoothstepf(0.04f, 0.35f, s));
    if (k <= 1e-4f) return out;
    float y = clampf(Luma709(in.r, in.g, in.b));
    RGBColor g = ApplyLookCore(RGBColor(y, y, y, 1.0f), p);
    float gy = Luma709(g);
    out.r = clampf(out.r - k * (g.r - gy));
    out.g = clampf(out.g - k * (g.g - gy));
    out.b = clampf(out.b - k * (g.b - gy));
    return out;
}

// ---------------------------------------------------------------------
// Creative look catalogue: 65 distinct, named looks in 6 families.
// ---------------------------------------------------------------------
int CreativeLookCount() { return 65; }
int FinishingProfileCount() { return 13; }

namespace {

struct Family {
    const char* label;
    const char* folder;
    const char* file;
    int count;
};
const Family kFamilies[6] = {
    {"Commercial",         "Commercial",     "Commercial",         12},
    {"Ethereal Green",     "Ethereal_Green", "Ethereal_Green",      5},
    {"Cinema Warm",        "Cinema_Warm",    "Cinema_Warm",        10},
    {"Cinema Blue",        "Cinema_Blue",    "Cinema_Blue",        10},
    {"Terra Tones",        "Terra_Tones",    "Terra_Tones",        13},
    {"Signature Creative", "Signature",      "Signature_Creative", 15},
};

bool Locate(int index, int& family, int& variant) {
    int i = index - 1;
    for (int f = 0; f < 6; ++f) {
        if (i < kFamilies[f].count) { family = f; variant = i; return true; }
        i -= kFamilies[f].count;
    }
    return false;
}

struct Recipe {
    const char* name;
    void (*build)(LookParams&);
};

inline void Tone(LookParams& p, float contrast, float gammaMid, float lift, float toe, float shoulder, float gainWhite = 1.0f) {
    p.contrast = contrast; p.gammaMid = gammaMid; p.lift = lift; p.toe = toe; p.shoulder = shoulder; p.gainWhite = gainWhite;
}
inline void Sat(LookParams& p, float sat, float satShadows, float satHighs, float vib, float density, float hiDesat) {
    p.saturation = sat; p.satShadows = satShadows; p.satHighs = satHighs; p.vibrance = vib; p.density = density; p.highlightDesat = hiDesat;
}
inline void Slope(LookParams& p, float r, float g, float b) { p.slope[0] = r; p.slope[1] = g; p.slope[2] = b; }
inline void Offset(LookParams& p, float r, float g, float b) { p.offset[0] = r; p.offset[1] = g; p.offset[2] = b; }
inline void Shadows(LookParams& p, float r, float g, float b) { SetTint(p.shadowTint, r, g, b); }
inline void Mids(LookParams& p, float r, float g, float b) { SetTint(p.midTint, r, g, b); }
inline void Highs(LookParams& p, float r, float g, float b) { SetTint(p.highTint, r, g, b); }
inline void Skin(LookParams& p, float shift, float sat, float luma = 1.02f) { AddWindow(p, 22, 24, shift, sat, luma); }

// ======================= COMMERCIAL (12) ============================
// Crisp, clean tonal separation with neutral whites, natural skin & rich depth.
const Recipe kCommercial[12] = {
    {"Clean Daylight", [](LookParams& p) {
        p.neutralProtect = 0.65f;
        SetMatrix(p, 0.96f, 0.03f, 0.01f,  0.02f, 0.94f, 0.04f,  0.01f, 0.07f, 0.92f);
        Tone(p, 1.18f, 1.00f, 0.0f, 0.20f, 0.25f); Sat(p, 1.15f, 0.95f, 0.92f, 0.14f, 0.12f, 0.18f);
        Skin(p, -3, 1.08f, 1.03f); AddWindow(p, 118, 40, 2, 0.92f, 0.92f); AddWindow(p, 218, 38, -2, 1.08f, 0.92f); }},
    {"Soft Beauty", [](LookParams& p) {
        p.neutralProtect = 0.50f;
        SetMatrix(p, 0.96f, 0.03f, 0.01f,  0.02f, 0.95f, 0.03f,  0.02f, 0.06f, 0.92f);
        Tone(p, 1.08f, 0.95f, 0.008f, 0.14f, 0.42f); Sat(p, 1.12f, 0.88f, 0.90f, 0.12f, 0.06f, 0.30f);
        Highs(p, 0.014f, 0.004f, -0.006f);
        Skin(p, -4, 1.10f, 1.05f); AddWindow(p, 115, 40, -4, 0.84f, 0.92f); }},
    {"Crisp Studio", [](LookParams& p) {
        p.neutralProtect = 0.68f;
        SetMatrix(p, 0.95f, 0.03f, 0.02f,  0.02f, 0.94f, 0.04f,  0.01f, 0.08f, 0.91f);
        Tone(p, 1.28f, 1.01f, 0.0f, 0.30f, 0.22f); Sat(p, 1.18f, 0.96f, 0.94f, 0.12f, 0.16f, 0.15f);
        Shadows(p, -0.006f, 0.001f, 0.008f);
        Skin(p, -3, 1.08f, 1.03f); AddWindow(p, 218, 40, -3, 1.10f, 0.90f); }},
    {"Warm Interview", [](LookParams& p) {
        p.neutralProtect = 0.32f;
        SetMatrix(p, 0.95f, 0.04f, 0.01f,  0.02f, 0.94f, 0.04f,  0.01f, 0.07f, 0.92f);
        Tone(p, 1.16f, 0.99f, 0.003f, 0.22f, 0.35f); Sat(p, 1.14f, 0.92f, 0.90f, 0.12f, 0.14f, 0.25f);
        Shadows(p, -0.008f, 0.002f, 0.010f); Mids(p, 0.010f, 0.003f, -0.008f); Highs(p, 0.016f, 0.004f, -0.010f);
        Skin(p, -4, 1.12f, 1.03f); AddWindow(p, 215, 40, -3, 0.90f, 0.90f); AddWindow(p, 118, 40, -8, 0.85f, 0.90f); }},
    {"Cool Tech", [](LookParams& p) {
        p.neutralProtect = 0.30f;
        SetMatrix(p, 0.94f, 0.03f, 0.03f,  0.01f, 0.93f, 0.06f,  0.01f, 0.09f, 0.90f);
        Tone(p, 1.24f, 1.01f, 0.0f, 0.26f, 0.25f); Sat(p, 1.08f, 0.95f, 0.95f, 0.08f, 0.15f, 0.20f);
        Shadows(p, -0.010f, 0.003f, 0.014f); Mids(p, -0.004f, 0.0f, 0.006f);
        Skin(p, -3, 1.08f, 1.03f); AddWindow(p, 205, 45, -2, 1.16f, 0.88f); AddWindow(p, 118, 40, 8, 0.82f, 0.88f); }},
    {"Punchy Social", [](LookParams& p) {
        p.neutralProtect = 0.62f;
        SetMatrix(p, 0.95f, 0.03f, 0.02f,  0.02f, 0.93f, 0.05f,  0.01f, 0.08f, 0.91f);
        Tone(p, 1.26f, 0.98f, 0.0f, 0.24f, 0.20f, 1.01f); Sat(p, 1.26f, 0.98f, 0.95f, 0.22f, 0.18f, 0.12f);
        Skin(p, -3, 1.08f, 1.02f); AddWindow(p, 115, 40, 4, 1.04f, 0.90f); AddWindow(p, 215, 40, -4, 1.16f, 0.88f); }},
    {"Matte Lifestyle", [](LookParams& p) {
        p.neutralProtect = 0.30f;
        SetMatrix(p, 0.95f, 0.04f, 0.01f,  0.02f, 0.94f, 0.04f,  0.02f, 0.08f, 0.90f);
        Tone(p, 1.12f, 1.00f, 0.026f, 0.04f, 0.48f); Sat(p, 1.12f, 0.88f, 0.85f, 0.08f, 0.14f, 0.32f);
        Mids(p, 0.008f, 0.002f, -0.006f);
        Skin(p, -4, 1.08f, 1.02f); AddWindow(p, 115, 42, -10, 0.82f, 0.90f); AddWindow(p, 215, 40, -4, 0.85f, 0.90f); }},
    {"Bright Airy", [](LookParams& p) {
        p.neutralProtect = 0.55f;
        SetMatrix(p, 0.96f, 0.03f, 0.01f,  0.02f, 0.94f, 0.04f,  0.02f, 0.07f, 0.91f);
        Tone(p, 1.08f, 0.93f, 0.004f, 0.08f, 0.35f, 1.02f); Sat(p, 1.12f, 0.85f, 0.92f, 0.16f, 0.06f, 0.30f);
        Highs(p, 0.006f, 0.002f, -0.004f);
        Skin(p, -3, 1.06f, 1.04f); AddWindow(p, 215, 40, -3, 1.05f, 0.95f); AddWindow(p, 115, 40, 2, 0.90f, 0.96f); }},
    {"Rich Product", [](LookParams& p) {
        p.neutralProtect = 0.55f;
        SetMatrix(p, 0.93f, 0.05f, 0.02f,  0.02f, 0.92f, 0.06f,  0.01f, 0.10f, 0.89f);
        Tone(p, 1.26f, 1.02f, 0.0f, 0.30f, 0.28f); Sat(p, 1.24f, 1.02f, 0.95f, 0.12f, 0.26f, 0.16f);
        AddWindow(p, 4, 24, 2, 1.14f, 0.90f); AddWindow(p, 215, 40, -4, 1.12f, 0.86f); AddWindow(p, 58, 25, -8, 1.00f, 0.92f); Skin(p, -3, 1.06f, 1.02f); }},
    {"Magazine Glow", [](LookParams& p) {
        p.neutralProtect = 0.28f;
        SetMatrix(p, 0.94f, 0.04f, 0.02f,  0.02f, 0.93f, 0.05f,  0.02f, 0.09f, 0.89f);
        Tone(p, 1.19f, 0.98f, 0.004f, 0.24f, 0.42f); Sat(p, 1.16f, 0.94f, 0.90f, 0.12f, 0.14f, 0.32f);
        Shadows(p, -0.006f, 0.0f, 0.008f); Mids(p, 0.010f, 0.002f, -0.004f); Highs(p, 0.012f, 0.003f, -0.006f);
        Skin(p, -5, 1.12f, 1.04f); AddWindow(p, 115, 40, -4, 0.80f, 0.88f); }},
    {"Night Neon", [](LookParams& p) {
        p.neutralProtect = 0.18f;
        SetMatrix(p, 0.92f, 0.04f, 0.04f,  0.01f, 0.91f, 0.08f,  0.02f, 0.11f, 0.87f);
        Tone(p, 1.30f, 1.04f, 0.0f, 0.34f, 0.24f); Sat(p, 1.24f, 0.95f, 1.08f, 0.14f, 0.20f, 0.10f);
        Offset(p, -0.006f, -0.002f, 0.012f); Shadows(p, -0.014f, 0.002f, 0.022f);
        AddWindow(p, 190, 40, 0, 1.24f, 0.90f); AddWindow(p, 305, 40, -4, 1.22f, 0.90f); Skin(p, -3, 1.04f, 1.02f); }},
    {"Pastel Pop", [](LookParams& p) {
        p.neutralProtect = 0.35f;
        SetMatrix(p, 0.95f, 0.04f, 0.01f,  0.02f, 0.94f, 0.04f,  0.02f, 0.08f, 0.90f);
        Tone(p, 1.08f, 0.94f, 0.020f, 0.06f, 0.38f, 1.01f); Sat(p, 1.18f, 0.78f, 0.98f, 0.22f, 0.08f, 0.26f);
        Mids(p, 0.006f, 0.002f, 0.004f); Skin(p, -3, 1.08f, 1.04f); AddWindow(p, 215, 40, -4, 1.10f, 0.94f); }},
};

// ======================= ETHEREAL GREEN (5) =========================
// Lush emerald, moss and forest palettes with rich density & warm skin balance.
const Recipe kEthereal[5] = {
    {"Emerald Forest", [](LookParams& p) {
        p.neutralProtect = 0.18f;
        SetMatrix(p, 0.92f, 0.06f, 0.02f,  0.01f, 0.90f, 0.09f,  0.02f, 0.15f, 0.83f);
        Tone(p, 1.20f, 1.01f, 0.004f, 0.28f, 0.36f); Sat(p, 1.16f, 0.94f, 0.88f, 0.08f, 0.24f, 0.30f);
        Shadows(p, -0.016f, 0.012f, 0.010f); Mids(p, -0.004f, 0.004f, 0.0f); Highs(p, 0.014f, 0.005f, -0.010f);
        AddWindow(p, 114, 46, 22, 1.04f, 0.82f); AddWindow(p, 62, 24, 18, 0.85f, 0.88f); AddWindow(p, 215, 40, -6, 0.92f, 0.88f); Skin(p, -4, 1.10f, 1.04f); }},
    {"Jade Mist", [](LookParams& p) {
        p.neutralProtect = 0.18f;
        SetMatrix(p, 0.93f, 0.05f, 0.02f,  0.02f, 0.90f, 0.08f,  0.03f, 0.14f, 0.83f);
        Tone(p, 1.08f, 0.96f, 0.024f, 0.08f, 0.48f); Sat(p, 1.04f, 0.78f, 0.90f, 0.04f, 0.14f, 0.38f);
        Shadows(p, -0.012f, 0.012f, 0.012f); Highs(p, 0.010f, 0.006f, -0.004f);
        AddWindow(p, 112, 46, 18, 0.90f, 0.86f); AddWindow(p, 62, 24, 14, 0.78f, 0.90f); Skin(p, -3, 1.06f, 1.04f); }},
    {"Mossy Film", [](LookParams& p) {
        p.neutralProtect = 0.18f;
        SetMatrix(p, 0.93f, 0.05f, 0.02f,  0.04f, 0.89f, 0.07f,  0.02f, 0.13f, 0.85f);
        Tone(p, 1.24f, 1.03f, 0.003f, 0.32f, 0.36f); Sat(p, 1.14f, 0.94f, 0.86f, 0.04f, 0.28f, 0.30f);
        Shadows(p, -0.010f, 0.010f, 0.004f); Highs(p, 0.016f, 0.005f, -0.012f);
        AddWindow(p, 112, 46, -14, 0.92f, 0.82f); AddWindow(p, 62, 24, 8, 0.84f, 0.88f); AddWindow(p, 215, 40, 0, 0.82f, 0.88f); Skin(p, -4, 1.10f, 1.03f); }},
    {"Spring Fresh", [](LookParams& p) {
        p.neutralProtect = 0.35f;
        SetMatrix(p, 0.95f, 0.03f, 0.02f,  0.01f, 0.93f, 0.06f,  0.02f, 0.10f, 0.88f);
        Tone(p, 1.18f, 0.97f, 0.002f, 0.18f, 0.30f, 1.01f); Sat(p, 1.24f, 0.95f, 0.95f, 0.18f, 0.14f, 0.20f);
        Highs(p, 0.010f, 0.004f, -0.006f);
        AddWindow(p, 114, 46, 10, 1.12f, 0.88f); AddWindow(p, 62, 24, 6, 1.02f, 0.94f); AddWindow(p, 215, 40, -4, 1.08f, 0.90f); Skin(p, -4, 1.08f, 1.03f); }},
    {"Teal Jungle", [](LookParams& p) {
        p.neutralProtect = 0.14f;
        SetMatrix(p, 0.91f, 0.05f, 0.04f,  0.00f, 0.89f, 0.11f,  0.02f, 0.17f, 0.81f);
        Tone(p, 1.26f, 1.02f, 0.0f, 0.36f, 0.36f); Sat(p, 1.16f, 0.96f, 0.86f, 0.08f, 0.26f, 0.30f);
        Shadows(p, -0.022f, 0.010f, 0.016f); Highs(p, 0.016f, 0.004f, -0.012f);
        AddWindow(p, 112, 46, 30, 1.06f, 0.80f); AddWindow(p, 62, 24, 20, 0.82f, 0.86f); AddWindow(p, 200, 42, -4, 1.05f, 0.86f); Skin(p, -4, 1.10f, 1.03f); }},
};

// ======================= CINEMA WARM (10) ===========================
// Warmth sculpted in rich amber/copper highlights against balanced shadows (never flat yellow).
const Recipe kWarm[10] = {
    {"Golden Hour", [](LookParams& p) {
        p.neutralProtect = 0.18f;
        SetMatrix(p, 0.94f, 0.05f, 0.01f,  0.03f, 0.92f, 0.05f,  0.01f, 0.10f, 0.89f);
        Tone(p, 1.20f, 1.00f, 0.0f, 0.26f, 0.38f); Sat(p, 1.18f, 0.94f, 0.92f, 0.08f, 0.20f, 0.24f);
        Shadows(p, -0.010f, 0.002f, 0.012f); Mids(p, 0.014f, 0.003f, -0.010f); Highs(p, 0.026f, 0.006f, -0.018f);
        Skin(p, -4, 1.10f, 1.03f); AddWindow(p, 56, 26, -12, 0.96f, 0.94f); AddWindow(p, 118, 42, -14, 0.84f, 0.86f); AddWindow(p, 218, 40, -4, 0.88f, 0.88f); }},
    {"Amber Film", [](LookParams& p) {
        p.neutralProtect = 0.16f;
        SetMatrix(p, 0.92f, 0.06f, 0.02f,  0.04f, 0.91f, 0.05f,  0.02f, 0.11f, 0.87f);
        Tone(p, 1.28f, 1.02f, 0.0f, 0.34f, 0.38f); Sat(p, 1.16f, 0.94f, 0.88f, 0.04f, 0.28f, 0.28f);
        Slope(p, 1.02f, 1.00f, 0.96f); Shadows(p, -0.006f, 0.0f, 0.008f); Mids(p, 0.014f, 0.002f, -0.012f); Highs(p, 0.022f, 0.004f, -0.016f);
        AddWindow(p, 8, 25, 4, 1.10f, 0.90f); AddWindow(p, 115, 42, -16, 0.84f, 0.84f); Skin(p, -4, 1.08f, 1.02f); }},
    {"Sunset Teal", [](LookParams& p) {
        p.neutralProtect = 0.12f;
        SetMatrix(p, 0.91f, 0.07f, 0.02f,  0.02f, 0.91f, 0.07f,  0.01f, 0.15f, 0.84f);
        Tone(p, 1.26f, 1.01f, 0.0f, 0.32f, 0.36f); Sat(p, 1.20f, 0.96f, 0.94f, 0.08f, 0.22f, 0.24f);
        Shadows(p, -0.024f, 0.008f, 0.024f); Mids(p, 0.008f, 0.0f, -0.008f); Highs(p, 0.028f, 0.006f, -0.020f);
        Skin(p, -4, 1.12f, 1.03f); AddWindow(p, 200, 44, -4, 1.15f, 0.84f); AddWindow(p, 118, 40, -14, 0.80f, 0.84f); }},
    {"Desert Dust", [](LookParams& p) {
        p.neutralProtect = 0.18f;
        SetMatrix(p, 0.93f, 0.06f, 0.01f,  0.04f, 0.91f, 0.05f,  0.03f, 0.12f, 0.85f);
        Tone(p, 1.14f, 0.99f, 0.016f, 0.12f, 0.42f); Sat(p, 1.02f, 0.72f, 0.90f, 0.0f, 0.20f, 0.34f);
        Mids(p, 0.014f, 0.004f, -0.010f); Highs(p, 0.018f, 0.005f, -0.014f);
        AddWindow(p, 215, 40, -4, 0.68f, 0.88f); AddWindow(p, 115, 42, -22, 0.72f, 0.86f); Skin(p, -3, 1.08f, 1.02f); }},
    {"Honey Skin", [](LookParams& p) {
        p.neutralProtect = 0.24f;
        SetMatrix(p, 0.95f, 0.04f, 0.01f,  0.02f, 0.94f, 0.04f,  0.01f, 0.08f, 0.91f);
        Tone(p, 1.18f, 0.98f, 0.003f, 0.20f, 0.36f); Sat(p, 1.16f, 0.94f, 0.92f, 0.08f, 0.14f, 0.24f);
        Highs(p, 0.016f, 0.004f, -0.010f);
        Skin(p, -5, 1.16f, 1.04f); AddWindow(p, 115, 40, -10, 0.84f, 0.88f); AddWindow(p, 215, 40, -3, 0.90f, 0.90f); }},
    {"Vintage 70s", [](LookParams& p) {
        p.neutralProtect = 0.14f;
        SetMatrix(p, 0.92f, 0.07f, 0.01f,  0.05f, 0.90f, 0.05f,  0.04f, 0.14f, 0.82f);
        Tone(p, 1.12f, 1.00f, 0.028f, 0.06f, 0.48f, 0.97f); Sat(p, 1.04f, 0.90f, 0.82f, 0.0f, 0.20f, 0.32f);
        Shadows(p, -0.004f, 0.006f, -0.006f); Mids(p, 0.012f, 0.006f, -0.014f); Highs(p, 0.020f, 0.008f, -0.018f);
        AddWindow(p, 215, 40, 8, 0.72f, 0.90f); AddWindow(p, 115, 42, -16, 0.82f, 0.88f); Skin(p, -4, 1.05f, 1.02f); }},
    {"Mediterranean", [](LookParams& p) {
        p.neutralProtect = 0.26f;
        SetMatrix(p, 0.94f, 0.04f, 0.02f,  0.02f, 0.92f, 0.06f,  0.01f, 0.10f, 0.89f);
        Tone(p, 1.22f, 0.98f, 0.0f, 0.24f, 0.28f, 1.01f); Sat(p, 1.24f, 0.95f, 0.96f, 0.12f, 0.18f, 0.20f);
        Highs(p, 0.014f, 0.004f, -0.008f);
        AddWindow(p, 212, 42, -6, 1.22f, 0.86f); Skin(p, -4, 1.10f, 1.03f); AddWindow(p, 58, 25, -8, 1.00f, 0.92f); AddWindow(p, 118, 40, -6, 0.90f, 0.88f); }},
    {"Caramel Matte", [](LookParams& p) {
        p.neutralProtect = 0.16f;
        SetMatrix(p, 0.93f, 0.05f, 0.02f,  0.04f, 0.91f, 0.05f,  0.03f, 0.11f, 0.86f);
        Tone(p, 1.14f, 1.00f, 0.024f, 0.04f, 0.44f); Sat(p, 1.18f, 0.86f, 0.92f, 0.10f, 0.16f, 0.26f);
        Shadows(p, 0.008f, 0.002f, -0.008f); Mids(p, 0.012f, 0.003f, -0.010f); Highs(p, 0.016f, 0.004f, -0.010f);
        AddWindow(p, 215, 40, -2, 0.82f, 0.88f); AddWindow(p, 115, 40, -14, 0.84f, 0.88f); Skin(p, -4, 1.10f, 1.02f); }},
    {"Tungsten Night", [](LookParams& p) {
        p.neutralProtect = 0.14f;
        SetMatrix(p, 0.92f, 0.05f, 0.03f,  0.03f, 0.91f, 0.06f,  0.02f, 0.13f, 0.85f);
        Tone(p, 1.30f, 1.05f, 0.0f, 0.40f, 0.30f); Sat(p, 1.16f, 0.86f, 0.94f, 0.02f, 0.24f, 0.28f);
        Shadows(p, -0.012f, 0.002f, 0.016f); Mids(p, 0.014f, 0.002f, -0.014f); Highs(p, 0.022f, 0.004f, -0.016f);
        AddWindow(p, 28, 28, -4, 1.12f, 0.96f); AddWindow(p, 215, 40, -4, 0.88f, 0.86f); }},
    {"Fire & Ice", [](LookParams& p) {
        p.neutralProtect = 0.10f;
        SetMatrix(p, 0.90f, 0.07f, 0.03f,  0.02f, 0.90f, 0.08f,  0.01f, 0.16f, 0.83f);
        Tone(p, 1.28f, 1.01f, 0.0f, 0.34f, 0.34f); Sat(p, 1.22f, 0.98f, 0.96f, 0.10f, 0.24f, 0.22f);
        Shadows(p, -0.028f, 0.008f, 0.032f); Highs(p, 0.026f, 0.005f, -0.020f);
        AddWindow(p, 22, 26, -5, 1.18f, 1.02f); AddWindow(p, 200, 45, -4, 1.22f, 0.84f); AddWindow(p, 115, 40, -14, 0.78f, 0.84f); }},
};

// ======================= CINEMA BLUE (10) ===========================
// Deep cool cinema steel/teal/cobalt palettes with warm healthy skin preservation.
const Recipe kBlue[10] = {
    {"Steel Blue", [](LookParams& p) {
        p.neutralProtect = 0.16f;
        SetMatrix(p, 0.93f, 0.04f, 0.03f,  0.01f, 0.92f, 0.07f,  0.02f, 0.12f, 0.86f);
        Tone(p, 1.22f, 1.01f, 0.0f, 0.28f, 0.32f); Sat(p, 1.08f, 0.92f, 0.94f, 0.04f, 0.18f, 0.22f);
        Shadows(p, -0.014f, 0.003f, 0.018f); Mids(p, -0.008f, 0.0f, 0.010f);
        AddWindow(p, 22, 26, -4, 1.08f, 1.03f); AddWindow(p, 215, 40, -4, 1.12f, 0.86f); AddWindow(p, 115, 40, 8, 0.82f, 0.88f); }},
    {"Teal Noir", [](LookParams& p) {
        p.neutralProtect = 0.10f;
        SetMatrix(p, 0.90f, 0.05f, 0.05f,  0.00f, 0.90f, 0.10f,  0.01f, 0.17f, 0.82f);
        Tone(p, 1.30f, 1.04f, 0.0f, 0.40f, 0.34f); Sat(p, 1.12f, 0.96f, 0.86f, 0.02f, 0.26f, 0.28f);
        Shadows(p, -0.028f, 0.010f, 0.026f); Mids(p, -0.010f, 0.004f, 0.010f); Highs(p, 0.010f, 0.002f, -0.008f);
        AddWindow(p, 192, 45, 0, 1.20f, 0.84f); AddWindow(p, 22, 26, -5, 1.12f, 1.03f); AddWindow(p, 60, 25, -4, 0.70f, 0.90f); }},
    {"Arctic", [](LookParams& p) {
        p.neutralProtect = 0.18f;
        SetMatrix(p, 0.94f, 0.03f, 0.03f,  0.01f, 0.92f, 0.07f,  0.02f, 0.12f, 0.86f);
        Tone(p, 1.14f, 0.95f, 0.005f, 0.12f, 0.36f, 1.01f); Sat(p, 0.88f, 0.72f, 0.94f, 0.0f, 0.10f, 0.36f);
        Shadows(p, -0.014f, 0.004f, 0.018f); Mids(p, -0.006f, 0.001f, 0.010f);
        AddWindow(p, 22, 26, -5, 1.00f, 1.02f); AddWindow(p, 60, 25, 0, 0.62f, 0.92f); AddWindow(p, 212, 42, -4, 1.08f, 0.90f); }},
    {"Midnight", [](LookParams& p) {
        p.neutralProtect = 0.10f;
        SetMatrix(p, 0.90f, 0.05f, 0.05f,  0.01f, 0.89f, 0.10f,  0.02f, 0.14f, 0.84f);
        Tone(p, 1.34f, 1.07f, 0.0f, 0.44f, 0.32f, 0.98f); Sat(p, 1.04f, 0.95f, 0.92f, 0.0f, 0.24f, 0.28f);
        Shadows(p, -0.020f, -0.004f, 0.030f); Mids(p, -0.010f, -0.002f, 0.016f);
        AddWindow(p, 22, 28, -4, 1.04f, 1.02f); AddWindow(p, 60, 25, 0, 0.70f, 0.90f); AddWindow(p, 225, 40, -4, 1.12f, 0.84f); }},
    {"Cyan Dream", [](LookParams& p) {
        p.neutralProtect = 0.16f;
        SetMatrix(p, 0.93f, 0.04f, 0.03f,  0.01f, 0.91f, 0.08f,  0.02f, 0.15f, 0.83f);
        Tone(p, 1.12f, 0.96f, 0.022f, 0.08f, 0.44f); Sat(p, 1.18f, 0.84f, 0.96f, 0.12f, 0.12f, 0.32f);
        Shadows(p, -0.014f, 0.008f, 0.016f); Highs(p, 0.008f, 0.002f, -0.004f);
        AddWindow(p, 190, 45, 0, 1.20f, 0.90f); Skin(p, -3, 1.06f, 1.03f); }},
    {"Blue Hour", [](LookParams& p) {
        p.neutralProtect = 0.14f;
        SetMatrix(p, 0.92f, 0.04f, 0.04f,  0.01f, 0.90f, 0.09f,  0.03f, 0.12f, 0.85f);
        Tone(p, 1.24f, 1.01f, 0.004f, 0.28f, 0.32f); Sat(p, 1.16f, 0.94f, 0.95f, 0.08f, 0.18f, 0.22f);
        Shadows(p, -0.012f, -0.004f, 0.024f); Highs(p, 0.012f, 0.003f, -0.004f);
        AddWindow(p, 22, 26, -4, 1.12f, 1.03f); AddWindow(p, 255, 40, -6, 1.12f, 0.88f); }},
    {"Ocean Travel", [](LookParams& p) {
        p.neutralProtect = 0.22f;
        SetMatrix(p, 0.94f, 0.04f, 0.02f,  0.01f, 0.92f, 0.07f,  0.02f, 0.14f, 0.84f);
        Tone(p, 1.20f, 0.98f, 0.0f, 0.22f, 0.28f, 1.01f); Sat(p, 1.24f, 0.95f, 0.96f, 0.14f, 0.16f, 0.18f);
        AddWindow(p, 198, 45, -2, 1.22f, 0.88f); AddWindow(p, 218, 40, -6, 1.18f, 0.86f); Skin(p, -4, 1.10f, 1.03f); }},
    {"Cold Interview", [](LookParams& p) {
        p.neutralProtect = 0.26f;
        SetMatrix(p, 0.94f, 0.03f, 0.03f,  0.01f, 0.93f, 0.06f,  0.02f, 0.10f, 0.88f);
        Tone(p, 1.18f, 1.00f, 0.0f, 0.22f, 0.30f); Sat(p, 1.12f, 0.94f, 0.95f, 0.08f, 0.14f, 0.22f);
        Shadows(p, -0.010f, 0.002f, 0.012f);
        AddWindow(p, 22, 26, -4, 1.12f, 1.04f); AddWindow(p, 115, 40, 6, 0.84f, 0.90f); AddWindow(p, 215, 40, -2, 1.08f, 0.90f); }},
    {"Neon Nights", [](LookParams& p) {
        p.neutralProtect = 0.12f;
        SetMatrix(p, 0.90f, 0.04f, 0.06f,  0.01f, 0.90f, 0.09f,  0.02f, 0.13f, 0.85f);
        Tone(p, 1.30f, 1.03f, 0.0f, 0.36f, 0.26f); Sat(p, 1.26f, 0.96f, 1.08f, 0.14f, 0.22f, 0.10f);
        Shadows(p, -0.016f, -0.002f, 0.026f);
        AddWindow(p, 190, 40, 0, 1.24f, 0.88f); AddWindow(p, 300, 40, 0, 1.24f, 0.90f); AddWindow(p, 60, 25, 0, 0.74f, 0.90f); Skin(p, -3, 1.05f, 1.02f); }},
    {"Slate Film", [](LookParams& p) {
        p.neutralProtect = 0.18f;
        SetMatrix(p, 0.93f, 0.04f, 0.03f,  0.02f, 0.92f, 0.06f,  0.02f, 0.11f, 0.87f);
        Tone(p, 1.24f, 1.01f, 0.010f, 0.28f, 0.38f); Sat(p, 0.98f, 0.74f, 0.94f, 0.0f, 0.22f, 0.34f);
        Shadows(p, -0.012f, 0.002f, 0.014f);
        AddWindow(p, 22, 26, -3, 1.06f, 1.02f); AddWindow(p, 115, 40, -10, 0.78f, 0.86f); AddWindow(p, 215, 40, -2, 1.04f, 0.88f); }},
};

// ======================= TERRA TONES (13) ===========================
// Earthy filmic palettes: copper/terracotta, olive/sage greens, natural skin.
const Recipe kTerra[13] = {
    {"Terracotta", [](LookParams& p) {
        p.neutralProtect = 0.18f;
        SetMatrix(p, 0.92f, 0.06f, 0.02f,  0.04f, 0.90f, 0.06f,  0.02f, 0.12f, 0.86f);
        Tone(p, 1.22f, 1.01f, 0.006f, 0.26f, 0.34f); Sat(p, 1.14f, 0.94f, 0.92f, 0.04f, 0.24f, 0.24f);
        Mids(p, 0.012f, 0.002f, -0.010f); Highs(p, 0.012f, 0.002f, -0.008f);
        AddWindow(p, 115, 45, -28, 0.74f, 0.84f); AddWindow(p, 28, 26, -8, 1.18f, 0.96f); AddWindow(p, 220, 40, 4, 0.76f, 0.88f); Skin(p, -4, 1.10f, 1.02f); }},
    {"Olive Grove", [](LookParams& p) {
        p.neutralProtect = 0.18f;
        SetMatrix(p, 0.93f, 0.06f, 0.01f,  0.05f, 0.89f, 0.06f,  0.02f, 0.13f, 0.85f);
        Tone(p, 1.22f, 1.01f, 0.005f, 0.26f, 0.34f); Sat(p, 1.12f, 0.92f, 0.90f, 0.02f, 0.22f, 0.24f);
        Shadows(p, -0.006f, 0.006f, -0.004f); Mids(p, 0.006f, 0.004f, -0.010f);
        AddWindow(p, 115, 45, -36, 0.84f, 0.84f); AddWindow(p, 62, 24, -10, 0.88f, 0.90f); AddWindow(p, 220, 40, 0, 0.72f, 0.88f); Skin(p, -4, 1.08f, 1.02f); }},
    {"Clay Matte", [](LookParams& p) {
        p.neutralProtect = 0.18f;
        SetMatrix(p, 0.93f, 0.05f, 0.02f,  0.04f, 0.90f, 0.06f,  0.03f, 0.11f, 0.86f);
        Tone(p, 1.12f, 1.00f, 0.028f, 0.04f, 0.46f); Sat(p, 1.02f, 0.74f, 0.90f, 0.0f, 0.18f, 0.38f);
        Mids(p, 0.010f, 0.002f, -0.008f);
        AddWindow(p, 115, 45, -24, 0.68f, 0.86f); Skin(p, -4, 1.08f, 1.02f); AddWindow(p, 220, 40, 0, 0.68f, 0.88f); }},
    {"Sand & Sea", [](LookParams& p) {
        p.neutralProtect = 0.22f;
        SetMatrix(p, 0.94f, 0.04f, 0.02f,  0.02f, 0.92f, 0.06f,  0.02f, 0.13f, 0.85f);
        Tone(p, 1.18f, 0.98f, 0.005f, 0.18f, 0.34f, 1.01f); Sat(p, 1.16f, 0.94f, 0.94f, 0.08f, 0.14f, 0.24f);
        Highs(p, 0.012f, 0.003f, -0.008f);
        AddWindow(p, 200, 45, 0, 1.08f, 0.90f); AddWindow(p, 215, 40, -10, 0.98f, 0.88f); AddWindow(p, 45, 30, -8, 1.04f, 0.94f); AddWindow(p, 115, 45, -20, 0.76f, 0.88f); Skin(p, -4, 1.08f, 1.02f); }},
    {"Rust Film", [](LookParams& p) {
        p.neutralProtect = 0.14f;
        SetMatrix(p, 0.91f, 0.07f, 0.02f,  0.05f, 0.89f, 0.06f,  0.02f, 0.13f, 0.85f);
        Tone(p, 1.28f, 1.03f, 0.0f, 0.34f, 0.36f); Sat(p, 1.16f, 0.94f, 0.88f, 0.0f, 0.30f, 0.28f);
        Shadows(p, -0.008f, 0.0f, 0.006f); Mids(p, 0.016f, 0.002f, -0.014f);
        AddWindow(p, 8, 28, 6, 1.18f, 0.88f); AddWindow(p, 115, 45, -26, 0.76f, 0.84f); AddWindow(p, 220, 40, 0, 0.72f, 0.86f); Skin(p, -4, 1.06f, 1.01f); }},
    {"Autumn Leaves", [](LookParams& p) {
        p.neutralProtect = 0.18f;
        SetMatrix(p, 0.92f, 0.06f, 0.02f,  0.04f, 0.90f, 0.06f,  0.02f, 0.11f, 0.87f);
        Tone(p, 1.22f, 1.00f, 0.002f, 0.26f, 0.32f); Sat(p, 1.22f, 0.96f, 0.94f, 0.12f, 0.20f, 0.20f);
        Highs(p, 0.014f, 0.004f, -0.010f);
        AddWindow(p, 40, 30, -12, 1.20f, 0.92f); AddWindow(p, 115, 45, -34, 0.88f, 0.84f); AddWindow(p, 220, 40, 0, 0.76f, 0.88f); Skin(p, -4, 1.08f, 1.02f); }},
    {"Coffee Tones", [](LookParams& p) {
        p.neutralProtect = 0.14f;
        SetMatrix(p, 0.92f, 0.06f, 0.02f,  0.05f, 0.89f, 0.06f,  0.03f, 0.12f, 0.85f);
        Tone(p, 1.24f, 1.04f, 0.006f, 0.30f, 0.36f); Sat(p, 1.14f, 0.90f, 0.88f, 0.04f, 0.22f, 0.28f);
        Shadows(p, 0.010f, 0.002f, -0.008f); Mids(p, 0.014f, 0.002f, -0.012f); Highs(p, 0.010f, 0.002f, -0.006f);
        AddWindow(p, 115, 45, -28, 0.70f, 0.84f); AddWindow(p, 220, 40, 0, 0.68f, 0.86f); Skin(p, -4, 1.10f, 1.02f); }},
    {"Earth Pastel", [](LookParams& p) {
        p.neutralProtect = 0.22f;
        SetMatrix(p, 0.94f, 0.05f, 0.01f,  0.03f, 0.92f, 0.05f,  0.02f, 0.10f, 0.88f);
        Tone(p, 1.10f, 0.95f, 0.020f, 0.08f, 0.42f, 1.01f); Sat(p, 1.22f, 0.82f, 0.95f, 0.14f, 0.10f, 0.30f);
        Mids(p, 0.008f, 0.002f, -0.006f);
        AddWindow(p, 115, 45, -22, 0.84f, 0.88f); AddWindow(p, 30, 26, -6, 1.10f, 0.98f); AddWindow(p, 220, 40, 0, 0.84f, 0.90f); Skin(p, -3, 1.06f, 1.03f); }},
    {"Dusty Road", [](LookParams& p) {
        p.neutralProtect = 0.18f;
        SetMatrix(p, 0.93f, 0.06f, 0.01f,  0.04f, 0.90f, 0.06f,  0.03f, 0.12f, 0.85f);
        Tone(p, 1.14f, 1.00f, 0.020f, 0.10f, 0.44f); Sat(p, 0.96f, 0.68f, 0.92f, 0.0f, 0.18f, 0.38f);
        Mids(p, 0.010f, 0.003f, -0.008f); Highs(p, 0.012f, 0.004f, -0.008f);
        AddWindow(p, 115, 45, -24, 0.68f, 0.86f); AddWindow(p, 220, 40, 0, 0.64f, 0.88f); Skin(p, -3, 1.04f, 1.02f); }},
    {"Canyon", [](LookParams& p) {
        p.neutralProtect = 0.16f;
        SetMatrix(p, 0.91f, 0.07f, 0.02f,  0.04f, 0.90f, 0.06f,  0.02f, 0.13f, 0.85f);
        Tone(p, 1.26f, 1.02f, 0.0f, 0.30f, 0.34f); Sat(p, 1.20f, 0.96f, 0.94f, 0.06f, 0.24f, 0.24f);
        Mids(p, 0.014f, 0.002f, -0.012f); Highs(p, 0.020f, 0.004f, -0.014f);
        AddWindow(p, 25, 28, -8, 1.20f, 0.96f); AddWindow(p, 115, 45, -28, 0.76f, 0.84f); AddWindow(p, 220, 40, 0, 0.60f, 0.86f); }},
    {"Safari", [](LookParams& p) {
        p.neutralProtect = 0.18f;
        SetMatrix(p, 0.93f, 0.06f, 0.01f,  0.04f, 0.90f, 0.06f,  0.02f, 0.12f, 0.86f);
        Tone(p, 1.20f, 1.00f, 0.004f, 0.24f, 0.34f); Sat(p, 1.16f, 0.94f, 0.92f, 0.06f, 0.20f, 0.24f);
        Highs(p, 0.014f, 0.005f, -0.012f);
        AddWindow(p, 115, 45, -36, 0.88f, 0.84f); AddWindow(p, 55, 28, -10, 1.08f, 0.92f); AddWindow(p, 220, 40, 0, 0.80f, 0.88f); Skin(p, -4, 1.08f, 1.02f); }},
    {"Brick & Stone", [](LookParams& p) {
        p.neutralProtect = 0.18f;
        SetMatrix(p, 0.92f, 0.05f, 0.03f,  0.02f, 0.91f, 0.07f,  0.02f, 0.11f, 0.87f);
        Tone(p, 1.26f, 1.01f, 0.0f, 0.32f, 0.32f); Sat(p, 1.12f, 0.94f, 0.94f, 0.02f, 0.24f, 0.24f);
        Shadows(p, -0.006f, 0.0f, 0.008f); Mids(p, 0.008f, 0.0f, -0.004f);
        AddWindow(p, 6, 28, 4, 1.14f, 0.90f); AddWindow(p, 115, 45, -24, 0.72f, 0.86f); AddWindow(p, 220, 40, -2, 0.78f, 0.88f); Skin(p, -3, 1.06f, 1.02f); }},
    {"Harvest Gold", [](LookParams& p) {
        p.neutralProtect = 0.16f;
        SetMatrix(p, 0.93f, 0.06f, 0.01f,  0.04f, 0.90f, 0.06f,  0.02f, 0.12f, 0.86f);
        Tone(p, 1.20f, 0.99f, 0.005f, 0.22f, 0.36f); Sat(p, 1.18f, 0.94f, 0.94f, 0.08f, 0.20f, 0.24f);
        Mids(p, 0.012f, 0.004f, -0.012f); Highs(p, 0.018f, 0.005f, -0.014f);
        AddWindow(p, 50, 30, -10, 1.14f, 0.92f); AddWindow(p, 115, 45, -30, 0.84f, 0.86f); AddWindow(p, 220, 40, 0, 0.78f, 0.88f); Skin(p, -4, 1.10f, 1.03f); }},
};

// ======================= SIGNATURE (15) =============================
// Authentic cinema print film stocks calibrated against studio LUT references.
const Recipe kSignature[15] = {
    {"Kodak 2383", [](LookParams& p) {
        p.neutralProtect = 0.18f;
        SetMatrix(p, 0.91f, 0.07f, 0.02f,  0.03f, 0.90f, 0.07f,  0.02f, 0.13f, 0.85f);
        Tone(p, 1.24f, 1.02f, 0.002f, 0.38f, 0.42f); Sat(p, 1.18f, 0.92f, 0.90f, 0.08f, 0.28f, 0.30f);
        Offset(p, -0.008f, 0.001f, 0.011f); Slope(p, 1.02f, 1.00f, 0.98f);
        Shadows(p, -0.012f, 0.003f, 0.016f); Mids(p, 0.004f, 0.001f, -0.004f); Highs(p, 0.016f, 0.004f, -0.010f);
        Skin(p, -3, 1.08f, 1.03f); AddWindow(p, 0, 22, 3, 1.12f, 0.90f); AddWindow(p, 118, 42, 8, 0.94f, 0.82f); AddWindow(p, 220, 40, -6, 1.08f, 0.86f); AddWindow(p, 56, 24, -10, 0.92f, 0.94f); }},
    {"Kodak 2383 Warm", [](LookParams& p) {
        p.neutralProtect = 0.15f;
        SetMatrix(p, 0.91f, 0.07f, 0.02f,  0.03f, 0.90f, 0.07f,  0.02f, 0.12f, 0.86f);
        Tone(p, 1.24f, 1.01f, 0.002f, 0.35f, 0.42f); Sat(p, 1.20f, 0.94f, 0.90f, 0.08f, 0.28f, 0.30f);
        Offset(p, -0.004f, 0.001f, 0.006f); Slope(p, 1.03f, 1.00f, 0.97f);
        Shadows(p, -0.008f, 0.002f, 0.010f); Mids(p, 0.010f, 0.002f, -0.008f); Highs(p, 0.022f, 0.005f, -0.014f);
        Skin(p, -4, 1.12f, 1.03f); AddWindow(p, 0, 22, 3, 1.14f, 0.90f); AddWindow(p, 118, 42, -10, 0.86f, 0.82f); AddWindow(p, 220, 40, -4, 0.98f, 0.86f); }},
    {"Kodak 2383 Cool", [](LookParams& p) {
        p.neutralProtect = 0.14f;
        SetMatrix(p, 0.90f, 0.06f, 0.04f,  0.02f, 0.90f, 0.08f,  0.02f, 0.15f, 0.83f);
        Tone(p, 1.26f, 1.02f, 0.002f, 0.40f, 0.42f); Sat(p, 1.16f, 0.94f, 0.90f, 0.06f, 0.28f, 0.30f);
        Offset(p, -0.014f, 0.002f, 0.018f);
        Shadows(p, -0.020f, 0.005f, 0.024f); Highs(p, 0.010f, 0.002f, -0.004f);
        Skin(p, -3, 1.08f, 1.03f); AddWindow(p, 0, 22, 2, 1.10f, 0.90f); AddWindow(p, 118, 42, 10, 0.90f, 0.82f); AddWindow(p, 200, 45, -2, 1.14f, 0.86f); }},
    {"Fuji 3513", [](LookParams& p) {
        p.neutralProtect = 0.18f;
        SetMatrix(p, 0.93f, 0.05f, 0.02f,  0.01f, 0.91f, 0.08f,  0.03f, 0.15f, 0.82f);
        Tone(p, 1.22f, 1.01f, 0.003f, 0.34f, 0.42f); Sat(p, 1.18f, 0.92f, 0.90f, 0.08f, 0.24f, 0.28f);
        Offset(p, -0.004f, 0.005f, 0.009f);
        Shadows(p, -0.010f, 0.008f, 0.014f); Mids(p, 0.002f, 0.005f, -0.002f); Highs(p, 0.012f, 0.003f, -0.006f);
        Skin(p, -7, 1.12f, 1.03f); AddWindow(p, 2, 22, -4, 1.10f, 0.90f); AddWindow(p, 120, 44, 14, 1.04f, 0.84f); AddWindow(p, 205, 42, 4, 1.10f, 0.88f); AddWindow(p, 58, 24, -6, 0.90f, 0.94f); }},
    {"Vision3 500T", [](LookParams& p) {
        p.neutralProtect = 0.16f;
        SetMatrix(p, 0.92f, 0.05f, 0.03f,  0.02f, 0.91f, 0.07f,  0.02f, 0.13f, 0.85f);
        Tone(p, 1.22f, 1.01f, 0.005f, 0.28f, 0.40f); Sat(p, 1.16f, 0.94f, 0.94f, 0.04f, 0.22f, 0.30f);
        Offset(p, -0.008f, 0.0f, 0.012f); Slope(p, 1.02f, 1.00f, 0.98f);
        Shadows(p, -0.012f, 0.002f, 0.016f); Highs(p, 0.014f, 0.003f, -0.008f);
        Skin(p, -4, 1.10f, 1.03f); AddWindow(p, 118, 40, 4, 0.92f, 0.86f); AddWindow(p, 215, 40, -4, 0.98f, 0.88f); }},
    {"Vision3 250D", [](LookParams& p) {
        p.neutralProtect = 0.24f;
        SetMatrix(p, 0.93f, 0.05f, 0.02f,  0.02f, 0.92f, 0.06f,  0.02f, 0.11f, 0.87f);
        Tone(p, 1.20f, 1.00f, 0.003f, 0.26f, 0.38f); Sat(p, 1.18f, 0.94f, 0.94f, 0.10f, 0.20f, 0.26f);
        Shadows(p, -0.006f, 0.002f, 0.008f); Highs(p, 0.012f, 0.003f, -0.006f);
        Skin(p, -4, 1.10f, 1.03f); AddWindow(p, 215, 40, -4, 1.08f, 0.88f); AddWindow(p, 120, 40, 2, 0.96f, 0.86f); }},
    {"Portra Film", [](LookParams& p) {
        p.neutralProtect = 0.20f;
        SetMatrix(p, 0.94f, 0.05f, 0.01f,  0.03f, 0.92f, 0.05f,  0.02f, 0.10f, 0.88f);
        Tone(p, 1.10f, 0.96f, 0.016f, 0.12f, 0.48f); Sat(p, 1.18f, 0.84f, 0.94f, 0.14f, 0.12f, 0.32f);
        Shadows(p, -0.004f, 0.004f, 0.004f); Mids(p, 0.008f, 0.002f, -0.004f); Highs(p, 0.012f, 0.004f, -0.008f);
        AddWindow(p, 20, 26, -4, 1.14f, 1.04f); AddWindow(p, 120, 40, -8, 0.86f, 0.90f); AddWindow(p, 215, 40, -2, 0.90f, 0.90f); }},
    {"Ektachrome", [](LookParams& p) {
        p.neutralProtect = 0.20f;
        SetMatrix(p, 0.92f, 0.05f, 0.03f,  0.01f, 0.92f, 0.07f,  0.03f, 0.10f, 0.87f);
        Tone(p, 1.28f, 1.01f, 0.0f, 0.36f, 0.26f); Sat(p, 1.26f, 0.96f, 0.96f, 0.12f, 0.24f, 0.14f);
        Shadows(p, -0.010f, 0.0f, 0.016f); Highs(p, 0.006f, 0.0f, 0.006f);
        AddWindow(p, 215, 40, -6, 1.24f, 0.84f); AddWindow(p, 6, 25, 0, 1.16f, 0.90f); AddWindow(p, 120, 40, 6, 1.06f, 0.86f); Skin(p, -4, 1.08f, 1.02f); }},
    {"Cinestill 800T", [](LookParams& p) {
        p.neutralProtect = 0.12f;
        SetMatrix(p, 0.91f, 0.05f, 0.04f,  0.01f, 0.91f, 0.08f,  0.02f, 0.15f, 0.83f);
        Tone(p, 1.24f, 1.01f, 0.005f, 0.32f, 0.36f); Sat(p, 1.18f, 0.94f, 0.96f, 0.04f, 0.22f, 0.22f);
        Shadows(p, -0.018f, 0.004f, 0.026f); Highs(p, 0.024f, 0.006f, -0.014f);
        AddWindow(p, 14, 28, -2, 1.16f, 0.96f); AddWindow(p, 208, 42, -6, 1.12f, 0.86f); AddWindow(p, 118, 40, 8, 0.84f, 0.84f); Skin(p, -4, 1.10f, 1.03f); }},
    {"Bleach Bypass Film", [](LookParams& p) {
        p.neutralProtect = 0.22f;
        SetMatrix(p, 0.90f, 0.06f, 0.04f,  0.04f, 0.90f, 0.06f,  0.03f, 0.08f, 0.89f);
        Tone(p, 1.38f, 1.03f, 0.0f, 0.42f, 0.34f); Sat(p, 0.72f, 0.58f, 0.86f, 0.0f, 0.32f, 0.42f);
        Shadows(p, -0.008f, 0.002f, 0.010f); Highs(p, 0.006f, 0.004f, -0.002f);
        Skin(p, -3, 1.06f, 1.00f); AddWindow(p, 120, 40, 0, 0.75f, 0.82f); AddWindow(p, 220, 40, 0, 0.80f, 0.84f); }},
    {"Technicolor", [](LookParams& p) {
        p.neutralProtect = 0.16f;
        SetMatrix(p, 0.92f, 0.04f, 0.04f,  0.02f, 0.88f, 0.10f,  0.03f, 0.17f, 0.80f);
        Tone(p, 1.26f, 1.00f, 0.0f, 0.30f, 0.30f); Sat(p, 1.32f, 0.98f, 0.96f, 0.10f, 0.28f, 0.12f);
        Shadows(p, -0.010f, 0.004f, 0.010f); Highs(p, 0.014f, 0.004f, -0.008f);
        AddWindow(p, 0, 28, -4, 1.26f, 0.90f); AddWindow(p, 185, 45, 0, 1.24f, 0.88f); AddWindow(p, 58, 25, -8, 0.86f, 0.94f); AddWindow(p, 120, 40, 16, 0.96f, 0.84f); Skin(p, -4, 1.08f, 1.02f); }},
    {"Black & White Noir", [](LookParams& p) {
        p.neutralProtect = 0.0f;
        // Red-orange filter look + rich selenium shadow density
        SetMatrix(p, 0.54f, 0.36f, 0.10f,  0.34f, 0.56f, 0.10f,  0.22f, 0.44f, 0.34f);
        Tone(p, 1.40f, 1.03f, 0.0f, 0.42f, 0.34f); p.mono = 1.0f; p.density = 0.20f;
        Shadows(p, 0.0f, 0.0f, 0.006f); }},
    {"Faded Print", [](LookParams& p) {
        p.neutralProtect = 0.14f;
        SetMatrix(p, 0.93f, 0.06f, 0.01f,  0.04f, 0.90f, 0.06f,  0.03f, 0.12f, 0.85f);
        Tone(p, 1.06f, 1.00f, 0.038f, 0.04f, 0.48f, 0.96f); Sat(p, 0.98f, 0.74f, 0.92f, 0.0f, 0.18f, 0.34f);
        Shadows(p, -0.006f, 0.006f, 0.002f); Mids(p, 0.010f, 0.005f, -0.010f); Highs(p, 0.014f, 0.006f, -0.012f);
        AddWindow(p, 215, 40, 6, 0.78f, 0.90f); AddWindow(p, 120, 40, -10, 0.82f, 0.88f); Skin(p, -3, 1.04f, 1.02f); }},
    {"Teal & Orange Blockbuster", [](LookParams& p) {
        p.neutralProtect = 0.10f;
        SetMatrix(p, 0.90f, 0.07f, 0.03f,  0.01f, 0.90f, 0.09f,  0.01f, 0.17f, 0.82f);
        Tone(p, 1.28f, 1.01f, 0.0f, 0.36f, 0.36f); Sat(p, 1.20f, 0.98f, 0.96f, 0.08f, 0.26f, 0.22f);
        Shadows(p, -0.030f, 0.010f, 0.032f); Mids(p, 0.004f, 0.0f, -0.004f); Highs(p, 0.024f, 0.006f, -0.018f);
        AddWindow(p, 22, 28, -5, 1.20f, 1.03f); AddWindow(p, 195, 45, 0, 1.24f, 0.84f); AddWindow(p, 120, 40, -16, 0.78f, 0.84f); }},
    {"Modern Streaming", [](LookParams& p) {
        p.neutralProtect = 0.26f;
        SetMatrix(p, 0.94f, 0.04f, 0.02f,  0.02f, 0.93f, 0.05f,  0.02f, 0.10f, 0.88f);
        Tone(p, 1.20f, 1.00f, 0.003f, 0.28f, 0.40f); Sat(p, 1.14f, 0.94f, 0.94f, 0.06f, 0.18f, 0.32f);
        Shadows(p, -0.008f, 0.002f, 0.010f); Highs(p, 0.010f, 0.003f, -0.006f);
        Skin(p, -4, 1.08f, 1.03f); AddWindow(p, 120, 40, -6, 0.86f, 0.88f); AddWindow(p, 215, 40, -3, 0.96f, 0.90f); }},
};

const Recipe* FamilyRecipes(int f) {
    switch (f) {
        case 0: return kCommercial;
        case 1: return kEthereal;
        case 2: return kWarm;
        case 3: return kBlue;
        case 4: return kTerra;
        case 5: return kSignature;
        default: return nullptr;
    }
}

std::string Slug(const char* name) {
    std::string out;
    for (const char* c = name; *c; ++c) {
        if (std::isalnum((unsigned char)*c)) out += *c;
        else if (*c == ' ' || *c == '&' || *c == '-') { if (!out.empty() && out.back() != '_') out += '_'; }
    }
    while (!out.empty() && out.back() == '_') out.pop_back();
    return out;
}

} // namespace

LookParams GetCreativeLook(int index) {
    int f = 0, v = 0;
    LookParams p;
    if (!Locate(index, f, v)) return p;
    FamilyRecipes(f)[v].build(p);
    return p;
}

// ---------------------------------------------------------------------
// Finishing profiles (13) - polished final layer stacked over any look
// ---------------------------------------------------------------------
LookParams GetFinishingLook(int index) {
    LookParams p;
    p.neutralProtect = 0.25f;
    switch (index) {
        case 1: // Hollywood Glow
            SetMatrix(p, 0.96f, 0.03f, 0.01f,  0.02f, 0.95f, 0.03f,  0.02f, 0.06f, 0.92f);
            p.contrast = 0.98f; p.gammaMid = 0.97f; p.lift = 0.010f; p.shoulder = 0.42f; p.saturation = 0.97f; p.highlightDesat = 0.34f;
            SetTint(p.highTint, 0.026f, 0.012f, -0.012f);
            break;
        case 2: // Gold Mist
            SetMatrix(p, 0.95f, 0.04f, 0.01f,  0.03f, 0.93f, 0.04f,  0.02f, 0.08f, 0.90f);
            p.contrast = 0.98f; p.lift = 0.014f; p.saturation = 0.96f; p.highlightDesat = 0.26f;
            SetTint(p.midTint, 0.022f, 0.008f, -0.016f); SetTint(p.highTint, 0.016f, 0.006f, -0.012f);
            break;
        case 3: // Deep Teal & Orange
            p.neutralProtect = 0.14f;
            SetMatrix(p, 0.93f, 0.05f, 0.02f,  0.01f, 0.93f, 0.06f,  0.01f, 0.12f, 0.87f);
            p.contrast = 1.10f; p.pivot = 0.435f; p.toe = 0.14f; p.density = 0.10f;
            SetTint(p.shadowTint, -0.022f, 0.008f, 0.024f); SetTint(p.highTint, 0.020f, 0.005f, -0.016f);
            AddWindow(p, 26.0f, 26.0f, -4.0f, 1.12f, 1.02f);
            AddWindow(p, 200.0f, 50.0f, 0.0f, 1.14f, 0.90f);
            break;
        case 4: // Vintage Print Kodak 2383
            p.neutralProtect = 0.18f;
            SetMatrix(p, 0.94f, 0.04f, 0.02f,  0.02f, 0.94f, 0.04f,  0.02f, 0.10f, 0.88f);
            p.contrast = 1.14f; p.pivot = 0.43f; p.toe = 0.24f; p.shoulder = 0.34f; p.saturation = 1.06f;
            p.density = 0.20f; p.highlightDesat = 0.28f;
            SetTint(p.shadowTint, -0.012f, 0.003f, 0.016f); SetTint(p.highTint, 0.012f, 0.003f, -0.008f);
            AddWindow(p, 120.0f, 40.0f, 6.0f, 0.92f, 0.88f);
            break;
        case 5: // Pastel Dream
            p.neutralProtect = 0.20f;
            p.contrast = 0.90f; p.gammaMid = 0.95f; p.lift = 0.026f; p.saturation = 0.84f; p.satShadows = 0.72f; p.highlightDesat = 0.38f; p.shoulder = 0.26f;
            SetTint(p.highTint, 0.008f, 0.004f, 0.010f);
            break;
        case 6: // Fuji Film Stock 3510
            p.neutralProtect = 0.18f;
            SetMatrix(p, 0.95f, 0.03f, 0.02f,  0.01f, 0.93f, 0.06f,  0.02f, 0.12f, 0.86f);
            p.contrast = 1.08f; p.pivot = 0.435f; p.saturation = 1.04f; p.density = 0.14f; p.highlightDesat = 0.18f;
            SetTint(p.shadowTint, -0.008f, 0.008f, 0.014f); SetTint(p.midTint, 0.0f, 0.005f, -0.002f);
            AddWindow(p, 120.0f, 40.0f, 8.0f, 1.05f, 0.88f);
            break;
        case 7: // Silverscreen Mono
            p.neutralProtect = 0.0f;
            p.mono = 1.0f; p.contrast = 1.18f; p.pivot = 0.44f; p.toe = 0.16f; p.shoulder = 0.24f;
            break;
        case 8: // High Fashion Editorial
            p.neutralProtect = 0.40f;
            p.contrast = 1.22f; p.pivot = 0.445f; p.saturation = 1.12f; p.vibrance = 0.14f; p.density = 0.14f; p.highlightDesat = 0.12f;
            SetTint(p.shadowTint, -0.006f, 0.0f, 0.008f);
            AddWindow(p, 24.0f, 25.0f, -2.0f, 0.96f, 1.02f);
            break;
        case 9: // Nordic Cold Grade
            p.neutralProtect = 0.14f;
            SetMatrix(p, 0.94f, 0.03f, 0.03f,  0.01f, 0.93f, 0.06f,  0.02f, 0.10f, 0.88f);
            p.contrast = 1.06f; p.lift = 0.006f; p.saturation = 0.84f; p.satShadows = 0.82f; p.highlightDesat = 0.18f;
            SetTint(p.shadowTint, -0.018f, 0.002f, 0.026f); SetTint(p.midTint, -0.008f, 0.0f, 0.012f);
            break;
        case 10: // Desert Sun Warmth
            p.neutralProtect = 0.18f;
            SetMatrix(p, 0.95f, 0.04f, 0.01f,  0.03f, 0.92f, 0.05f,  0.02f, 0.09f, 0.89f);
            p.contrast = 1.06f; p.saturation = 1.02f; p.density = 0.10f;
            SetTint(p.midTint, 0.018f, 0.004f, -0.016f); SetTint(p.highTint, 0.016f, 0.004f, -0.014f);
            AddWindow(p, 50.0f, 30.0f, -8.0f, 1.06f, 0.94f);
            AddWindow(p, 220.0f, 40.0f, 0.0f, 0.82f, 0.90f);
            break;
        case 11: // Moody Shadow Balance
            p.neutralProtect = 0.22f;
            p.contrast = 1.12f; p.gammaMid = 1.04f; p.pivot = 0.48f; p.toe = 0.26f; p.shoulder = 0.24f; p.saturation = 0.90f; p.density = 0.14f;
            p.highlightDesat = 0.22f;
            SetTint(p.shadowTint, -0.008f, 0.002f, 0.010f);
            break;
        case 12: // Clean Commercial Pop
            p.neutralProtect = 0.55f;
            p.contrast = 1.12f; p.pivot = 0.44f; p.saturation = 1.16f; p.vibrance = 0.16f; p.density = 0.10f; p.highlightDesat = 0.10f;
            p.gainWhite = 1.01f;
            break;
        case 13: // Cinematic Soft Rolloff
            p.neutralProtect = 0.25f;
            p.contrast = 1.02f; p.lift = 0.005f; p.shoulder = 0.60f; p.saturation = 0.98f; p.satHighs = 0.86f; p.highlightDesat = 0.44f;
            break;
        default:
            break;
    }
    return p;
}

// ---------------------------------------------------------------------
// Names & paths
// ---------------------------------------------------------------------
const std::vector<std::string>& CreativeLookNames() {
    static std::vector<std::string> names;
    if (names.empty()) {
        names.push_back("None");
        for (int f = 0; f < 6; ++f) {
            for (int i = 0; i < kFamilies[f].count; ++i) {
                names.push_back(std::string(kFamilies[f].label) + " " + std::to_string(i + 1) + " - " + FamilyRecipes(f)[i].name);
            }
        }
    }
    return names;
}

const std::vector<std::string>& FinishingProfileNames() {
    static const std::vector<std::string> names = {
        "None",
        "01 Hollywood Glow",
        "02 Gold Mist",
        "03 Deep Teal & Orange",
        "04 Vintage Print Kodak 2383",
        "05 Pastel Dream",
        "06 Fuji Film Stock 3510",
        "07 Silverscreen Mono",
        "08 High Fashion Editorial",
        "09 Nordic Cold Grade",
        "10 Desert Sun Warmth",
        "11 Moody Shadow Balance",
        "12 Clean Commercial Pop",
        "13 Cinematic Soft Rolloff"
    };
    return names;
}

// ======================= MOVIE REFERENCES (16) =======================
// Iconic master print emulations with deep dye separation & zone harmony.
const Recipe kMovieRefs[16] = {
    {"Oppenheimer", [](LookParams& p) {
        p.neutralProtect = 0.16f;
        SetMatrix(p, 0.91f, 0.07f, 0.02f,  0.03f, 0.90f, 0.07f,  0.02f, 0.13f, 0.85f);
        Tone(p, 1.24f, 1.00f, 0.002f, 0.34f, 0.44f); Sat(p, 1.16f, 0.92f, 0.90f, 0.06f, 0.26f, 0.30f);
        Shadows(p, -0.012f, 0.004f, 0.016f); Mids(p, 0.008f, 0.002f, -0.006f); Highs(p, 0.018f, 0.004f, -0.012f);
        Skin(p, -4, 1.12f, 1.03f); AddWindow(p, 4, 24, 2, 1.14f, 0.90f); AddWindow(p, 118, 42, 4, 0.86f, 0.82f); AddWindow(p, 218, 40, -6, 0.96f, 0.86f); }},
    {"Dune", [](LookParams& p) {
        p.neutralProtect = 0.12f;
        SetMatrix(p, 0.91f, 0.07f, 0.02f,  0.05f, 0.89f, 0.06f,  0.03f, 0.13f, 0.84f);
        Tone(p, 1.22f, 1.02f, 0.004f, 0.30f, 0.46f); Sat(p, 1.08f, 0.86f, 0.88f, 0.0f, 0.26f, 0.34f);
        Shadows(p, 0.006f, 0.002f, -0.006f); Mids(p, 0.016f, 0.004f, -0.014f); Highs(p, 0.022f, 0.006f, -0.018f);
        AddWindow(p, 40, 30, -10, 1.16f, 0.94f); AddWindow(p, 115, 45, -34, 0.72f, 0.84f); AddWindow(p, 215, 40, 4, 0.68f, 0.86f); Skin(p, -4, 1.08f, 1.02f); }},
    {"Blade Runner 2049", [](LookParams& p) {
        p.neutralProtect = 0.08f;
        SetMatrix(p, 0.89f, 0.07f, 0.04f,  0.01f, 0.89f, 0.10f,  0.01f, 0.18f, 0.81f);
        Tone(p, 1.30f, 1.01f, 0.0f, 0.40f, 0.36f); Sat(p, 1.22f, 0.98f, 0.96f, 0.10f, 0.26f, 0.22f);
        Shadows(p, -0.032f, 0.010f, 0.036f); Mids(p, 0.006f, 0.0f, -0.006f); Highs(p, 0.028f, 0.007f, -0.022f);
        AddWindow(p, 24, 28, -5, 1.22f, 1.02f); AddWindow(p, 194, 45, 0, 1.26f, 0.84f); AddWindow(p, 120, 40, -18, 0.72f, 0.82f); }},
    {"The Matrix", [](LookParams& p) {
        p.neutralProtect = 0.08f;
        SetMatrix(p, 0.88f, 0.08f, 0.04f,  0.00f, 0.92f, 0.08f,  0.02f, 0.16f, 0.82f);
        Tone(p, 1.30f, 1.02f, 0.0f, 0.38f, 0.32f); Sat(p, 1.04f, 0.96f, 0.88f, 0.0f, 0.24f, 0.20f);
        Shadows(p, -0.026f, 0.024f, -0.012f); Mids(p, -0.014f, 0.018f, -0.010f); Highs(p, -0.006f, 0.012f, -0.008f);
        AddWindow(p, 120, 50, 10, 1.26f, 0.88f); AddWindow(p, 20, 26, -8, 0.90f, 0.98f); AddWindow(p, 290, 40, 0, 0.65f, 0.86f); }},
    {"The Batman", [](LookParams& p) {
        p.neutralProtect = 0.10f;
        SetMatrix(p, 0.90f, 0.06f, 0.04f,  0.03f, 0.89f, 0.08f,  0.03f, 0.13f, 0.84f);
        Tone(p, 1.36f, 1.05f, 0.0f, 0.44f, 0.38f); Sat(p, 1.04f, 0.74f, 0.92f, 0.0f, 0.32f, 0.34f);
        Shadows(p, 0.012f, 0.002f, -0.014f); Mids(p, 0.010f, 0.0f, -0.010f); Highs(p, 0.014f, 0.002f, -0.012f);
        AddWindow(p, 26, 26, -4, 1.16f, 0.96f); AddWindow(p, 220, 40, 0, 0.68f, 0.82f); AddWindow(p, 0, 24, 2, 1.20f, 0.88f); }},
    {"Joker", [](LookParams& p) {
        p.neutralProtect = 0.10f;
        SetMatrix(p, 0.91f, 0.07f, 0.02f,  0.03f, 0.90f, 0.07f,  0.03f, 0.16f, 0.81f);
        Tone(p, 1.26f, 0.99f, 0.006f, 0.32f, 0.36f); Sat(p, 1.14f, 0.90f, 0.92f, 0.04f, 0.24f, 0.28f);
        Shadows(p, -0.018f, 0.014f, 0.010f); Mids(p, 0.006f, 0.006f, -0.010f); Highs(p, 0.016f, 0.006f, -0.014f);
        AddWindow(p, 52, 30, -12, 1.18f, 0.90f); AddWindow(p, 178, 45, -12, 1.14f, 0.86f); AddWindow(p, 115, 40, 6, 0.84f, 0.84f); Skin(p, -6, 1.10f, 1.02f); }},
    {"Top Gun: Maverick", [](LookParams& p) {
        p.neutralProtect = 0.14f;
        SetMatrix(p, 0.92f, 0.06f, 0.02f,  0.02f, 0.91f, 0.07f,  0.01f, 0.12f, 0.87f);
        Tone(p, 1.26f, 0.99f, 0.002f, 0.30f, 0.36f); Sat(p, 1.24f, 0.98f, 0.98f, 0.12f, 0.20f, 0.20f);
        Shadows(p, -0.014f, 0.002f, 0.018f); Mids(p, 0.010f, 0.003f, -0.008f); Highs(p, 0.022f, 0.006f, -0.016f);
        AddWindow(p, 24, 26, -4, 1.18f, 1.03f); AddWindow(p, 215, 40, -4, 1.24f, 0.86f); AddWindow(p, 120, 40, -12, 0.84f, 0.84f); }},
    {"Mad Max: Fury Road", [](LookParams& p) {
        p.neutralProtect = 0.08f;
        SetMatrix(p, 0.89f, 0.08f, 0.03f,  0.02f, 0.89f, 0.09f,  0.01f, 0.18f, 0.81f);
        Tone(p, 1.32f, 0.99f, 0.0f, 0.38f, 0.30f); Sat(p, 1.34f, 1.00f, 1.02f, 0.14f, 0.26f, 0.16f);
        Shadows(p, -0.036f, 0.012f, 0.038f); Highs(p, 0.030f, 0.008f, -0.024f);
        AddWindow(p, 26, 28, -5, 1.30f, 1.00f); AddWindow(p, 192, 45, 0, 1.34f, 0.86f); AddWindow(p, 120, 40, -20, 0.72f, 0.82f); }},
    {"The Godfather", [](LookParams& p) {
        p.neutralProtect = 0.12f;
        SetMatrix(p, 0.92f, 0.06f, 0.02f,  0.05f, 0.89f, 0.06f,  0.03f, 0.13f, 0.84f);
        Tone(p, 1.24f, 1.04f, 0.004f, 0.36f, 0.42f); Sat(p, 1.10f, 0.84f, 0.90f, 0.0f, 0.28f, 0.32f);
        Shadows(p, 0.014f, 0.004f, -0.014f); Mids(p, 0.014f, 0.004f, -0.014f); Highs(p, 0.018f, 0.006f, -0.016f);
        AddWindow(p, 32, 28, -8, 1.16f, 0.96f); AddWindow(p, 115, 45, -28, 0.72f, 0.82f); AddWindow(p, 220, 40, 0, 0.64f, 0.84f); Skin(p, -5, 1.12f, 1.02f); }},
    {"Grand Budapest Hotel", [](LookParams& p) {
        p.neutralProtect = 0.16f;
        SetMatrix(p, 0.94f, 0.04f, 0.02f,  0.02f, 0.92f, 0.06f,  0.03f, 0.10f, 0.87f);
        Tone(p, 1.10f, 0.95f, 0.024f, 0.06f, 0.46f); Sat(p, 1.18f, 0.82f, 0.96f, 0.12f, 0.10f, 0.30f);
        Shadows(p, 0.006f, 0.002f, 0.006f); Mids(p, 0.008f, 0.002f, 0.002f); Highs(p, 0.012f, 0.004f, -0.006f);
        AddWindow(p, 350, 30, -4, 1.22f, 0.94f); AddWindow(p, 48, 28, -8, 1.16f, 0.94f); AddWindow(p, 120, 40, 2, 0.88f, 0.90f); Skin(p, -3, 1.10f, 1.04f); }},
    {"Fight Club", [](LookParams& p) {
        p.neutralProtect = 0.10f;
        SetMatrix(p, 0.91f, 0.06f, 0.03f,  0.01f, 0.91f, 0.08f,  0.02f, 0.15f, 0.83f);
        Tone(p, 1.28f, 1.02f, 0.0f, 0.36f, 0.34f); Sat(p, 1.00f, 0.82f, 0.88f, 0.0f, 0.28f, 0.30f);
        Shadows(p, -0.020f, 0.016f, 0.006f); Mids(p, -0.006f, 0.008f, -0.004f); Highs(p, 0.006f, 0.004f, -0.004f);
        AddWindow(p, 140, 45, 10, 1.18f, 0.84f); AddWindow(p, 205, 40, -10, 1.08f, 0.86f); AddWindow(p, 28, 26, -4, 0.96f, 0.98f); }},
    {"La La Land", [](LookParams& p) {
        p.neutralProtect = 0.16f;
        SetMatrix(p, 0.92f, 0.04f, 0.04f,  0.02f, 0.90f, 0.08f,  0.02f, 0.14f, 0.84f);
        Tone(p, 1.24f, 0.99f, 0.002f, 0.28f, 0.36f); Sat(p, 1.28f, 0.98f, 1.00f, 0.14f, 0.22f, 0.18f);
        Shadows(p, -0.016f, 0.002f, 0.022f); Highs(p, 0.014f, 0.003f, -0.008f);
        AddWindow(p, 220, 40, -5, 1.28f, 0.88f); AddWindow(p, 46, 30, -8, 1.22f, 0.94f); AddWindow(p, 330, 35, 4, 1.24f, 0.92f); Skin(p, -4, 1.12f, 1.03f); }},
    {"Interstellar", [](LookParams& p) {
        p.neutralProtect = 0.16f;
        SetMatrix(p, 0.92f, 0.05f, 0.03f,  0.02f, 0.91f, 0.07f,  0.02f, 0.12f, 0.86f);
        Tone(p, 1.22f, 1.01f, 0.003f, 0.30f, 0.40f); Sat(p, 1.12f, 0.92f, 0.92f, 0.04f, 0.20f, 0.28f);
        Shadows(p, -0.016f, 0.002f, 0.020f); Highs(p, 0.012f, 0.003f, -0.008f);
        AddWindow(p, 215, 40, -2, 1.14f, 0.86f); AddWindow(p, 30, 26, -4, 1.08f, 1.00f); AddWindow(p, 120, 40, -10, 0.86f, 0.84f); Skin(p, -4, 1.08f, 1.03f); }},
    {"Amelie", [](LookParams& p) {
        p.neutralProtect = 0.12f;
        SetMatrix(p, 0.92f, 0.06f, 0.02f,  0.04f, 0.90f, 0.06f,  0.03f, 0.13f, 0.84f);
        Tone(p, 1.20f, 0.98f, 0.004f, 0.26f, 0.36f); Sat(p, 1.22f, 0.96f, 0.96f, 0.10f, 0.22f, 0.24f);
        Shadows(p, -0.006f, 0.012f, -0.014f); Mids(p, 0.012f, 0.008f, -0.016f); Highs(p, 0.018f, 0.006f, -0.016f);
        AddWindow(p, 90, 45, -22, 1.22f, 0.86f); AddWindow(p, 44, 30, -10, 1.20f, 0.94f); AddWindow(p, 220, 40, 0, 0.72f, 0.86f); Skin(p, -4, 1.14f, 1.03f); }},
    {"Drive", [](LookParams& p) {
        p.neutralProtect = 0.10f;
        SetMatrix(p, 0.90f, 0.05f, 0.05f,  0.01f, 0.90f, 0.09f,  0.02f, 0.14f, 0.84f);
        Tone(p, 1.30f, 1.01f, 0.0f, 0.38f, 0.32f); Sat(p, 1.22f, 0.98f, 0.96f, 0.08f, 0.26f, 0.24f);
        Shadows(p, -0.024f, -0.004f, 0.034f); Highs(p, 0.020f, 0.002f, -0.012f);
        AddWindow(p, 215, 40, -6, 1.26f, 0.86f); AddWindow(p, 325, 35, 4, 1.28f, 0.90f); AddWindow(p, 45, 30, -8, 1.14f, 0.94f); Skin(p, -4, 1.10f, 1.02f); }},
    {"Euphoria", [](LookParams& p) {
        p.neutralProtect = 0.12f;
        SetMatrix(p, 0.91f, 0.04f, 0.05f,  0.01f, 0.90f, 0.09f,  0.03f, 0.11f, 0.86f);
        Tone(p, 1.28f, 1.00f, 0.0f, 0.34f, 0.32f); Sat(p, 1.30f, 0.98f, 1.02f, 0.14f, 0.24f, 0.16f);
        Shadows(p, -0.020f, -0.004f, 0.028f); Highs(p, 0.012f, 0.0f, 0.016f);
        AddWindow(p, 205, 45, -2, 1.28f, 0.88f); AddWindow(p, 315, 40, 0, 1.28f, 0.90f); AddWindow(p, 24, 26, -4, 1.14f, 1.02f); }},
};

int MovieReferenceCount() { return 16; }

LookParams GetMovieReferenceLook(int index) {
    LookParams p;
    if (index >= 1 && index <= 16) {
        kMovieRefs[index - 1].build(p);
    }
    return p;
}

const std::vector<std::string>& MovieReferenceNames() {
    static const std::vector<std::string> names = {
        "None",
        "01 Oppenheimer (Vision3 70mm)",
        "02 Dune (Arrakis Golden Amber)",
        "03 Blade Runner 2049 (Neon Teal & Orange)",
        "04 The Matrix (Emerald Green Shadow)",
        "05 The Batman (Dark Amber Noir)",
        "06 Joker (70s Gotham Olive Cyan)",
        "07 Top Gun: Maverick (Golden Hour Cobalt)",
        "08 Mad Max: Fury Road (Turquoise & Sand)",
        "09 The Godfather (Prince of Darkness)",
        "10 Grand Budapest Hotel (Pastel Symphony)",
        "11 Fight Club (Acid Grimy Shadow)",
        "12 La La Land (Technicolor Romance)",
        "13 Interstellar (Cosmic 65mm Film)",
        "14 Amelie (Paris Warm Green)",
        "15 Drive (LA Neon Night)",
        "16 Euphoria (Ektachrome Glow)"
    };
    return names;
}

std::string MovieReferenceRelativePath(int index) {
    if (index < 1 || index > 16) return "";
    return std::string("References/") + Slug(kMovieRefs[index - 1].name);
}

std::string CreativeLookRelativePath(int index) {
    int f = 0, v = 0;
    if (!Locate(index, f, v)) return "";
    char buf[200];
    std::snprintf(buf, sizeof(buf), "Creative/%s/%s_%02d_%s", kFamilies[f].folder, kFamilies[f].file, v + 1, Slug(FamilyRecipes(f)[v].name).c_str());
    return buf;
}

std::string FinishingProfileRelativePath(int index) {
    static const char* files[14] = {
        "",
        "01_Hollywood_Glow", "02_Gold_Mist", "03_Deep_Teal_Orange", "04_Vintage_Print_Kodak2383",
        "05_Pastel_Dream", "06_Fuji_Film_Stock_3510", "07_Silverscreen_Mono", "08_High_Fashion_Editorial",
        "09_Nordic_Cold_Grade", "10_Desert_Sun_Warmth", "11_Moody_Shadow_Balance", "12_Clean_Commercial_Pop",
        "13_Cinematic_Soft_Rolloff"
    };
    if (index < 1 || index > 13) return "";
    return std::string("Finishing/") + files[index];
}

} // namespace Chroma
