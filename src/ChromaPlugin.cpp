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
    float haloThresh = 85, haloSpread = 5, haloSmooth = 50, haloInner = 50, haloDiff = 0, haloInt = 0;
};

static void FetchAllParams(PluginInstance *inst, OfxTime time, Chroma::ColorPipelineParams &cp, SpatialParams &sp) {
    cp.cameraProfile = FetchInt(inst->pConvLut, time, 0);
    cp.outputGamma = FetchInt(inst->pConvOut, time, 0);
    cp.creativeLook = FetchInt(inst->pCreatLut, time, 0);
    cp.creativeIntensity = (float)FetchDouble(inst->pLutInt, time, 100.0);

    cp.movieEnable = FetchBool(inst->pMovieEnable, time, false);
    cp.movieReference = FetchInt(inst->pMovieRef, time, 0);
    cp.movieIntensity = (float)FetchDouble(inst->pMovieInt, time, 100.0);
    cp.movieWarmth = (float)FetchDouble(inst->pMovieWarmth, time, 0.0);
    cp.movieSkinProtect = (float)FetchDouble(inst->pMovieSkinProtect, time, 75.0);
    cp.movieHighlightRoll = (float)FetchDouble(inst->pMovieHighlightRoll, time, 30.0);
    cp.movieShadowLift = (float)FetchDouble(inst->pMovieShadowLift, time, 0.0);

    cp.basicEnable = FetchBool(inst->pBasicEnable, time, false);
    cp.basic.exposure = (float)FetchDouble(inst->pExp, time, 0.0);
    cp.basic.temperature = (float)FetchDouble(inst->pTemp, time, 0.0);
    cp.basic.tint = (float)FetchDouble(inst->pTint, time, 0.0);
    cp.basic.saturation = (float)FetchDouble(inst->pSat, time, 1.0);
    cp.basic.contrast = (float)FetchDouble(inst->pCont, time, 1.0);
    cp.basic.highlights = (float)FetchDouble(inst->pHigh, time, 0.0);
    cp.basic.shadows = (float)FetchDouble(inst->pShadows, time, 0.0);
    cp.basic.midtones = (float)FetchDouble(inst->pMidtones, time, 0.0);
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
    cp.splitMidHue = (float)FetchDouble(inst->pSplitMidHue, time, 35.0);
    cp.splitMidSat = (float)FetchDouble(inst->pSplitMidSat, time, 0.0);
    cp.splitShadowHue = (float)FetchDouble(inst->pSplitShadowHue, time, 210.0);
    cp.splitShadowSat = (float)FetchDouble(inst->pSplitShadowSat, time, 0.0);
    cp.splitBalance = (float)FetchDouble(inst->pSplitBalance, time, 0.0);
    cp.filmDensity = (float)FetchDouble(inst->pFilmDensity, time, 0.0);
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
    sp.haloDiff = (float)FetchDouble(inst->pHaloDiff, time, 0.0);
    sp.haloInt = (float)FetchDouble(inst->pHaloInt, time, 0.0);
    sp.doHalo = haloEnable && (sp.haloInt > 1e-3f || sp.haloDiff > 1e-3f);
}

// ---------------------------------------------------------------------
// Baked LUT cache
// ---------------------------------------------------------------------
static std::shared_ptr<Chroma::Lut3D> GetBakedLut(const Chroma::ColorPipelineParams &cp) {
    // 65^3 keeps log footage conversions accurate; 33^3 would show banding in gradients.
    // The process-wide cache shares finished LUTs between instances and only recomputes the
    // stages downstream of the control being dragged.
    static const Chroma::Lut3D::Parallel par = [](const std::function<void(int, int)> &fn) { ParallelForStd(fn); };
    return Chroma::BakeCache::Instance().GetOrBake(cp, 65, &par);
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

    // 3. Composite: warm red-orange halation + optical Pro-Mist diffusion glow, screen blended
    const float tint[3] = {1.0f, 0.30f, 0.08f};
    const float diffTint[3] = {1.0f, 0.96f, 0.90f};
    float amount = Chroma::clampf(sp.haloInt / 100.0f) * 0.7f;
    float diffAmt = Chroma::clampf(sp.haloDiff / 100.0f) * 0.65f;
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
                    float rawGlow = top + (bot - top) * ty;
                    // inner glow: let part of the un-blurred highlight contribute inside bright areas
                    float glow = rawGlow * (1.0f - 0.5f * inner) + inner * 0.5f * std::max(rawGlow, p[ch] * localMask);
                    float add = Chroma::clampf(glow * amount * tint[ch] + rawGlow * diffAmt * diffTint[ch]);
                    p[ch] = Chroma::clampf(1.0f - (1.0f - p[ch]) * (1.0f - add));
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

    // ----- AI Assistant ---------------------------------------------
    DefineGroup(kParamGroupAi, "AI Assistant", false);
    {
        Chroma::AiConfig saved = Chroma::LoadAiConfig();
        const char *providers[] = {"OpenAI (GPT-4o / GPT-4o-mini)", "MiniMax (M3.1-Flash)", "Groq (Llama-3.3-70b / Fast)", "Ollama / Local (http://localhost:11434/v1)"};
        OfxPropertySetHandle pr = DefineChoice(kParamAiProvider, "AI Provider", kParamGroupAi, providers, 4, 0,
                                               "Choose OpenAI, MiniMax, Groq, or Local Ollama endpoint.");
        if (pr) gPropSuite->propSetInt(pr, kOfxParamPropEvaluateOnChange, 0, 0);

        OfxPropertySetHandle k = DefineParam(kOfxParamTypeString, kParamAiKey, "API Key", kParamGroupAi,
                                             "Your OpenAI, MiniMax, or compatible API key. Use 'Save API key' to persist on this computer.");
        if (k) {
            gPropSuite->propSetString(k, kOfxParamPropStringMode, 0, kOfxParamStringIsSingleLine);
            gPropSuite->propSetString(k, kOfxParamPropDefault, 0, "");
            gPropSuite->propSetInt(k, kOfxParamPropPersistant, 0, 0);
            gPropSuite->propSetInt(k, kOfxParamPropAnimates, 0, 0);
            gPropSuite->propSetInt(k, kOfxParamPropEvaluateOnChange, 0, 0);
        }
        OfxPropertySetHandle u = DefineParam(kOfxParamTypeString, kParamAiBaseUrl, "API Base URL", kParamGroupAi,
                                             "OpenAI-compatible base URL. MiniMax: https://api.minimax.io/v1");
        if (u) {
            gPropSuite->propSetString(u, kOfxParamPropStringMode, 0, kOfxParamStringIsSingleLine);
            gPropSuite->propSetString(u, kOfxParamPropDefault, 0, saved.baseUrl.c_str());
            gPropSuite->propSetInt(u, kOfxParamPropAnimates, 0, 0);
            gPropSuite->propSetInt(u, kOfxParamPropEvaluateOnChange, 0, 0);
        }
        OfxPropertySetHandle m = DefineParam(kOfxParamTypeString, kParamAiModel, "Model", kParamGroupAi,
                                             "Model name, e.g. MiniMax-M3.1-Flash (vision capable).");
        if (m) {
            gPropSuite->propSetString(m, kOfxParamPropStringMode, 0, kOfxParamStringIsSingleLine);
            gPropSuite->propSetString(m, kOfxParamPropDefault, 0, saved.model.c_str());
            gPropSuite->propSetInt(m, kOfxParamPropAnimates, 0, 0);
            gPropSuite->propSetInt(m, kOfxParamPropEvaluateOnChange, 0, 0);
        }
        const char *styles[] = {"Auto (let the AI decide)", "Cinematic", "Clean & Natural", "Social / Vibrant", "Film Emulation",
                                "Moody / Dark", "Interview / Talking Head", "Travel / Vlog"};
        OfxPropertySetHandle s = DefineChoice(kParamAiStyle, "Target Style", kParamGroupAi, styles, 8, 0,
                                              "What the shot is for. The AI picks looks and settings to match.");
        if (s) gPropSuite->propSetInt(s, kOfxParamPropEvaluateOnChange, 0, 0);
        OfxPropertySetHandle ctx = DefineParam(kOfxParamTypeString, kParamAiContext, "Context for the AI", kParamGroupAi,
                                               "Tell the AI what the video is and what you want, e.g. 'iPhone 15 Pro Apple Log, travel vlog at the beach, warm but natural skin'.");
        if (ctx) {
            gPropSuite->propSetString(ctx, kOfxParamPropStringMode, 0, kOfxParamStringIsMultiLine);
            gPropSuite->propSetString(ctx, kOfxParamPropDefault, 0, "");
            gPropSuite->propSetInt(ctx, kOfxParamPropAnimates, 0, 0);
            gPropSuite->propSetInt(ctx, kOfxParamPropEvaluateOnChange, 0, 0);
        }
        OfxPropertySetHandle pv = DefineParam(kOfxParamTypeBoolean, kParamAiPreview, "Send frame preview", kParamGroupAi,
                                              "Send a small preview image of the frame to the model (recommended). Off = statistics only.");
        if (pv) {
            gPropSuite->propSetInt(pv, kOfxParamPropDefault, 0, 1);
            gPropSuite->propSetInt(pv, kOfxParamPropEvaluateOnChange, 0, 0);
            gPropSuite->propSetInt(pv, kOfxParamPropAnimates, 0, 0);
        }
        DefineButton(kParamAiGeneratePrompt, "✦ Generate Color from Prompt (Offline) ✦", kParamGroupAi,
                     "Applies complete multi-layer color grading from your prompt text without needing an API key.");
        DefineButton(kParamAiTest, "Test Connection", kParamGroupAi, "Sends a tiny request to check the key, URL and model.");
        DefineButton(kParamAiAnalyze, "Analyze Frame & Auto-Grade (API)", kParamGroupAi,
                     "Analyses the current frame with the AI model and applies the suggested look and settings.");
        DefineButton(kParamAiSaveKey, "Save API key on this computer", kParamGroupAi,
                     "Stores key, URL and model in your user folder so every project can use them.");
        OfxPropertySetHandle st = DefineParam(kOfxParamTypeString, kParamAiStatus, "Status", kParamGroupAi);
        if (st) {
            gPropSuite->propSetString(st, kOfxParamPropStringMode, 0, kOfxParamStringIsLabel);
            gPropSuite->propSetString(st, kOfxParamPropDefault, 0, saved.apiKey.empty() ? Chroma::T("No API key yet.") : Chroma::T("API key loaded from this computer."));
            gPropSuite->propSetInt(st, kOfxParamPropPersistant, 0, 0);
            gPropSuite->propSetInt(st, kOfxParamPropAnimates, 0, 0);
            gPropSuite->propSetInt(st, kOfxParamPropEvaluateOnChange, 0, 0);
        }
    }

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

    // ----- Movie References / Cinema Grade --------------------------
    DefineGroup(kParamGroupMovie, "Movie References / Cinema Grade", false);
    DefineBool(kParamMovieEnable, "Enable", kParamGroupMovie, false);
    {
        const auto &names = Chroma::MovieReferenceNames();
        std::vector<const char*> mn;
        for (const auto &s : names) mn.push_back(s.c_str());
        DefineChoice(kParamMovieRef, "Movie Reference", kParamGroupMovie, mn.data(), (int)mn.size(), 0,
                     "16 iconic cinema references: Oppenheimer, Dune, Blade Runner 2049, Matrix, The Batman, Joker, Top Gun...");
        DefineSlider(kParamMovieIntensity, "Movie Intensity", kParamGroupMovie, 100.0, 0.0, 200.0,
                     "Strength of the movie grade. Above 100% extrapolates the palette.");
        DefineSlider(kParamMovieWarmth, "Movie Warmth", kParamGroupMovie, 0.0, -50.0, 50.0,
                     "Shifts the movie color temperature to adapt to your clip.");
        DefineSlider(kParamMovieSkinProtect, "Skin Preservation", kParamGroupMovie, 75.0, 0.0, 100.0,
                     "Intelligent human skin protection: preserves natural healthy skin tones even with heavy movie grades.");
        DefineSlider(kParamMovieHighlightRoll, "Highlight Roll-off", kParamGroupMovie, 30.0, 0.0, 100.0,
                     "Soft clip shoulder for organic analog highlights.");
        DefineSlider(kParamMovieShadowLift, "Shadow Lift", kParamGroupMovie, 0.0, -50.0, 50.0,
                     "Pedestal adjustment for cinema shadow depth.");
        DefineButton(kParamMovieAutoMatch, "Auto-Match Reference", kParamGroupMovie,
                     "Analyzes the frame, auto-exposes, balances white point, and applies the selected movie grade with skin protection.");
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
    DefineSlider(kParamShadows, "Shadows", kParamGroupBasic, 0.0, -100.0, 100.0, "Lift (+) or deepen (-) shadows without crushing blacks.");
    DefineSlider(kParamMidtones, "Midtones", kParamGroupBasic, 0.0, -100.0, 100.0, "Brighten (+) or deepen (-) midtones while preserving black and white points.");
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
    DefineSlider(kParamSplitMidHue, "Midtone Hue", kParamGroupSplit, 35.0, 0.0, 360.0);
    DefineSlider(kParamSplitMidSat, "Midtone Saturation", kParamGroupSplit, 0.0, 0.0, 100.0);
    DefineSlider(kParamSplitShadowHue, "Shadow Hue", kParamGroupSplit, 210.0, 0.0, 360.0);
    DefineSlider(kParamSplitShadowSat, "Shadow Saturation", kParamGroupSplit, 0.0, 0.0, 100.0);
    DefineSlider(kParamSplitBalance, "Balance", kParamGroupSplit, 0.0, -100.0, 100.0, "Moves the pivot between shadows and highlights.");
    DefineSlider(kParamFilmDensity, "Film Density", kParamGroupSplit, 0.0, 0.0, 100.0, "Subtle subtractive photochemical dye density (darkens saturated colors nicely without muddy greys).");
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
    DefineSlider(kParamHaloDiffusion, "Glow / Pro-Mist", kParamGroupHalo, 0.0, 0.0, 100.0, "Soft optical highlight bloom (Mist diffusion) layered smoothly with halation.");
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

    H(kParamMovieEnable, inst->pMovieEnable); H(kParamMovieRef, inst->pMovieRef); H(kParamMovieIntensity, inst->pMovieInt);
    H(kParamMovieWarmth, inst->pMovieWarmth); H(kParamMovieSkinProtect, inst->pMovieSkinProtect);
    H(kParamMovieHighlightRoll, inst->pMovieHighlightRoll); H(kParamMovieShadowLift, inst->pMovieShadowLift);

    H(kParamBasicEnable, inst->pBasicEnable); H(kParamExposure, inst->pExp); H(kParamTemperature, inst->pTemp);
    H(kParamTint, inst->pTint); H(kParamSaturation, inst->pSat); H(kParamContrast, inst->pCont);
    H(kParamHighlights, inst->pHigh); H(kParamShadows, inst->pShadows); H(kParamMidtones, inst->pMidtones);
    H(kParamFade, inst->pFade); H(kParamColourRichness, inst->pRich);
    H(kParamBleachBypass, inst->pBleach); H(kParamBasicIntensity, inst->pBasicInt);

    H(kParamBWEnable, inst->pBWEnable); H(kParamBWPreset, inst->pBWPreset); H(kParamBlackPoint, inst->pBP);
    H(kParamWhitePoint, inst->pWP); H(kParamColorMode, inst->pColorMode); H(kParamBWIntensity, inst->pBWInt);

    H(kParamCustomLutFolder, inst->pCustomFolder); H(kParamCustomLutIndex, inst->pCustomIndex);
    H(kParamCustomLutFile, inst->pCustomFile); H(kParamCustomIntensity, inst->pCustomInt);

    H(kParamFinishingEnable, inst->pFinEnable); H(kParamFinishingProfile, inst->pFinProfile); H(kParamFinishingIntensity, inst->pFinInt);

    H(kParamSplitEnable, inst->pSplitEnable); H(kParamSplitHighHue, inst->pSplitHighHue); H(kParamSplitHighSat, inst->pSplitHighSat);
    H(kParamSplitMidHue, inst->pSplitMidHue); H(kParamSplitMidSat, inst->pSplitMidSat);
    H(kParamSplitShadowHue, inst->pSplitShadowHue); H(kParamSplitShadowSat, inst->pSplitShadowSat);
    H(kParamSplitBalance, inst->pSplitBalance); H(kParamFilmDensity, inst->pFilmDensity); H(kParamSplitIntensity, inst->pSplitInt);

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
    H(kParamHaloDiffusion, inst->pHaloDiff); H(kParamHaloIntensity, inst->pHaloInt);

    H(kParamAiProvider, inst->pAiProvider); H(kParamAiKey, inst->pAiKey); H(kParamAiBaseUrl, inst->pAiBaseUrl); H(kParamAiModel, inst->pAiModel);
    H(kParamAiStyle, inst->pAiStyle); H(kParamAiContext, inst->pAiContext); H(kParamAiPreview, inst->pAiPreview); H(kParamAiStatus, inst->pAiStatus);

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
static inline void SetS(OfxParamHandle h, const std::string &v) { if (h) gParamSuite->paramSetValue(h, v.c_str()); }

static void ApplyGrainPreset(PluginInstance *inst, int preset) {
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
}

static void ApplyHaloPreset(PluginInstance *inst, int preset) {
    auto set6 = [&](double th, double sp, double sm, double in, double df, double it) {
        SetD(inst->pHaloThresh, th); SetD(inst->pHaloSpread, sp); SetD(inst->pHaloSmooth, sm);
        SetD(inst->pHaloInner, in); SetD(inst->pHaloDiff, df); SetD(inst->pHaloInt, it);
    };
    switch (preset) {
        case 0: set6(85, 6, 60, 40, 0, 30); break;   // Subtle 35mm
        case 1: set6(80, 8, 50, 50, 12, 45); break;  // Classic Kodak 2383
        case 2: set6(70, 12, 45, 65, 15, 65); break; // 16mm Red Glow
        case 3: set6(75, 18, 70, 35, 45, 40); break; // Dream Bleed
        default: break;
    }
}

// ---------------------------------------------------------------------
// AI assistant glue
// ---------------------------------------------------------------------
static Chroma::AiConfig ReadAiConfig(PluginInstance *inst) {
    Chroma::AiConfig cfg = Chroma::LoadAiConfig();
    std::string key = Chroma::TrimQuotesAndSpaces(FetchString(inst->pAiKey, 0.0));
    std::string url = Chroma::TrimQuotesAndSpaces(FetchString(inst->pAiBaseUrl, 0.0));
    std::string model = Chroma::TrimQuotesAndSpaces(FetchString(inst->pAiModel, 0.0));
    if (!key.empty()) cfg.apiKey = key;
    if (!url.empty()) cfg.baseUrl = url;
    if (!model.empty()) cfg.model = model;
    cfg.sendPreview = FetchBool(inst->pAiPreview, 0.0, true);
    return cfg;
}

static void SetAiStatus(PluginInstance *inst, const std::string &text) { SetS(inst->pAiStatus, text); }

// Grabs one frame through clipGetImage (hosts that allow it inside instanceChanged)
static bool GrabFrameAt(PluginInstance *inst, OfxTime time, Chroma::FrameSnapshot &out) {
    out = Chroma::FrameSnapshot();
    OfxPropertySetHandle img = nullptr;
    if (!inst->srcClip || gEffectSuite->clipGetImage(inst->srcClip, time, nullptr, &img) != kOfxStatOK || !img) return false;
    ImageView v;
    if (GetImageView(img, v)) {
        int w = v.bounds.x2 - v.bounds.x1, h = v.bounds.y2 - v.bounds.y1;
        if (w > 0 && h > 0 && v.rowBytes > 0) {
            Chroma::BuildSnapshot(v.data, w, h, v.rowBytes / (int)sizeof(float), v.channels, true, 320, out);
        }
    }
    gEffectSuite->clipReleaseImage(img);
    return out.Valid();
}

// Grabs the current frame plus one a second before and after (so the AI sees the clip, not a single
// instant). Falls back to the snapshot captured during the last render.
static bool GrabFramesForAi(PluginInstance *inst, OfxTime time, std::vector<Chroma::FrameSnapshot> &frames) {
    frames.clear();
    Chroma::FrameSnapshot cur;
    if (GrabFrameAt(inst, time, cur)) {
        {
            std::lock_guard<std::mutex> lock(inst->aiMutex);
            inst->aiSnapshot = cur;
            inst->aiSnapshotTime = time;
            inst->aiCaptureWanted = false;
        }
        Chroma::FrameSnapshot before, after;
        if (time >= 24.0 && GrabFrameAt(inst, time - 24.0, before)) frames.push_back(before);
        frames.push_back(cur);
        if (GrabFrameAt(inst, time + 24.0, after)) frames.push_back(after);
        return true;
    }
    std::lock_guard<std::mutex> lock(inst->aiMutex);
    if (inst->aiSnapshot.Valid()) {
        if (std::fabs(time - inst->aiSnapshotTime) > 1e-4) inst->aiCaptureWanted = true; // refresh on the next render
        frames.push_back(inst->aiSnapshot);
        return true;
    }
    inst->aiCaptureWanted = true;
    return false;
}

// Applies the preview the user actually sees (camera conversion) before sending it to the model
static void ConvertSnapshot(Chroma::FrameSnapshot &snap, int cameraProfile, int outGamma) {
    if (cameraProfile <= 0) return;
    for (size_t i = 0; i + 2 < snap.rgb.size(); i += 3) {
        Chroma::RGBColor c = Chroma::ConvertCameraLogToRec709(Chroma::RGBColor(snap.rgb[i], snap.rgb[i + 1], snap.rgb[i + 2]), cameraProfile, outGamma);
        snap.rgb[i] = c.r; snap.rgb[i + 1] = c.g; snap.rgb[i + 2] = c.b;
    }
}

static void ResetGradingLayers(PluginInstance *inst) {
    SetI(inst->pCreatLut, 0); SetD(inst->pLutInt, 100.0);
    SetI(inst->pMovieEnable, 0); SetI(inst->pMovieRef, 0); SetD(inst->pMovieInt, 100.0);
    SetD(inst->pMovieWarmth, 0.0); SetD(inst->pMovieSkinProtect, 75.0);
    SetD(inst->pMovieHighlightRoll, 30.0); SetD(inst->pMovieShadowLift, 0.0);

    SetI(inst->pBasicEnable, 0);
    SetD(inst->pExp, 0.0); SetD(inst->pTemp, 0.0); SetD(inst->pTint, 0.0);
    SetD(inst->pSat, 1.0); SetD(inst->pCont, 1.0); SetD(inst->pHigh, 0.0);
    SetD(inst->pShadows, 0.0); SetD(inst->pMidtones, 0.0);
    SetD(inst->pFade, 0.0); SetD(inst->pRich, 0.0); SetD(inst->pBleach, 0.0); SetD(inst->pBasicInt, 100.0);

    SetI(inst->pBWEnable, 0); SetI(inst->pBWPreset, 0);
    SetD(inst->pBP, 0.0); SetD(inst->pWP, 0.0); SetI(inst->pColorMode, 0); SetD(inst->pBWInt, 100.0);

    SetI(inst->pFinEnable, 0); SetI(inst->pFinProfile, 0); SetD(inst->pFinInt, 100.0);

    SetI(inst->pSplitEnable, 0);
    SetD(inst->pSplitHighHue, 40.0); SetD(inst->pSplitHighSat, 0.0);
    SetD(inst->pSplitMidHue, 35.0); SetD(inst->pSplitMidSat, 0.0);
    SetD(inst->pSplitShadowHue, 210.0); SetD(inst->pSplitShadowSat, 0.0);
    SetD(inst->pSplitBalance, 0.0); SetD(inst->pFilmDensity, 0.0); SetD(inst->pSplitInt, 100.0);

    SetI(inst->pSkinEnable, 0); SetI(inst->pSkinPreset, 0);
    SetD(inst->pSkinProtect, 0.0); SetD(inst->pSkinHueShift, 0.0);
    SetD(inst->pSkinSmooth, 0.0); SetD(inst->pSkinInt, 100.0);

    SetI(inst->pPunchEnable, 0); SetI(inst->pPunchPreset, 0);
    SetD(inst->pRedBoost, 0.0); SetD(inst->pGreenBoost, 0.0); SetD(inst->pBlueBoost, 0.0);
    SetD(inst->pCyanBoost, 0.0); SetD(inst->pMagBoost, 0.0); SetD(inst->pYelBoost, 0.0);
    SetD(inst->pPunchInt, 100.0);

    SetI(inst->pVigEnable, 0); SetD(inst->pVigAmount, 0.0); SetD(inst->pVigSize, 1.0);
    SetD(inst->pVigFeather, 0.5); SetD(inst->pVigRound, 1.0); SetD(inst->pVigCX, 0.5); SetD(inst->pVigCY, 0.5);

    SetI(inst->pGrainEnable, 0); SetI(inst->pGrainPreset, 7);
    SetD(inst->pGrainSize, 1.5); SetD(inst->pGrainRough, 50.0); SetD(inst->pGrainShad, 25.0);
    SetD(inst->pGrainMid, 80.0); SetD(inst->pGrainHigh, 30.0); SetD(inst->pGrainInt, 0.0);

    SetI(inst->pHaloEnable, 0); SetI(inst->pHaloPreset, 4);
    SetD(inst->pHaloThresh, 85.0); SetD(inst->pHaloSpread, 5.0); SetD(inst->pHaloSmooth, 50.0);
    SetD(inst->pHaloInner, 50.0); SetD(inst->pHaloDiff, 0.0); SetD(inst->pHaloInt, 0.0);
}

static void ApplyAiSuggestion(PluginInstance *inst, const Chroma::AiSuggestion &s) {
    ResetGradingLayers(inst);
    struct Map { const char *name; OfxParamHandle h; bool isInt; OfxParamHandle enable; };
    const Map table[] = {
        {"CreativeLUT", inst->pCreatLut, true, nullptr}, {"LutIntensity", inst->pLutInt, false, nullptr},
        {"FinishingProfile", inst->pFinProfile, true, inst->pFinEnable}, {"FinishingIntensity", inst->pFinInt, false, inst->pFinEnable},
        {"Exposure", inst->pExp, false, inst->pBasicEnable}, {"Temperature", inst->pTemp, false, inst->pBasicEnable},
        {"Tint", inst->pTint, false, inst->pBasicEnable}, {"Saturation", inst->pSat, false, inst->pBasicEnable},
        {"Contrast", inst->pCont, false, inst->pBasicEnable}, {"Highlights", inst->pHigh, false, inst->pBasicEnable},
        {"Shadows", inst->pShadows, false, inst->pBasicEnable}, {"Midtones", inst->pMidtones, false, inst->pBasicEnable},
        {"Fade", inst->pFade, false, inst->pBasicEnable}, {"ColourRichness", inst->pRich, false, inst->pBasicEnable},
        {"BleachBypass", inst->pBleach, false, inst->pBasicEnable}, {"BasicIntensity", inst->pBasicInt, false, inst->pBasicEnable},
        {"BlackPoint", inst->pBP, false, inst->pBWEnable}, {"WhitePoint", inst->pWP, false, inst->pBWEnable},
        {"BWIntensity", inst->pBWInt, false, inst->pBWEnable},
        {"SplitHighHue", inst->pSplitHighHue, false, inst->pSplitEnable}, {"SplitHighSat", inst->pSplitHighSat, false, inst->pSplitEnable},
        {"SplitMidHue", inst->pSplitMidHue, false, inst->pSplitEnable}, {"SplitMidSat", inst->pSplitMidSat, false, inst->pSplitEnable},
        {"SplitShadowHue", inst->pSplitShadowHue, false, inst->pSplitEnable}, {"SplitShadowSat", inst->pSplitShadowSat, false, inst->pSplitEnable},
        {"SplitBalance", inst->pSplitBalance, false, inst->pSplitEnable}, {"FilmDensity", inst->pFilmDensity, false, inst->pSplitEnable},
        {"SplitIntensity", inst->pSplitInt, false, inst->pSplitEnable},
        {"SkinProtection", inst->pSkinProtect, false, inst->pSkinEnable}, {"SkinHueShift", inst->pSkinHueShift, false, inst->pSkinEnable},
        {"SkinSmoothness", inst->pSkinSmooth, false, inst->pSkinEnable}, {"SkinPreset", inst->pSkinPreset, true, inst->pSkinEnable},
        {"SkinIntensity", inst->pSkinInt, false, inst->pSkinEnable},
        {"RedBoost", inst->pRedBoost, false, inst->pPunchEnable}, {"YellowBoost", inst->pYelBoost, false, inst->pPunchEnable},
        {"GreenBoost", inst->pGreenBoost, false, inst->pPunchEnable}, {"CyanBoost", inst->pCyanBoost, false, inst->pPunchEnable},
        {"BlueBoost", inst->pBlueBoost, false, inst->pPunchEnable}, {"MagentaBoost", inst->pMagBoost, false, inst->pPunchEnable},
        {"PunchIntensity", inst->pPunchInt, false, inst->pPunchEnable},
        {"VigAmount", inst->pVigAmount, false, inst->pVigEnable}, {"VigSize", inst->pVigSize, false, inst->pVigEnable},
        {"VigFeather", inst->pVigFeather, false, inst->pVigEnable}, {"VigRoundness", inst->pVigRound, false, inst->pVigEnable},
        {"GrainIntensity", inst->pGrainInt, false, inst->pGrainEnable},
        {"GrainSize", inst->pGrainSize, false, inst->pGrainEnable}, {"GrainRoughness", inst->pGrainRough, false, inst->pGrainEnable},
        {"GrainShadows", inst->pGrainShad, false, inst->pGrainEnable}, {"GrainMidtones", inst->pGrainMid, false, inst->pGrainEnable},
        {"GrainHighlights", inst->pGrainHigh, false, inst->pGrainEnable},
        {"HaloIntensity", inst->pHaloInt, false, inst->pHaloEnable}, {"HaloThreshold", inst->pHaloThresh, false, inst->pHaloEnable},
        {"HaloSpread", inst->pHaloSpread, false, inst->pHaloEnable}, {"HaloSmoothness", inst->pHaloSmooth, false, inst->pHaloEnable},
        {"HaloInnerGlow", inst->pHaloInner, false, inst->pHaloEnable}, {"HaloDiffusion", inst->pHaloDiff, false, inst->pHaloEnable},
        {"MovieReference", inst->pMovieRef, true, inst->pMovieEnable},
        {"MovieIntensity", inst->pMovieInt, false, inst->pMovieEnable},
        {"MovieWarmth", inst->pMovieWarmth, false, inst->pMovieEnable},
        {"MovieSkinProtect", inst->pMovieSkinProtect, false, inst->pMovieEnable},
        {"MovieHighlightRoll", inst->pMovieHighlightRoll, false, inst->pMovieEnable},
        {"MovieShadowLift", inst->pMovieShadowLift, false, inst->pMovieEnable},
    };
    // Presets first (they fill several sliders), then explicit values override
    auto git = s.params.find("GrainPreset");
    if (git != s.params.end()) { SetI(inst->pGrainPreset, (int)git->second); ApplyGrainPreset(inst, (int)git->second); SetI(inst->pGrainEnable, 1); }
    auto hit = s.params.find("HaloPreset");
    if (hit != s.params.end()) { SetI(inst->pHaloPreset, (int)hit->second); ApplyHaloPreset(inst, (int)hit->second); SetI(inst->pHaloEnable, 1); }
    for (const Map &m : table) {
        auto it = s.params.find(m.name);
        if (it == s.params.end() || !m.h) continue;
        if (m.isInt) SetI(m.h, (int)it->second); else SetD(m.h, it->second);
        if (m.enable) SetI(m.enable, 1);
    }
    if (s.cameraProfile > 0 && inst->pConvLut) {
        SetI(inst->pConvLut, s.cameraProfile);
    }
    // Presets that were not mentioned but whose intensity was: make sure the preset menu reads "Custom"
    if (git == s.params.end() && s.params.count("GrainIntensity")) SetI(inst->pGrainPreset, 7);
    if (hit == s.params.end() && (s.params.count("HaloIntensity") || s.params.count("HaloDiffusion"))) SetI(inst->pHaloPreset, 4);
}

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
        static const char *movP[] = {kParamMovieRef, kParamMovieIntensity, kParamMovieWarmth, kParamMovieSkinProtect,
                                     kParamMovieHighlightRoll, kParamMovieShadowLift};
        static const char *basicP[] = {kParamExposure, kParamTemperature, kParamTint, kParamSaturation, kParamContrast, kParamHighlights,
                                       kParamShadows, kParamMidtones, kParamFade, kParamColourRichness, kParamBleachBypass, kParamBasicIntensity};
        static const char *bwP[] = {kParamBWPreset, kParamBlackPoint, kParamWhitePoint, kParamColorMode, kParamBWIntensity};
        static const char *finP[] = {kParamFinishingProfile, kParamFinishingIntensity};
        static const char *splitP[] = {kParamSplitHighHue, kParamSplitHighSat, kParamSplitMidHue, kParamSplitMidSat,
                                       kParamSplitShadowHue, kParamSplitShadowSat, kParamSplitBalance, kParamFilmDensity, kParamSplitIntensity};
        static const char *skinP[] = {kParamSkinPreset, kParamSkinProtection, kParamSkinHueShift, kParamSkinSmoothness, kParamSkinIntensity};
        static const char *punchP[] = {kParamPunchPreset, kParamRedBoost, kParamGreenBoost, kParamBlueBoost, kParamCyanBoost, kParamMagentaBoost, kParamYellowBoost, kParamPunchIntensity};
        static const char *vigP[] = {kParamVigAmount, kParamVigSize, kParamVigFeather, kParamVigRoundness, kParamVigCenterX, kParamVigCenterY};
        static const char *grainP[] = {kParamGrainPreset, kParamGrainSize, kParamGrainRoughness, kParamGrainShadows, kParamGrainMidtones, kParamGrainHighlights, kParamGrainIntensity};
        static const char *haloP[] = {kParamHaloPreset, kParamHaloThreshold, kParamHaloSpread, kParamHaloSmoothness, kParamHaloInnerGlow, kParamHaloDiffusion, kParamHaloIntensity};
        const ModuleMap modules[] = {
            {movP, 6, inst->pMovieEnable}, {basicP, 12, inst->pBasicEnable}, {bwP, 5, inst->pBWEnable}, {finP, 2, inst->pFinEnable},
            {splitP, 9, inst->pSplitEnable}, {skinP, 5, inst->pSkinEnable}, {punchP, 8, inst->pPunchEnable},
            {vigP, 6, inst->pVigEnable}, {grainP, 7, inst->pGrainEnable}, {haloP, 7, inst->pHaloEnable},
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
        SetD(inst->pHigh, 0.0); SetD(inst->pShadows, 0.0); SetD(inst->pMidtones, 0.0);
        SetD(inst->pFade, 0.0); SetD(inst->pRich, 0.0); SetD(inst->pBleach, 0.0); SetD(inst->pBasicInt, 100.0);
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
        ApplyGrainPreset(inst, preset);
    } else if (userEdit && std::strcmp(paramName, kParamHaloPreset) == 0) {
        int preset = 0; gParamSuite->paramGetValue(inst->pHaloPreset, &preset);
        ApplyHaloPreset(inst, preset);
    } else if (std::strcmp(paramName, kParamMovieAutoMatch) == 0) {
        OfxTime time = 0.0;
        gPropSuite->propGetDouble(inArgs, kOfxPropTime, 0, &time);
        std::vector<Chroma::FrameSnapshot> frames;
        if (!GrabFramesForAi(inst, time, frames) || frames.empty()) {
            SetAiStatus(inst, Chroma::T("Play or step one frame in the viewer, then click Auto-Match again."));
        } else {
            Chroma::FrameSnapshot snapConv = frames[0];
            Chroma::FrameStats rawStats = Chroma::ComputeFrameStats(snapConv);
            int curConv = FetchInt(inst->pConvLut, time, 0);
            int outGamma = FetchInt(inst->pConvOut, time, 0);
            if (curConv == 0 && rawStats.looksLikeLog) {
                curConv = 1; // Default to Apple iPhone Log if unmistakably flat log
                SetI(inst->pConvLut, curConv);
            }
            if (curConv > 0) ConvertSnapshot(snapConv, curConv, outGamma);
            Chroma::FrameStats stats = Chroma::ComputeFrameStats(snapConv);
            if (stats.p50 > 0.05f && stats.p50 < 0.95f) {
                double ev = std::log2(0.42 / (double)stats.p50) * 0.65;
                if (ev > 2.5) ev = 2.5;
                if (ev < -2.5) ev = -2.5;
                SetD(inst->pExp, ev);
            }
            SetD(inst->pTemp, Chroma::clampf(stats.neutralizeTemperature, -25.0f, 25.0f));
            SetD(inst->pTint, Chroma::clampf(stats.neutralizeTint, -18.0f, 18.0f));
            SetD(inst->pCont, (stats.contrast < 0.45f) ? 1.18 : 1.04);
            SetD(inst->pHigh, (stats.p99 > 0.94f) ? -25.0 : 0.0);
            SetD(inst->pShadows, (stats.p1 < 0.03f && stats.p50 < 0.35f) ? 15.0 : 0.0);
            SetI(inst->pBasicEnable, 1);
            SetI(inst->pMovieEnable, 1);
            SetD(inst->pMovieSkinProtect, 75.0);
            SetD(inst->pMovieHighlightRoll, (stats.p99 > 0.90f) ? 45.0 : 30.0);
            int movIdx = FetchInt(inst->pMovieRef, time, 0);
            if (movIdx <= 0) {
                movIdx = 1; // Default to Oppenheimer
                SetI(inst->pMovieRef, movIdx);
            }
            std::string movName = (movIdx > 0 && movIdx <= Chroma::MovieReferenceCount()) ?
                                  Chroma::MovieReferenceNames()[movIdx] : "Oppenheimer";
            std::string msg = std::string(Chroma::T("Auto-Match applied: ")) + movName;
            SetAiStatus(inst, msg);
        }
    } else if (userEdit && std::strcmp(paramName, kParamAiProvider) == 0) {
        int pr = 0; gParamSuite->paramGetValue(inst->pAiProvider, &pr);
        if (pr == 0) { // OpenAI
            if (inst->pAiBaseUrl) gParamSuite->paramSetValue(inst->pAiBaseUrl, "https://api.openai.com/v1");
            if (inst->pAiModel) gParamSuite->paramSetValue(inst->pAiModel, "gpt-4o-mini");
            SetAiStatus(inst, Chroma::T("Provider: OpenAI (gpt-4o-mini). Introduce tu clave de OpenAI."));
        } else if (pr == 1) { // MiniMax
            if (inst->pAiBaseUrl) gParamSuite->paramSetValue(inst->pAiBaseUrl, "https://api.minimax.io/v1");
            if (inst->pAiModel) gParamSuite->paramSetValue(inst->pAiModel, "MiniMax-M3.1-Flash");
            SetAiStatus(inst, Chroma::T("Provider: MiniMax (M3.1-Flash). Nota: requiere saldo activo en minimax.io."));
        } else if (pr == 2) { // Groq (Fast & Free tier)
            if (inst->pAiBaseUrl) gParamSuite->paramSetValue(inst->pAiBaseUrl, "https://api.groq.com/openai/v1");
            if (inst->pAiModel) gParamSuite->paramSetValue(inst->pAiModel, "llama-3.3-70b-versatile");
            SetAiStatus(inst, Chroma::T("Provider: Groq (Llama-3.3-70b ultra rápido). Introduce tu API key de console.groq.com."));
        } else { // Ollama / Local
            if (inst->pAiBaseUrl) gParamSuite->paramSetValue(inst->pAiBaseUrl, "http://localhost:11434/v1");
            if (inst->pAiModel) gParamSuite->paramSetValue(inst->pAiModel, "llama3.2-vision");
            SetAiStatus(inst, Chroma::T("Provider: Local Ollama (100% offline y gratis en http://localhost:11434/v1)."));
        }
    } else if (std::strcmp(paramName, kParamAiGeneratePrompt) == 0) {
        OfxTime time = 0.0;
        gPropSuite->propGetDouble(inArgs, kOfxPropTime, 0, &time);
        std::string context = Chroma::TrimQuotesAndSpaces(FetchString(inst->pAiContext, 0.0));
        if (context.empty()) {
            SetAiStatus(inst, Chroma::T("Escribe tus indicaciones en 'Context for the AI' (ej: 'Look The Batman oscuro para iPhone Log')."));
        } else {
            std::vector<Chroma::FrameSnapshot> frames;
            GrabFramesForAi(inst, time, frames);
            int curConv = FetchInt(inst->pConvLut, time, 0);
            int outGamma = FetchInt(inst->pConvOut, time, 0);
            Chroma::FrameStats stats;
            const Chroma::FrameStats *statsPtr = nullptr;
            if (!frames.empty() && frames[0].Valid()) {
                Chroma::FrameSnapshot snap = frames[0];
                if (curConv > 0) ConvertSnapshot(snap, curConv, outGamma);
                stats = Chroma::ComputeFrameStats(snap);
                statsPtr = &stats;
            }
            int styleIdx = FetchInt(inst->pAiStyle, 0.0, 0);
            Chroma::AiStyle style = (styleIdx >= 0 && styleIdx < (int)Chroma::AiStyle::Count) ? (Chroma::AiStyle)styleIdx : Chroma::AiStyle::Auto;
            Chroma::AiSuggestion s = Chroma::GeneratePromptGrade(context, statsPtr, style, curConv);
            ApplyAiSuggestion(inst, s);
            std::string msg = "✓ " + s.notes;
            SetAiStatus(inst, msg);
        }
    } else if (std::strcmp(paramName, kParamAiTest) == 0) {
        Chroma::AiConfig cfg = ReadAiConfig(inst);
        if (cfg.apiKey.empty() && cfg.baseUrl.find("localhost") == std::string::npos && cfg.baseUrl.find("127.0.0.1") == std::string::npos) {
            SetAiStatus(inst, Chroma::T("Introduce primero tu clave API (o usa el botón 'Generar desde Prompt Offline' sin clave)."));
        } else {
            SetAiStatus(inst, Chroma::T("Testing connection..."));
            Chroma::AiResult r = Chroma::AiTestConnection(cfg);
            if (r.ok) SetAiStatus(inst, std::string(Chroma::T("Connection OK")) + " - " + r.modelUsed + " - " + std::to_string(r.latencyMs) + " ms");
            else SetAiStatus(inst, std::string(Chroma::T("Connection failed")) + ": " + r.error);
        }
    } else if (std::strcmp(paramName, kParamAiSaveKey) == 0) {
        Chroma::AiConfig cfg = ReadAiConfig(inst);
        std::string err;
        if (cfg.apiKey.empty() && cfg.baseUrl.find("localhost") == std::string::npos) SetAiStatus(inst, Chroma::T("Enter your API key first (or save one on this computer)."));
        else if (Chroma::SaveAiConfig(cfg, &err)) SetAiStatus(inst, std::string(Chroma::T("Saved to")) + " " + Chroma::AiConfigPath());
        else SetAiStatus(inst, std::string(Chroma::T("Could not save")) + ": " + err);
    } else if (std::strcmp(paramName, kParamAiAnalyze) == 0) {
        Chroma::AiConfig cfg = ReadAiConfig(inst);
        OfxTime time = 0.0;
        gPropSuite->propGetDouble(inArgs, kOfxPropTime, 0, &time);
        std::string context = Chroma::TrimQuotesAndSpaces(FetchString(inst->pAiContext, 0.0));

        if (cfg.apiKey.empty() && cfg.baseUrl.find("localhost") == std::string::npos && cfg.baseUrl.find("127.0.0.1") == std::string::npos) {
            // No API key provided: automatically run the built-in Intelligent Color Engine!
            std::vector<Chroma::FrameSnapshot> frames;
            GrabFramesForAi(inst, time, frames);
            int curConv = FetchInt(inst->pConvLut, time, 0);
            int outGamma = FetchInt(inst->pConvOut, time, 0);
            Chroma::FrameStats stats;
            const Chroma::FrameStats *statsPtr = nullptr;
            if (!frames.empty() && frames[0].Valid()) {
                Chroma::FrameSnapshot snap = frames[0];
                if (curConv > 0) ConvertSnapshot(snap, curConv, outGamma);
                stats = Chroma::ComputeFrameStats(snap);
                statsPtr = &stats;
            }
            int styleIdx = FetchInt(inst->pAiStyle, 0.0, 0);
            Chroma::AiStyle style = (styleIdx >= 0 && styleIdx < (int)Chroma::AiStyle::Count) ? (Chroma::AiStyle)styleIdx : Chroma::AiStyle::Auto;
            Chroma::AiSuggestion s = Chroma::GeneratePromptGrade(context, statsPtr, style, curConv);
            ApplyAiSuggestion(inst, s);
            std::string msg = "✓ Sin API: Se aplicó gradación inteligente con Motor Offline Chroma Pro: " + s.notes;
            SetAiStatus(inst, msg);
        } else {
            std::vector<Chroma::FrameSnapshot> frames;
            if (!GrabFramesForAi(inst, time, frames)) {
                SetAiStatus(inst, Chroma::T("No frame captured yet: play or step one frame in the viewer, then click again."));
            } else {
                int conv = FetchInt(inst->pConvLut, time, 0);
                int outGamma = FetchInt(inst->pConvOut, time, 0);
                for (auto &f : frames) ConvertSnapshot(f, conv, outGamma);
                int styleIdx = FetchInt(inst->pAiStyle, 0.0, 0);
                Chroma::AiStyle style = (styleIdx >= 0 && styleIdx < (int)Chroma::AiStyle::Count) ? (Chroma::AiStyle)styleIdx : Chroma::AiStyle::Auto;
                std::string lang = (Chroma::CurrentUiLanguage() == Chroma::Lang::Spanish) ? "es" : "en";
                SetAiStatus(inst, Chroma::T("Analyzing frame..."));
                Chroma::AiResult r = Chroma::AiAnalyzeFrame(cfg, frames, style, conv, lang, context);
                if (!r.ok) {
                    SetAiStatus(inst, std::string(Chroma::T("Analysis failed")) + ": " + r.error);
                } else {
                    std::string msg;
                    if (conv == 0 && r.suggestion.cameraProfile > 0) {
                        SetI(inst->pConvLut, r.suggestion.cameraProfile);
                        msg += std::string(Chroma::T("Camera conversion set to")) + " " + Chroma::CameraProfileName(r.suggestion.cameraProfile) + ". ";
                    } else if (r.suggestion.looksLikeLog && conv == 0) {
                        msg += std::string(Chroma::T("Looks like LOG footage: choose the camera profile in Conversion LUT")) +
                               (r.suggestion.cameraGuess.empty() ? "" : " (" + r.suggestion.cameraGuess + ")") + ". ";
                    }
                    ApplyAiSuggestion(inst, r.suggestion);
                    auto lk = r.suggestion.params.find("CreativeLUT");
                    if (lk != r.suggestion.params.end() && lk->second > 0 && lk->second <= Chroma::CreativeLookCount())
                        msg += std::string(Chroma::T("Look")) + ": " + Chroma::CreativeLookNames()[(size_t)lk->second] + ". ";
                    msg += std::string(Chroma::T("Applied")) + " (" + std::to_string(r.suggestion.params.size()) + " " +
                           Chroma::T("settings") + ", " + std::to_string(frames.size()) + " " + Chroma::T("frames") + ", " +
                           std::to_string(r.latencyMs / 1000) + " s). " + r.suggestion.notes;
                    SetAiStatus(inst, msg);
                }
                {
                    std::lock_guard<std::mutex> lock(inst->aiMutex);
                    inst->aiCaptureWanted = false;
                }
            }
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
// The AI assistant needs a recent thumbnail of the source, not one per frame. Reading a frame
// back from the GPU costs far more than rendering it, so a snapshot is only taken when asked
// for, when there is none yet, or when the user is parked on a frame (same frame rendered
// again, or the first render after a pause) - never during continuous playback.
static bool WantAiSnapshot(PluginInstance *inst, OfxTime time) {
    auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(inst->aiMutex);
    bool sameFrameAgain = std::fabs(time - inst->lastRenderTime) <= 1e-4;
    bool afterPause = (now - inst->lastRenderWall) > std::chrono::milliseconds(500);
    inst->lastRenderTime = time;
    inst->lastRenderWall = now;
    if (inst->aiCaptureWanted || !inst->aiSnapshot.Valid()) return true;
    if (std::fabs(time - inst->aiSnapshotTime) <= 1e-4) return false;
    return sameFrameAgain || afterPause;
}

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
    std::shared_ptr<Chroma::Lut3D> lut = GetBakedLut(cp);
    const Chroma::Lut3D *lutPtr = lut.get();

    // Geometry for spatial modules: use the full source frame, not just the render window
    int frameW = src.bounds.x2 - src.bounds.x1;
    int frameH = src.bounds.y2 - src.bounds.y1;
    if (frameW <= 0 || frameH <= 0) { frameW = win.x2 - win.x1; frameH = win.y2 - win.y1; }
    float aspect = (float)frameW / (float)std::max(1, frameH);
    float grainScale = std::max(0.5f, (float)frameH / 1080.0f);
    int frame = (int)std::lround(time);
    const bool wantSnapshot = WantAiSnapshot(inst, time);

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
            gp.haloDiff = Chroma::clampf(sp.haloDiff / 100.0f) * 0.65f;

            std::string err;
            bool ok = false;
#if defined(__APPLE__)
            ok = Chroma::MetalRenderFrame(queue, src.data, dst.data, gp, lutPtr, cp.Hash(), &err);
#else
            ok = Chroma::OpenCLRenderFrame(queue, src.data, dst.data, gp, lutPtr, cp.Hash(), &err);
#endif
            // AI snapshot of the source (captures automatically on first render or frame time change)
            const bool wantSnap = wantSnapshot;
            if (ok && wantSnap && frameW > 0 && frameH > 0) {
                std::vector<float> host;
                size_t bytes = (size_t)frameH * (size_t)src.rowBytes;
#if defined(__APPLE__)
                bool got = Chroma::MetalReadBuffer(queue, src.data, bytes, host);
#else
                bool got = Chroma::OpenCLReadBuffer(queue, src.data, bytes, host);
#endif
                if (got && host.size() >= (size_t)frameH * (src.rowBytes / sizeof(float))) {
                    Chroma::FrameSnapshot snap;
                    Chroma::BuildSnapshot(host.data(), frameW, frameH, src.rowBytes / (int)sizeof(float), src.channels, true, 320, snap);
                    std::lock_guard<std::mutex> lock(inst->aiMutex);
                    inst->aiSnapshot = snap;
                    inst->aiSnapshotTime = time;
                    inst->aiCaptureWanted = false;
                }
            }
            gEffectSuite->clipReleaseImage(srcImg);
            gEffectSuite->clipReleaseImage(dstImg);
            return ok ? kOfxStatOK : kOfxStatFailed;
        }
    }

    // Pass 1: colour LUT + vignette + grain
    const bool fastLut = lutPtr && lutPtr->IsUnit3D();
    const int srcCh = src.channels, dstCh = dst.channels;
    // Part of the window that is covered by the source; everything else is transparent black
    const int sx1 = std::max(win.x1, src.bounds.x1), sx2 = std::min(win.x2, src.bounds.x2);
    ParallelFor([&](int task, int count) {
        int H = win.y2 - win.y1;
        int per = (H + count - 1) / count;
        int y0 = win.y1 + task * per;
        int y1 = std::min(win.y2, y0 + per);
        for (int y = y0; y < y1; ++y) {
            float ny = ((float)(y - src.bounds.y1) + 0.5f) / (float)frameH;
            // OFX images are bottom-up; vignette centre Y is expressed top-down like the UI
            ny = 1.0f - ny;
            const bool rowInside = y >= src.bounds.y1 && y < src.bounds.y2;
            float *d = dst.Pixel(win.x1, y);
            const float *s = (rowInside && sx1 < sx2) ? src.Pixel(sx1, y) : nullptr;
            for (int x = win.x1; x < win.x2; ++x, d += dstCh) {
                float rgb[3] = {0.0f, 0.0f, 0.0f};
                float a = 0.0f;
                if (s && x >= sx1 && x < sx2) {
                    rgb[0] = s[0]; rgb[1] = s[1]; rgb[2] = s[2];
                    a = (srcCh == 4) ? s[3] : 1.0f;
                    s += srcCh;
                }

                if (fastLut) {
                    lutPtr->SampleUnit(rgb[0], rgb[1], rgb[2], rgb);
                } else if (lutPtr) {
                    Chroma::RGBColor c = lutPtr->SampleTetrahedral(rgb[0], rgb[1], rgb[2]);
                    rgb[0] = c.r; rgb[1] = c.g; rgb[2] = c.b;
                }

                if (sp.doVig) {
                    float nx = ((float)(x - src.bounds.x1) + 0.5f) / (float)frameW;
                    Chroma::RGBColor c = Chroma::ApplyAdvancedVignette(Chroma::RGBColor(rgb[0], rgb[1], rgb[2], a), nx, ny, aspect,
                        sp.vigAmount, sp.vigSize, sp.vigFeather, sp.vigRound, sp.vigCX, sp.vigCY);
                    rgb[0] = c.r; rgb[1] = c.g; rgb[2] = c.b;
                }

                if (sp.doGrain) {
                    Chroma::RGBColor c = Chroma::ApplyFilmGrain(Chroma::RGBColor(rgb[0], rgb[1], rgb[2], a), x - src.bounds.x1,
                        y - src.bounds.y1, frame, sp.grain, grainScale);
                    rgb[0] = c.r; rgb[1] = c.g; rgb[2] = c.b;
                }

                d[0] = rgb[0]; d[1] = rgb[1]; d[2] = rgb[2];
                if (dstCh == 4) d[3] = a;
            }
        }
    });

    // AI snapshot of the source (CPU path; captures automatically on first render or frame time change)
    {
        const bool wantSnap = wantSnapshot;
        if (wantSnap && frameW > 0 && frameH > 0 && src.rowBytes > 0) {
            Chroma::FrameSnapshot snap;
            Chroma::BuildSnapshot(src.data, frameW, frameH, src.rowBytes / (int)sizeof(float), src.channels, true, 320, snap);
            std::lock_guard<std::mutex> lock(inst->aiMutex);
            inst->aiSnapshot = snap;
            inst->aiSnapshotTime = time;
            inst->aiCaptureWanted = false;
        }
    }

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
            Chroma::BakeCache::Instance().Clear();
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
