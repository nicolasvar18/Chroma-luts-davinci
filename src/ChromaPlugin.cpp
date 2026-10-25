// =============================================================================
// Chroma Pro - OpenFX plugin for DaVinci Resolve
// Colour pipeline is baked into a 65^3 LUT per parameter state (real-time CPU
// playback), followed by spatial modules (vignette, film grain, halation blur).
// =============================================================================
#include "ChromaPlugin.h"
#include "GpuRender.h"
#include "Localization.h"
#include "NativeDialog.h"
#include "ofx/ofxGPURender.h"
#include <cstring>
#include <vector>
#include <string>
#include <algorithm>
#include <cmath>
#include <functional>
#include <thread>

static OfxHost *gHost = nullptr;
static OfxPropertySuiteV1 *gPropSuite = nullptr;
static OfxParameterSuiteV1 *gParamSuite = nullptr;
static OfxImageEffectSuiteV1 *gEffectSuite = nullptr;
static OfxMultiThreadSuiteV1 *gThreadSuite = nullptr;
static OfxMemorySuiteV1 *gMemorySuite = nullptr;

// ---------------------------------------------------------------------
// Parameter helpers
// ---------------------------------------------------------------------
static inline int FetchInt(OfxParamHandle h, OfxTime t, int def) {
    if (!h || !gParamSuite) return def;
    int v = def;
    return (gParamSuite->paramGetValueAtTime(h, t, &v) == kOfxStatOK) ? v : def;
}
static inline double FetchDouble(OfxParamHandle h, OfxTime t, double def) {
    if (!h || !gParamSuite) return def;
    double v = def;
    return (gParamSuite->paramGetValueAtTime(h, t, &v) == kOfxStatOK) ? v : def;
}
static inline bool FetchBool(OfxParamHandle h, OfxTime t, bool def) {
    if (!h || !gParamSuite) return def;
    int v = def ? 1 : 0;
    return (gParamSuite->paramGetValueAtTime(h, t, &v) == kOfxStatOK) ? (v != 0) : def;
}
static inline std::string FetchString(OfxParamHandle h, OfxTime t) {
    if (!h || !gParamSuite) return "";
    char *v = nullptr;
    if (gParamSuite->paramGetValueAtTime(h, t, &v) == kOfxStatOK && v) return std::string(v);
    return "";
}

// ---------------------------------------------------------------------
// Parallel execution through the host's multi-thread suite (std::thread fallback)
// ---------------------------------------------------------------------
namespace {
struct ParallelCtx {
    const std::function<void(int, int)> *fn;
};
void ParallelTrampoline(unsigned int threadIndex, unsigned int threadMax, void *customArg) {
    ParallelCtx *ctx = static_cast<ParallelCtx*>(customArg);
    (*ctx->fn)(static_cast<int>(threadIndex), static_cast<int>(threadMax));
}

unsigned int WorkerCount() {
    unsigned int n = 1;
    if (gThreadSuite && gThreadSuite->multiThreadNumCPUs) {
        gThreadSuite->multiThreadNumCPUs(&n);
    }
    if (n < 1) n = 1;
    unsigned int hw = std::thread::hardware_concurrency();
    if (hw > 0 && n > hw * 2) n = hw * 2;
    return std::min(n, 64u);
}

// Runs fn(task, taskCount) on our own std::threads (used for LUT baking, independent of the host suite)
void ParallelForStd(const std::function<void(int, int)> &fn) {
    unsigned int n = std::max(1u, std::thread::hardware_concurrency());
    n = std::min(n, 32u);
    if (n <= 1) { fn(0, 1); return; }
    std::vector<std::thread> pool;
    pool.reserve(n);
    for (unsigned int i = 0; i < n; ++i) pool.emplace_back([&fn, i, n]() { fn(static_cast<int>(i), static_cast<int>(n)); });
    for (auto &t : pool) t.join();
}

// Runs fn(task, taskCount) across the host's worker threads.
void ParallelFor(const std::function<void(int, int)> &fn, int maxTasks = 0) {
    unsigned int n = WorkerCount();
    if (maxTasks > 0 && (unsigned)maxTasks < n) n = (unsigned)maxTasks;
    if (n <= 1) { fn(0, 1); return; }

    if (gThreadSuite && gThreadSuite->multiThread) {
        ParallelCtx ctx{&fn};
        if (gThreadSuite->multiThread(ParallelTrampoline, n, &ctx) == kOfxStatOK) return;
    }
    // Fallback: std::thread
    std::vector<std::thread> pool;
    pool.reserve(n);
    for (unsigned int i = 0; i < n; ++i) {
        pool.emplace_back([&fn, i, n]() { fn(static_cast<int>(i), static_cast<int>(n)); });
    }
    for (auto &t : pool) t.join();
}
} // namespace

// ---------------------------------------------------------------------
// Parameter snapshot
// ---------------------------------------------------------------------
struct SpatialParams {
    bool doVig = false;
    float vigAmount = 0, vigSize = 1, vigFeather = 0.5f, vigRound = 1, vigCX = 0.5f, vigCY = 0.5f;

    bool doGrain = false;
    Chroma::GrainParams grain;

    bool doHalo = false;
    float haloThresh = 85, haloSpread = 5, haloSmooth = 50, haloInner = 50, haloInt = 0;
};

static void FetchAllParams(PluginInstance *inst, OfxTime time, Chroma::ColorPipelineParams &cp, SpatialParams &sp) {
    cp.cameraProfile = FetchInt(inst->pConvLut, time, 0);
    cp.outputGamma = FetchInt(inst->pConvOut, time, 0);
    cp.creativeLook = FetchInt(inst->pCreatLut, time, 0);
    cp.creativeIntensity = (float)FetchDouble(inst->pLutInt, time, 100.0);

    cp.basicEnable = FetchBool(inst->pBasicEnable, time, false);
    cp.basic.exposure = (float)FetchDouble(inst->pExp, time, 0.0);
    cp.basic.temperature = (float)FetchDouble(inst->pTemp, time, 0.0);
    cp.basic.tint = (float)FetchDouble(inst->pTint, time, 0.0);
    cp.basic.saturation = (float)FetchDouble(inst->pSat, time, 1.0);
    cp.basic.contrast = (float)FetchDouble(inst->pCont, time, 1.0);
    cp.basic.highlights = (float)FetchDouble(inst->pHigh, time, 0.0);
    cp.basic.fade = (float)FetchDouble(inst->pFade, time, 0.0);
    cp.basic.colourRichness = (float)FetchDouble(inst->pRich, time, 0.0);
    cp.basic.bleachBypass = (float)FetchDouble(inst->pBleach, time, 0.0);
    cp.basic.intensity = (float)FetchDouble(inst->pBasicInt, time, 100.0);

    cp.bwEnable = FetchBool(inst->pBWEnable, time, false);
    cp.blackPoint = (float)FetchDouble(inst->pBP, time, 0.0);
    cp.whitePoint = (float)FetchDouble(inst->pWP, time, 0.0);
    cp.colorMode = FetchInt(inst->pColorMode, time, 0);
    cp.bwIntensity = (float)FetchDouble(inst->pBWInt, time, 100.0);

    cp.customLutPath = Chroma::TrimQuotesAndSpaces(FetchString(inst->pCustomFile, time));
    cp.customIntensity = (float)FetchDouble(inst->pCustomInt, time, 100.0);
    if (!cp.customLutPath.empty() && cp.customIntensity > 1e-3f) {
        cp.customLut = Chroma::LutManager::Instance().LoadCustomLut(cp.customLutPath);
    }

    cp.finishingEnable = FetchBool(inst->pFinEnable, time, false);
    cp.finishingProfile = FetchInt(inst->pFinProfile, time, 0);
    cp.finishingIntensity = (float)FetchDouble(inst->pFinInt, time, 100.0);

    cp.splitEnable = FetchBool(inst->pSplitEnable, time, false);
    cp.splitHighHue = (float)FetchDouble(inst->pSplitHighHue, time, 40.0);
    cp.splitHighSat = (float)FetchDouble(inst->pSplitHighSat, time, 0.0);
    cp.splitShadowHue = (float)FetchDouble(inst->pSplitShadowHue, time, 210.0);
    cp.splitShadowSat = (float)FetchDouble(inst->pSplitShadowSat, time, 0.0);
    cp.splitBalance = (float)FetchDouble(inst->pSplitBalance, time, 0.0);
    cp.splitIntensity = (float)FetchDouble(inst->pSplitInt, time, 100.0);

    cp.skinEnable = FetchBool(inst->pSkinEnable, time, false);
    cp.skinProtection = (float)FetchDouble(inst->pSkinProtect, time, 0.0);
    cp.skinHueShift = (float)FetchDouble(inst->pSkinHueShift, time, 0.0);
    cp.skinSmoothness = (float)FetchDouble(inst->pSkinSmooth, time, 0.0);
    cp.skinIntensity = (float)FetchDouble(inst->pSkinInt, time, 100.0);

    cp.punchEnable = FetchBool(inst->pPunchEnable, time, false);
    cp.redBoost = (float)FetchDouble(inst->pRedBoost, time, 0.0);
    cp.greenBoost = (float)FetchDouble(inst->pGreenBoost, time, 0.0);
    cp.blueBoost = (float)FetchDouble(inst->pBlueBoost, time, 0.0);
    cp.cyanBoost = (float)FetchDouble(inst->pCyanBoost, time, 0.0);
    cp.magentaBoost = (float)FetchDouble(inst->pMagBoost, time, 0.0);
    cp.yellowBoost = (float)FetchDouble(inst->pYelBoost, time, 0.0);
    cp.punchIntensity = (float)FetchDouble(inst->pPunchInt, time, 100.0);

    // Spatial
    bool vigEnable = FetchBool(inst->pVigEnable, time, false);
    sp.vigAmount = (float)FetchDouble(inst->pVigAmount, time, 0.0);
    sp.vigSize = (float)FetchDouble(inst->pVigSize, time, 1.0);
    sp.vigFeather = (float)FetchDouble(inst->pVigFeather, time, 0.5);
    sp.vigRound = (float)FetchDouble(inst->pVigRound, time, 1.0);
    sp.vigCX = (float)FetchDouble(inst->pVigCX, time, 0.5);
    sp.vigCY = (float)FetchDouble(inst->pVigCY, time, 0.5);
    sp.doVig = vigEnable && std::fabs(sp.vigAmount) > 1e-3f;

    bool grainEnable = FetchBool(inst->pGrainEnable, time, false);
    int grainPreset = FetchInt(inst->pGrainPreset, time, 0);
    sp.grain.size = (float)FetchDouble(inst->pGrainSize, time, 1.5);
    sp.grain.roughness = (float)FetchDouble(inst->pGrainRough, time, 50.0);
    sp.grain.shadows = (float)FetchDouble(inst->pGrainShad, time, 25.0);
    sp.grain.midtones = (float)FetchDouble(inst->pGrainMid, time, 80.0);
    sp.grain.highlights = (float)FetchDouble(inst->pGrainHigh, time, 30.0);
    sp.grain.intensity = (float)FetchDouble(inst->pGrainInt, time, 0.0);
    sp.grain.monochrome = (grainPreset == 6) || (grainPreset == 2) || (grainPreset == 4); // B&W, 35mm fine, 65mm: mono grain
    sp.doGrain = grainEnable && sp.grain.intensity > 1e-3f;

    bool haloEnable = FetchBool(inst->pHaloEnable, time, false);
    sp.haloThresh = (float)FetchDouble(inst->pHaloThresh, time, 85.0);
    sp.haloSpread = (float)FetchDouble(inst->pHaloSpread, time, 5.0);
    sp.haloSmooth = (float)FetchDouble(inst->pHaloSmooth, time, 50.0);
    sp.haloInner = (float)FetchDouble(inst->pHaloInner, time, 50.0);
    sp.haloInt = (float)FetchDouble(inst->pHaloInt, time, 0.0);
    sp.doHalo = haloEnable && sp.haloInt > 1e-3f;
}

// ---------------------------------------------------------------------
// Baked LUT cache
// ---------------------------------------------------------------------
static std::shared_ptr<Chroma::Lut3D> GetBakedLut(PluginInstance *inst, const Chroma::ColorPipelineParams &cp) {
    if (cp.IsIdentity()) return nullptr;
    std::uint64_t key = cp.Hash();
    {
        std::lock_guard<std::mutex> lock(inst->cacheMutex);
        for (auto &e : inst->bakedCache) {
            if (e.key == key) return e.lut;
        }
    }
    // 65^3 keeps log footage conversions accurate; 33^3 would show banding in gradients.
    Chroma::Lut3D::Parallel par = [](const std::function<void(int, int)> &fn) { ParallelForStd(fn); };
    auto lut = Chroma::BakePipelineLut(cp, 65, &par);
    {
        std::lock_guard<std::mutex> lock(inst->cacheMutex);
        if (inst->bakedCache.size() >= 6) inst->bakedCache.erase(inst->bakedCache.begin());
        PluginInstance::BakedEntry e; e.key = key; e.lut = lut;
        inst->bakedCache.push_back(e);
    }
    return lut;
}

// ---------------------------------------------------------------------
// Image access
// ---------------------------------------------------------------------
struct ImageView {
    float *data = nullptr;
    OfxRectI bounds{0, 0, 0, 0};
    int rowBytes = 0;
    int channels = 4;

    inline float *Pixel(int x, int y) const {
        char *row = reinterpret_cast<char*>(data) + (std::int64_t)(y - bounds.y1) * rowBytes;
        return reinterpret_cast<float*>(row) + (std::int64_t)(x - bounds.x1) * channels;
    }
    inline bool Contains(int x, int y) const {
        return x >= bounds.x1 && x < bounds.x2 && y >= bounds.y1 && y < bounds.y2;
    }
};

static bool GetImageView(OfxPropertySetHandle img, ImageView &v) {
    void *data = nullptr;
    gPropSuite->propGetPointer(img, kOfxImagePropData, 0, &data);
    gPropSuite->propGetInt(img, kOfxImagePropRowBytes, 0, &v.rowBytes);
    gPropSuite->propGetIntN(img, kOfxImagePropBounds, 4, &v.bounds.x1);
    char *comp = nullptr;
    gPropSuite->propGetString(img, kOfxImageEffectPropComponents, 0, &comp);
    v.channels = (comp && std::strcmp(comp, kOfxImageComponentRGB) == 0) ? 3 : 4;
    char *depth = nullptr;
    gPropSuite->propGetString(img, kOfxImageEffectPropPixelDepth, 0, &depth);
    if (depth && std::strcmp(depth, kOfxBitDepthFloat) != 0) return false;
    v.data = static_cast<float*>(data);
    return v.data != nullptr;
}

// ---------------------------------------------------------------------
// Halation (highlight extraction + separable blur at reduced resolution)
// ---------------------------------------------------------------------
namespace {

struct Buffer3 {
    int w = 0, h = 0;
    std::vector<float> px; // w*h*3
    void Alloc(int W, int H) { w = W; h = H; px.assign((size_t)W * H * 3, 0.0f); }
    inline float *At(int x, int y) { return &px[((size_t)y * w + x) * 3]; }
    inline const float *At(int x, int y) const { return &px[((size_t)y * w + x) * 3]; }
};

// Box blur along rows with running sum (radius r), src -> dst
void BoxBlurH(const Buffer3 &src, Buffer3 &dst, int r) {
    ParallelFor([&](int task, int count) {
        int per = (src.h + count - 1) / count;
        int y0 = task * per, y1 = std::min(src.h, y0 + per);
        float inv = 1.0f / (2 * r + 1);
        for (int y = y0; y < y1; ++y) {
            for (int c = 0; c < 3; ++c) {
                float sum = 0.0f;
                for (int x = -r; x <= r; ++x) {
                    int xc = std::min(src.w - 1, std::max(0, x));
                    sum += src.At(xc, y)[c];
                }
                for (int x = 0; x < src.w; ++x) {
                    dst.At(x, y)[c] = sum * inv;
                    int xa = std::min(src.w - 1, std::max(0, x + r + 1));
                    int xr = std::min(src.w - 1, std::max(0, x - r));
                    sum += src.At(xa, y)[c] - src.At(xr, y)[c];
                }
            }
        }
    });
}

void BoxBlurV(const Buffer3 &src, Buffer3 &dst, int r) {
    ParallelFor([&](int task, int count) {
        int per = (src.w + count - 1) / count;
        int x0 = task * per, x1 = std::min(src.w, x0 + per);
        float inv = 1.0f / (2 * r + 1);
        for (int x = x0; x < x1; ++x) {
            for (int c = 0; c < 3; ++c) {
                float sum = 0.0f;
                for (int y = -r; y <= r; ++y) {
                    int yc = std::min(src.h - 1, std::max(0, y));
                    sum += src.At(x, yc)[c];
                }
                for (int y = 0; y < src.h; ++y) {
                    dst.At(x, y)[c] = sum * inv;
                    int ya = std::min(src.h - 1, std::max(0, y + r + 1));
                    int yr = std::min(src.h - 1, std::max(0, y - r));
                    sum += src.At(x, ya)[c] - src.At(x, yr)[c];
                }
            }
        }
    });
}

void ApplyHalationPass(const ImageView &dst, const OfxRectI &win, const SpatialParams &sp, float renderScale) {
    int W = win.x2 - win.x1, H = win.y2 - win.y1;
    if (W < 4 || H < 4) return;

    float thr = Chroma::clampf(sp.haloThresh / 100.0f, 0.3f, 0.99f);
    float soft = 0.02f + 0.30f * Chroma::clampf(sp.haloSmooth / 100.0f);
    float radiusPx = std::max(1.0f, sp.haloSpread * 0.004f * (float)H);
    (void)renderScale; // radius is relative to the frame height so it scales with proxies automatically

    int ds = std::max(1, std::min(8, (int)std::lround(radiusPx / 6.0f)));
    int w = std::max(2, (W + ds - 1) / ds), h = std::max(2, (H + ds - 1) / ds);
    int rLow = std::max(1, (int)std::lround(radiusPx / ds / 2.0f)); // two box passes ~ gaussian sigma ~ r

    // 1. Highlight extraction (downsampled)
    Buffer3 high, tmp;
    high.Alloc(w, h);
    tmp.Alloc(w, h);
    ParallelFor([&](int task, int count) {
        int per = (h + count - 1) / count;
        int y0 = task * per, y1 = std::min(h, y0 + per);
        for (int yy = y0; yy < y1; ++yy) {
            for (int xx = 0; xx < w; ++xx) {
                float acc[3] = {0, 0, 0};
                int n = 0;
                for (int sy = 0; sy < ds; ++sy) {
                    int y = win.y1 + yy * ds + sy;
                    if (y >= win.y2) break;
                    for (int sx = 0; sx < ds; ++sx) {
                        int x = win.x1 + xx * ds + sx;
                        if (x >= win.x2) break;
                        const float *p = dst.Pixel(x, y);
                        float luma = Chroma::Luma709(p[0], p[1], p[2]);
                        float m = Chroma::smoothstepf(thr - soft, thr + soft * 0.5f, luma);
                        acc[0] += p[0] * m; acc[1] += p[1] * m; acc[2] += p[2] * m;
                        ++n;
                    }
                }
                float inv = (n > 0) ? 1.0f / n : 0.0f;
                float *o = high.At(xx, yy);
                o[0] = acc[0] * inv; o[1] = acc[1] * inv; o[2] = acc[2] * inv;
            }
        }
    });

    // 2. Blur: two box passes in each direction (close to a gaussian)
    BoxBlurH(high, tmp, rLow);
    BoxBlurV(tmp, high, rLow);
    BoxBlurH(high, tmp, rLow);
    BoxBlurV(tmp, high, rLow);

    // 3. Composite: warm red-orange bleed, screen blended
    const float tint[3] = {1.0f, 0.30f, 0.08f};
    float amount = Chroma::clampf(sp.haloInt / 100.0f) * 0.7f;
    float inner = Chroma::clampf(sp.haloInner / 100.0f);

    ParallelFor([&](int task, int count) {
        int per = (H + count - 1) / count;
        int y0 = task * per, y1 = std::min(H, y0 + per);
        for (int yy = y0; yy < y1; ++yy) {
            int y = win.y1 + yy;
            float fy = ((float)yy + 0.5f) / ds - 0.5f;
            int iy0 = std::max(0, std::min(h - 1, (int)std::floor(fy)));
            int iy1 = std::min(h - 1, iy0 + 1);
            float ty = Chroma::clampf(fy - iy0);
            for (int xx = 0; xx < W; ++xx) {
                int x = win.x1 + xx;
                float fx = ((float)xx + 0.5f) / ds - 0.5f;
                int ix0 = std::max(0, std::min(w - 1, (int)std::floor(fx)));
                int ix1 = std::min(w - 1, ix0 + 1);
                float tx = Chroma::clampf(fx - ix0);
                const float *a = high.At(ix0, iy0), *b = high.At(ix1, iy0);
                const float *c = high.At(ix0, iy1), *d = high.At(ix1, iy1);
                float *p = dst.Pixel(x, y);
                float luma = Chroma::Luma709(p[0], p[1], p[2]);
                float localMask = Chroma::smoothstepf(thr - soft, thr + soft * 0.5f, luma);
                for (int ch = 0; ch < 3; ++ch) {
                    float top = a[ch] + (b[ch] - a[ch]) * tx;
                    float bot = c[ch] + (d[ch] - c[ch]) * tx;
                    float glow = top + (bot - top) * ty;
                    // inner glow: let part of the un-blurred highlight contribute inside bright areas
                    glow = glow * (1.0f - 0.5f * inner) + inner * 0.5f * std::max(glow, p[ch] * localMask);
                    float add = glow * amount * tint[ch];
                    p[ch] = Chroma::clampf(1.0f - (1.0f - p[ch]) * (1.0f - Chroma::clampf(add)));
                }
            }
        }
    });
}

} // namespace

// ---------------------------------------------------------------------
// Describe
// ---------------------------------------------------------------------
static OfxStatus ActionDescribe(OfxImageEffectHandle effect) {
    OfxPropertySetHandle props;
    gEffectSuite->getPropertySet(effect, &props);

    gPropSuite->propSetString(props, kOfxPropLabel, 0, "Chroma Pro");
    gPropSuite->propSetString(props, kOfxPropShortLabel, 0, "Chroma Pro");
    gPropSuite->propSetString(props, kOfxPropLongLabel, 0, "Chroma Pro Suite");
    gPropSuite->propSetString(props, kOfxPropPluginDescription, 0, Chroma::T(
        "Camera log to Rec.709 conversion (Apple Log, Sony, Canon, ARRI, RED, BMD, Fuji, DJI, Nikon, Panasonic), "
        "65 creative looks, 13 finishing profiles, skin tones, split toning, colour punch, vignette, film grain and halation."));
    gPropSuite->propSetString(props, kOfxImageEffectPluginPropGrouping, 0, "Color");

    gPropSuite->propSetString(props, kOfxImageEffectPropSupportedContexts, 0, kOfxImageEffectContextFilter);
    gPropSuite->propSetString(props, kOfxImageEffectPropSupportedContexts, 1, kOfxImageEffectContextGeneral);
    gPropSuite->propSetString(props, kOfxImageEffectPropSupportedPixelDepths, 0, kOfxBitDepthFloat);

    gPropSuite->propSetInt(props, kOfxImageEffectPluginPropSingleInstance, 0, 0);
    gPropSuite->propSetInt(props, kOfxImageEffectPluginPropHostFrameThreading, 0, 0);
    gPropSuite->propSetString(props, kOfxImageEffectPluginRenderThreadSafety, 0, kOfxImageEffectRenderFullySafe);
    gPropSuite->propSetInt(props, kOfxImageEffectPropSupportsMultiResolution, 0, 0);
    gPropSuite->propSetInt(props, kOfxImageEffectPropSupportsTiles, 0, 0);          // halation needs the whole frame
    gPropSuite->propSetInt(props, kOfxImageEffectPropTemporalClipAccess, 0, 0);
    gPropSuite->propSetInt(props, kOfxImageEffectPluginPropFieldRenderTwiceAlways, 0, 0);
    gPropSuite->propSetInt(props, kOfxImageEffectPropSupportsMultipleClipDepths, 0, 0);
    gPropSuite->propSetInt(props, kOfxImageEffectPropSupportsMultipleClipPARs, 0, 0);

    // GPU rendering: Metal on macOS, OpenCL buffers elsewhere (only when the runtime is present)
#if defined(__APPLE__)
    gPropSuite->propSetString(props, kOfxImageEffectPropMetalRenderSupported, 0, "true");
#else
    if (Chroma::OpenCLAvailable()) {
        gPropSuite->propSetString(props, kOfxImageEffectPropOpenCLRenderSupported, 0, "true");
    }
#endif
    return kOfxStatOK;
}

// ---------------------------------------------------------------------
// Describe in context: clips & parameters
// ---------------------------------------------------------------------
namespace {
OfxParamSetHandle gDescParamSet = nullptr;

OfxPropertySetHandle DefineParam(const char *type, const char *name, const char *label, const char *group, const char *hint = nullptr) {
    OfxPropertySetHandle p = nullptr;
    gParamSuite->paramDefine(gDescParamSet, type, name, &p);
    if (!p) return nullptr;
    gPropSuite->propSetString(p, kOfxPropLabel, 0, Chroma::T(label));
    gPropSuite->propSetString(p, kOfxParamPropScriptName, 0, name);
    if (group) gPropSuite->propSetString(p, kOfxParamPropParent, 0, group);
    if (hint) gPropSuite->propSetString(p, kOfxParamPropHint, 0, Chroma::T(hint));
    return p;
}

void DefineGroup(const char *name, const char *label, bool open) {
    OfxPropertySetHandle p = DefineParam(kOfxParamTypeGroup, name, label, nullptr);
    if (p) gPropSuite->propSetInt(p, kOfxParamPropGroupOpen, 0, open ? 1 : 0);
}

void DefineBool(const char *name, const char *label, const char *group, bool def, const char *hint = nullptr) {
    OfxPropertySetHandle p = DefineParam(kOfxParamTypeBoolean, name, label, group, hint);
    if (p) gPropSuite->propSetInt(p, kOfxParamPropDefault, 0, def ? 1 : 0);
}

void DefineSlider(const char *name, const char *label, const char *group, double def, double minV, double maxV, const char *hint = nullptr) {
    OfxPropertySetHandle p = DefineParam(kOfxParamTypeDouble, name, label, group, hint);
    if (!p) return;
    gPropSuite->propSetString(p, kOfxParamPropDoubleType, 0, kOfxParamDoubleTypePlain);
    gPropSuite->propSetDouble(p, kOfxParamPropDefault, 0, def);
    gPropSuite->propSetDouble(p, kOfxParamPropMin, 0, minV);
    gPropSuite->propSetDouble(p, kOfxParamPropMax, 0, maxV);
    gPropSuite->propSetDouble(p, kOfxParamPropDisplayMin, 0, minV);
    gPropSuite->propSetDouble(p, kOfxParamPropDisplayMax, 0, maxV);
    double range = maxV - minV;
    gPropSuite->propSetDouble(p, kOfxParamPropIncrement, 0, (range <= 10.0) ? 0.01 : (range <= 100.0 ? 0.1 : 1.0));
    gPropSuite->propSetInt(p, kOfxParamPropDigits, 0, (range <= 10.0) ? 2 : 1);
}

OfxPropertySetHandle DefineChoice(const char *name, const char *label, const char *group, const char *const *options, int count, int def = 0, const char *hint = nullptr) {
    OfxPropertySetHandle p = DefineParam(kOfxParamTypeChoice, name, label, group, hint);
    if (!p) return nullptr;
    for (int i = 0; i < count; ++i) gPropSuite->propSetString(p, kOfxParamPropChoiceOption, i, Chroma::T(options[i]));
    gPropSuite->propSetInt(p, kOfxParamPropDefault, 0, def);
    gPropSuite->propSetInt(p, kOfxParamPropAnimates, 0, 0);
    return p;
}

void DefineButton(const char *name, const char *label, const char *group, const char *hint = nullptr) {
    DefineParam(kOfxParamTypePushButton, name, label, group, hint);
}
} // namespace

static OfxStatus ActionDescribeInContext(OfxImageEffectHandle effect, OfxPropertySetHandle /*inArgs*/) {
    OfxPropertySetHandle clipProps = nullptr;
    gEffectSuite->clipDefine(effect, kOfxImageEffectSimpleSourceClipName, &clipProps);
    gPropSuite->propSetString(clipProps, kOfxImageEffectPropSupportedComponents, 0, kOfxImageComponentRGBA);
    gPropSuite->propSetString(clipProps, kOfxImageEffectPropSupportedComponents, 1, kOfxImageComponentRGB);
    gPropSuite->propSetInt(clipProps, kOfxImageClipPropOptional, 0, 0);
    gPropSuite->propSetInt(clipProps, kOfxImageEffectPropTemporalClipAccess, 0, 0);
    gPropSuite->propSetInt(clipProps, kOfxImageClipPropIsMask, 0, 0);

    gEffectSuite->clipDefine(effect, kOfxImageEffectOutputClipName, &clipProps);
    gPropSuite->propSetString(clipProps, kOfxImageEffectPropSupportedComponents, 0, kOfxImageComponentRGBA);
    gPropSuite->propSetString(clipProps, kOfxImageEffectPropSupportedComponents, 1, kOfxImageComponentRGB);

    gEffectSuite->getParamSet(effect, &gDescParamSet);
    if (!gDescParamSet) return kOfxStatFailed;

    // ----- LUTs ------------------------------------------------------
    DefineGroup(kParamGroupLuts, "LUTs", true);
    {
        const char *cams[Chroma::CAM_COUNT];
        for (int i = 0; i < Chroma::CAM_COUNT; ++i) cams[i] = Chroma::CameraProfileName(i);
        DefineChoice(kParamConversionLut, "Conversion LUT", kParamGroupLuts, cams, Chroma::CAM_COUNT, 0,
                     "Camera log profile of the source clip. Converts it to display referred Rec.709 before any other module.");
        const char *outs[] = {"Rec.709 Gamma 2.4 (BT.1886)", "Rec.709 Gamma 2.2", "Rec.709 Scene (BT.709 OETF)", "sRGB"};
        DefineChoice(kParamConversionOutput, "Conversion output", kParamGroupLuts, outs, 4, 0,
                     "Output encoding of the camera conversion. Gamma 2.4 matches a Rec.709 timeline in DaVinci Resolve.");
        const auto &names = Chroma::CreativeLookNames();
        std::vector<const char*> cn;
        for (const auto &s : names) cn.push_back(s.c_str());
        DefineChoice(kParamCreativeLut, "Creative LUT", kParamGroupLuts, cn.data(), (int)cn.size(), 0,
                     "65 creative looks: Commercial, Ethereal Green, Cinema Warm, Cinema Blue, Terra Tones, Signature Creative.");
        DefineButton(kParamPrevLut, "Prev LUT", kParamGroupLuts);
        DefineButton(kParamNextLut, "Next LUT", kParamGroupLuts);
        DefineSlider(kParamLutIntensity, "Intensity", kParamGroupLuts, 100.0, 0.0, 200.0, "Creative look strength. Above 100% extrapolates the look.");
    }

    // ----- Basic Adjustments ----------------------------------------
    DefineGroup(kParamGroupBasic, "Basic Adjustments", false);
    DefineBool(kParamBasicEnable, "Enable", kParamGroupBasic, false);
    DefineSlider(kParamExposure, "Exposure", kParamGroupBasic, 0.0, -5.0, 5.0, "Exposure in stops (applied in linear light).");
    DefineSlider(kParamTemperature, "Temperature", kParamGroupBasic, 0.0, -100.0, 100.0, "Warm (+) / cool (-) white balance.");
    DefineSlider(kParamTint, "Tint", kParamGroupBasic, 0.0, -100.0, 100.0, "Green (+) / magenta (-) tint.");
    DefineSlider(kParamSaturation, "Saturation", kParamGroupBasic, 1.0, 0.0, 2.0);
    DefineSlider(kParamContrast, "Contrast", kParamGroupBasic, 1.0, 0.0, 2.0, "Pivoted S-curve contrast.");
    DefineSlider(kParamHighlights, "Highlights", kParamGroupBasic, 0.0, -100.0, 100.0, "Recover (-) or boost (+) highlights.");
    DefineSlider(kParamFade, "Fade", kParamGroupBasic, 0.0, 0.0, 100.0, "Matte / lifted blacks.");
    DefineSlider(kParamColourRichness, "Colour Richness", kParamGroupBasic, 0.0, 0.0, 100.0, "Vibrance: boosts muted colours more than saturated ones.");
    DefineSlider(kParamBleachBypass, "Bleach Bypass", kParamGroupBasic, 0.0, 0.0, 100.0, "Silver retention look: high contrast, low saturation.");
    DefineSlider(kParamBasicIntensity, "Intensity", kParamGroupBasic, 100.0, 0.0, 100.0);
    DefineButton(kParamResetBasic, "Reset Basic Adjustments", kParamGroupBasic);

    // ----- Black & White Point --------------------------------------
    DefineGroup(kParamGroupBW, "Black & White Point", false);
    DefineBool(kParamBWEnable, "Enable", kParamGroupBW, false);
    {
        const char *opts[] = {"Custom", "Deep Film Blacks", "Soft Shadows", "Super Clean Whites"};
        DefineChoice(kParamBWPreset, "Preset", kParamGroupBW, opts, 4, 0, "Presets set the Black / White Point sliders.");
    }
    DefineSlider(kParamBlackPoint, "Black Point", kParamGroupBW, 0.0, -50.0, 50.0, "Positive crushes blacks, negative lifts them.");
    DefineSlider(kParamWhitePoint, "White Point", kParamGroupBW, 0.0, -50.0, 50.0, "Positive compresses whites, negative stretches them.");
    {
        const char *opts[] = {"Normal", "Luma Only", "Hue Preserved"};
        DefineChoice(kParamColorMode, "Color Mode", kParamGroupBW, opts, 3, 0);
    }
    DefineSlider(kParamBWIntensity, "Intensity", kParamGroupBW, 100.0, 0.0, 200.0);
    DefineButton(kParamResetBW, "Reset Black White Point", kParamGroupBW);

    // ----- Custom LUT ------------------------------------------------
    DefineGroup(kParamGroupCustom, "Custom LUT", false);
    {
        OfxPropertySetHandle p = DefineParam(kOfxParamTypeString, kParamCustomLutFolder, "LUT Folder", kParamGroupCustom,
                                             "Folder with your own .cube files. Pick it once, then use LUT Number or Prev/Next to browse.");
        if (p) {
            gPropSuite->propSetString(p, kOfxParamPropStringMode, 0, kOfxParamStringIsDirectoryPath);
            gPropSuite->propSetString(p, kOfxParamPropDefault, 0, "");
            gPropSuite->propSetInt(p, kOfxParamPropAnimates, 0, 0);
        }
        OfxPropertySetHandle q = DefineParam(kOfxParamTypeInteger, kParamCustomLutIndex, "LUT Number", kParamGroupCustom,
                                             "Index of the .cube file inside LUT Folder (sorted by name). 0 = none.");
        if (q) {
            gPropSuite->propSetInt(q, kOfxParamPropDefault, 0, 0);
            gPropSuite->propSetInt(q, kOfxParamPropMin, 0, 0);
            gPropSuite->propSetInt(q, kOfxParamPropMax, 0, 9999);
            gPropSuite->propSetInt(q, kOfxParamPropDisplayMin, 0, 0);
            gPropSuite->propSetInt(q, kOfxParamPropDisplayMax, 0, 100);
            gPropSuite->propSetInt(q, kOfxParamPropAnimates, 0, 0);
        }
        OfxPropertySetHandle r = DefineParam(kOfxParamTypeString, kParamCustomLutFile, "LUT File", kParamGroupCustom,
                                             "Full path of the .cube (3D or 1D) in use. Filled in automatically from LUT Folder + LUT Number, or pick a file directly.");
        if (r) {
            gPropSuite->propSetString(r, kOfxParamPropStringMode, 0, kOfxParamStringIsFilePath);
            gPropSuite->propSetInt(r, kOfxParamPropStringFilePathExists, 0, 1);
            gPropSuite->propSetString(r, kOfxParamPropDefault, 0, "");
            gPropSuite->propSetInt(r, kOfxParamPropAnimates, 0, 0);
        }
    }
    DefineButton(kParamCustomLutBrowse, "Browse Folder...", kParamGroupCustom, "Opens a folder picker and loads the first .cube inside.");
    DefineButton(kParamCustomPrevLut, "Prev LUT", kParamGroupCustom, "Previous .cube file in LUT Folder.");
    DefineButton(kParamCustomNextLut, "Next LUT", kParamGroupCustom, "Next .cube file in LUT Folder.");
    DefineSlider(kParamCustomIntensity, "Intensity", kParamGroupCustom, 100.0, 0.0, 100.0);

    // ----- Finishing Tones ------------------------------------------
    DefineGroup(kParamGroupFinishing, "Finishing Tones", false);
    DefineBool(kParamFinishingEnable, "Enable", kParamGroupFinishing, false);
    {
        const auto &names = Chroma::FinishingProfileNames();
        std::vector<const char*> fn;
        for (const auto &s : names) fn.push_back(s.c_str());
        DefineChoice(kParamFinishingProfile, "Profile", kParamGroupFinishing, fn.data(), (int)fn.size(), 0);
    }
    DefineSlider(kParamFinishingIntensity, "Intensity", kParamGroupFinishing, 100.0, 0.0, 100.0);

    // ----- Split Tone -----------------------------------------------
    DefineGroup(kParamGroupSplit, "Split Tone", false);
    DefineBool(kParamSplitEnable, "Enable", kParamGroupSplit, false);
    DefineSlider(kParamSplitHighHue, "Highlight Hue", kParamGroupSplit, 40.0, 0.0, 360.0);
    DefineSlider(kParamSplitHighSat, "Highlight Saturation", kParamGroupSplit, 0.0, 0.0, 100.0);
    DefineSlider(kParamSplitShadowHue, "Shadow Hue", kParamGroupSplit, 210.0, 0.0, 360.0);
    DefineSlider(kParamSplitShadowSat, "Shadow Saturation", kParamGroupSplit, 0.0, 0.0, 100.0);
    DefineSlider(kParamSplitBalance, "Balance", kParamGroupSplit, 0.0, -100.0, 100.0, "Moves the pivot between shadows and highlights.");
    DefineSlider(kParamSplitIntensity, "Intensity", kParamGroupSplit, 100.0, 0.0, 100.0);

    // ----- Skin Tones -----------------------------------------------
    DefineGroup(kParamGroupSkin, "Skin Tones", false);
    DefineBool(kParamSkinEnable, "Enable", kParamGroupSkin, false);
    {
        const char *opts[] = {"Custom", "Natural Warmth", "Golden Glow", "Fair Skin", "Deep Tone", "Rose Tint"};
        DefineChoice(kParamSkinPreset, "Skin Preset", kParamGroupSkin, opts, 6, 0, "Presets set the sliders below.");
    }
    DefineSlider(kParamSkinProtection, "Skin Protection", kParamGroupSkin, 0.0, 0.0, 100.0, "Keeps skin close to the camera-converted image regardless of the look.");
    DefineSlider(kParamSkinHueShift, "Skin Hue Shift", kParamGroupSkin, 0.0, -50.0, 50.0, "Negative = rosier, positive = more golden.");
    DefineSlider(kParamSkinSmoothness, "Skin Smoothness", kParamGroupSkin, 0.0, 0.0, 100.0, "Evens out blotchy saturation and tonal contrast on skin.");
    DefineSlider(kParamSkinIntensity, "Intensity", kParamGroupSkin, 100.0, 0.0, 100.0);

    // ----- Colour Punch ---------------------------------------------
    DefineGroup(kParamGroupPunch, "Color Punch", false);
    DefineBool(kParamPunchEnable, "Enable", kParamGroupPunch, false);
    {
        const char *opts[] = {"Custom", "Vivid Punch", "Deep Reds", "Ocean Pop", "Foliage Boost", "Sunset Glow"};
        DefineChoice(kParamPunchPreset, "Preset", kParamGroupPunch, opts, 6, 0, "Presets set the six boost sliders.");
    }
    DefineSlider(kParamRedBoost, "Red Boost", kParamGroupPunch, 0.0, -100.0, 100.0);
    DefineSlider(kParamGreenBoost, "Green Boost", kParamGroupPunch, 0.0, -100.0, 100.0);
    DefineSlider(kParamBlueBoost, "Blue Boost", kParamGroupPunch, 0.0, -100.0, 100.0);
    DefineSlider(kParamCyanBoost, "Cyan Boost", kParamGroupPunch, 0.0, -100.0, 100.0);
    DefineSlider(kParamMagentaBoost, "Magenta Boost", kParamGroupPunch, 0.0, -100.0, 100.0);
    DefineSlider(kParamYellowBoost, "Yellow Boost", kParamGroupPunch, 0.0, -100.0, 100.0);
    DefineSlider(kParamPunchIntensity, "Intensity", kParamGroupPunch, 100.0, 0.0, 100.0);

    // ----- Advanced Vignette ----------------------------------------
    DefineGroup(kParamGroupVig, "Advanced Vignette", false);
    DefineBool(kParamVigEnable, "Enable", kParamGroupVig, false);
    DefineSlider(kParamVigAmount, "Amount", kParamGroupVig, 0.0, -100.0, 100.0, "Negative darkens the edges, positive brightens them.");
    DefineSlider(kParamVigSize, "Size", kParamGroupVig, 1.0, 0.0, 2.0);
    DefineSlider(kParamVigFeather, "Feather", kParamGroupVig, 0.5, 0.0, 1.0);
    DefineSlider(kParamVigRoundness, "Roundness", kParamGroupVig, 1.0, 0.1, 2.0);
    DefineSlider(kParamVigCenterX, "Center X", kParamGroupVig, 0.5, 0.0, 1.0);
    DefineSlider(kParamVigCenterY, "Center Y", kParamGroupVig, 0.5, 0.0, 1.0);

    // ----- Film Grain -----------------------------------------------
    DefineGroup(kParamGroupGrain, "Film Grain", false);
    DefineBool(kParamGrainEnable, "Enable", kParamGroupGrain, false);
    {
        const char *opts[] = {"8mm Vintage", "16mm Indie", "35mm Fine", "35mm Dirty", "65mm Ultra-Clean", "Documentary Raw", "B&W Film Grain", "Custom"};
        DefineChoice(kParamGrainPreset, "Preset", kParamGroupGrain, opts, 8, 7, "Presets set the grain sliders (including Intensity).");
    }
    DefineSlider(kParamGrainSize, "Size", kParamGroupGrain, 1.5, 1.0, 5.0, "Grain diameter in pixels (at 1080p).");
    DefineSlider(kParamGrainRoughness, "Roughness", kParamGroupGrain, 50.0, 0.0, 100.0, "Soft organic clumps (0) to sharp crystals (100).");
    DefineSlider(kParamGrainShadows, "Shadows", kParamGroupGrain, 25.0, 0.0, 100.0);
    DefineSlider(kParamGrainMidtones, "Midtones", kParamGroupGrain, 80.0, 0.0, 100.0);
    DefineSlider(kParamGrainHighlights, "Highlights", kParamGroupGrain, 30.0, 0.0, 100.0);
    DefineSlider(kParamGrainIntensity, "Intensity", kParamGroupGrain, 0.0, 0.0, 100.0);

    // ----- Halation -------------------------------------------------
    DefineGroup(kParamGroupHalo, "Halation", false);
    DefineBool(kParamHaloEnable, "Enable", kParamGroupHalo, false);
    {
        const char *opts[] = {"Subtle 35mm", "Classic Kodak 2383", "16mm Red Glow", "Dream Bleed", "Custom"};
        DefineChoice(kParamHaloPreset, "Preset", kParamGroupHalo, opts, 5, 4, "Presets set the halation sliders (including Intensity).");
    }
    DefineSlider(kParamHaloThreshold, "Threshold", kParamGroupHalo, 85.0, 50.0, 100.0, "Brightness above which highlights start to bleed.");
    DefineSlider(kParamHaloSpread, "Spread", kParamGroupHalo, 5.0, 1.0, 20.0, "Blur radius of the bleed (relative to frame height).");
    DefineSlider(kParamHaloSmoothness, "Smoothness", kParamGroupHalo, 50.0, 0.0, 100.0, "Softness of the highlight threshold.");
    DefineSlider(kParamHaloInnerGlow, "Inner Glow", kParamGroupHalo, 50.0, 0.0, 100.0, "How much the glow also fills the bright area itself.");
    DefineSlider(kParamHaloIntensity, "Intensity", kParamGroupHalo, 0.0, 0.0, 100.0);

    gDescParamSet = nullptr;
    return kOfxStatOK;
}

// ---------------------------------------------------------------------
// Instance lifecycle
// ---------------------------------------------------------------------
static PluginInstance *GetInstance(OfxImageEffectHandle effect) {
    OfxPropertySetHandle props = nullptr;
    gEffectSuite->getPropertySet(effect, &props);
    void *data = nullptr;
    gPropSuite->propGetPointer(props, kOfxPropInstanceData, 0, &data);
    return static_cast<PluginInstance*>(data);
}

static OfxStatus ActionCreateInstance(OfxImageEffectHandle effect) {
    PluginInstance *inst = new PluginInstance();
    inst->handle = effect;
    gEffectSuite->getParamSet(effect, &inst->paramSet);
    gEffectSuite->clipGetHandle(effect, kOfxImageEffectSimpleSourceClipName, &inst->srcClip, nullptr);
    gEffectSuite->clipGetHandle(effect, kOfxImageEffectOutputClipName, &inst->dstClip, nullptr);

    auto H = [&](const char *name, OfxParamHandle &out) { gParamSuite->paramGetHandle(inst->paramSet, name, &out, nullptr); };
    H(kParamConversionLut, inst->pConvLut); H(kParamConversionOutput, inst->pConvOut);
    H(kParamCreativeLut, inst->pCreatLut); H(kParamLutIntensity, inst->pLutInt);

    H(kParamBasicEnable, inst->pBasicEnable); H(kParamExposure, inst->pExp); H(kParamTemperature, inst->pTemp);
    H(kParamTint, inst->pTint); H(kParamSaturation, inst->pSat); H(kParamContrast, inst->pCont);
    H(kParamHighlights, inst->pHigh); H(kParamFade, inst->pFade); H(kParamColourRichness, inst->pRich);
    H(kParamBleachBypass, inst->pBleach); H(kParamBasicIntensity, inst->pBasicInt);

    H(kParamBWEnable, inst->pBWEnable); H(kParamBWPreset, inst->pBWPreset); H(kParamBlackPoint, inst->pBP);
    H(kParamWhitePoint, inst->pWP); H(kParamColorMode, inst->pColorMode); H(kParamBWIntensity, inst->pBWInt);

    H(kParamCustomLutFolder, inst->pCustomFolder); H(kParamCustomLutIndex, inst->pCustomIndex);
    H(kParamCustomLutFile, inst->pCustomFile); H(kParamCustomIntensity, inst->pCustomInt);

    H(kParamFinishingEnable, inst->pFinEnable); H(kParamFinishingProfile, inst->pFinProfile); H(kParamFinishingIntensity, inst->pFinInt);

    H(kParamSplitEnable, inst->pSplitEnable); H(kParamSplitHighHue, inst->pSplitHighHue); H(kParamSplitHighSat, inst->pSplitHighSat);
    H(kParamSplitShadowHue, inst->pSplitShadowHue); H(kParamSplitShadowSat, inst->pSplitShadowSat);
    H(kParamSplitBalance, inst->pSplitBalance); H(kParamSplitIntensity, inst->pSplitInt);

    H(kParamSkinEnable, inst->pSkinEnable); H(kParamSkinPreset, inst->pSkinPreset); H(kParamSkinProtection, inst->pSkinProtect);
    H(kParamSkinHueShift, inst->pSkinHueShift); H(kParamSkinSmoothness, inst->pSkinSmooth); H(kParamSkinIntensity, inst->pSkinInt);

    H(kParamPunchEnable, inst->pPunchEnable); H(kParamPunchPreset, inst->pPunchPreset); H(kParamRedBoost, inst->pRedBoost);
    H(kParamGreenBoost, inst->pGreenBoost); H(kParamBlueBoost, inst->pBlueBoost); H(kParamCyanBoost, inst->pCyanBoost);
    H(kParamMagentaBoost, inst->pMagBoost); H(kParamYellowBoost, inst->pYelBoost); H(kParamPunchIntensity, inst->pPunchInt);

    H(kParamVigEnable, inst->pVigEnable); H(kParamVigAmount, inst->pVigAmount); H(kParamVigSize, inst->pVigSize);
    H(kParamVigFeather, inst->pVigFeather); H(kParamVigRoundness, inst->pVigRound); H(kParamVigCenterX, inst->pVigCX);
    H(kParamVigCenterY, inst->pVigCY);

    H(kParamGrainEnable, inst->pGrainEnable); H(kParamGrainPreset, inst->pGrainPreset); H(kParamGrainSize, inst->pGrainSize);
    H(kParamGrainRoughness, inst->pGrainRough); H(kParamGrainShadows, inst->pGrainShad); H(kParamGrainMidtones, inst->pGrainMid);
    H(kParamGrainHighlights, inst->pGrainHigh); H(kParamGrainIntensity, inst->pGrainInt);

    H(kParamHaloEnable, inst->pHaloEnable); H(kParamHaloPreset, inst->pHaloPreset); H(kParamHaloThreshold, inst->pHaloThresh);
    H(kParamHaloSpread, inst->pHaloSpread); H(kParamHaloSmoothness, inst->pHaloSmooth); H(kParamHaloInnerGlow, inst->pHaloInner);
    H(kParamHaloIntensity, inst->pHaloInt);

    OfxPropertySetHandle props = nullptr;
    gEffectSuite->getPropertySet(effect, &props);
    gPropSuite->propSetPointer(props, kOfxPropInstanceData, 0, inst);
    return kOfxStatOK;
}

static OfxStatus ActionDestroyInstance(OfxImageEffectHandle effect) {
    PluginInstance *inst = GetInstance(effect);
    delete inst;
    OfxPropertySetHandle props = nullptr;
    gEffectSuite->getPropertySet(effect, &props);
    if (props) gPropSuite->propSetPointer(props, kOfxPropInstanceData, 0, nullptr);
    return kOfxStatOK;
}

// ---------------------------------------------------------------------
// Instance changed: buttons & presets
// ---------------------------------------------------------------------
static inline void SetD(OfxParamHandle h, double v) { if (h) gParamSuite->paramSetValue(h, v); }
static inline void SetI(OfxParamHandle h, int v) { if (h) gParamSuite->paramSetValue(h, v); }

// Folder used for custom LUT browsing: the LUT Folder param, else the folder of the current file,
// else the plugin's default LUT folder.
static std::string CustomLutFolder(PluginInstance *inst) {
    std::string folder = Chroma::TrimQuotesAndSpaces(FetchString(inst->pCustomFolder, 0.0));
    if (!folder.empty()) return folder;
    std::string file = Chroma::TrimQuotesAndSpaces(FetchString(inst->pCustomFile, 0.0));
    if (!file.empty()) {
        size_t cut = file.find_last_of("/\\");
        if (cut != std::string::npos) return file.substr(0, cut);
    }
    return Chroma::LutManager::Instance().GetDefaultLutDirectory();
}

static OfxStatus ActionInstanceChanged(OfxImageEffectHandle effect, OfxPropertySetHandle inArgs) {
    char *type = nullptr;
    gPropSuite->propGetString(inArgs, kOfxPropType, 0, &type);
    if (type && std::strcmp(type, kOfxTypeParameter) != 0) return kOfxStatReplyDefault;

    char *paramName = nullptr;
    gPropSuite->propGetString(inArgs, kOfxPropName, 0, &paramName);
    if (!paramName) return kOfxStatReplyDefault;

    char *reason = nullptr;
    gPropSuite->propGetString(inArgs, kOfxPropChangeReason, 0, &reason);
    bool userEdit = (!reason) || std::strcmp(reason, kOfxChangeUserEdited) == 0;

    PluginInstance *inst = GetInstance(effect);
    if (!inst) return kOfxStatReplyDefault;

    const int nLooks = Chroma::CreativeLookCount();

    // Touching a module's controls switches that module on (modules start disabled)
    if (userEdit) {
        struct ModuleMap { const char *const *params; int count; OfxParamHandle enable; };
        static const char *basicP[] = {kParamExposure, kParamTemperature, kParamTint, kParamSaturation, kParamContrast, kParamHighlights,
                                       kParamFade, kParamColourRichness, kParamBleachBypass, kParamBasicIntensity};
        static const char *bwP[] = {kParamBWPreset, kParamBlackPoint, kParamWhitePoint, kParamColorMode, kParamBWIntensity};
        static const char *finP[] = {kParamFinishingProfile, kParamFinishingIntensity};
        static const char *splitP[] = {kParamSplitHighHue, kParamSplitHighSat, kParamSplitShadowHue, kParamSplitShadowSat, kParamSplitBalance, kParamSplitIntensity};
        static const char *skinP[] = {kParamSkinPreset, kParamSkinProtection, kParamSkinHueShift, kParamSkinSmoothness, kParamSkinIntensity};
        static const char *punchP[] = {kParamPunchPreset, kParamRedBoost, kParamGreenBoost, kParamBlueBoost, kParamCyanBoost, kParamMagentaBoost, kParamYellowBoost, kParamPunchIntensity};
        static const char *vigP[] = {kParamVigAmount, kParamVigSize, kParamVigFeather, kParamVigRoundness, kParamVigCenterX, kParamVigCenterY};
        static const char *grainP[] = {kParamGrainPreset, kParamGrainSize, kParamGrainRoughness, kParamGrainShadows, kParamGrainMidtones, kParamGrainHighlights, kParamGrainIntensity};
        static const char *haloP[] = {kParamHaloPreset, kParamHaloThreshold, kParamHaloSpread, kParamHaloSmoothness, kParamHaloInnerGlow, kParamHaloIntensity};
        const ModuleMap modules[] = {
            {basicP, 10, inst->pBasicEnable}, {bwP, 5, inst->pBWEnable}, {finP, 2, inst->pFinEnable},
            {splitP, 6, inst->pSplitEnable}, {skinP, 5, inst->pSkinEnable}, {punchP, 8, inst->pPunchEnable},
            {vigP, 6, inst->pVigEnable}, {grainP, 7, inst->pGrainEnable}, {haloP, 6, inst->pHaloEnable},
        };
        for (const ModuleMap &m : modules) {
            for (int i = 0; i < m.count; ++i) {
                if (std::strcmp(paramName, m.params[i]) == 0 && m.enable) {
                    int on = 0;
                    gParamSuite->paramGetValue(m.enable, &on);
                    if (!on) SetI(m.enable, 1);
                }
            }
        }
    }

    if (std::strcmp(paramName, kParamCustomLutBrowse) == 0) {
        std::string start = CustomLutFolder(inst);
        std::string picked = Chroma::PickFolderDialog(start, Chroma::T("LUT Folder"));
        if (!picked.empty() && inst->pCustomFolder) {
            gParamSuite->paramSetValue(inst->pCustomFolder, picked.c_str());
            std::vector<std::string> files = Chroma::LutManager::Instance().ListCubeFiles(picked);
            if (!files.empty()) {
                SetI(inst->pCustomIndex, 1);
                if (inst->pCustomFile) gParamSuite->paramSetValue(inst->pCustomFile, files[0].c_str());
            }
        }
    } else if (std::strcmp(paramName, kParamPrevLut) == 0) {
        int cur = 0; gParamSuite->paramGetValue(inst->pCreatLut, &cur);
        SetI(inst->pCreatLut, (cur <= 0) ? nLooks : cur - 1);
    } else if (std::strcmp(paramName, kParamNextLut) == 0) {
        int cur = 0; gParamSuite->paramGetValue(inst->pCreatLut, &cur);
        SetI(inst->pCreatLut, (cur >= nLooks) ? 0 : cur + 1);
    } else if (std::strcmp(paramName, kParamResetBasic) == 0) {
        SetD(inst->pExp, 0.0); SetD(inst->pTemp, 0.0); SetD(inst->pTint, 0.0); SetD(inst->pSat, 1.0); SetD(inst->pCont, 1.0);
        SetD(inst->pHigh, 0.0); SetD(inst->pFade, 0.0); SetD(inst->pRich, 0.0); SetD(inst->pBleach, 0.0); SetD(inst->pBasicInt, 100.0);
    } else if (std::strcmp(paramName, kParamResetBW) == 0) {
        SetI(inst->pBWPreset, 0); SetD(inst->pBP, 0.0); SetD(inst->pWP, 0.0); SetI(inst->pColorMode, 0); SetD(inst->pBWInt, 100.0);
    } else if (std::strcmp(paramName, kParamCustomPrevLut) == 0 || std::strcmp(paramName, kParamCustomNextLut) == 0) {
        int dir = (std::strcmp(paramName, kParamCustomPrevLut) == 0) ? -1 : 1;
        std::string folder = CustomLutFolder(inst);
        std::vector<std::string> files = Chroma::LutManager::Instance().ListCubeFiles(folder);
        if (files.empty()) {
            // No folder yet: fall back to browsing next to the current file / default LUT folder
            std::string cur = FetchString(inst->pCustomFile, 0.0);
            std::string next = Chroma::LutManager::Instance().GetNextCustomLutPath(cur, dir);
            if (!next.empty() && next != cur && inst->pCustomFile) gParamSuite->paramSetValue(inst->pCustomFile, next.c_str());
        } else {
            int n = (int)files.size();
            int idx = FetchInt(inst->pCustomIndex, 0.0, 0);
            if (idx < 1 || idx > n) {
                std::string cur = Chroma::TrimQuotesAndSpaces(FetchString(inst->pCustomFile, 0.0));
                idx = 0;
                for (int i = 0; i < n; ++i) if (files[i] == cur) { idx = i + 1; break; }
            }
            int next = (idx <= 0) ? ((dir > 0) ? 1 : n) : ((idx - 1 + dir + n) % n) + 1;
            SetI(inst->pCustomIndex, next);
            if (inst->pCustomFile) gParamSuite->paramSetValue(inst->pCustomFile, files[next - 1].c_str());
        }
    } else if (userEdit && std::strcmp(paramName, kParamCustomLutFolder) == 0) {
        std::vector<std::string> files = Chroma::LutManager::Instance().ListCubeFiles(CustomLutFolder(inst));
        if (!files.empty()) {
            SetI(inst->pCustomIndex, 1);
            if (inst->pCustomFile) gParamSuite->paramSetValue(inst->pCustomFile, files[0].c_str());
        }
    } else if (userEdit && std::strcmp(paramName, kParamCustomLutIndex) == 0) {
        std::vector<std::string> files = Chroma::LutManager::Instance().ListCubeFiles(CustomLutFolder(inst));
        int idx = FetchInt(inst->pCustomIndex, 0.0, 0);
        if (files.empty()) {
            // nothing to index
        } else if (idx <= 0) {
            if (inst->pCustomFile) gParamSuite->paramSetValue(inst->pCustomFile, "");
        } else {
            int n = (int)files.size();
            if (idx > n) { idx = n; SetI(inst->pCustomIndex, idx); }
            if (inst->pCustomFile) gParamSuite->paramSetValue(inst->pCustomFile, files[idx - 1].c_str());
        }
    } else if (userEdit && std::strcmp(paramName, kParamBWPreset) == 0) {
        int preset = 0; gParamSuite->paramGetValue(inst->pBWPreset, &preset);
        switch (preset) {
            case 1: SetD(inst->pBP, 8.0);  SetD(inst->pWP, -2.0); break; // Deep Film Blacks
            case 2: SetD(inst->pBP, -4.0); SetD(inst->pWP, 0.0);  break; // Soft Shadows (lifted)
            case 3: SetD(inst->pBP, 0.0);  SetD(inst->pWP, -5.0); break; // Super Clean Whites (stretched)
            default: break;
        }
    } else if (userEdit && std::strcmp(paramName, kParamSkinPreset) == 0) {
        int preset = 0; gParamSuite->paramGetValue(inst->pSkinPreset, &preset);
        switch (preset) {
            case 1: SetD(inst->pSkinProtect, 50.0); SetD(inst->pSkinHueShift, 4.0);   SetD(inst->pSkinSmooth, 15.0); break; // Natural Warmth
            case 2: SetD(inst->pSkinProtect, 60.0); SetD(inst->pSkinHueShift, 12.0);  SetD(inst->pSkinSmooth, 25.0); break; // Golden Glow
            case 3: SetD(inst->pSkinProtect, 60.0); SetD(inst->pSkinHueShift, -6.0);  SetD(inst->pSkinSmooth, 30.0); break; // Fair Skin
            case 4: SetD(inst->pSkinProtect, 70.0); SetD(inst->pSkinHueShift, 6.0);   SetD(inst->pSkinSmooth, 20.0); break; // Deep Tone
            case 5: SetD(inst->pSkinProtect, 55.0); SetD(inst->pSkinHueShift, -14.0); SetD(inst->pSkinSmooth, 15.0); break; // Rose Tint
            default: break;
        }
    } else if (userEdit && std::strcmp(paramName, kParamPunchPreset) == 0) {
        int preset = 0; gParamSuite->paramGetValue(inst->pPunchPreset, &preset);
        auto set6 = [&](double r, double g, double b, double c, double m, double y) {
            SetD(inst->pRedBoost, r); SetD(inst->pGreenBoost, g); SetD(inst->pBlueBoost, b);
            SetD(inst->pCyanBoost, c); SetD(inst->pMagBoost, m); SetD(inst->pYelBoost, y);
        };
        switch (preset) {
            case 1: set6(20, 15, 18, 10, 12, 15); break;      // Vivid Punch
            case 2: set6(35, -5, -5, -10, 20, 5); break;      // Deep Reds
            case 3: set6(-5, 5, 35, 30, -5, -10); break;      // Ocean Pop
            case 4: set6(-5, 35, -5, 10, -10, 20); break;     // Foliage Boost
            case 5: set6(25, 0, -15, -20, 10, 35); break;     // Sunset Glow
            default: break;
        }
    } else if (userEdit && std::strcmp(paramName, kParamGrainPreset) == 0) {
        int preset = 0; gParamSuite->paramGetValue(inst->pGrainPreset, &preset);
        auto set6 = [&](double size, double rough, double sh, double mid, double hi, double in) {
            SetD(inst->pGrainSize, size); SetD(inst->pGrainRough, rough); SetD(inst->pGrainShad, sh);
            SetD(inst->pGrainMid, mid); SetD(inst->pGrainHigh, hi); SetD(inst->pGrainInt, in);
        };
        switch (preset) {
            case 0: set6(3.0, 70, 40, 90, 30, 65); break;  // 8mm Vintage
            case 1: set6(2.2, 60, 30, 80, 25, 50); break;  // 16mm Indie
            case 2: set6(1.4, 40, 20, 65, 15, 35); break;  // 35mm Fine
            case 3: set6(1.8, 75, 50, 85, 45, 55); break;  // 35mm Dirty
            case 4: set6(1.0, 25, 10, 40, 10, 20); break;  // 65mm Ultra-Clean
            case 5: set6(2.0, 55, 35, 75, 30, 45); break;  // Documentary Raw
            case 6: set6(1.6, 65, 45, 85, 40, 60); break;  // B&W Film Grain
            default: break;
        }
    } else if (userEdit && std::strcmp(paramName, kParamHaloPreset) == 0) {
        int preset = 0; gParamSuite->paramGetValue(inst->pHaloPreset, &preset);
        auto set5 = [&](double th, double sp, double sm, double in, double it) {
            SetD(inst->pHaloThresh, th); SetD(inst->pHaloSpread, sp); SetD(inst->pHaloSmooth, sm);
            SetD(inst->pHaloInner, in); SetD(inst->pHaloInt, it);
        };
        switch (preset) {
            case 0: set5(85, 6, 60, 40, 30); break;   // Subtle 35mm
            case 1: set5(80, 8, 50, 50, 45); break;   // Classic Kodak 2383
            case 2: set5(70, 12, 45, 65, 65); break;  // 16mm Red Glow
            case 3: set5(75, 18, 70, 35, 40); break;  // Dream Bleed
            default: break;
        }
    } else {
        return kOfxStatReplyDefault;
    }
    return kOfxStatOK;
}

// ---------------------------------------------------------------------
// Is identity / clip preferences
// ---------------------------------------------------------------------
static OfxStatus ActionIsIdentity(OfxImageEffectHandle effect, OfxPropertySetHandle inArgs, OfxPropertySetHandle outArgs) {
    PluginInstance *inst = GetInstance(effect);
    if (!inst) return kOfxStatReplyDefault;
    OfxTime time = 0.0;
    gPropSuite->propGetDouble(inArgs, kOfxPropTime, 0, &time);

    Chroma::ColorPipelineParams cp;
    SpatialParams sp;
    FetchAllParams(inst, time, cp, sp);
    if (cp.IsIdentity() && !sp.doVig && !sp.doGrain && !sp.doHalo) {
        gPropSuite->propSetString(outArgs, kOfxPropName, 0, kOfxImageEffectSimpleSourceClipName);
        gPropSuite->propSetDouble(outArgs, kOfxPropTime, 0, time);
        return kOfxStatOK;
    }
    return kOfxStatReplyDefault;
}

static OfxStatus ActionGetClipPreferences(OfxImageEffectHandle effect, OfxPropertySetHandle outArgs) {
    PluginInstance *inst = GetInstance(effect);
    if (!inst) return kOfxStatReplyDefault;
    bool grainOn = FetchBool(inst->pGrainEnable, 0.0, false) && FetchDouble(inst->pGrainInt, 0.0, 0.0) > 1e-3;
    gPropSuite->propSetInt(outArgs, kOfxImageEffectFrameVarying, 0, grainOn ? 1 : 0);
    return kOfxStatOK;
}

// ---------------------------------------------------------------------
// Render
// ---------------------------------------------------------------------
static OfxStatus ActionRender(OfxImageEffectHandle effect, OfxPropertySetHandle inArgs) {
    PluginInstance *inst = GetInstance(effect);
    if (!inst) return kOfxStatFailed;

    OfxTime time = 0.0;
    gPropSuite->propGetDouble(inArgs, kOfxPropTime, 0, &time);
    OfxRectI renderWindow;
    gPropSuite->propGetIntN(inArgs, kOfxImageEffectPropRenderWindow, 4, &renderWindow.x1);
    double renderScale[2] = {1.0, 1.0};
    gPropSuite->propGetDoubleN(inArgs, kOfxImageEffectPropRenderScale, 2, renderScale);

    OfxPropertySetHandle srcImg = nullptr, dstImg = nullptr;
    gEffectSuite->clipGetImage(inst->srcClip, time, nullptr, &srcImg);
    gEffectSuite->clipGetImage(inst->dstClip, time, nullptr, &dstImg);
    if (!srcImg || !dstImg) {
        if (srcImg) gEffectSuite->clipReleaseImage(srcImg);
        if (dstImg) gEffectSuite->clipReleaseImage(dstImg);
        return kOfxStatFailed;
    }

    ImageView src, dst;
    bool ok = GetImageView(srcImg, src) && GetImageView(dstImg, dst);
    if (!ok) {
        gEffectSuite->clipReleaseImage(srcImg);
        gEffectSuite->clipReleaseImage(dstImg);
        return kOfxStatErrImageFormat;
    }

    // Clamp the render window to what we can actually write
    OfxRectI win = renderWindow;
    win.x1 = std::max(win.x1, dst.bounds.x1); win.y1 = std::max(win.y1, dst.bounds.y1);
    win.x2 = std::min(win.x2, dst.bounds.x2); win.y2 = std::min(win.y2, dst.bounds.y2);
    if (win.x2 <= win.x1 || win.y2 <= win.y1) {
        gEffectSuite->clipReleaseImage(srcImg);
        gEffectSuite->clipReleaseImage(dstImg);
        return kOfxStatOK;
    }

    // Parameters & baked colour LUT
    Chroma::ColorPipelineParams cp;
    SpatialParams sp;
    FetchAllParams(inst, time, cp, sp);
    std::shared_ptr<Chroma::Lut3D> lut = GetBakedLut(inst, cp);
    const Chroma::Lut3D *lutPtr = lut.get();

    // Geometry for spatial modules: use the full source frame, not just the render window
    int frameW = src.bounds.x2 - src.bounds.x1;
    int frameH = src.bounds.y2 - src.bounds.y1;
    if (frameW <= 0 || frameH <= 0) { frameW = win.x2 - win.x1; frameH = win.y2 - win.y1; }
    float aspect = (float)frameW / (float)std::max(1, frameH);
    float grainScale = std::max(0.5f, (float)frameH / 1080.0f);
    int frame = (int)std::lround(time);

    // ---- GPU path (Metal / OpenCL): images are device buffers --------------
    {
        int gpuEnabled = 0;
        void *queue = nullptr;
#if defined(__APPLE__)
        gPropSuite->propGetInt(inArgs, kOfxImageEffectPropMetalEnabled, 0, &gpuEnabled);
        if (gpuEnabled) gPropSuite->propGetPointer(inArgs, kOfxImageEffectPropMetalCommandQueue, 0, &queue);
#else
        gPropSuite->propGetInt(inArgs, kOfxImageEffectPropOpenCLEnabled, 0, &gpuEnabled);
        if (gpuEnabled) gPropSuite->propGetPointer(inArgs, kOfxImageEffectPropOpenCLCommandQueue, 0, &queue);
#endif
        if (gpuEnabled && queue) {
            Chroma::GpuRenderParams gp;
            gp.srcX1 = src.bounds.x1; gp.srcY1 = src.bounds.y1; gp.srcW = frameW; gp.srcH = frameH;
            gp.dstX1 = dst.bounds.x1; gp.dstY1 = dst.bounds.y1;
            gp.winX1 = win.x1; gp.winY1 = win.y1; gp.winX2 = win.x2; gp.winY2 = win.y2;
            gp.srcRowFloats = src.rowBytes / (int)sizeof(float); gp.dstRowFloats = dst.rowBytes / (int)sizeof(float);
            gp.srcChannels = src.channels; gp.dstChannels = dst.channels;
            gp.useLut = lutPtr ? 1 : 0; gp.lutSize = lutPtr ? lutPtr->GetSize() : 65;
            gp.doVig = sp.doVig ? 1 : 0; gp.vigAmount = sp.vigAmount; gp.vigSize = sp.vigSize; gp.vigFeather = sp.vigFeather;
            gp.vigRound = sp.vigRound; gp.vigCX = sp.vigCX; gp.vigCY = sp.vigCY; gp.aspect = aspect;
            gp.doGrain = sp.doGrain ? 1 : 0; gp.grainMono = sp.grain.monochrome ? 1 : 0; gp.frame = frame;
            gp.grainSize = sp.grain.size; gp.grainRough = sp.grain.roughness; gp.grainShad = sp.grain.shadows;
            gp.grainMid = sp.grain.midtones; gp.grainHigh = sp.grain.highlights; gp.grainInt = sp.grain.intensity;
            gp.grainScale = grainScale;
            gp.doHalo = sp.doHalo ? 1 : 0;
            gp.haloThresh = Chroma::clampf(sp.haloThresh / 100.0f, 0.3f, 0.99f);
            gp.haloSoft = 0.02f + 0.30f * Chroma::clampf(sp.haloSmooth / 100.0f);
            gp.haloRadiusPx = std::max(1.0f, sp.haloSpread * 0.004f * (float)(win.y2 - win.y1));
            gp.haloInner = Chroma::clampf(sp.haloInner / 100.0f);
            gp.haloAmount = Chroma::clampf(sp.haloInt / 100.0f) * 0.7f;

            std::string err;
            bool ok = false;
#if defined(__APPLE__)
            ok = Chroma::MetalRenderFrame(queue, src.data, dst.data, gp, lutPtr, cp.Hash(), &err);
#else
            ok = Chroma::OpenCLRenderFrame(queue, src.data, dst.data, gp, lutPtr, cp.Hash(), &err);
#endif
            gEffectSuite->clipReleaseImage(srcImg);
            gEffectSuite->clipReleaseImage(dstImg);
            return ok ? kOfxStatOK : kOfxStatFailed;
        }
    }

    // Pass 1: colour LUT + vignette + grain
    ParallelFor([&](int task, int count) {
        int H = win.y2 - win.y1;
        int per = (H + count - 1) / count;
        int y0 = win.y1 + task * per;
        int y1 = std::min(win.y2, y0 + per);
        for (int y = y0; y < y1; ++y) {
            float ny = ((float)(y - src.bounds.y1) + 0.5f) / (float)frameH;
            // OFX images are bottom-up; vignette centre Y is expressed top-down like the UI
            ny = 1.0f - ny;
            for (int x = win.x1; x < win.x2; ++x) {
                float *d = dst.Pixel(x, y);
                float r = 0.0f, g = 0.0f, b = 0.0f, a = 1.0f;
                if (src.Contains(x, y)) {
                    const float *s = src.Pixel(x, y);
                    r = s[0]; g = s[1]; b = s[2];
                    if (src.channels == 4) a = s[3];
                } else {
                    a = 0.0f;
                }

                if (lutPtr) {
                    Chroma::RGBColor c = lutPtr->SampleTetrahedral(r, g, b);
                    r = c.r; g = c.g; b = c.b;
                }

                if (sp.doVig) {
                    float nx = ((float)(x - src.bounds.x1) + 0.5f) / (float)frameW;
                    Chroma::RGBColor c = Chroma::ApplyAdvancedVignette(Chroma::RGBColor(r, g, b, a), nx, ny, aspect,
                        sp.vigAmount, sp.vigSize, sp.vigFeather, sp.vigRound, sp.vigCX, sp.vigCY);
                    r = c.r; g = c.g; b = c.b;
                }

                if (sp.doGrain) {
                    Chroma::RGBColor c = Chroma::ApplyFilmGrain(Chroma::RGBColor(r, g, b, a), x - src.bounds.x1,
                        y - src.bounds.y1, frame, sp.grain, grainScale);
                    r = c.r; g = c.g; b = c.b;
                }

                d[0] = r; d[1] = g; d[2] = b;
                if (dst.channels == 4) d[3] = a;
            }
        }
    });

    // Pass 2: halation (needs the fully graded frame)
    if (sp.doHalo) {
        ApplyHalationPass(dst, win, sp, (float)renderScale[0]);
    }

    gEffectSuite->clipReleaseImage(srcImg);
    gEffectSuite->clipReleaseImage(dstImg);
    return kOfxStatOK;
}

// ---------------------------------------------------------------------
// Entry points
// ---------------------------------------------------------------------
static void FetchSuites(const OfxHost *host) {
    gHost = const_cast<OfxHost*>(host);
    if (!gHost) return;
    gPropSuite = (OfxPropertySuiteV1*)gHost->fetchSuite(gHost->host, kOfxPropertySuite, 1);
    gParamSuite = (OfxParameterSuiteV1*)gHost->fetchSuite(gHost->host, kOfxParameterSuite, 1);
    gEffectSuite = (OfxImageEffectSuiteV1*)gHost->fetchSuite(gHost->host, kOfxImageEffectSuite, 1);
    gThreadSuite = (OfxMultiThreadSuiteV1*)gHost->fetchSuite(gHost->host, kOfxMultiThreadSuite, 1);
    gMemorySuite = (OfxMemorySuiteV1*)gHost->fetchSuite(gHost->host, kOfxMemorySuite, 1);
}

static OfxStatus PluginMainEntry(const char *action, const void *handle, OfxPropertySetHandle inArgs, OfxPropertySetHandle outArgs) {
    if (!gPropSuite || !gParamSuite || !gEffectSuite) {
        if (std::strcmp(action, kOfxActionLoad) == 0) return kOfxStatErrMissingHostFeature;
    }
    OfxImageEffectHandle effect = (OfxImageEffectHandle)handle;
    try {
        if (std::strcmp(action, kOfxActionLoad) == 0) return kOfxStatOK;
        if (std::strcmp(action, kOfxActionUnload) == 0) return kOfxStatOK;
        if (std::strcmp(action, kOfxActionDescribe) == 0) return ActionDescribe(effect);
        if (std::strcmp(action, kOfxImageEffectActionDescribeInContext) == 0) return ActionDescribeInContext(effect, inArgs);
        if (std::strcmp(action, kOfxActionCreateInstance) == 0) return ActionCreateInstance(effect);
        if (std::strcmp(action, kOfxActionDestroyInstance) == 0) return ActionDestroyInstance(effect);
        if (std::strcmp(action, kOfxActionInstanceChanged) == 0) return ActionInstanceChanged(effect, inArgs);
        if (std::strcmp(action, kOfxImageEffectActionIsIdentity) == 0) return ActionIsIdentity(effect, inArgs, outArgs);
        if (std::strcmp(action, kOfxImageEffectActionGetClipPreferences) == 0) return ActionGetClipPreferences(effect, outArgs);
        if (std::strcmp(action, kOfxImageEffectActionRender) == 0) return ActionRender(effect, inArgs);
        if (std::strcmp(action, kOfxActionPurgeCaches) == 0) {
            if (PluginInstance *inst = GetInstance(effect)) {
                std::lock_guard<std::mutex> lock(inst->cacheMutex);
                inst->bakedCache.clear();
            }
            return kOfxStatOK;
        }
        if (std::strcmp(action, kOfxActionSyncPrivateData) == 0) return kOfxStatOK;
    } catch (...) {
        return kOfxStatFailed;
    }
    return kOfxStatReplyDefault;
}

static void PluginSetHost(OfxHost *host) { FetchSuites(host); }

static OfxPlugin s_plugin = {
    kOfxImageEffectPluginApi,
    1,
    kPluginIdentifier,
    kPluginVersionMajor,
    kPluginVersionMinor,
    PluginSetHost,
    PluginMainEntry
};

#ifdef __cplusplus
extern "C" {
#endif

OfxExport OfxStatus OfxSetHost(const OfxHost *host) {
    FetchSuites(host);
    return kOfxStatOK;
}

OfxExport int OfxGetNumberOfPlugins(void) { return 1; }

OfxExport OfxPlugin *OfxGetPlugin(int nth) {
    if (nth == 0) return &s_plugin;
    return nullptr;
}

#ifdef __cplusplus
}
#endif
