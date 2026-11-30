#ifndef _CHROMA_COLOR_PIPELINE_H_
#define _CHROMA_COLOR_PIPELINE_H_

#include "ColorScience.h"
#include "Looks.h"
#include "LutEngine.h"
#include <memory>
#include <string>
#include <cstdint>

namespace Chroma {

// Everything in the per-pixel colour chain that depends only on the input RGB.
// This gets baked into one 3D LUT per parameter state so playback stays real time.
struct ColorPipelineParams {
    // Camera conversion
    int cameraProfile = 0;
    int outputGamma = 0;

    // Basic adjustments
    bool basicEnable = true;
    BasicAdjustParams basic;

    // Black & white point
    bool bwEnable = true;
    float blackPoint = 0.0f;
    float whitePoint = 0.0f;
    int colorMode = 0;
    float bwIntensity = 100.0f;

    // Creative look (1..65), intensity 0..200
    int creativeLook = 0;
    float creativeIntensity = 100.0f;

    // Movie reference look (1..16), intensity 0..200
    bool movieEnable = true;
    int movieReference = 0;
    float movieIntensity = 100.0f;
    float movieWarmth = 0.0f;          // -50..50
    float movieSkinProtect = 75.0f;     // 0..100
    float movieHighlightRoll = 30.0f;   // 0..100
    float movieShadowLift = 0.0f;       // -50..50

    // Custom LUT
    std::shared_ptr<Lut3D> customLut;
    std::string customLutPath;
    float customIntensity = 100.0f;

    // Finishing profile (1..13)
    bool finishingEnable = true;
    int finishingProfile = 0;
    float finishingIntensity = 100.0f;

    // Split toning
    bool splitEnable = true;
    float splitHighHue = 40.0f, splitHighSat = 0.0f;
    float splitMidHue = 35.0f, splitMidSat = 0.0f;
    float splitShadowHue = 210.0f, splitShadowSat = 0.0f;
    float splitBalance = 0.0f, splitIntensity = 100.0f;
    float filmDensity = 0.0f;

    // Skin tones
    bool skinEnable = true;
    float skinProtection = 0.0f, skinHueShift = 0.0f, skinSmoothness = 0.0f, skinIntensity = 100.0f;

    // Colour punch
    bool punchEnable = true;
    float redBoost = 0.0f, greenBoost = 0.0f, blueBoost = 0.0f;
    float cyanBoost = 0.0f, magentaBoost = 0.0f, yellowBoost = 0.0f;
    float punchIntensity = 100.0f;

    // Derived
    bool DoConversion() const { return cameraProfile > 0; }
    bool DoBasic() const;
    bool DoBW() const;
    bool DoCreative() const { return creativeLook > 0 && creativeIntensity > 1e-3f; }
    bool DoMovie() const { return movieEnable && movieReference > 0 && movieIntensity > 1e-3f; }
    bool DoCustom() const { return customLut && customLut->IsLoaded() && customIntensity > 1e-3f; }
    bool DoFinishing() const { return finishingEnable && finishingProfile > 0 && finishingIntensity > 1e-3f; }
    bool DoSplit() const;
    bool DoSkin() const;
    bool DoPunch() const;
    bool IsIdentity() const;

    // Stable hash of every value that influences Evaluate()
    std::uint64_t Hash() const;
};

class ColorPipeline {
public:
    explicit ColorPipeline(const ColorPipelineParams& p);
    RGBColor Evaluate(const RGBColor& in) const;
    const ColorPipelineParams& Params() const { return m_p; }

private:
    ColorPipelineParams m_p;
    LookParams m_creative;
    LookParams m_movie;
    LookParams m_finishing;
};

// Bake the whole pipeline into a 3D LUT (default 65^3).
std::shared_ptr<Lut3D> BakePipelineLut(const ColorPipelineParams& p, int size = 65,
                                       const Lut3D::Parallel* parallel = nullptr);

} // namespace Chroma

#endif
