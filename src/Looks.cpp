#include "Looks.h"
#include <cmath>
#include <cstdio>
#include <cctype>
#include <string>

namespace Chroma {

// ---------------------------------------------------------------------
// Look evaluation
// ---------------------------------------------------------------------
static inline void SetTint(float* t, float r, float g, float b) { t[0] = r; t[1] = g; t[2] = b; }
static inline void AddWindow(LookParams& p, float center, float width, float hueShift, float satScale) {
    if (p.numWindows >= 4) return;
    HueWindow& w = p.windows[p.numWindows++];
    w.center = center; w.width = width; w.hueShift = hueShift; w.satScale = satScale;
}

RGBColor ApplyLook(const RGBColor& in, const LookParams& p) {
    float r = clampf(in.r), g = clampf(in.g), b = clampf(in.b);

    // --- 0. Per-channel primaries (slope / offset / power) -----------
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

    // --- 1. Tone -----------------------------------------------------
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
        auto toeFn = [&](float x) {
            float w = (1.0f - x); w *= w; w *= w;          // (1-x)^4
            return x * (1.0f - 0.5f * p.toe * w);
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

    // --- 2. Hue windows (hue vs hue, hue vs sat) + global rotation ---
    if (p.numWindows > 0 || std::fabs(p.hueRotate) > 1e-6f) {
        float h, s, v;
        RGBtoHSV(r, g, b, h, s, v);
        if (s > 1e-4f) {
            float chromaW = smoothstepf(0.0f, 0.15f, s);
            float hueDelta = p.hueRotate * chromaW;
            float satMul = 1.0f;
            for (int i = 0; i < p.numWindows; ++i) {
                const HueWindow& w = p.windows[i];
                float wt = HueWindowWeight(h, w.center, w.width) * chromaW;
                hueDelta += w.hueShift * wt;
                satMul *= 1.0f + (w.satScale - 1.0f) * wt;
            }
            if (std::fabs(hueDelta) > 1e-5f) {
                HSVtoRGB(h + hueDelta, s, v, r, g, b);
            }
            if (std::fabs(satMul - 1.0f) > 1e-5f) {
                ScaleChroma(r, g, b, std::max(0.0f, satMul));
                r = clampf(r); g = clampf(g); b = clampf(b);
            }
        }
    }

    // --- 3. Zone tints (luminance preserving, whites stay white) -----
    {
        float y = clampf(Luma709(r, g, b));
        float ws = (1.0f - y) * (1.0f - y) * (0.3f + 0.7f * smoothstepf(0.0f, 0.10f, y));
        float wh = y * y * (1.0f - smoothstepf(0.84f, 1.0f, y));
        float wm = 4.0f * y * (1.0f - y);
        float tr = ws * p.shadowTint[0] + wm * p.midTint[0] + wh * p.highTint[0];
        float tg = ws * p.shadowTint[1] + wm * p.midTint[1] + wh * p.highTint[1];
        float tb = ws * p.shadowTint[2] + wm * p.midTint[2] + wh * p.highTint[2];
        float ty = Luma709(tr, tg, tb);
        r += tr - ty; g += tg - ty; b += tb - ty;
        r = clampf(r); g = clampf(g); b = clampf(b);
    }

    // --- 4. Density / vibrance / saturation / highlight desat / mono --
    if (p.density > 1e-6f || std::fabs(p.vibrance) > 1e-6f) {
        float h, s, v;
        RGBtoHSV(r, g, b, h, s, v);
        if (p.density > 1e-6f) {
            float d = 1.0f - p.density * 0.5f * s * (0.35f + 0.65f * v);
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

// ---------------------------------------------------------------------
// Creative look catalogue: 65 distinct, named looks in 6 families.
// Each recipe is hand tuned so neighbouring entries differ clearly in
// structure (contrast, brightness, blacks), channel curves and palette.
// ---------------------------------------------------------------------
int CreativeLookCount() { return 65; }
int FinishingProfileCount() { return 13; }

namespace {

struct Family {
    const char* label;     // UI label prefix
    const char* folder;    // folder in the LUT pack
    const char* file;      // file prefix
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

// Small helpers used by the recipes
inline void Tone(LookParams& p, float contrast, float gammaMid, float lift, float toe, float shoulder, float gainWhite = 1.0f) {
    p.contrast = contrast; p.gammaMid = gammaMid; p.lift = lift; p.toe = toe; p.shoulder = shoulder; p.gainWhite = gainWhite;
}
inline void Sat(LookParams& p, float sat, float satShadows, float satHighs, float vib, float density, float hiDesat) {
    p.saturation = sat; p.satShadows = satShadows; p.satHighs = satHighs; p.vibrance = vib; p.density = density; p.highlightDesat = hiDesat;
}
inline void Slope(LookParams& p, float r, float g, float b) { p.slope[0] = r; p.slope[1] = g; p.slope[2] = b; }
inline void Offset(LookParams& p, float r, float g, float b) { p.offset[0] = r; p.offset[1] = g; p.offset[2] = b; }
inline void Power(LookParams& p, float r, float g, float b) { p.power[0] = r; p.power[1] = g; p.power[2] = b; }
inline void Shadows(LookParams& p, float r, float g, float b) { SetTint(p.shadowTint, r, g, b); }
inline void Mids(LookParams& p, float r, float g, float b) { SetTint(p.midTint, r, g, b); }
inline void Highs(LookParams& p, float r, float g, float b) { SetTint(p.highTint, r, g, b); }

// ======================= COMMERCIAL (12) ============================
// Clean, bright looks for interviews, product, YouTube and social.
const Recipe kCommercial[12] = {
    {"Clean Daylight", [](LookParams& p) {
        Tone(p, 1.15f, 0.97f, 0.0f, 0.06f, 0.10f); Sat(p, 1.12f, 1.0f, 1.0f, 0.20f, 0.0f, 0.10f);
        AddWindow(p, 25, 24, 2, 1.06f); AddWindow(p, 110, 40, -4, 0.88f); AddWindow(p, 215, 40, 0, 1.10f); }},
    {"Soft Beauty", [](LookParams& p) {
        Tone(p, 0.95f, 0.92f, 0.015f, 0.0f, 0.40f); Sat(p, 0.95f, 0.85f, 0.9f, 0.10f, 0.0f, 0.30f);
        Slope(p, 1.02f, 1.0f, 0.98f); AddWindow(p, 22, 24, 2, 0.92f); AddWindow(p, 110, 40, 0, 0.85f); }},
    {"Crisp Studio", [](LookParams& p) {
        Tone(p, 1.35f, 1.0f, 0.0f, 0.20f, 0.15f); Sat(p, 1.15f, 1.05f, 1.0f, 0.15f, 0.05f, 0.10f);
        Offset(p, -0.006f, 0.0f, 0.008f); AddWindow(p, 25, 24, 2, 1.06f); AddWindow(p, 215, 40, 0, 1.15f); }},
    {"Warm Interview", [](LookParams& p) {
        Tone(p, 1.10f, 0.98f, 0.004f, 0.05f, 0.25f); Sat(p, 1.06f, 1.0f, 0.9f, 0.15f, 0.04f, 0.20f);
        Slope(p, 1.06f, 1.01f, 0.94f); Mids(p, 0.016f, 0.008f, -0.012f);
        AddWindow(p, 25, 26, 4, 1.10f); AddWindow(p, 215, 40, 0, 0.90f); }},
    {"Cool Tech", [](LookParams& p) {
        Tone(p, 1.22f, 1.0f, 0.0f, 0.10f, 0.15f); Sat(p, 0.92f, 1.0f, 1.0f, 0.10f, 0.0f, 0.15f);
        Slope(p, 0.95f, 1.0f, 1.06f); Offset(p, -0.010f, 0.0f, 0.015f);
        AddWindow(p, 28, 26, -3, 0.92f); AddWindow(p, 200, 45, 0, 1.15f); }},
    {"Punchy Social", [](LookParams& p) {
        Tone(p, 1.30f, 0.96f, 0.0f, 0.10f, 0.10f, 1.03f); Sat(p, 1.35f, 1.10f, 1.0f, 0.30f, 0.0f, 0.08f);
        AddWindow(p, 25, 24, 3, 1.08f); AddWindow(p, 110, 40, 0, 1.05f); AddWindow(p, 215, 40, 0, 1.18f); }},
    {"Matte Lifestyle", [](LookParams& p) {
        Tone(p, 1.05f, 1.0f, 0.040f, 0.0f, 0.50f); Sat(p, 1.0f, 1.0f, 0.80f, 0.10f, 0.0f, 0.30f);
        Mids(p, 0.010f, 0.006f, -0.006f); AddWindow(p, 110, 40, -6, 0.85f); }},
    {"Bright Airy", [](LookParams& p) {
        Tone(p, 0.95f, 0.85f, 0.0f, 0.0f, 0.30f, 1.05f); Sat(p, 1.05f, 0.80f, 1.0f, 0.20f, 0.0f, 0.35f);
        Offset(p, 0.0f, 0.002f, 0.006f); AddWindow(p, 22, 24, 1, 0.96f); AddWindow(p, 215, 40, 0, 1.06f); }},
    {"Rich Product", [](LookParams& p) {
        Tone(p, 1.22f, 1.04f, 0.0f, 0.12f, 0.20f); Sat(p, 1.25f, 1.15f, 1.0f, 0.15f, 0.20f, 0.12f);
        AddWindow(p, 10, 25, 0, 1.15f); AddWindow(p, 215, 40, 0, 1.12f); AddWindow(p, 60, 25, 0, 1.08f); }},
    {"Magazine Glow", [](LookParams& p) {
        Tone(p, 1.12f, 0.95f, 0.006f, 0.04f, 0.40f); Sat(p, 1.06f, 1.0f, 0.9f, 0.15f, 0.0f, 0.40f);
        Slope(p, 1.03f, 0.99f, 1.01f); Mids(p, 0.010f, 0.0f, 0.008f);
        AddWindow(p, 22, 24, -2, 1.10f); AddWindow(p, 110, 40, 0, 0.80f); }},
    {"Night Neon", [](LookParams& p) {
        Tone(p, 1.28f, 1.08f, 0.0f, 0.25f, 0.15f); Sat(p, 1.20f, 1.0f, 1.2f, 0.20f, 0.0f, 0.05f);
        Offset(p, -0.012f, -0.008f, 0.030f);
        AddWindow(p, 190, 40, 0, 1.30f); AddWindow(p, 300, 40, 0, 1.30f); AddWindow(p, 25, 24, 0, 0.95f); }},
    {"Pastel Pop", [](LookParams& p) {
        Tone(p, 1.02f, 0.90f, 0.030f, 0.0f, 0.35f, 1.02f); Sat(p, 1.15f, 0.70f, 1.10f, 0.35f, 0.0f, 0.25f);
        Power(p, 0.97f, 0.97f, 1.0f); AddWindow(p, 25, 24, 0, 1.0f); AddWindow(p, 215, 40, 0, 1.10f); }},
};

// ======================= ETHEREAL GREEN (5) =========================
// Nature, parks, forests and travel greenery.
const Recipe kEthereal[5] = {
    {"Emerald Forest", [](LookParams& p) {
        Tone(p, 1.10f, 1.0f, 0.010f, 0.08f, 0.30f); Sat(p, 1.0f, 1.0f, 0.9f, 0.10f, 0.05f, 0.30f);
        Slope(p, 0.96f, 1.03f, 0.98f);
        AddWindow(p, 108, 46, 30, 0.95f); AddWindow(p, 62, 24, 20, 0.80f); AddWindow(p, 215, 40, -8, 0.85f);
        Shadows(p, -0.020f, 0.010f, 0.012f); Highs(p, 0.020f, 0.016f, -0.008f); }},
    {"Jade Mist", [](LookParams& p) {
        Tone(p, 0.95f, 0.90f, 0.040f, 0.0f, 0.45f); Sat(p, 0.85f, 0.70f, 1.0f, 0.05f, 0.0f, 0.40f);
        Offset(p, 0.0f, 0.006f, 0.008f);
        AddWindow(p, 108, 46, 22, 0.80f); AddWindow(p, 62, 24, 16, 0.70f);
        Shadows(p, -0.012f, 0.012f, 0.014f); Highs(p, 0.016f, 0.020f, 0.0f); }},
    {"Mossy Film", [](LookParams& p) {
        Tone(p, 1.18f, 1.05f, 0.008f, 0.15f, 0.30f); Sat(p, 0.98f, 1.0f, 0.85f, 0.0f, 0.20f, 0.30f);
        Slope(p, 1.02f, 1.0f, 0.94f); Offset(p, -0.004f, 0.006f, 0.0f);
        AddWindow(p, 108, 46, -12, 0.85f); AddWindow(p, 62, 24, 10, 0.80f); AddWindow(p, 215, 40, 0, 0.75f);
        Highs(p, 0.026f, 0.018f, -0.012f); }},
    {"Spring Fresh", [](LookParams& p) {
        Tone(p, 1.12f, 0.93f, 0.004f, 0.04f, 0.25f, 1.02f); Sat(p, 1.18f, 1.0f, 1.0f, 0.25f, 0.0f, 0.20f);
        Slope(p, 1.0f, 1.02f, 0.98f);
        AddWindow(p, 108, 46, 12, 1.18f); AddWindow(p, 62, 24, 8, 1.05f); AddWindow(p, 215, 40, 0, 1.05f);
        Highs(p, 0.024f, 0.018f, -0.006f); }},
    {"Teal Jungle", [](LookParams& p) {
        Tone(p, 1.22f, 1.0f, 0.0f, 0.22f, 0.30f); Sat(p, 1.02f, 1.0f, 0.85f, 0.10f, 0.12f, 0.30f);
        Offset(p, -0.020f, 0.0f, 0.020f);
        AddWindow(p, 108, 46, 40, 1.0f); AddWindow(p, 62, 24, 24, 0.75f); AddWindow(p, 25, 24, 0, 1.0f);
        Highs(p, 0.024f, 0.014f, -0.010f); }},
};

// ======================= CINEMA WARM (10) ===========================
// Golden hour, travel, sunsets, cosy interiors.
const Recipe kWarm[10] = {
    {"Golden Hour", [](LookParams& p) {
        Tone(p, 1.14f, 1.0f, 0.0f, 0.08f, 0.30f); Sat(p, 1.08f, 1.0f, 1.0f, 0.10f, 0.08f, 0.25f);
        Slope(p, 1.05f, 1.01f, 0.94f); Mids(p, 0.020f, 0.010f, -0.016f); Highs(p, 0.030f, 0.016f, -0.022f);
        AddWindow(p, 25, 24, 4, 1.08f); AddWindow(p, 215, 40, 0, 0.85f); }},
    {"Amber Film", [](LookParams& p) {
        Tone(p, 1.26f, 1.04f, 0.0f, 0.22f, 0.30f); Sat(p, 1.05f, 1.0f, 0.85f, 0.0f, 0.25f, 0.30f);
        Power(p, 0.96f, 1.0f, 1.04f); Mids(p, 0.016f, 0.006f, -0.014f);
        AddWindow(p, 10, 25, 4, 1.12f); AddWindow(p, 110, 40, -12, 0.85f); }},
    {"Sunset Teal", [](LookParams& p) {
        Tone(p, 1.20f, 1.0f, 0.0f, 0.12f, 0.25f); Sat(p, 1.10f, 1.0f, 1.0f, 0.10f, 0.10f, 0.25f);
        Offset(p, -0.030f, 0.0f, 0.036f); Slope(p, 1.07f, 1.01f, 0.92f); Highs(p, 0.030f, 0.014f, -0.026f);
        AddWindow(p, 25, 24, 4, 1.10f); AddWindow(p, 200, 45, 0, 1.10f); }},
    {"Desert Dust", [](LookParams& p) {
        Tone(p, 1.08f, 0.95f, 0.025f, 0.0f, 0.35f); Sat(p, 0.80f, 0.60f, 1.0f, 0.0f, 0.10f, 0.35f);
        Slope(p, 1.04f, 1.02f, 0.96f); Mids(p, 0.020f, 0.012f, -0.014f);
        AddWindow(p, 215, 40, 0, 0.65f); AddWindow(p, 110, 40, -15, 0.70f); }},
    {"Honey Skin", [](LookParams& p) {
        Tone(p, 1.10f, 0.96f, 0.004f, 0.05f, 0.30f); Sat(p, 1.04f, 1.0f, 0.95f, 0.10f, 0.02f, 0.25f);
        Slope(p, 1.03f, 1.0f, 0.97f); Highs(p, 0.020f, 0.012f, -0.010f);
        AddWindow(p, 24, 24, 6, 1.16f); AddWindow(p, 110, 40, -6, 0.85f); AddWindow(p, 215, 40, 0, 0.90f); }},
    {"Vintage 70s", [](LookParams& p) {
        Tone(p, 0.98f, 1.0f, 0.050f, 0.0f, 0.45f, 0.96f); Sat(p, 0.88f, 1.0f, 0.80f, 0.0f, 0.10f, 0.30f);
        Slope(p, 1.06f, 1.04f, 0.92f); Power(p, 1.0f, 1.0f, 1.05f); Mids(p, 0.016f, 0.014f, -0.018f);
        AddWindow(p, 215, 40, 10, 0.70f); AddWindow(p, 110, 40, -10, 0.85f); }},
    {"Mediterranean", [](LookParams& p) {
        Tone(p, 1.16f, 0.95f, 0.0f, 0.06f, 0.20f, 1.02f); Sat(p, 1.12f, 1.0f, 1.0f, 0.15f, 0.04f, 0.20f);
        Slope(p, 1.03f, 1.0f, 0.98f); Highs(p, 0.022f, 0.014f, -0.014f);
        AddWindow(p, 215, 40, -5, 1.25f); AddWindow(p, 25, 24, 3, 1.08f); AddWindow(p, 60, 25, 0, 1.06f); }},
    {"Caramel Matte", [](LookParams& p) {
        Tone(p, 1.06f, 1.0f, 0.040f, 0.0f, 0.40f); Sat(p, 0.95f, 0.80f, 1.0f, 0.05f, 0.08f, 0.30f);
        Offset(p, 0.020f, 0.010f, -0.008f); Slope(p, 1.03f, 1.0f, 0.96f); Mids(p, 0.012f, 0.006f, -0.010f);
        AddWindow(p, 215, 40, 0, 0.80f); }},
    {"Tungsten Night", [](LookParams& p) {
        Tone(p, 1.26f, 1.10f, 0.0f, 0.25f, 0.20f); Sat(p, 1.0f, 0.80f, 1.0f, 0.0f, 0.12f, 0.30f);
        Slope(p, 1.07f, 1.01f, 0.90f); Offset(p, -0.004f, -0.004f, 0.012f); Mids(p, 0.016f, 0.004f, -0.016f);
        AddWindow(p, 30, 28, 0, 1.10f); AddWindow(p, 215, 40, 0, 0.85f); }},
    {"Fire & Ice", [](LookParams& p) {
        Tone(p, 1.22f, 1.0f, 0.0f, 0.15f, 0.25f); Sat(p, 1.15f, 1.0f, 1.0f, 0.15f, 0.08f, 0.25f);
        Offset(p, -0.050f, 0.0f, 0.060f); Slope(p, 1.10f, 1.02f, 0.88f); Highs(p, 0.034f, 0.016f, -0.030f);
        AddWindow(p, 25, 26, 4, 1.15f); AddWindow(p, 200, 45, 0, 1.20f); AddWindow(p, 110, 40, -10, 0.80f); }},
};

// ======================= CINEMA BLUE (10) ===========================
// Thrillers, moody city, tech, night and cold climates.
const Recipe kBlue[10] = {
    {"Steel Blue", [](LookParams& p) {
        Tone(p, 1.14f, 1.0f, 0.0f, 0.10f, 0.20f); Sat(p, 0.90f, 1.0f, 1.0f, 0.05f, 0.0f, 0.20f);
        Slope(p, 0.96f, 1.0f, 1.06f); Offset(p, -0.010f, 0.0f, 0.012f);
        AddWindow(p, 28, 28, -3, 0.95f); AddWindow(p, 215, 40, 0, 1.05f); }},
    {"Teal Noir", [](LookParams& p) {
        Tone(p, 1.26f, 1.06f, 0.0f, 0.25f, 0.25f); Sat(p, 0.90f, 1.0f, 0.80f, 0.0f, 0.10f, 0.30f);
        Offset(p, -0.045f, 0.004f, 0.050f); Slope(p, 1.0f, 1.0f, 0.98f);
        AddWindow(p, 190, 45, 0, 1.20f); AddWindow(p, 28, 28, -4, 0.95f); AddWindow(p, 60, 25, 0, 0.70f); }},
    {"Arctic", [](LookParams& p) {
        Tone(p, 1.08f, 0.90f, 0.008f, 0.0f, 0.30f, 1.03f); Sat(p, 0.72f, 0.60f, 1.0f, 0.0f, 0.0f, 0.40f);
        Slope(p, 0.96f, 1.0f, 1.08f); Offset(p, -0.010f, 0.0f, 0.014f);
        AddWindow(p, 25, 26, -6, 0.85f); AddWindow(p, 60, 25, 0, 0.60f); }},
    {"Midnight", [](LookParams& p) {
        Tone(p, 1.30f, 1.15f, 0.0f, 0.35f, 0.25f, 0.98f); Sat(p, 0.80f, 1.0f, 1.0f, 0.0f, 0.10f, 0.30f);
        Offset(p, -0.024f, -0.008f, 0.040f); Slope(p, 0.97f, 0.98f, 1.05f);
        AddWindow(p, 28, 28, -4, 0.90f); AddWindow(p, 60, 25, 0, 0.70f); }},
    {"Cyan Dream", [](LookParams& p) {
        Tone(p, 1.02f, 0.92f, 0.035f, 0.0f, 0.40f); Sat(p, 0.95f, 0.80f, 1.0f, 0.10f, 0.0f, 0.35f);
        Slope(p, 0.98f, 1.02f, 1.04f); Offset(p, -0.010f, 0.006f, 0.012f);
        AddWindow(p, 190, 45, 0, 1.20f); AddWindow(p, 25, 24, 0, 0.95f); }},
    {"Blue Hour", [](LookParams& p) {
        Tone(p, 1.16f, 1.0f, 0.006f, 0.10f, 0.25f); Sat(p, 1.0f, 1.0f, 1.0f, 0.10f, 0.05f, 0.20f);
        Offset(p, -0.005f, -0.012f, 0.040f); Slope(p, 1.02f, 0.98f, 1.04f); Highs(p, 0.014f, 0.006f, 0.0f);
        AddWindow(p, 25, 26, 2, 1.06f); AddWindow(p, 260, 40, 0, 1.12f); }},
    {"Ocean Travel", [](LookParams& p) {
        Tone(p, 1.14f, 0.95f, 0.0f, 0.06f, 0.20f, 1.02f); Sat(p, 1.15f, 1.0f, 1.0f, 0.20f, 0.0f, 0.15f);
        Slope(p, 0.99f, 1.01f, 1.03f);
        AddWindow(p, 200, 45, 0, 1.30f); AddWindow(p, 215, 40, -8, 1.20f); AddWindow(p, 25, 24, 3, 1.06f); }},
    {"Cold Interview", [](LookParams& p) {
        Tone(p, 1.12f, 1.0f, 0.0f, 0.05f, 0.25f); Sat(p, 0.96f, 1.0f, 1.0f, 0.10f, 0.0f, 0.20f);
        Slope(p, 0.98f, 1.0f, 1.03f); Offset(p, -0.006f, 0.0f, 0.008f);
        AddWindow(p, 25, 26, 0, 1.04f); AddWindow(p, 110, 40, 0, 0.85f); }},
    {"Neon Nights", [](LookParams& p) {
        Tone(p, 1.24f, 1.05f, 0.0f, 0.22f, 0.15f); Sat(p, 1.20f, 1.0f, 1.20f, 0.20f, 0.0f, 0.05f);
        Offset(p, -0.012f, -0.012f, 0.030f);
        AddWindow(p, 190, 40, 0, 1.30f); AddWindow(p, 300, 40, 0, 1.30f); AddWindow(p, 60, 25, 0, 0.75f); }},
    {"Slate Film", [](LookParams& p) {
        Tone(p, 1.18f, 1.0f, 0.020f, 0.15f, 0.35f); Sat(p, 0.75f, 0.60f, 1.0f, 0.0f, 0.15f, 0.35f);
        Slope(p, 0.98f, 1.0f, 1.03f); Offset(p, -0.008f, 0.0f, 0.010f);
        AddWindow(p, 25, 26, 0, 0.95f); AddWindow(p, 110, 40, -8, 0.80f); }},
};

// ======================= TERRA TONES (13) ===========================
// Earthy, organic palettes for lifestyle, influencer and documentary.
const Recipe kTerra[13] = {
    {"Terracotta", [](LookParams& p) {
        Tone(p, 1.12f, 1.0f, 0.012f, 0.05f, 0.25f); Sat(p, 0.98f, 1.0f, 1.0f, 0.0f, 0.15f, 0.25f);
        Slope(p, 1.05f, 1.0f, 0.94f);
        AddWindow(p, 115, 45, -30, 0.65f); AddWindow(p, 30, 26, -8, 1.15f); AddWindow(p, 220, 40, 5, 0.70f); }},
    {"Olive Grove", [](LookParams& p) {
        Tone(p, 1.14f, 1.0f, 0.010f, 0.08f, 0.25f); Sat(p, 0.95f, 1.0f, 1.0f, 0.0f, 0.12f, 0.25f);
        Slope(p, 1.02f, 1.02f, 0.93f); Power(p, 1.0f, 0.98f, 1.02f);
        AddWindow(p, 115, 45, -40, 0.80f); AddWindow(p, 62, 24, -10, 0.85f); AddWindow(p, 220, 40, 0, 0.65f); }},
    {"Clay Matte", [](LookParams& p) {
        Tone(p, 1.0f, 0.98f, 0.050f, 0.0f, 0.45f); Sat(p, 0.80f, 0.65f, 1.0f, 0.0f, 0.10f, 0.40f);
        Offset(p, 0.012f, 0.006f, -0.004f); Slope(p, 1.03f, 1.0f, 0.96f);
        AddWindow(p, 115, 45, -25, 0.60f); AddWindow(p, 30, 26, -4, 1.0f); AddWindow(p, 220, 40, 0, 0.60f); }},
    {"Sand & Sea", [](LookParams& p) {
        Tone(p, 1.10f, 0.95f, 0.008f, 0.04f, 0.30f, 1.02f); Sat(p, 1.0f, 1.0f, 1.0f, 0.10f, 0.05f, 0.25f);
        Slope(p, 1.03f, 1.01f, 0.98f);
        AddWindow(p, 200, 45, 0, 1.05f); AddWindow(p, 215, 40, -12, 0.95f); AddWindow(p, 45, 30, -6, 1.05f); AddWindow(p, 115, 45, -20, 0.70f); }},
    {"Rust Film", [](LookParams& p) {
        Tone(p, 1.22f, 1.05f, 0.0f, 0.20f, 0.30f); Sat(p, 1.02f, 1.0f, 0.9f, 0.0f, 0.28f, 0.30f);
        Slope(p, 1.06f, 0.99f, 0.92f); Power(p, 0.98f, 1.0f, 1.04f);
        AddWindow(p, 10, 28, 6, 1.18f); AddWindow(p, 115, 45, -28, 0.70f); AddWindow(p, 220, 40, 0, 0.70f); }},
    {"Autumn Leaves", [](LookParams& p) {
        Tone(p, 1.16f, 1.0f, 0.004f, 0.08f, 0.25f); Sat(p, 1.12f, 1.0f, 1.0f, 0.15f, 0.10f, 0.20f);
        Slope(p, 1.05f, 1.0f, 0.94f);
        AddWindow(p, 40, 30, -8, 1.25f); AddWindow(p, 115, 45, -35, 0.85f); AddWindow(p, 220, 40, 0, 0.75f); }},
    {"Coffee Tones", [](LookParams& p) {
        Tone(p, 1.18f, 1.06f, 0.010f, 0.15f, 0.30f); Sat(p, 0.90f, 1.0f, 0.9f, 0.0f, 0.18f, 0.30f);
        Offset(p, 0.018f, 0.008f, -0.008f); Slope(p, 1.03f, 0.99f, 0.93f);
        AddWindow(p, 115, 45, -30, 0.60f); AddWindow(p, 220, 40, 0, 0.60f); }},
    {"Earth Pastel", [](LookParams& p) {
        Tone(p, 1.0f, 0.90f, 0.035f, 0.0f, 0.40f, 1.02f); Sat(p, 0.95f, 0.70f, 1.0f, 0.15f, 0.0f, 0.35f);
        Slope(p, 1.02f, 1.0f, 0.97f);
        AddWindow(p, 115, 45, -22, 0.75f); AddWindow(p, 30, 26, -4, 1.05f); AddWindow(p, 220, 40, 0, 0.80f); }},
    {"Dusty Road", [](LookParams& p) {
        Tone(p, 1.06f, 0.98f, 0.030f, 0.0f, 0.40f); Sat(p, 0.75f, 0.55f, 1.0f, 0.0f, 0.12f, 0.40f);
        Slope(p, 1.04f, 1.02f, 0.96f); Offset(p, 0.008f, 0.006f, -0.004f);
        AddWindow(p, 115, 45, -25, 0.60f); AddWindow(p, 220, 40, 0, 0.60f); }},
    {"Canyon", [](LookParams& p) {
        Tone(p, 1.20f, 1.02f, 0.0f, 0.12f, 0.25f); Sat(p, 1.08f, 1.0f, 1.0f, 0.05f, 0.15f, 0.25f);
        Slope(p, 1.07f, 1.0f, 0.92f);
        AddWindow(p, 25, 28, -6, 1.25f); AddWindow(p, 115, 45, -30, 0.70f); AddWindow(p, 220, 40, 0, 0.55f); }},
    {"Safari", [](LookParams& p) {
        Tone(p, 1.14f, 1.0f, 0.006f, 0.06f, 0.30f); Sat(p, 1.0f, 1.0f, 1.0f, 0.05f, 0.10f, 0.25f);
        Slope(p, 1.04f, 1.03f, 0.92f); Power(p, 1.0f, 1.0f, 1.03f);
        AddWindow(p, 115, 45, -38, 0.85f); AddWindow(p, 55, 28, -6, 1.12f); AddWindow(p, 220, 40, 0, 0.80f); }},
    {"Brick & Stone", [](LookParams& p) {
        Tone(p, 1.20f, 1.0f, 0.0f, 0.15f, 0.25f); Sat(p, 0.92f, 1.0f, 1.0f, 0.0f, 0.22f, 0.25f);
        Slope(p, 1.04f, 0.99f, 0.97f); Offset(p, 0.006f, 0.0f, -0.002f); Highs(p, -0.004f, 0.004f, 0.010f);
        AddWindow(p, 8, 28, 4, 1.15f); AddWindow(p, 115, 45, -25, 0.65f); AddWindow(p, 220, 40, 0, 0.75f); }},
    {"Harvest Gold", [](LookParams& p) {
        Tone(p, 1.12f, 0.96f, 0.008f, 0.05f, 0.30f); Sat(p, 1.06f, 1.0f, 1.0f, 0.10f, 0.10f, 0.25f);
        Slope(p, 1.07f, 1.03f, 0.90f);
        AddWindow(p, 50, 30, -4, 1.20f); AddWindow(p, 115, 45, -30, 0.80f); AddWindow(p, 220, 40, 0, 0.75f); }},
};

// ======================= SIGNATURE (15) =============================
// Film stock and cinema print emulations.
const Recipe kSignature[15] = {
    {"Kodak 2383", [](LookParams& p) {
        Tone(p, 1.22f, 1.0f, 0.0f, 0.20f, 0.35f); Sat(p, 1.08f, 1.0f, 1.0f, 0.0f, 0.22f, 0.35f);
        Offset(p, -0.020f, 0.0f, 0.028f); Slope(p, 1.04f, 1.0f, 0.96f);
        AddWindow(p, 10, 25, 3, 1.12f); AddWindow(p, 120, 40, -10, 0.82f); AddWindow(p, 230, 35, -6, 1.0f); }},
    {"Kodak 2383 Warm", [](LookParams& p) {
        Tone(p, 1.22f, 1.0f, 0.0f, 0.18f, 0.35f); Sat(p, 1.10f, 1.0f, 1.0f, 0.0f, 0.22f, 0.35f);
        Offset(p, -0.010f, 0.0f, 0.014f); Slope(p, 1.08f, 1.01f, 0.92f); Mids(p, 0.010f, 0.004f, -0.010f);
        AddWindow(p, 10, 25, 3, 1.12f); AddWindow(p, 120, 40, -14, 0.80f); }},
    {"Kodak 2383 Cool", [](LookParams& p) {
        Tone(p, 1.24f, 1.0f, 0.0f, 0.22f, 0.35f); Sat(p, 1.04f, 1.0f, 1.0f, 0.0f, 0.22f, 0.35f);
        Offset(p, -0.035f, 0.0f, 0.045f); Slope(p, 1.0f, 1.0f, 0.99f);
        AddWindow(p, 10, 25, 2, 1.10f); AddWindow(p, 120, 40, -8, 0.82f); AddWindow(p, 200, 45, 0, 1.08f); }},
    {"Fuji 3513", [](LookParams& p) {
        Tone(p, 1.18f, 1.0f, 0.004f, 0.15f, 0.35f); Sat(p, 1.04f, 1.0f, 1.0f, 0.0f, 0.18f, 0.30f);
        Offset(p, -0.008f, 0.012f, 0.022f); Slope(p, 1.0f, 1.02f, 0.98f);
        AddWindow(p, 120, 40, 6, 1.08f); AddWindow(p, 190, 40, 0, 1.08f); AddWindow(p, 25, 24, 2, 1.04f); }},
    {"Vision3 500T", [](LookParams& p) {
        Tone(p, 1.14f, 1.0f, 0.008f, 0.12f, 0.35f); Sat(p, 1.0f, 1.0f, 1.0f, 0.0f, 0.15f, 0.30f);
        Offset(p, -0.018f, 0.0f, 0.026f); Slope(p, 1.05f, 1.01f, 0.95f);
        AddWindow(p, 25, 24, 3, 1.06f); AddWindow(p, 215, 40, 0, 0.90f); }},
    {"Vision3 250D", [](LookParams& p) {
        Tone(p, 1.12f, 1.0f, 0.004f, 0.08f, 0.30f); Sat(p, 1.06f, 1.0f, 1.0f, 0.10f, 0.10f, 0.25f);
        Offset(p, -0.005f, 0.0f, 0.008f); Slope(p, 1.01f, 1.0f, 1.0f);
        AddWindow(p, 25, 24, 2, 1.06f); AddWindow(p, 215, 40, 0, 1.06f); AddWindow(p, 120, 40, -4, 0.92f); }},
    {"Portra Film", [](LookParams& p) {
        Tone(p, 1.04f, 0.94f, 0.025f, 0.0f, 0.45f); Sat(p, 0.95f, 0.75f, 1.0f, 0.10f, 0.05f, 0.40f);
        Slope(p, 1.03f, 1.0f, 0.98f);
        AddWindow(p, 22, 26, 0, 1.08f); AddWindow(p, 120, 40, -6, 0.80f); AddWindow(p, 215, 40, 0, 0.85f); }},
    {"Ektachrome", [](LookParams& p) {
        Tone(p, 1.26f, 1.0f, 0.0f, 0.18f, 0.20f); Sat(p, 1.25f, 1.0f, 1.0f, 0.15f, 0.12f, 0.10f);
        Slope(p, 1.0f, 1.0f, 1.03f); Offset(p, -0.010f, 0.0f, 0.016f);
        AddWindow(p, 215, 40, -6, 1.30f); AddWindow(p, 10, 25, 0, 1.15f); AddWindow(p, 120, 40, 0, 1.10f); }},
    {"Cinestill 800T", [](LookParams& p) {
        Tone(p, 1.16f, 1.0f, 0.008f, 0.15f, 0.30f); Sat(p, 1.02f, 1.0f, 1.0f, 0.0f, 0.12f, 0.20f);
        Offset(p, -0.030f, 0.0f, 0.046f); Slope(p, 1.06f, 1.0f, 0.94f); Highs(p, 0.040f, 0.012f, -0.020f);
        AddWindow(p, 15, 28, 0, 1.15f); AddWindow(p, 215, 40, -8, 1.0f); }},
    {"Bleach Bypass Film", [](LookParams& p) {
        Tone(p, 1.34f, 1.0f, 0.0f, 0.25f, 0.30f); Sat(p, 0.62f, 0.50f, 1.0f, 0.0f, 0.20f, 0.40f);
        Power(p, 1.05f, 1.05f, 1.05f);
        AddWindow(p, 25, 24, 0, 1.05f); }},
    {"Technicolor", [](LookParams& p) {
        Tone(p, 1.22f, 1.0f, 0.0f, 0.15f, 0.25f); Sat(p, 1.30f, 1.0f, 1.0f, 0.10f, 0.20f, 0.05f);
        Slope(p, 1.04f, 0.98f, 1.0f);
        AddWindow(p, 0, 28, -4, 1.35f); AddWindow(p, 185, 45, 0, 1.25f); AddWindow(p, 60, 25, 0, 0.75f); AddWindow(p, 120, 40, 20, 0.90f); }},
    {"Black & White Noir", [](LookParams& p) {
        Tone(p, 1.32f, 1.0f, 0.0f, 0.25f, 0.30f); p.mono = 1.0f; Power(p, 1.05f, 1.0f, 0.95f); }},
    {"Faded Print", [](LookParams& p) {
        Tone(p, 0.94f, 1.0f, 0.065f, 0.0f, 0.45f, 0.96f); Sat(p, 0.82f, 0.70f, 1.0f, 0.0f, 0.10f, 0.35f);
        Slope(p, 1.05f, 1.03f, 0.94f); Offset(p, 0.008f, 0.010f, -0.004f);
        AddWindow(p, 215, 40, 8, 0.75f); AddWindow(p, 120, 40, -10, 0.80f); }},
    {"Teal & Orange Blockbuster", [](LookParams& p) {
        Tone(p, 1.26f, 1.0f, 0.0f, 0.20f, 0.30f); Sat(p, 1.12f, 1.0f, 1.0f, 0.10f, 0.15f, 0.20f);
        Offset(p, -0.055f, 0.0f, 0.065f); Slope(p, 1.10f, 1.02f, 0.90f); Highs(p, 0.034f, 0.016f, -0.030f);
        AddWindow(p, 28, 28, 4, 1.20f); AddWindow(p, 195, 45, 0, 1.25f); AddWindow(p, 120, 40, -15, 0.75f); }},
    {"Modern Streaming", [](LookParams& p) {
        Tone(p, 1.16f, 1.0f, 0.006f, 0.12f, 0.35f); Sat(p, 0.96f, 1.0f, 1.0f, 0.05f, 0.12f, 0.35f);
        Offset(p, -0.016f, 0.0f, 0.022f); Slope(p, 1.02f, 1.0f, 0.98f);
        AddWindow(p, 25, 24, 2, 1.04f); AddWindow(p, 120, 40, -8, 0.85f); AddWindow(p, 215, 40, 0, 0.95f); }},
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
// Finishing profiles (13)
// ---------------------------------------------------------------------
LookParams GetFinishingLook(int index) {
    LookParams p;
    switch (index) {
        case 1: // Hollywood Glow
            p.contrast = 0.98f; p.gammaMid = 0.95f; p.lift = 0.012f; p.shoulder = 0.40f; p.saturation = 0.97f; p.highlightDesat = 0.35f;
            SetTint(p.highTint, 0.030f, 0.016f, -0.006f);
            break;
        case 2: // Gold Mist
            p.contrast = 0.97f; p.lift = 0.018f; p.saturation = 0.95f; p.highlightDesat = 0.25f;
            Slope(p, 1.04f, 1.01f, 0.95f);
            SetTint(p.midTint, 0.026f, 0.014f, -0.012f);
            break;
        case 3: // Deep Teal & Orange
            p.contrast = 1.12f; p.pivot = 0.43f; p.toe = 0.1f;
            Offset(p, -0.035f, 0.0f, 0.045f); Slope(p, 1.06f, 1.01f, 0.94f);
            AddWindow(p, 28.0f, 25.0f, 0.0f, 1.15f);
            AddWindow(p, 200.0f, 50.0f, 0.0f, 1.15f);
            break;
        case 4: // Vintage Print Kodak 2383
            p.contrast = 1.22f; p.pivot = 0.42f; p.toe = 0.25f; p.shoulder = 0.3f; p.saturation = 1.06f;
            p.density = 0.25f; p.highlightDesat = 0.3f;
            Offset(p, -0.012f, 0.0f, 0.018f); Slope(p, 1.03f, 1.0f, 0.97f);
            AddWindow(p, 120.0f, 40.0f, -8.0f, 0.88f);
            break;
        case 5: // Pastel Dream
            p.contrast = 0.88f; p.gammaMid = 0.92f; p.lift = 0.035f; p.saturation = 0.80f; p.satShadows = 0.7f; p.highlightDesat = 0.4f; p.shoulder = 0.2f;
            SetTint(p.highTint, 0.008f, 0.006f, 0.010f);
            break;
        case 6: // Fuji Film Stock 3510
            p.contrast = 1.10f; p.pivot = 0.43f; p.saturation = 1.02f; p.density = 0.1f; p.highlightDesat = 0.15f;
            Offset(p, -0.004f, 0.010f, 0.020f);
            SetTint(p.midTint, 0.0f, 0.008f, 0.0f);
            AddWindow(p, 120.0f, 40.0f, 5.0f, 1.05f);
            break;
        case 7: // Silverscreen Mono
            p.mono = 1.0f; p.contrast = 1.2f; p.pivot = 0.45f; p.toe = 0.1f; p.shoulder = 0.2f;
            break;
        case 8: // High Fashion Editorial
            p.contrast = 1.30f; p.pivot = 0.45f; p.saturation = 1.15f; p.vibrance = 0.15f; p.highlightDesat = 0.1f;
            Offset(p, 0.0f, 0.0f, 0.006f);
            AddWindow(p, 25.0f, 25.0f, 0.0f, 0.95f);
            break;
        case 9: // Nordic Cold Grade
            p.contrast = 1.05f; p.lift = 0.008f; p.saturation = 0.82f; p.satShadows = 0.8f; p.highlightDesat = 0.15f;
            Offset(p, -0.020f, 0.0f, 0.035f); Slope(p, 0.97f, 1.0f, 1.05f);
            break;
        case 10: // Desert Sun Warmth
            p.contrast = 1.05f; p.saturation = 1.0f; p.density = 0.05f;
            Slope(p, 1.06f, 1.02f, 0.92f);
            SetTint(p.midTint, 0.020f, 0.008f, -0.014f);
            AddWindow(p, 50.0f, 30.0f, 0.0f, 1.10f);
            AddWindow(p, 220.0f, 40.0f, 0.0f, 0.80f);
            break;
        case 11: // Moody Shadow Balance
            p.contrast = 1.12f; p.gammaMid = 1.06f; p.pivot = 0.50f; p.toe = 0.25f; p.shoulder = 0.2f; p.saturation = 0.90f;
            p.highlightDesat = 0.2f;
            Offset(p, -0.008f, 0.0f, 0.010f);
            break;
        case 12: // Clean Commercial Pop
            p.contrast = 1.14f; p.pivot = 0.44f; p.saturation = 1.20f; p.vibrance = 0.20f; p.highlightDesat = 0.1f;
            p.gainWhite = 1.02f;
            break;
        case 13: // Cinematic Soft Rolloff
            p.contrast = 1.02f; p.lift = 0.005f; p.shoulder = 0.6f; p.saturation = 0.98f; p.satHighs = 0.85f; p.highlightDesat = 0.45f;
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
