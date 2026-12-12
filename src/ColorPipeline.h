#ifndef _CHROMA_COLOR_PIPELINE_H_
#define _CHROMA_COLOR_PIPELINE_H_

#include "ColorScience.h"
#include "Looks.h"
#include "LutEngine.h"
#include <memory>
#include <string>
#include <cstdint>
#include <mutex>
#include <vector>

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

// The pipeline is an ordered chain of stages. Each stage is split into an expensive
// "core" (e.g. evaluating a look) and a cheap "mix" (e.g. blending it by its intensity),
// and carries chained keys so intermediate results can be reused between bakes.
struct PipelineStage {
    enum Kind { CONV, BASIC, BW, MOVIE, CREATIVE, CUSTOM, FINISH, SPLIT, SKIN, PUNCH };
    Kind kind = CONV;
    bool hasMix = false;
    bool usesBase = false;
    std::uint64_t coreKey = 0; // identifies core(input) given everything upstream
    std::uint64_t outKey = 0;  // identifies the stage output given everything upstream
};

class ColorPipeline {
public:
    explicit ColorPipeline(const ColorPipelineParams& p);
    RGBColor Evaluate(const RGBColor& in) const;
    const ColorPipelineParams& Params() const { return m_p; }

    const std::vector<PipelineStage>& Stages() const { return m_stages; }
    RGBColor Core(const PipelineStage& s, const RGBColor& prev, const RGBColor& base) const;
    RGBColor Mix(const PipelineStage& s, const RGBColor& prev, const RGBColor& core, const RGBColor& base) const;

private:
    ColorPipelineParams m_p;
    LookParams m_creative;
    LookParams m_movie;
    LookParams m_finishing;
    std::vector<PipelineStage> m_stages;
};

// Process-wide cache used by the plugin so grading stays interactive:
//  - finished LUTs, keyed by ColorPipelineParams::Hash() (shared by every instance)
//  - intermediate stage tables, so dragging one control only recomputes the stages
//    downstream of it instead of the whole chain.
// Results are bit-identical to an uncached bake.
class BakeCache {
public:
    using Table = std::vector<RGBColor>;
    static BakeCache& Instance();

    std::shared_ptr<Lut3D> GetOrBake(const ColorPipelineParams& p, int size, const Lut3D::Parallel* parallel);
    void Clear();

    // internals used by BakePipelineLut
    std::shared_ptr<const Table> GetTable(std::uint64_t key);
    void PutTable(std::uint64_t key, std::shared_ptr<const Table> t);
    std::vector<std::uint64_t> lastOutKeys, lastCoreKeys; // chain of the previous bake (guarded by the bake mutex)

private:
    struct TableEntry { std::uint64_t key; std::shared_ptr<const Table> table; };
    struct LutEntry { std::uint64_t key; std::shared_ptr<Lut3D> lut; };
    std::mutex m_mutex;       // protects the containers
    std::mutex m_bakeMutex;   // one bake at a time (a bake already uses every core)
    std::vector<TableEntry> m_tables; // most recently used last
    std::vector<LutEntry> m_luts;
};

// Bake the whole pipeline into a 3D LUT (default 65^3). With a cache, unchanged upstream
// stages are reused; the result is identical either way.
std::shared_ptr<Lut3D> BakePipelineLut(const ColorPipelineParams& p, int size = 65,
                                       const Lut3D::Parallel* parallel = nullptr, BakeCache* cache = nullptr);

} // namespace Chroma

#endif
