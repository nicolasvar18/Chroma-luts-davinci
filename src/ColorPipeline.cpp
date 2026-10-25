#include "ColorPipeline.h"
#include <cmath>
#include <cstring>

namespace Chroma {

// ---------------------------------------------------------------------
// Activity flags
// ---------------------------------------------------------------------
static inline bool nz(float v) { return std::fabs(v) > 1e-4f; }

bool ColorPipelineParams::DoBasic() const {
    if (!basicEnable || basic.intensity <= 1e-3f) return false;
    return nz(basic.exposure) || nz(basic.temperature) || nz(basic.tint) || nz(basic.saturation - 1.0f) ||
           nz(basic.contrast - 1.0f) || nz(basic.highlights) || nz(basic.fade) || nz(basic.colourRichness) ||
           nz(basic.bleachBypass);
}

bool ColorPipelineParams::DoBW() const {
    return bwEnable && bwIntensity > 1e-3f && (nz(blackPoint) || nz(whitePoint));
}

bool ColorPipelineParams::DoSplit() const {
    return splitEnable && splitIntensity > 1e-3f && (splitHighSat > 1e-4f || splitShadowSat > 1e-4f);
}

bool ColorPipelineParams::DoSkin() const {
    return skinEnable && skinIntensity > 1e-3f && (skinProtection > 1e-4f || nz(skinHueShift) || skinSmoothness > 1e-4f);
}

bool ColorPipelineParams::DoPunch() const {
    return punchEnable && punchIntensity > 1e-3f &&
           (nz(redBoost) || nz(greenBoost) || nz(blueBoost) || nz(cyanBoost) || nz(magentaBoost) || nz(yellowBoost));
}

bool ColorPipelineParams::IsIdentity() const {
    return !DoConversion() && !DoBasic() && !DoBW() && !DoCreative() && !DoCustom() && !DoFinishing() && !DoSplit() &&
           !DoSkin() && !DoPunch();
}

// ---------------------------------------------------------------------
// Hash (FNV-1a over the relevant values)
// ---------------------------------------------------------------------
namespace {
struct Hasher {
    std::uint64_t h = 1469598103934665603ULL;
    void bytes(const void* p, size_t n) {
        const unsigned char* c = static_cast<const unsigned char*>(p);
        for (size_t i = 0; i < n; ++i) { h ^= c[i]; h *= 1099511628211ULL; }
    }
    void f(float v) { if (v == 0.0f) v = 0.0f; bytes(&v, sizeof(v)); } // normalise -0
    void i(int v) { bytes(&v, sizeof(v)); }
    void b(bool v) { unsigned char c = v ? 1 : 0; bytes(&c, 1); }
    void s(const std::string& str) { bytes(str.data(), str.size()); unsigned char z = 0; bytes(&z, 1); }
};
}

std::uint64_t ColorPipelineParams::Hash() const {
    Hasher H;
    H.i(cameraProfile); H.i(outputGamma);
    bool doBasic = DoBasic();
    H.b(doBasic);
    if (doBasic) {
        H.f(basic.exposure); H.f(basic.temperature); H.f(basic.tint); H.f(basic.saturation); H.f(basic.contrast);
        H.f(basic.highlights); H.f(basic.fade); H.f(basic.colourRichness); H.f(basic.bleachBypass); H.f(basic.intensity);
    }
    bool doBW = DoBW();
    H.b(doBW);
    if (doBW) { H.f(blackPoint); H.f(whitePoint); H.i(colorMode); H.f(bwIntensity); }
    bool doCr = DoCreative();
    H.b(doCr);
    if (doCr) { H.i(creativeLook); H.f(creativeIntensity); }
    bool doCu = DoCustom();
    H.b(doCu);
    if (doCu) { H.s(customLutPath); H.f(customIntensity); H.bytes(&customLut, sizeof(void*)); }
    bool doFin = DoFinishing();
    H.b(doFin);
    if (doFin) { H.i(finishingProfile); H.f(finishingIntensity); }
    bool doSplit = DoSplit();
    H.b(doSplit);
    if (doSplit) { H.f(splitHighHue); H.f(splitHighSat); H.f(splitShadowHue); H.f(splitShadowSat); H.f(splitBalance); H.f(splitIntensity); }
    bool doSkin = DoSkin();
    H.b(doSkin);
    if (doSkin) { H.f(skinProtection); H.f(skinHueShift); H.f(skinSmoothness); H.f(skinIntensity); }
    bool doPunch = DoPunch();
    H.b(doPunch);
    if (doPunch) { H.f(redBoost); H.f(greenBoost); H.f(blueBoost); H.f(cyanBoost); H.f(magentaBoost); H.f(yellowBoost); H.f(punchIntensity); }
    return H.h;
}

// ---------------------------------------------------------------------
// Pipeline
// ---------------------------------------------------------------------
ColorPipeline::ColorPipeline(const ColorPipelineParams& p) : m_p(p) {
    if (m_p.DoCreative()) m_creative = GetCreativeLook(m_p.creativeLook);
    if (m_p.DoFinishing()) m_finishing = GetFinishingLook(m_p.finishingProfile);
}

static inline RGBColor Blend(const RGBColor& a, const RGBColor& b, float t) {
    return RGBColor(clampf(a.r + (b.r - a.r) * t), clampf(a.g + (b.g - a.g) * t), clampf(a.b + (b.b - a.b) * t), a.a);
}

RGBColor ColorPipeline::Evaluate(const RGBColor& in) const {
    RGBColor pixel(clampf(in.r), clampf(in.g), clampf(in.b), in.a);

    // 1. Camera log -> Rec.709
    if (m_p.DoConversion()) {
        pixel = ConvertCameraLogToRec709(pixel, m_p.cameraProfile, m_p.outputGamma);
    }
    const RGBColor base = pixel;

    // 2. Basic adjustments
    if (m_p.DoBasic()) {
        pixel = ApplyBasicAdjustments(pixel, m_p.basic);
    }

    // 3. Black & white point
    if (m_p.DoBW()) {
        pixel = ApplyBlackWhitePoint(pixel, m_p.blackPoint, m_p.whitePoint, m_p.colorMode, m_p.bwIntensity);
    }

    // 4. Creative look (intensity up to 200% extrapolates)
    if (m_p.DoCreative()) {
        RGBColor look = ApplyLook(pixel, m_creative);
        pixel = Blend(pixel, look, clampf(m_p.creativeIntensity / 100.0f, 0.0f, 2.0f));
    }

    // 5. Custom LUT
    if (m_p.DoCustom()) {
        RGBColor c = m_p.customLut->Sample(pixel.r, pixel.g, pixel.b);
        pixel = Blend(pixel, c, clampf(m_p.customIntensity / 100.0f));
    }

    // 6. Finishing profile
    if (m_p.DoFinishing()) {
        RGBColor fin = ApplyLook(pixel, m_finishing);
        pixel = Blend(pixel, fin, clampf(m_p.finishingIntensity / 100.0f));
    }

    // 7. Split toning
    if (m_p.DoSplit()) {
        pixel = ApplySplitToning(pixel, m_p.splitHighHue, m_p.splitHighSat, m_p.splitShadowHue, m_p.splitShadowSat,
                                 m_p.splitBalance, m_p.splitIntensity);
    }

    // 8. Skin tones (uses the normalised base as the reference)
    if (m_p.DoSkin()) {
        pixel = ApplySkinTones(base, pixel, m_p.skinProtection, m_p.skinHueShift, m_p.skinSmoothness, m_p.skinIntensity);
    }

    // 9. Colour punch
    if (m_p.DoPunch()) {
        pixel = ApplyColorPunch(pixel, m_p.redBoost, m_p.greenBoost, m_p.blueBoost, m_p.cyanBoost, m_p.magentaBoost,
                                m_p.yellowBoost, m_p.punchIntensity);
    }

    pixel.a = in.a;
    return pixel;
}

std::shared_ptr<Lut3D> BakePipelineLut(const ColorPipelineParams& p, int size, const Lut3D::Parallel* parallel) {
    ColorPipeline pipe(p);
    auto lut = std::make_shared<Lut3D>();
    lut->BuildProcedural(size, [&pipe](float r, float g, float b) { return pipe.Evaluate(RGBColor(r, g, b)); }, parallel);
    return lut;
}

} // namespace Chroma
