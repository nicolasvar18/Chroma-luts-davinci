#include "ColorPipeline.h"
#include <cmath>
#include <cstring>
#include <atomic>
#include <cstddef>
#include <algorithm>

namespace Chroma {

// ---------------------------------------------------------------------
// Activity flags
// ---------------------------------------------------------------------
static inline bool nz(float v) { return std::fabs(v) > 1e-4f; }

bool ColorPipelineParams::DoBasic() const {
    if (!basicEnable || basic.intensity <= 1e-3f) return false;
    return nz(basic.exposure) || nz(basic.temperature) || nz(basic.tint) || nz(basic.saturation - 1.0f) ||
           nz(basic.contrast - 1.0f) || nz(basic.highlights) || nz(basic.shadows) || nz(basic.midtones) ||
           nz(basic.fade) || nz(basic.colourRichness) || nz(basic.bleachBypass);
}

bool ColorPipelineParams::DoBW() const {
    return bwEnable && bwIntensity > 1e-3f && (nz(blackPoint) || nz(whitePoint));
}

bool ColorPipelineParams::DoSplit() const {
    return splitEnable && splitIntensity > 1e-3f &&
           (splitHighSat > 1e-4f || splitMidSat > 1e-4f || splitShadowSat > 1e-4f || filmDensity > 1e-4f);
}

bool ColorPipelineParams::DoSkin() const {
    return skinEnable && skinIntensity > 1e-3f && (skinProtection > 1e-4f || nz(skinHueShift) || skinSmoothness > 1e-4f);
}

bool ColorPipelineParams::DoPunch() const {
    return punchEnable && punchIntensity > 1e-3f &&
           (nz(redBoost) || nz(greenBoost) || nz(blueBoost) || nz(cyanBoost) || nz(magentaBoost) || nz(yellowBoost));
}

bool ColorPipelineParams::IsIdentity() const {
    return !DoConversion() && !DoBasic() && !DoBW() && !DoCreative() && !DoMovie() && !DoCustom() && !DoFinishing() && !DoSplit() &&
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
        H.f(basic.highlights); H.f(basic.shadows); H.f(basic.midtones); H.f(basic.fade); H.f(basic.colourRichness);
        H.f(basic.bleachBypass); H.f(basic.intensity);
    }
    bool doBW = DoBW();
    H.b(doBW);
    if (doBW) { H.f(blackPoint); H.f(whitePoint); H.i(colorMode); H.f(bwIntensity); }
    bool doCr = DoCreative();
    H.b(doCr);
    if (doCr) { H.i(creativeLook); H.f(creativeIntensity); }
    bool doMov = DoMovie();
    H.b(doMov);
    if (doMov) {
        H.i(movieReference); H.f(movieIntensity); H.f(movieWarmth); H.f(movieSkinProtect);
        H.f(movieHighlightRoll); H.f(movieShadowLift);
    }
    bool doCu = DoCustom();
    H.b(doCu);
    if (doCu) { H.s(customLutPath); H.f(customIntensity); H.bytes(&customLut, sizeof(void*)); }
    bool doFin = DoFinishing();
    H.b(doFin);
    if (doFin) { H.i(finishingProfile); H.f(finishingIntensity); }
    bool doSplit = DoSplit();
    H.b(doSplit);
    if (doSplit) {
        H.f(splitHighHue); H.f(splitHighSat); H.f(splitMidHue); H.f(splitMidSat);
        H.f(splitShadowHue); H.f(splitShadowSat); H.f(splitBalance); H.f(splitIntensity); H.f(filmDensity);
    }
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
    if (m_p.DoMovie()) m_movie = GetMovieReferenceLook(m_p.movieReference);
    if (m_p.DoFinishing()) m_finishing = GetFinishingLook(m_p.finishingProfile);

    // Build the stage chain. Keys are chained so a key identifies the complete upstream state.
    std::uint64_t chain = 0x43484D41ULL;
    auto add = [&](PipelineStage::Kind kind, bool hasMix, bool usesBase, const Hasher& core, const Hasher& mix) {
        PipelineStage s;
        s.kind = kind; s.hasMix = hasMix; s.usesBase = usesBase;
        Hasher c; c.bytes(&chain, sizeof(chain)); c.i((int)kind); c.bytes(&core.h, sizeof(core.h));
        s.coreKey = c.h;
        Hasher o; o.bytes(&s.coreKey, sizeof(s.coreKey)); o.bytes(&mix.h, sizeof(mix.h));
        s.outKey = o.h;
        chain = s.outKey;
        m_stages.push_back(s);
    };
    Hasher none;
    if (m_p.DoConversion()) {
        Hasher c; c.i(m_p.cameraProfile); c.i(m_p.outputGamma);
        add(PipelineStage::CONV, false, false, c, none);
    }
    if (m_p.DoBasic()) {
        const BasicAdjustParams& b = m_p.basic;
        Hasher c; c.f(b.exposure); c.f(b.temperature); c.f(b.tint); c.f(b.saturation); c.f(b.contrast); c.f(b.highlights);
        c.f(b.shadows); c.f(b.midtones); c.f(b.fade); c.f(b.colourRichness); c.f(b.bleachBypass); c.f(b.intensity);
        add(PipelineStage::BASIC, false, false, c, none);
    }
    if (m_p.DoBW()) {
        Hasher c; c.f(m_p.blackPoint); c.f(m_p.whitePoint); c.i(m_p.colorMode); c.f(m_p.bwIntensity);
        add(PipelineStage::BW, false, false, c, none);
    }
    if (m_p.DoMovie()) {
        Hasher c; c.i(m_p.movieReference);
        Hasher m; m.f(m_p.movieIntensity); m.f(m_p.movieWarmth); m.f(m_p.movieSkinProtect); m.f(m_p.movieHighlightRoll);
        m.f(m_p.movieShadowLift);
        add(PipelineStage::MOVIE, true, m_p.movieSkinProtect > 1e-4f, c, m);
    }
    if (m_p.DoCreative()) {
        Hasher c; c.i(m_p.creativeLook);
        Hasher m; m.f(m_p.creativeIntensity);
        add(PipelineStage::CREATIVE, true, false, c, m);
    }
    if (m_p.DoCustom()) {
        Hasher c; c.s(m_p.customLutPath); const void* ptr = m_p.customLut.get(); c.bytes(&ptr, sizeof(ptr));
        Hasher m; m.f(m_p.customIntensity);
        add(PipelineStage::CUSTOM, true, false, c, m);
    }
    if (m_p.DoFinishing()) {
        Hasher c; c.i(m_p.finishingProfile);
        Hasher m; m.f(m_p.finishingIntensity);
        add(PipelineStage::FINISH, true, false, c, m);
    }
    if (m_p.DoSplit()) {
        Hasher c; c.f(m_p.splitHighHue); c.f(m_p.splitHighSat); c.f(m_p.splitMidHue); c.f(m_p.splitMidSat); c.f(m_p.splitShadowHue);
        c.f(m_p.splitShadowSat); c.f(m_p.splitBalance); c.f(m_p.splitIntensity); c.f(m_p.filmDensity);
        add(PipelineStage::SPLIT, false, false, c, none);
    }
    if (m_p.DoSkin()) {
        Hasher c; c.f(m_p.skinProtection); c.f(m_p.skinHueShift); c.f(m_p.skinSmoothness); c.f(m_p.skinIntensity);
        add(PipelineStage::SKIN, false, true, c, none);
    }
    if (m_p.DoPunch()) {
        Hasher c; c.f(m_p.redBoost); c.f(m_p.greenBoost); c.f(m_p.blueBoost); c.f(m_p.cyanBoost); c.f(m_p.magentaBoost);
        c.f(m_p.yellowBoost); c.f(m_p.punchIntensity);
        add(PipelineStage::PUNCH, false, false, c, none);
    }
}

static inline RGBColor Blend(const RGBColor& a, const RGBColor& b, float t) {
    return RGBColor(clampf(a.r + (b.r - a.r) * t), clampf(a.g + (b.g - a.g) * t), clampf(a.b + (b.b - a.b) * t), a.a);
}

// The expensive part of a stage. 'base' is the pixel after camera conversion.
RGBColor ColorPipeline::Core(const PipelineStage& s, const RGBColor& pixel, const RGBColor& base) const {
    switch (s.kind) {
        case PipelineStage::CONV:     return ConvertCameraLogToRec709(pixel, m_p.cameraProfile, m_p.outputGamma);
        case PipelineStage::BASIC:    return ApplyBasicAdjustments(pixel, m_p.basic);
        case PipelineStage::BW:       return ApplyBlackWhitePoint(pixel, m_p.blackPoint, m_p.whitePoint, m_p.colorMode, m_p.bwIntensity);
        case PipelineStage::MOVIE:    return ApplyLook(pixel, m_movie);
        case PipelineStage::CREATIVE: return ApplyLook(pixel, m_creative);
        case PipelineStage::CUSTOM:   return m_p.customLut->Sample(pixel.r, pixel.g, pixel.b);
        case PipelineStage::FINISH:   return ApplyLook(pixel, m_finishing);
        case PipelineStage::SPLIT:
            return ApplySplitToning(pixel, m_p.splitHighHue, m_p.splitHighSat, m_p.splitShadowHue, m_p.splitShadowSat,
                                    m_p.splitBalance, m_p.splitIntensity, m_p.splitMidHue, m_p.splitMidSat, m_p.filmDensity);
        case PipelineStage::SKIN:     // uses the normalised base as the reference
            return ApplySkinTones(base, pixel, m_p.skinProtection, m_p.skinHueShift, m_p.skinSmoothness, m_p.skinIntensity);
        case PipelineStage::PUNCH:
            return ApplyColorPunch(pixel, m_p.redBoost, m_p.greenBoost, m_p.blueBoost, m_p.cyanBoost, m_p.magentaBoost,
                                   m_p.yellowBoost, m_p.punchIntensity);
    }
    return pixel;
}

// The cheap part of a stage: combine the stage input with its core result.
RGBColor ColorPipeline::Mix(const PipelineStage& s, const RGBColor& pixel, const RGBColor& core, const RGBColor& base) const {
    switch (s.kind) {
        case PipelineStage::MOVIE: {
            RGBColor mov = core;
            if (std::fabs(m_p.movieWarmth) > 1e-4f) {
                float w = m_p.movieWarmth * 0.0015f;
                mov.r = clampf(mov.r + w);
                mov.b = clampf(mov.b - w);
            }
            if (std::fabs(m_p.movieShadowLift) > 1e-4f) {
                float sl = m_p.movieShadowLift * 0.001f;
                mov.r = clampf(mov.r + sl);
                mov.g = clampf(mov.g + sl);
                mov.b = clampf(mov.b + sl);
            }
            if (m_p.movieHighlightRoll > 1e-4f) {
                float rollK = (m_p.movieHighlightRoll / 100.0f) * 0.25f;
                float ks = 1.0f - rollK;
                auto rollFn = [&](float x) {
                    if (x <= ks) return x;
                    float c = ks + (1.0f - ks) * (1.0f - std::exp(-(x - ks) / (1.0f - ks)));
                    return lerpf(x, c, 0.7f);
                };
                mov.r = rollFn(mov.r); mov.g = rollFn(mov.g); mov.b = rollFn(mov.b);
            }
            RGBColor blended = Blend(pixel, mov, clampf(m_p.movieIntensity / 100.0f, 0.0f, 2.0f));
            if (m_p.movieSkinProtect > 1e-4f) {
                float sMask = SkinMask(base.r, base.g, base.b);
                float pFactor = (m_p.movieSkinProtect / 100.0f) * sMask * 0.75f;
                blended = Blend(blended, pixel, pFactor);
            }
            return blended;
        }
        case PipelineStage::CREATIVE: // intensity up to 200% extrapolates
            return Blend(pixel, core, clampf(m_p.creativeIntensity / 100.0f, 0.0f, 2.0f));
        case PipelineStage::CUSTOM:
            return Blend(pixel, core, clampf(m_p.customIntensity / 100.0f));
        case PipelineStage::FINISH:
            return Blend(pixel, core, clampf(m_p.finishingIntensity / 100.0f));
        default:
            return core;
    }
}

RGBColor ColorPipeline::Evaluate(const RGBColor& in) const {
    RGBColor pixel(clampf(in.r), clampf(in.g), clampf(in.b), in.a);
    RGBColor base = pixel;
    for (const PipelineStage& s : m_stages) {
        RGBColor core = Core(s, pixel, base);
        pixel = s.hasMix ? Mix(s, pixel, core, base) : core;
        if (s.kind == PipelineStage::CONV) base = pixel;
    }
    pixel.a = in.a;
    return pixel;
}

// ---------------------------------------------------------------------
// Bake cache
// ---------------------------------------------------------------------
namespace {
const size_t kMaxTables = 10; // intermediate stage tables (4.4 MB each at 65^3)
const size_t kMaxLuts = 20;   // finished LUTs shared by all instances
inline std::uint64_t SizedKey(std::uint64_t key, int size) {
    Hasher h; h.bytes(&key, sizeof(key)); h.i(size);
    return h.h;
}
}

BakeCache& BakeCache::Instance() {
    static BakeCache* inst = new BakeCache(); // intentionally leaked: render threads may outlive static destruction
    return *inst;
}

std::shared_ptr<const BakeCache::Table> BakeCache::GetTable(std::uint64_t key) {
    std::lock_guard<std::mutex> lock(m_mutex);
    for (size_t i = 0; i < m_tables.size(); ++i) {
        if (m_tables[i].key == key) {
            TableEntry e = m_tables[i];
            m_tables.erase(m_tables.begin() + (std::ptrdiff_t)i);
            m_tables.push_back(e);
            return e.table;
        }
    }
    return nullptr;
}

void BakeCache::PutTable(std::uint64_t key, std::shared_ptr<const Table> t) {
    std::lock_guard<std::mutex> lock(m_mutex);
    for (auto& e : m_tables) if (e.key == key) return;
    if (m_tables.size() >= kMaxTables) m_tables.erase(m_tables.begin());
    m_tables.push_back({key, std::move(t)});
}

void BakeCache::Clear() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_tables.clear();
    m_luts.clear();
}

std::shared_ptr<Lut3D> BakeCache::GetOrBake(const ColorPipelineParams& p, int size, const Lut3D::Parallel* parallel) {
    if (p.IsIdentity()) return nullptr;
    const std::uint64_t key = SizedKey(p.Hash(), size);
    auto find = [&]() -> std::shared_ptr<Lut3D> {
        std::lock_guard<std::mutex> lock(m_mutex);
        for (size_t i = 0; i < m_luts.size(); ++i) {
            if (m_luts[i].key == key) {
                LutEntry e = m_luts[i];
                m_luts.erase(m_luts.begin() + (std::ptrdiff_t)i);
                m_luts.push_back(e);
                return e.lut;
            }
        }
        return nullptr;
    };
    if (auto lut = find()) return lut;
    // Several frames are often rendered at once: bake once, let the others wait and reuse it.
    std::lock_guard<std::mutex> bake(m_bakeMutex);
    if (auto lut = find()) return lut;
    auto lut = BakePipelineLut(p, size, parallel, this);
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_luts.size() >= kMaxLuts) m_luts.erase(m_luts.begin());
        m_luts.push_back({key, lut});
    }
    return lut;
}

std::shared_ptr<Lut3D> BakePipelineLut(const ColorPipelineParams& p, int size, const Lut3D::Parallel* parallel, BakeCache* cache) {
    if (size < 2) size = 33;
    ColorPipeline pipe(p);
    const std::vector<PipelineStage>& S = pipe.Stages();
    const int m = (int)S.size();
    const size_t total = (size_t)size * size * size;
    using Table = BakeCache::Table;

    std::vector<std::uint64_t> outKeys(m), coreKeys(m);
    for (int k = 0; k < m; ++k) { outKeys[k] = SizedKey(S[k].outKey, size); coreKeys[k] = SizedKey(S[k].coreKey, size); }
    const bool convFirst = m > 0 && S[0].kind == PipelineStage::CONV;

    // ---- Where can we resume from? ------------------------------------------
    int start = 0;                 // first stage to run
    bool mixOnly = false;          // stage 'start' only needs its mix (core table is cached)
    std::shared_ptr<const Table> prevT, coreT, baseT;
    if (cache) {
        for (int k = m - 1; k >= 0; --k) {
            if (auto t = cache->GetTable(outKeys[k])) { start = k + 1; prevT = t; break; }
            if (S[k].hasMix) {
                auto c = cache->GetTable(coreKeys[k]);
                if (!c) continue;
                std::shared_ptr<const Table> in;
                if (k > 0 && !(in = cache->GetTable(outKeys[k - 1]))) continue;
                start = k; mixOnly = true; prevT = in; coreT = c;
                break;
            }
        }
        // Downstream stages that read the camera-converted base need its table
        bool needBase = false;
        for (int k = start; k < m; ++k) needBase = needBase || S[k].usesBase;
        if (convFirst && start >= 1 && needBase) {
            baseT = (start == 1 && !mixOnly) ? prevT : cache->GetTable(outKeys[0]);
            if (!baseT) { start = 0; mixOnly = false; prevT.reset(); coreT.reset(); }
        }
    }

    // ---- Which intermediate tables are worth keeping for the next bake? -----
    // 'd' is the first stage that differs from the previous bake, i.e. the control being dragged.
    std::shared_ptr<Table> ckBase, ckIn, ckCore;
    int d = m;
    if (cache) {
        for (int k = 0; k < m; ++k) {
            if (k >= (int)cache->lastOutKeys.size() || cache->lastOutKeys[k] != outKeys[k]) { d = k; break; }
        }
        if (convFirst && start == 0 && !mixOnly) ckBase = std::make_shared<Table>(total);
        if (d < m) {
            bool inComputed = d >= 1 && start <= d - 1;               // output of stage d-1 is produced in this pass
            if (inComputed && !(convFirst && d == 1)) ckIn = std::make_shared<Table>(total);
            bool coreStable = d < (int)cache->lastCoreKeys.size() && cache->lastCoreKeys[d] == coreKeys[d];
            bool coreComputed = start <= d && !(mixOnly && start == d);
            if (S[d].hasMix && coreStable && coreComputed) ckCore = std::make_shared<Table>(total);
        }
    }

    Table out(total);
    const float inv = 1.0f / static_cast<float>(size - 1);
    const RGBColor* prevP = prevT ? prevT->data() : nullptr;
    const RGBColor* coreP = coreT ? coreT->data() : nullptr;
    const RGBColor* baseP = baseT ? baseT->data() : nullptr;
    RGBColor* ckBaseP = ckBase ? ckBase->data() : nullptr;
    RGBColor* ckInP = ckIn ? ckIn->data() : nullptr;
    RGBColor* ckCoreP = ckCore ? ckCore->data() : nullptr;

    // Blue slices are handed out dynamically so slow (efficiency) cores never hold the bake back
    std::atomic<int> nextSlice{0};
    auto work = [&](int, int) {
        for (;;) {
            int b = nextSlice.fetch_add(1);
            if (b >= size) break;
            size_t idx = (size_t)b * size * size;
            float fb = b * inv;
            for (int g = 0; g < size; ++g) {
                float fg = g * inv;
                for (int r = 0; r < size; ++r, ++idx) {
                    RGBColor lattice(clampf(r * inv), clampf(fg), clampf(fb));
                    RGBColor pixel = prevP ? prevP[idx] : lattice;
                    RGBColor base = baseP ? baseP[idx] : lattice;
                    for (int k = start; k < m; ++k) {
                        const PipelineStage& s = S[k];
                        if (k == d && ckInP) ckInP[idx] = pixel;
                        RGBColor core = (mixOnly && k == start) ? coreP[idx] : pipe.Core(s, pixel, base);
                        if (k == d && ckCoreP) ckCoreP[idx] = core;
                        pixel = s.hasMix ? pipe.Mix(s, pixel, core, base) : core;
                        if (k == 0 && convFirst) { base = pixel; if (ckBaseP) ckBaseP[idx] = pixel; }
                    }
                    pixel.a = 1.0f;
                    out[idx] = pixel;
                }
            }
        }
    };
    if (parallel && *parallel) (*parallel)(work); else work(0, 1);

    if (cache) {
        if (ckBase) cache->PutTable(outKeys[0], ckBase);
        if (ckIn) cache->PutTable(outKeys[d - 1], ckIn);
        if (ckCore) cache->PutTable(coreKeys[d], ckCore);
        cache->lastOutKeys = outKeys;
        cache->lastCoreKeys = coreKeys;
    }

    auto lut = std::make_shared<Lut3D>();
    lut->Adopt(size, std::move(out));
    return lut;
}

} // namespace Chroma
