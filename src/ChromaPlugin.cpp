#include "ChromaPlugin.h"
#include <cstring>
#include <vector>
#include <string>
#include <algorithm>
#include <cmath>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#endif

static OfxHost *gHost = nullptr;
static OfxPropertySuiteV1 *gPropSuite = nullptr;
static OfxParameterSuiteV1 *gParamSuite = nullptr;
static OfxImageEffectSuiteV1 *gEffectSuite = nullptr;
static OfxMultiThreadSuiteV1 *gThreadSuite = nullptr;
static OfxMemorySuiteV1 *gMemorySuite = nullptr;

// ---------------------------------------------------------------------
// Safe Parameter Retrieval Helpers (100% OpenFX Render-Safe)
// ---------------------------------------------------------------------
static inline int FetchParamInt(OfxParamHandle handle, OfxTime time, int defVal) {
    if (!handle || !gParamSuite) return defVal;
    int v = defVal;
    if (gParamSuite->paramGetValueAtTime(handle, time, &v) == kOfxStatOK) {
        return v;
    }
    return defVal;
}

static inline double FetchParamDouble(OfxParamHandle handle, OfxTime time, double defVal) {
    if (!handle || !gParamSuite) return defVal;
    double v = defVal;
    if (gParamSuite->paramGetValueAtTime(handle, time, &v) == kOfxStatOK) {
        return v;
    }
    return defVal;
}

static inline bool FetchParamBool(OfxParamHandle handle, OfxTime time, bool defVal) {
    if (!handle || !gParamSuite) return defVal;
    int v = defVal ? 1 : 0;
    if (gParamSuite->paramGetValueAtTime(handle, time, &v) == kOfxStatOK) {
        return (v != 0);
    }
    return defVal;
}

// ---------------------------------------------------------------------
// Lightweight Thread Render Context Struct (< 200 bytes)
// ---------------------------------------------------------------------
struct RenderArgs {
    PluginInstance *plugin;
    float *srcData;
    float *dstData;
    OfxRectI renderWindow;
    int srcRowBytes;
    int dstRowBytes;
    int width;
    int height;
    int channels;
    OfxTime time;

    // Fast-path cached LUT pointers
    Chroma::Lut3D *convLutPtr;
    Chroma::Lut3D *creatLut;
    Chroma::Lut3D *finLut;
    Chroma::Lut3D *customLut;

    // Snapshot parameters
    int convLut;
    int convOut;
    int creativeLut;
    float lutInt;

    bool basicEnable;
    float exp, temp, tint, sat, cont, high, fade, rich, bleach, basicInt;

    bool bwEnable;
    int bwPreset;
    float bp, wp;
    int colorMode;
    float bwInt;

    bool finEnable;
    int finProfile;
    float finInt;

    bool splitEnable;
    float splitHHue, splitHSat, splitSHue, splitSSat, splitBal, splitInt;

    bool skinEnable;
    int skinPreset;
    float skinProtect, skinHueShift, skinSmooth, skinInt;

    bool punchEnable;
    int punchPreset;
    float rBoost, gBoost, bBoost, cBoost, mBoost, yBoost, punchInt;

    bool vigEnable;
    float vigAmount, vigSize, vigFeather, vigRound, vigCX, vigCY;

    bool grainEnable;
    int grainPreset;
    float grainSize, grainRough, grainShad, grainMid, grainHigh, grainInt;

    bool haloEnable;
    int haloPreset;
    float haloThresh, haloSpread, haloSmooth, haloInner, haloInt;
    float customInt;

    // Precomputed module active flags
    bool doBasic;
    bool doBW;
    bool doCreative;
    bool doFinishing;
    bool doSplit;
    bool doSkin;
    bool doPunch;
    bool doVig;
    bool doGrain;
    bool doHalo;
    bool doCustom;
};

// ---------------------------------------------------------------------
// Worker Thread Function (SIMD-Friendly, Multi-Threaded Real-Time)
// ---------------------------------------------------------------------
static void MultiThreadRender(unsigned int threadIndex, unsigned int threadMax, void *customArg) {
    RenderArgs *args = static_cast<RenderArgs*>(customArg);
    if (!args || !args->srcData || !args->dstData) return;

    int yMin = args->renderWindow.y1;
    int yMax = args->renderWindow.y2;
    int xMin = args->renderWindow.x1;
    int xMax = args->renderWindow.x2;

    int totalLines = yMax - yMin;
    int linesPerThread = (totalLines + threadMax - 1) / threadMax;
    int startY = yMin + threadIndex * linesPerThread;
    int endY = std::min(yMax, startY + linesPerThread);

    int channels = args->channels; // 3 (RGB) or 4 (RGBA)
    int rowStrideFloats = args->dstRowBytes / sizeof(float);
    int srcStrideFloats = args->srcRowBytes / sizeof(float);

    Chroma::Lut3D *creatLut = args->creatLut;
    Chroma::Lut3D *finLut = args->finLut;
    Chroma::Lut3D *customLutPtr = args->customLut;

    for (int y = startY; y < endY; ++y) {
        float *dstPixel = args->dstData + y * rowStrideFloats + xMin * channels;
        float *srcPixel = args->srcData + y * srcStrideFloats + xMin * channels;

        float normY = (args->height > 0) ? (static_cast<float>(y) / args->height) : 0.5f;

        for (int x = xMin; x < xMax; ++x) {
            float normX = (args->width > 0) ? (static_cast<float>(x) / args->width) : 0.5f;

            float in_a = (channels == 4) ? srcPixel[3] : 1.0f;
            Chroma::RGBColor origPixel(srcPixel[0], srcPixel[1], srcPixel[2], in_a);
            Chroma::RGBColor pixel = origPixel;

            // 1. Camera Log Conversion (Apple Log, Sony, Canon, BMD, ARRI, etc.)
            if (args->convLut > 0) {
                if (args->convLutPtr) {
                    pixel = args->convLutPtr->SampleTetrahedral(pixel.r, pixel.g, pixel.b);
                } else {
                    pixel = Chroma::ConvertCameraLogToRec709(pixel, args->convLut, args->convOut);
                }
            }

            // Reference base after camera conversion (used for skin tone protection)
            Chroma::RGBColor normalizedBase = pixel;

            // 2. Basic Adjustments
            if (args->doBasic) {
                pixel = Chroma::ApplyBasicAdjustments(
                    pixel,
                    args->exp, args->temp, args->tint, args->sat, args->cont,
                    args->high, args->fade, args->rich, args->bleach, args->basicInt
                );
            }

            // 3. Black & White Point
            if (args->doBW) {
                pixel = Chroma::ApplyBlackWhitePoint(
                    pixel,
                    args->bp, args->wp, args->colorMode, args->bwInt
                );
            }

            // 4. Creative Look Emulation (3D LUT Tetrahedral Interpolation)
            if (args->doCreative && creatLut) {
                Chroma::RGBColor crPixel = creatLut->SampleTetrahedral(pixel.r, pixel.g, pixel.b);
                float blend = Chroma::clampf(args->lutInt / 100.0f);
                pixel.r = (1.0f - blend) * pixel.r + blend * crPixel.r;
                pixel.g = (1.0f - blend) * pixel.g + blend * crPixel.g;
                pixel.b = (1.0f - blend) * pixel.b + blend * crPixel.b;
            }

            // 4b. Custom LUT (3D LUT Tetrahedral Interpolation)
            if (args->doCustom && customLutPtr) {
                Chroma::RGBColor custPixel = customLutPtr->SampleTetrahedral(pixel.r, pixel.g, pixel.b);
                float cBlend = Chroma::clampf(args->customInt / 100.0f);
                pixel.r = (1.0f - cBlend) * pixel.r + cBlend * custPixel.r;
                pixel.g = (1.0f - cBlend) * pixel.g + cBlend * custPixel.g;
                pixel.b = (1.0f - cBlend) * pixel.b + cBlend * custPixel.b;
            }

            // 5. Finishing Tones (3D LUT Tetrahedral Interpolation)
            if (args->doFinishing && finLut) {
                Chroma::RGBColor finPixel = finLut->SampleTetrahedral(pixel.r, pixel.g, pixel.b);
                float fBlend = Chroma::clampf(args->finInt / 100.0f);
                pixel.r = (1.0f - fBlend) * pixel.r + fBlend * finPixel.r;
                pixel.g = (1.0f - fBlend) * pixel.g + fBlend * finPixel.g;
                pixel.b = (1.0f - fBlend) * pixel.b + fBlend * finPixel.b;
            }

            // 6. Split Toning
            if (args->doSplit) {
                pixel = Chroma::ApplySplitToning(
                    pixel,
                    args->splitHHue, args->splitHSat,
                    args->splitSHue, args->splitSSat,
                    args->splitBal, args->splitInt
                );
            }

            // 7. Skin Tones
            if (args->doSkin) {
                pixel = Chroma::ApplySkinToneProtection(
                    normalizedBase, pixel,
                    args->skinProtect, args->skinHueShift, args->skinSmooth, args->skinInt
                );
            }

            // 8. Color Punch
            if (args->doPunch) {
                pixel = Chroma::ApplyColorPunch(
                    pixel, args->punchPreset,
                    args->rBoost, args->gBoost, args->bBoost,
                    args->cBoost, args->mBoost, args->yBoost,
                    args->punchInt
                );
            }

            // 9. Advanced Vignette
            if (args->doVig) {
                pixel = Chroma::ApplyAdvancedVignette(
                    pixel, normX, normY,
                    args->vigAmount, args->vigSize, args->vigFeather, args->vigRound,
                    args->vigCX, args->vigCY
                );
            }

            // 10. Film Grain
            if (args->doGrain) {
                int frame = static_cast<int>(args->time);
                pixel = Chroma::ApplyFilmGrain(
                    pixel, x, y, frame,
                    args->grainPreset, args->grainSize, args->grainRough,
                    args->grainShad, args->grainMid, args->grainHigh, args->grainInt
                );
            }

            // 11. Halation
            if (args->doHalo) {
                Chroma::RGBColor highs = pixel;
                pixel = Chroma::ApplyHalation(
                    pixel, highs,
                    args->haloThresh, args->haloSpread, args->haloSmooth,
                    args->haloInner, 1.0f, args->haloInt
                );
            }

            // Write output (RGB or RGBA)
            dstPixel[0] = pixel.r;
            dstPixel[1] = pixel.g;
            dstPixel[2] = pixel.b;
            if (channels == 4) {
                dstPixel[3] = pixel.a;
            }

            srcPixel += channels;
            dstPixel += channels;
        }
    }
}

// ---------------------------------------------------------------------
// Plugin Action Implementations
// ---------------------------------------------------------------------

static OfxStatus ActionDescribe(OfxImageEffectHandle effect) {
    OfxPropertySetHandle effectProps;
    gEffectSuite->getPropertySet(effect, &effectProps);

    gPropSuite->propSetString(effectProps, kOfxPropLabel, 0, "Chroma Pro");
    gPropSuite->propSetString(effectProps, kOfxPropShortLabel, 0, "Chroma Pro");
    gPropSuite->propSetString(effectProps, kOfxPropLongLabel, 0, "Chroma Pro Suite");
    gPropSuite->propSetString(effectProps, kOfxPropPluginDescription, 0, "Professional Color Grading & Camera Log Transform");
    gPropSuite->propSetString(effectProps, kOfxImageEffectPluginPropGrouping, 0, "Color");
    gPropSuite->propSetString(effectProps, kOfxImageEffectPropSupportedContexts, 0, kOfxImageEffectContextFilter);
    gPropSuite->propSetString(effectProps, kOfxImageEffectPropSupportedContexts, 1, kOfxImageEffectContextGeneral);
    gPropSuite->propSetInt(effectProps, kOfxImageEffectPluginPropSingleInstance, 0, 0);

    return kOfxStatOK;
}

static OfxStatus ActionDescribeInContext(OfxImageEffectHandle effect, OfxPropertySetHandle inArgs) {
    OfxPropertySetHandle effectProps;
    gEffectSuite->getPropertySet(effect, &effectProps);
    gPropSuite->propSetInt(effectProps, kOfxImageEffectPropSupportsTiles, 0, 1);
    gPropSuite->propSetInt(effectProps, kOfxImageEffectPropSupportsMultiResolution, 0, 1);
    gPropSuite->propSetInt(effectProps, kOfxImageEffectPropSupportsMultipleClipDepths, 0, 0);

    OfxPropertySetHandle clipProps;
    gEffectSuite->clipDefine(effect, kOfxImageEffectSimpleSourceClipName, &clipProps);
    gPropSuite->propSetString(clipProps, kOfxImageEffectPropSupportedComponents, 0, kOfxImageComponentRGBA);
    gPropSuite->propSetString(clipProps, kOfxImageEffectPropSupportedComponents, 1, kOfxImageComponentRGB);
    gPropSuite->propSetString(clipProps, kOfxImageEffectPropSupportedPixelDepths, 0, kOfxBitDepthFloat);

    gEffectSuite->clipDefine(effect, kOfxImageEffectOutputClipName, &clipProps);
    gPropSuite->propSetString(clipProps, kOfxImageEffectPropSupportedComponents, 0, kOfxImageComponentRGBA);
    gPropSuite->propSetString(clipProps, kOfxImageEffectPropSupportedComponents, 1, kOfxImageComponentRGB);
    gPropSuite->propSetString(clipProps, kOfxImageEffectPropSupportedPixelDepths, 0, kOfxBitDepthFloat);

    OfxParamSetHandle paramSet = nullptr;
    gEffectSuite->getParamSet(effect, &paramSet);
    if (!paramSet) {
        paramSet = (OfxParamSetHandle)effect;
    }

    OfxPropertySetHandle pProps;

    // -----------------------------------------------------------------
    // Group: LUTs
    // -----------------------------------------------------------------
    gParamSuite->paramDefine(paramSet, kOfxParamTypeGroup, kParamGroupLuts, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "LUTs");
    gPropSuite->propSetInt(pProps, kOfxParamPropGroupOpen, 0, 1);

    // Conversion LUT
    gParamSuite->paramDefine(paramSet, kOfxParamTypeChoice, kParamConversionLut, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Conversion LUT");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupLuts);
    const char *camOptions[] = {
        "None",
        "Apple iPhone Log (ProRes)",
        "Sony S-Log3 (S-Gamut3.Cine)",
        "Sony S-Log2",
        "Canon C-Log",
        "Canon C-Log2 (Cinema Gamut)",
        "Canon C-Log3 (Cinema Gamut)",
        "Panasonic V-Log (V-Gamut)",
        "Blackmagic Film Gen 5",
        "Blackmagic Film Gen 4",
        "Fujifilm F-Log",
        "Fujifilm F-Log2",
        "DJI D-Log",
        "DJI D-Log M",
        "ARRI LogC3",
        "ARRI LogC4",
        "RED Log3G10",
        "Nikon N-Log"
    };
    for (int i = 0; i < 18; ++i) {
        gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, i, camOptions[i]);
    }
    gPropSuite->propSetInt(pProps, kOfxParamPropDefault, 0, 0);

    // Conversion Output
    gParamSuite->paramDefine(paramSet, kOfxParamTypeChoice, kParamConversionOutput, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Conversion output");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupLuts);
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 0, "Rec709 Gamma 2.4");
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 1, "Rec709 Gamma 2.2");
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 2, "Rec709 Standard OETF");
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 3, "sRGB");
    gPropSuite->propSetInt(pProps, kOfxParamPropDefault, 0, 0);

    // Creative LUT
    gParamSuite->paramDefine(paramSet, kOfxParamTypeChoice, kParamCreativeLut, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Creative LUT");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupLuts);
    const auto& cNames = Chroma::LutManager::Instance().GetCreativeLutNames();
    for (size_t i = 0; i < cNames.size(); ++i) {
        gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, static_cast<int>(i), cNames[i].c_str());
    }
    gPropSuite->propSetInt(pProps, kOfxParamPropDefault, 0, 0);

    // Prev / Next LUT buttons
    gParamSuite->paramDefine(paramSet, kOfxParamTypePushButton, kParamPrevLut, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Prev LUT");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupLuts);

    gParamSuite->paramDefine(paramSet, kOfxParamTypePushButton, kParamNextLut, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Next LUT");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupLuts);

    // Intensity
    gParamSuite->paramDefine(paramSet, kOfxParamTypeDouble, kParamLutIntensity, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Intensity");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupLuts);
    gPropSuite->propSetDouble(pProps, kOfxParamPropDefault, 0, 100.0);
    gPropSuite->propSetDouble(pProps, kOfxParamPropDisplayMin, 0, 0.0);
    gPropSuite->propSetDouble(pProps, kOfxParamPropDisplayMax, 0, 200.0);

    // -----------------------------------------------------------------
    // Group: Basic Adjustments
    // -----------------------------------------------------------------
    gParamSuite->paramDefine(paramSet, kOfxParamTypeGroup, kParamGroupBasic, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Basic Adjustments");
    gPropSuite->propSetInt(pProps, kOfxParamPropGroupOpen, 0, 0);

    gParamSuite->paramDefine(paramSet, kOfxParamTypeBoolean, kParamBasicEnable, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Enable");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupBasic);
    gPropSuite->propSetInt(pProps, kOfxParamPropDefault, 0, 1);

    auto defSlider = [&](const char* name, const char* label, const char* group, double def, double minD, double maxD) {
        gParamSuite->paramDefine(paramSet, kOfxParamTypeDouble, name, &pProps);
        gPropSuite->propSetString(pProps, kOfxPropLabel, 0, label);
        gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, group);
        gPropSuite->propSetDouble(pProps, kOfxParamPropDefault, 0, def);
        gPropSuite->propSetDouble(pProps, kOfxParamPropDisplayMin, 0, minD);
        gPropSuite->propSetDouble(pProps, kOfxParamPropDisplayMax, 0, maxD);
    };

    defSlider(kParamExposure, "Exposure", kParamGroupBasic, 0.0, -5.0, 5.0);
    defSlider(kParamTemperature, "Temperature", kParamGroupBasic, 0.0, -100.0, 100.0);
    defSlider(kParamTint, "Tint", kParamGroupBasic, 0.0, -100.0, 100.0);
    defSlider(kParamSaturation, "Saturation", kParamGroupBasic, 1.0, 0.0, 2.0);
    defSlider(kParamContrast, "Contrast", kParamGroupBasic, 1.0, 0.0, 2.0);
    defSlider(kParamHighlights, "Highlights", kParamGroupBasic, 0.0, -100.0, 100.0);
    defSlider(kParamFade, "Fade", kParamGroupBasic, 0.0, 0.0, 100.0);
    defSlider(kParamColourRichness, "Colour Richness", kParamGroupBasic, 0.0, 0.0, 100.0);
    defSlider(kParamBleachBypass, "Bleach Bypass", kParamGroupBasic, 0.0, 0.0, 100.0);
    defSlider(kParamBasicIntensity, "Intensity", kParamGroupBasic, 100.0, 0.0, 100.0);

    gParamSuite->paramDefine(paramSet, kOfxParamTypePushButton, kParamResetBasic, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Reset Basic Adjustments");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupBasic);

    // -----------------------------------------------------------------
    // Group: Black & White Point
    // -----------------------------------------------------------------
    gParamSuite->paramDefine(paramSet, kOfxParamTypeGroup, kParamGroupBW, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Black & White Point");
    gPropSuite->propSetInt(pProps, kOfxParamPropGroupOpen, 0, 0);

    gParamSuite->paramDefine(paramSet, kOfxParamTypeBoolean, kParamBWEnable, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Enable");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupBW);
    gPropSuite->propSetInt(pProps, kOfxParamPropDefault, 0, 1);

    gParamSuite->paramDefine(paramSet, kOfxParamTypeChoice, kParamBWPreset, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Preset");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupBW);
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 0, "Custom");
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 1, "Deep Film Blacks");
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 2, "Soft Shadows");
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 3, "Super Clean Whites");

    defSlider(kParamBlackPoint, "Black Point", kParamGroupBW, 0.0, -50.0, 50.0);
    defSlider(kParamWhitePoint, "White Point", kParamGroupBW, 0.0, -50.0, 50.0);

    gParamSuite->paramDefine(paramSet, kOfxParamTypeChoice, kParamColorMode, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Color Mode");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupBW);
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 0, "Normal");
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 1, "Luma Only");
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 2, "Hue Preserved");

    defSlider(kParamBWIntensity, "Intensity", kParamGroupBW, 100.0, 0.0, 200.0);

    gParamSuite->paramDefine(paramSet, kOfxParamTypePushButton, kParamResetBW, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Reset Black White Point");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupBW);

    // -----------------------------------------------------------------
    // Group: Custom LUT
    // -----------------------------------------------------------------
    gParamSuite->paramDefine(paramSet, kOfxParamTypeGroup, kParamGroupCustom, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Custom LUT");
    gPropSuite->propSetInt(pProps, kOfxParamPropGroupOpen, 0, 0);

    gParamSuite->paramDefine(paramSet, kOfxParamTypeString, kParamCustomLutFile, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "File Name");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupCustom);
    gPropSuite->propSetString(pProps, kOfxParamPropStringMode, 0, kOfxParamStringIsFilePath);

    gParamSuite->paramDefine(paramSet, kOfxParamTypePushButton, kParamLoadCustomLut, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Load Custom LUT...");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupCustom);

    gParamSuite->paramDefine(paramSet, kOfxParamTypePushButton, kParamCustomPrevLut, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Prev LUT");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupCustom);

    gParamSuite->paramDefine(paramSet, kOfxParamTypePushButton, kParamCustomNextLut, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Next LUT");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupCustom);

    defSlider(kParamCustomIntensity, "Intensity", kParamGroupCustom, 100.0, 0.0, 100.0);

    // -----------------------------------------------------------------
    // Group: Finishing Tones
    // -----------------------------------------------------------------
    gParamSuite->paramDefine(paramSet, kOfxParamTypeGroup, kParamGroupFinishing, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Finishing Tones");
    gPropSuite->propSetInt(pProps, kOfxParamPropGroupOpen, 0, 0);

    gParamSuite->paramDefine(paramSet, kOfxParamTypeBoolean, kParamFinishingEnable, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Enable");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupFinishing);
    gPropSuite->propSetInt(pProps, kOfxParamPropDefault, 0, 1);

    gParamSuite->paramDefine(paramSet, kOfxParamTypeChoice, kParamFinishingProfile, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Profile");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupFinishing);
    const auto& fNames = Chroma::LutManager::Instance().GetFinishingNames();
    for (size_t i = 0; i < fNames.size(); ++i) {
        gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, static_cast<int>(i), fNames[i].c_str());
    }

    defSlider(kParamFinishingIntensity, "Intensity", kParamGroupFinishing, 100.0, 0.0, 100.0);

    // -----------------------------------------------------------------
    // Group: Split Tone
    // -----------------------------------------------------------------
    gParamSuite->paramDefine(paramSet, kOfxParamTypeGroup, kParamGroupSplit, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Split Tone");
    gPropSuite->propSetInt(pProps, kOfxParamPropGroupOpen, 0, 0);

    gParamSuite->paramDefine(paramSet, kOfxParamTypeBoolean, kParamSplitEnable, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Enable");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupSplit);
    gPropSuite->propSetInt(pProps, kOfxParamPropDefault, 0, 1);

    defSlider(kParamSplitHighHue, "Highlight Hue", kParamGroupSplit, 40.0, 0.0, 360.0);
    defSlider(kParamSplitHighSat, "Highlight Saturation", kParamGroupSplit, 0.0, 0.0, 100.0);
    defSlider(kParamSplitShadowHue, "Shadow Hue", kParamGroupSplit, 210.0, 0.0, 360.0);
    defSlider(kParamSplitShadowSat, "Shadow Saturation", kParamGroupSplit, 0.0, 0.0, 100.0);
    defSlider(kParamSplitBalance, "Balance", kParamGroupSplit, 0.0, -100.0, 100.0);
    defSlider(kParamSplitIntensity, "Intensity", kParamGroupSplit, 100.0, 0.0, 100.0);

    // -----------------------------------------------------------------
    // Group: Skin Tones
    // -----------------------------------------------------------------
    gParamSuite->paramDefine(paramSet, kOfxParamTypeGroup, kParamGroupSkin, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Skin Tones");
    gPropSuite->propSetInt(pProps, kOfxParamPropGroupOpen, 0, 0);

    gParamSuite->paramDefine(paramSet, kOfxParamTypeBoolean, kParamSkinEnable, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Enable");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupSkin);
    gPropSuite->propSetInt(pProps, kOfxParamPropDefault, 0, 1);

    gParamSuite->paramDefine(paramSet, kOfxParamTypeChoice, kParamSkinPreset, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Skin Preset");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupSkin);
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 0, "Natural Warmth");
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 1, "Golden Glow");
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 2, "Fair Skin");
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 3, "Deep Tone");
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 4, "Rose Tint");

    defSlider(kParamSkinProtection, "Skin Protection", kParamGroupSkin, 0.0, 0.0, 100.0);
    defSlider(kParamSkinHueShift, "Skin Hue Shift", kParamGroupSkin, 0.0, -50.0, 50.0);
    defSlider(kParamSkinSmoothness, "Skin Smoothness", kParamGroupSkin, 0.0, 0.0, 100.0);
    defSlider(kParamSkinIntensity, "Intensity", kParamGroupSkin, 100.0, 0.0, 100.0);

    // -----------------------------------------------------------------
    // Group: Color Punch
    // -----------------------------------------------------------------
    gParamSuite->paramDefine(paramSet, kOfxParamTypeGroup, kParamGroupPunch, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Color Punch");
    gPropSuite->propSetInt(pProps, kOfxParamPropGroupOpen, 0, 0);

    gParamSuite->paramDefine(paramSet, kOfxParamTypeBoolean, kParamPunchEnable, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Enable");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupPunch);
    gPropSuite->propSetInt(pProps, kOfxParamPropDefault, 0, 1);

    gParamSuite->paramDefine(paramSet, kOfxParamTypeChoice, kParamPunchPreset, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Preset");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupPunch);
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 0, "Custom");
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 1, "Vivid Punch");
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 2, "Deep Reds");
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 3, "Ocean Pop");
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 4, "Foliage Boost");
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 5, "Sunset Glow");

    defSlider(kParamRedBoost, "Red Boost", kParamGroupPunch, 0.0, -100.0, 100.0);
    defSlider(kParamGreenBoost, "Green Boost", kParamGroupPunch, 0.0, -100.0, 100.0);
    defSlider(kParamBlueBoost, "Blue Boost", kParamGroupPunch, 0.0, -100.0, 100.0);
    defSlider(kParamCyanBoost, "Cyan Boost", kParamGroupPunch, 0.0, -100.0, 100.0);
    defSlider(kParamMagentaBoost, "Magenta Boost", kParamGroupPunch, 0.0, -100.0, 100.0);
    defSlider(kParamYellowBoost, "Yellow Boost", kParamGroupPunch, 0.0, -100.0, 100.0);
    defSlider(kParamPunchIntensity, "Intensity", kParamGroupPunch, 100.0, 0.0, 100.0);

    // -----------------------------------------------------------------
    // Group: Advanced Vignette
    // -----------------------------------------------------------------
    gParamSuite->paramDefine(paramSet, kOfxParamTypeGroup, kParamGroupVig, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Advanced Vignette");
    gPropSuite->propSetInt(pProps, kOfxParamPropGroupOpen, 0, 0);

    gParamSuite->paramDefine(paramSet, kOfxParamTypeBoolean, kParamVigEnable, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Enable");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupVig);
    gPropSuite->propSetInt(pProps, kOfxParamPropDefault, 0, 1);

    defSlider(kParamVigAmount, "Amount", kParamGroupVig, 0.0, -100.0, 100.0);
    defSlider(kParamVigSize, "Size", kParamGroupVig, 1.0, 0.0, 2.0);
    defSlider(kParamVigFeather, "Feather", kParamGroupVig, 0.5, 0.0, 1.0);
    defSlider(kParamVigRoundness, "Roundness", kParamGroupVig, 1.0, 0.1, 2.0);
    defSlider(kParamVigCenterX, "Center X", kParamGroupVig, 0.5, 0.0, 1.0);
    defSlider(kParamVigCenterY, "Center Y", kParamGroupVig, 0.5, 0.0, 1.0);

    // -----------------------------------------------------------------
    // Group: Film Grain
    // -----------------------------------------------------------------
    gParamSuite->paramDefine(paramSet, kOfxParamTypeGroup, kParamGroupGrain, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Film Grain");
    gPropSuite->propSetInt(pProps, kOfxParamPropGroupOpen, 0, 0);

    gParamSuite->paramDefine(paramSet, kOfxParamTypeBoolean, kParamGrainEnable, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Enable");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupGrain);
    gPropSuite->propSetInt(pProps, kOfxParamPropDefault, 0, 1);

    gParamSuite->paramDefine(paramSet, kOfxParamTypeChoice, kParamGrainPreset, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Preset");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupGrain);
    const char *grainPresets[] = {
        "8mm Vintage", "16mm Indie", "35mm Fine", "35mm Dirty",
        "65mm Ultra-Clean", "Documentary Raw", "B&W Film Grain", "Custom"
    };
    for (int i = 0; i < 8; ++i) {
        gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, i, grainPresets[i]);
    }

    defSlider(kParamGrainSize, "Size", kParamGroupGrain, 1.5, 1.0, 5.0);
    defSlider(kParamGrainRoughness, "Roughness", kParamGroupGrain, 50.0, 0.0, 100.0);
    defSlider(kParamGrainShadows, "Shadows", kParamGroupGrain, 25.0, 0.0, 100.0);
    defSlider(kParamGrainMidtones, "Midtones", kParamGroupGrain, 80.0, 0.0, 100.0);
    defSlider(kParamGrainHighlights, "Highlights", kParamGroupGrain, 30.0, 0.0, 100.0);
    defSlider(kParamGrainIntensity, "Intensity", kParamGroupGrain, 0.0, 0.0, 100.0);

    // -----------------------------------------------------------------
    // Group: Halation
    // -----------------------------------------------------------------
    gParamSuite->paramDefine(paramSet, kOfxParamTypeGroup, kParamGroupHalo, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Halation");
    gPropSuite->propSetInt(pProps, kOfxParamPropGroupOpen, 0, 0);

    gParamSuite->paramDefine(paramSet, kOfxParamTypeBoolean, kParamHaloEnable, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Enable");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupHalo);
    gPropSuite->propSetInt(pProps, kOfxParamPropDefault, 0, 1);

    gParamSuite->paramDefine(paramSet, kOfxParamTypeChoice, kParamHaloPreset, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Preset");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupHalo);
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 0, "Subtle 35mm");
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 1, "Classic Kodak 2383");
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 2, "16mm Red Glow");
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 3, "Dream Bleed");

    defSlider(kParamHaloThreshold, "Threshold", kParamGroupHalo, 85.0, 50.0, 100.0);
    defSlider(kParamHaloSpread, "Spread", kParamGroupHalo, 5.0, 1.0, 20.0);
    defSlider(kParamHaloSmoothness, "Smoothness", kParamGroupHalo, 50.0, 0.0, 100.0);
    defSlider(kParamHaloInnerGlow, "Inner Glow", kParamGroupHalo, 50.0, 0.0, 100.0);
    defSlider(kParamHaloIntensity, "Intensity", kParamGroupHalo, 0.0, 0.0, 100.0);

    return kOfxStatOK;
}

static OfxStatus ActionCreateInstance(OfxImageEffectHandle effect) {
    PluginInstance *inst = new PluginInstance();
    inst->handle = effect;
    gEffectSuite->getParamSet(effect, &inst->paramSet);
    if (!inst->paramSet) {
        inst->paramSet = (OfxParamSetHandle)effect;
    }

    gEffectSuite->clipGetHandle(effect, kOfxImageEffectSimpleSourceClipName, &inst->srcClip, nullptr);
    gEffectSuite->clipGetHandle(effect, kOfxImageEffectOutputClipName, &inst->dstClip, nullptr);

    // Cache handles
    gParamSuite->paramGetHandle(inst->paramSet, kParamConversionLut, &inst->pConvLut, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamConversionOutput, &inst->pConvOut, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamCreativeLut, &inst->pCreatLut, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamLutIntensity, &inst->pLutInt, nullptr);

    gParamSuite->paramGetHandle(inst->paramSet, kParamBasicEnable, &inst->pBasicEnable, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamExposure, &inst->pExp, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamTemperature, &inst->pTemp, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamTint, &inst->pTint, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamSaturation, &inst->pSat, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamContrast, &inst->pCont, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamHighlights, &inst->pHigh, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamFade, &inst->pFade, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamColourRichness, &inst->pRich, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamBleachBypass, &inst->pBleach, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamBasicIntensity, &inst->pBasicInt, nullptr);

    gParamSuite->paramGetHandle(inst->paramSet, kParamBWEnable, &inst->pBWEnable, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamBWPreset, &inst->pBWPreset, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamBlackPoint, &inst->pBP, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamWhitePoint, &inst->pWP, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamColorMode, &inst->pColorMode, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamBWIntensity, &inst->pBWInt, nullptr);

    gParamSuite->paramGetHandle(inst->paramSet, kParamCustomLutFile, &inst->pCustomFile, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamCustomIntensity, &inst->pCustomInt, nullptr);

    gParamSuite->paramGetHandle(inst->paramSet, kParamFinishingEnable, &inst->pFinEnable, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamFinishingProfile, &inst->pFinProfile, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamFinishingIntensity, &inst->pFinInt, nullptr);

    gParamSuite->paramGetHandle(inst->paramSet, kParamSplitEnable, &inst->pSplitEnable, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamSplitHighHue, &inst->pSplitHighHue, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamSplitHighSat, &inst->pSplitHighSat, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamSplitShadowHue, &inst->pSplitShadowHue, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamSplitShadowSat, &inst->pSplitShadowSat, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamSplitBalance, &inst->pSplitBalance, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamSplitIntensity, &inst->pSplitInt, nullptr);

    gParamSuite->paramGetHandle(inst->paramSet, kParamSkinEnable, &inst->pSkinEnable, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamSkinPreset, &inst->pSkinPreset, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamSkinProtection, &inst->pSkinProtect, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamSkinHueShift, &inst->pSkinHueShift, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamSkinSmoothness, &inst->pSkinSmooth, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamSkinIntensity, &inst->pSkinInt, nullptr);

    gParamSuite->paramGetHandle(inst->paramSet, kParamPunchEnable, &inst->pPunchEnable, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamPunchPreset, &inst->pPunchPreset, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamRedBoost, &inst->pRedBoost, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamGreenBoost, &inst->pGreenBoost, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamBlueBoost, &inst->pBlueBoost, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamCyanBoost, &inst->pCyanBoost, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamMagentaBoost, &inst->pMagBoost, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamYellowBoost, &inst->pYelBoost, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamPunchIntensity, &inst->pPunchInt, nullptr);

    gParamSuite->paramGetHandle(inst->paramSet, kParamVigEnable, &inst->pVigEnable, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamVigAmount, &inst->pVigAmount, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamVigSize, &inst->pVigSize, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamVigFeather, &inst->pVigFeather, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamVigRoundness, &inst->pVigRound, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamVigCenterX, &inst->pVigCX, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamVigCenterY, &inst->pVigCY, nullptr);

    gParamSuite->paramGetHandle(inst->paramSet, kParamGrainEnable, &inst->pGrainEnable, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamGrainPreset, &inst->pGrainPreset, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamGrainSize, &inst->pGrainSize, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamGrainRoughness, &inst->pGrainRough, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamGrainShadows, &inst->pGrainShad, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamGrainMidtones, &inst->pGrainMid, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamGrainHighlights, &inst->pGrainHigh, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamGrainIntensity, &inst->pGrainInt, nullptr);

    gParamSuite->paramGetHandle(inst->paramSet, kParamHaloEnable, &inst->pHaloEnable, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamHaloPreset, &inst->pHaloPreset, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamHaloThreshold, &inst->pHaloThresh, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamHaloSpread, &inst->pHaloSpread, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamHaloSmoothness, &inst->pHaloSmooth, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamHaloInnerGlow, &inst->pHaloInner, nullptr);
    gParamSuite->paramGetHandle(inst->paramSet, kParamHaloIntensity, &inst->pHaloInt, nullptr);

    OfxPropertySetHandle effectProps;
    gEffectSuite->getPropertySet(effect, &effectProps);
    gPropSuite->propSetPointer(effectProps, kOfxPropInstanceData, 0, inst);

    return kOfxStatOK;
}

static OfxStatus ActionDestroyInstance(OfxImageEffectHandle effect) {
    OfxPropertySetHandle effectProps;
    gEffectSuite->getPropertySet(effect, &effectProps);
    void *data = nullptr;
    gPropSuite->propGetPointer(effectProps, kOfxPropInstanceData, 0, &data);
    PluginInstance *inst = static_cast<PluginInstance*>(data);
    delete inst;
    return kOfxStatOK;
}

static OfxStatus ActionInstanceChanged(OfxImageEffectHandle effect, OfxPropertySetHandle inArgs) {
    char *paramName = nullptr;
    gPropSuite->propGetString(inArgs, kOfxPropName, 0, &paramName);
    if (!paramName) return kOfxStatOK;

    OfxPropertySetHandle effectProps;
    gEffectSuite->getPropertySet(effect, &effectProps);
    void *data = nullptr;
    gPropSuite->propGetPointer(effectProps, kOfxPropInstanceData, 0, &data);
    PluginInstance *inst = static_cast<PluginInstance*>(data);
    if (!inst) return kOfxStatOK;

    // Handle "Prev LUT" button
    if (std::strcmp(paramName, kParamPrevLut) == 0) {
        int currentLut = 0;
        gParamSuite->paramGetValue(inst->pCreatLut, &currentLut);
        int maxLut = static_cast<int>(Chroma::LutManager::Instance().GetCreativeLutNames().size()) - 1;
        if (currentLut > 0) {
            gParamSuite->paramSetValue(inst->pCreatLut, currentLut - 1);
        } else {
            gParamSuite->paramSetValue(inst->pCreatLut, maxLut);
        }
    }
    // Handle "Next LUT" button
    else if (std::strcmp(paramName, kParamNextLut) == 0) {
        int currentLut = 0;
        gParamSuite->paramGetValue(inst->pCreatLut, &currentLut);
        int maxLut = static_cast<int>(Chroma::LutManager::Instance().GetCreativeLutNames().size()) - 1;
        if (currentLut < maxLut) {
            gParamSuite->paramSetValue(inst->pCreatLut, currentLut + 1);
        } else {
            gParamSuite->paramSetValue(inst->pCreatLut, 0);
        }
    }
    // Handle "Reset Basic Adjustments"
    else if (std::strcmp(paramName, kParamResetBasic) == 0) {
        gParamSuite->paramSetValue(inst->pExp, 0.0);
        gParamSuite->paramSetValue(inst->pTemp, 0.0);
        gParamSuite->paramSetValue(inst->pTint, 0.0);
        gParamSuite->paramSetValue(inst->pSat, 1.0);
        gParamSuite->paramSetValue(inst->pCont, 1.0);
        gParamSuite->paramSetValue(inst->pHigh, 0.0);
        gParamSuite->paramSetValue(inst->pFade, 0.0);
        gParamSuite->paramSetValue(inst->pRich, 0.0);
        gParamSuite->paramSetValue(inst->pBleach, 0.0);
        gParamSuite->paramSetValue(inst->pBasicInt, 100.0);
    }
    // Handle "Reset Black White Point"
    else if (std::strcmp(paramName, kParamResetBW) == 0) {
        gParamSuite->paramSetValue(inst->pBP, 0.0);
        gParamSuite->paramSetValue(inst->pWP, 0.0);
        gParamSuite->paramSetValue(inst->pColorMode, 0);
        gParamSuite->paramSetValue(inst->pBWInt, 100.0);
    }
    // Handle "Load Custom LUT" button
    else if (std::strcmp(paramName, kParamLoadCustomLut) == 0) {
#if defined(_WIN32)
        char szFile[MAX_PATH] = {0};
        OPENFILENAMEA ofn;
        ZeroMemory(&ofn, sizeof(ofn));
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = NULL;
        ofn.lpstrFile = szFile;
        ofn.nMaxFile = sizeof(szFile);
        ofn.lpstrFilter = "3D LUT Files (*.cube)\0*.cube\0All Files (*.*)\0*.*\0";
        ofn.nFilterIndex = 1;
        ofn.lpstrTitle = "Select 3D LUT File (.cube)";
        ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameA(&ofn)) {
            if (inst->pCustomFile) {
                gParamSuite->paramSetValue(inst->pCustomFile, szFile);
            }
        }
#endif
        double curInt = 100.0;
        if (inst->pCustomInt) {
            gParamSuite->paramGetValue(inst->pCustomInt, &curInt);
            gParamSuite->paramSetValue(inst->pCustomInt, curInt);
        }
    }
    // Handle "Custom Prev LUT" button
    else if (std::strcmp(paramName, kParamCustomPrevLut) == 0) {
        char *currentPath = nullptr;
        if (inst->pCustomFile) {
            gParamSuite->paramGetValue(inst->pCustomFile, &currentPath);
            std::string nextPath = Chroma::LutManager::Instance().GetNextCustomLutPath(currentPath ? currentPath : "", -1);
            if (!nextPath.empty()) {
                gParamSuite->paramSetValue(inst->pCustomFile, nextPath.c_str());
            }
        }
    }
    // Handle "Custom Next LUT" button
    else if (std::strcmp(paramName, kParamCustomNextLut) == 0) {
        char *currentPath = nullptr;
        if (inst->pCustomFile) {
            gParamSuite->paramGetValue(inst->pCustomFile, &currentPath);
            std::string nextPath = Chroma::LutManager::Instance().GetNextCustomLutPath(currentPath ? currentPath : "", 1);
            if (!nextPath.empty()) {
                gParamSuite->paramSetValue(inst->pCustomFile, nextPath.c_str());
            }
        }
    }
    // Handle Custom LUT file path change
    else if (std::strcmp(paramName, kParamCustomLutFile) == 0) {
        double curInt = 100.0;
        if (inst->pCustomInt) {
            gParamSuite->paramGetValue(inst->pCustomInt, &curInt);
            gParamSuite->paramSetValue(inst->pCustomInt, curInt);
        }
    }
    // Handle BW Preset selection
    else if (std::strcmp(paramName, kParamBWPreset) == 0) {
        int preset = 0;
        gParamSuite->paramGetValue(inst->pBWPreset, &preset);
        switch (preset) {
            case 1: // Deep Film Blacks
                gParamSuite->paramSetValue(inst->pBP, 8.0);
                gParamSuite->paramSetValue(inst->pWP, -2.0);
                break;
            case 2: // Soft Shadows
                gParamSuite->paramSetValue(inst->pBP, 4.0);
                gParamSuite->paramSetValue(inst->pWP, 0.0);
                break;
            case 3: // Super Clean Whites
                gParamSuite->paramSetValue(inst->pBP, 0.0);
                gParamSuite->paramSetValue(inst->pWP, 5.0);
                break;
            default:
                break;
        }
    }
    // Handle Skin Preset selection
    else if (std::strcmp(paramName, kParamSkinPreset) == 0) {
        int preset = 0;
        gParamSuite->paramGetValue(inst->pSkinPreset, &preset);
        switch (preset) {
            case 0: // Natural Warmth
                gParamSuite->paramSetValue(inst->pSkinProtect, 50.0);
                gParamSuite->paramSetValue(inst->pSkinHueShift, 2.0);
                gParamSuite->paramSetValue(inst->pSkinSmooth, 15.0);
                break;
            case 1: // Golden Glow
                gParamSuite->paramSetValue(inst->pSkinProtect, 65.0);
                gParamSuite->paramSetValue(inst->pSkinHueShift, 6.0);
                gParamSuite->paramSetValue(inst->pSkinSmooth, 25.0);
                break;
            case 2: // Fair Skin
                gParamSuite->paramSetValue(inst->pSkinProtect, 60.0);
                gParamSuite->paramSetValue(inst->pSkinHueShift, -4.0);
                gParamSuite->paramSetValue(inst->pSkinSmooth, 20.0);
                break;
            case 3: // Deep Tone
                gParamSuite->paramSetValue(inst->pSkinProtect, 70.0);
                gParamSuite->paramSetValue(inst->pSkinHueShift, 4.0);
                gParamSuite->paramSetValue(inst->pSkinSmooth, 30.0);
                break;
            case 4: // Rose Tint
                gParamSuite->paramSetValue(inst->pSkinProtect, 55.0);
                gParamSuite->paramSetValue(inst->pSkinHueShift, -8.0);
                gParamSuite->paramSetValue(inst->pSkinSmooth, 15.0);
                break;
            default:
                break;
        }
    }
    // Handle Color Punch Preset selection
    else if (std::strcmp(paramName, kParamPunchPreset) == 0) {
        int preset = 0;
        gParamSuite->paramGetValue(inst->pPunchPreset, &preset);
        switch (preset) {
            case 1: // Vivid Punch
                gParamSuite->paramSetValue(inst->pRedBoost, 15.0);
                gParamSuite->paramSetValue(inst->pGreenBoost, 10.0);
                gParamSuite->paramSetValue(inst->pBlueBoost, 12.0);
                gParamSuite->paramSetValue(inst->pCyanBoost, -5.0);
                gParamSuite->paramSetValue(inst->pMagBoost, 8.0);
                gParamSuite->paramSetValue(inst->pYelBoost, 10.0);
                break;
            case 2: // Deep Reds
                gParamSuite->paramSetValue(inst->pRedBoost, 25.0);
                gParamSuite->paramSetValue(inst->pGreenBoost, -5.0);
                gParamSuite->paramSetValue(inst->pBlueBoost, -5.0);
                gParamSuite->paramSetValue(inst->pCyanBoost, -10.0);
                gParamSuite->paramSetValue(inst->pMagBoost, 15.0);
                gParamSuite->paramSetValue(inst->pYelBoost, 5.0);
                break;
            case 3: // Ocean Pop
                gParamSuite->paramSetValue(inst->pRedBoost, -5.0);
                gParamSuite->paramSetValue(inst->pGreenBoost, 5.0);
                gParamSuite->paramSetValue(inst->pBlueBoost, 25.0);
                gParamSuite->paramSetValue(inst->pCyanBoost, 20.0);
                gParamSuite->paramSetValue(inst->pMagBoost, -5.0);
                gParamSuite->paramSetValue(inst->pYelBoost, -10.0);
                break;
            case 4: // Foliage Boost
                gParamSuite->paramSetValue(inst->pRedBoost, -5.0);
                gParamSuite->paramSetValue(inst->pGreenBoost, 25.0);
                gParamSuite->paramSetValue(inst->pBlueBoost, -5.0);
                gParamSuite->paramSetValue(inst->pCyanBoost, 10.0);
                gParamSuite->paramSetValue(inst->pMagBoost, -10.0);
                gParamSuite->paramSetValue(inst->pYelBoost, 15.0);
                break;
            case 5: // Sunset Glow
                gParamSuite->paramSetValue(inst->pRedBoost, 20.0);
                gParamSuite->paramSetValue(inst->pGreenBoost, 0.0);
                gParamSuite->paramSetValue(inst->pBlueBoost, -15.0);
                gParamSuite->paramSetValue(inst->pCyanBoost, -20.0);
                gParamSuite->paramSetValue(inst->pMagBoost, 10.0);
                gParamSuite->paramSetValue(inst->pYelBoost, 25.0);
                break;
            default:
                break;
        }
    }
    // Handle Film Grain Preset selection
    else if (std::strcmp(paramName, kParamGrainPreset) == 0) {
        int preset = 0;
        gParamSuite->paramGetValue(inst->pGrainPreset, &preset);
        switch (preset) {
            case 0: // 8mm Vintage
                gParamSuite->paramSetValue(inst->pGrainSize, 3.0);
                gParamSuite->paramSetValue(inst->pGrainRough, 70.0);
                gParamSuite->paramSetValue(inst->pGrainShad, 40.0);
                gParamSuite->paramSetValue(inst->pGrainMid, 90.0);
                gParamSuite->paramSetValue(inst->pGrainHigh, 30.0);
                gParamSuite->paramSetValue(inst->pGrainInt, 65.0);
                break;
            case 1: // 16mm Indie
                gParamSuite->paramSetValue(inst->pGrainSize, 2.2);
                gParamSuite->paramSetValue(inst->pGrainRough, 60.0);
                gParamSuite->paramSetValue(inst->pGrainShad, 30.0);
                gParamSuite->paramSetValue(inst->pGrainMid, 80.0);
                gParamSuite->paramSetValue(inst->pGrainHigh, 25.0);
                gParamSuite->paramSetValue(inst->pGrainInt, 50.0);
                break;
            case 2: // 35mm Fine
                gParamSuite->paramSetValue(inst->pGrainSize, 1.4);
                gParamSuite->paramSetValue(inst->pGrainRough, 40.0);
                gParamSuite->paramSetValue(inst->pGrainShad, 20.0);
                gParamSuite->paramSetValue(inst->pGrainMid, 65.0);
                gParamSuite->paramSetValue(inst->pGrainHigh, 15.0);
                gParamSuite->paramSetValue(inst->pGrainInt, 35.0);
                break;
            case 3: // 35mm Dirty
                gParamSuite->paramSetValue(inst->pGrainSize, 1.8);
                gParamSuite->paramSetValue(inst->pGrainRough, 75.0);
                gParamSuite->paramSetValue(inst->pGrainShad, 50.0);
                gParamSuite->paramSetValue(inst->pGrainMid, 85.0);
                gParamSuite->paramSetValue(inst->pGrainHigh, 45.0);
                gParamSuite->paramSetValue(inst->pGrainInt, 55.0);
                break;
            case 4: // 65mm Ultra-Clean
                gParamSuite->paramSetValue(inst->pGrainSize, 1.0);
                gParamSuite->paramSetValue(inst->pGrainRough, 25.0);
                gParamSuite->paramSetValue(inst->pGrainShad, 10.0);
                gParamSuite->paramSetValue(inst->pGrainMid, 40.0);
                gParamSuite->paramSetValue(inst->pGrainHigh, 10.0);
                gParamSuite->paramSetValue(inst->pGrainInt, 20.0);
                break;
            case 5: // Documentary Raw
                gParamSuite->paramSetValue(inst->pGrainSize, 2.0);
                gParamSuite->paramSetValue(inst->pGrainRough, 55.0);
                gParamSuite->paramSetValue(inst->pGrainShad, 35.0);
                gParamSuite->paramSetValue(inst->pGrainMid, 75.0);
                gParamSuite->paramSetValue(inst->pGrainHigh, 30.0);
                gParamSuite->paramSetValue(inst->pGrainInt, 45.0);
                break;
            case 6: // B&W Film Grain
                gParamSuite->paramSetValue(inst->pGrainSize, 1.6);
                gParamSuite->paramSetValue(inst->pGrainRough, 65.0);
                gParamSuite->paramSetValue(inst->pGrainShad, 45.0);
                gParamSuite->paramSetValue(inst->pGrainMid, 85.0);
                gParamSuite->paramSetValue(inst->pGrainHigh, 40.0);
                gParamSuite->paramSetValue(inst->pGrainInt, 60.0);
                break;
            default:
                break;
        }
    }
    // Handle Halation Preset selection
    else if (std::strcmp(paramName, kParamHaloPreset) == 0) {
        int preset = 0;
        gParamSuite->paramGetValue(inst->pHaloPreset, &preset);
        switch (preset) {
            case 0: // Subtle 35mm
                gParamSuite->paramSetValue(inst->pHaloThresh, 85.0);
                gParamSuite->paramSetValue(inst->pHaloSpread, 6.0);
                gParamSuite->paramSetValue(inst->pHaloSmooth, 60.0);
                gParamSuite->paramSetValue(inst->pHaloInner, 40.0);
                gParamSuite->paramSetValue(inst->pHaloInt, 30.0);
                break;
            case 1: // Classic Kodak 2383
                gParamSuite->paramSetValue(inst->pHaloThresh, 80.0);
                gParamSuite->paramSetValue(inst->pHaloSpread, 8.0);
                gParamSuite->paramSetValue(inst->pHaloSmooth, 50.0);
                gParamSuite->paramSetValue(inst->pHaloInner, 50.0);
                gParamSuite->paramSetValue(inst->pHaloInt, 45.0);
                break;
            case 2: // 16mm Red Glow
                gParamSuite->paramSetValue(inst->pHaloThresh, 70.0);
                gParamSuite->paramSetValue(inst->pHaloSpread, 12.0);
                gParamSuite->paramSetValue(inst->pHaloSmooth, 45.0);
                gParamSuite->paramSetValue(inst->pHaloInner, 65.0);
                gParamSuite->paramSetValue(inst->pHaloInt, 65.0);
                break;
            case 3: // Dream Bleed
                gParamSuite->paramSetValue(inst->pHaloThresh, 75.0);
                gParamSuite->paramSetValue(inst->pHaloSpread, 18.0);
                gParamSuite->paramSetValue(inst->pHaloSmooth, 70.0);
                gParamSuite->paramSetValue(inst->pHaloInner, 35.0);
                gParamSuite->paramSetValue(inst->pHaloInt, 40.0);
                break;
            default:
                break;
        }
    }

    return kOfxStatOK;
}

static OfxStatus ActionRender(OfxImageEffectHandle effect, OfxPropertySetHandle inArgs) {
    OfxPropertySetHandle effectProps;
    gEffectSuite->getPropertySet(effect, &effectProps);
    void *data = nullptr;
    gPropSuite->propGetPointer(effectProps, kOfxPropInstanceData, 0, &data);
    PluginInstance *inst = static_cast<PluginInstance*>(data);
    if (!inst) return kOfxStatFailed;

    OfxTime time = 0.0;
    gPropSuite->propGetDouble(inArgs, kOfxPropTime, 0, &time);

    OfxRectI renderWindow;
    gPropSuite->propGetIntN(inArgs, kOfxImageEffectPropRenderWindow, 4, &renderWindow.x1);

    OfxPropertySetHandle srcImg = nullptr, dstImg = nullptr;
    gEffectSuite->clipGetImage(inst->srcClip, time, nullptr, &srcImg);
    gEffectSuite->clipGetImage(inst->dstClip, time, nullptr, &dstImg);

    if (!srcImg || !dstImg) {
        if (srcImg) gEffectSuite->clipReleaseImage(srcImg);
        if (dstImg) gEffectSuite->clipReleaseImage(dstImg);
        return kOfxStatFailed;
    }

    void *srcData = nullptr, *dstData = nullptr;
    int srcRowBytes = 0, dstRowBytes = 0;
    OfxRectI srcBounds;
    gPropSuite->propGetPointer(srcImg, kOfxImagePropData, 0, &srcData);
    gPropSuite->propGetPointer(dstImg, kOfxImagePropData, 0, &dstData);
    gPropSuite->propGetInt(srcImg, kOfxImagePropRowBytes, 0, &srcRowBytes);
    gPropSuite->propGetInt(dstImg, kOfxImagePropRowBytes, 0, &dstRowBytes);
    gPropSuite->propGetIntN(srcImg, kOfxImagePropBounds, 4, &srcBounds.x1);

    char *compStr = nullptr;
    gPropSuite->propGetString(dstImg, kOfxImageEffectPropComponents, 0, &compStr);
    int channels = 4;
    if (compStr && std::strcmp(compStr, kOfxImageComponentRGB) == 0) {
        channels = 3;
    }

    RenderArgs args;
    std::memset(&args, 0, sizeof(RenderArgs));
    args.plugin = inst;
    args.srcData = static_cast<float*>(srcData);
    args.dstData = static_cast<float*>(dstData);
    args.renderWindow = renderWindow;
    args.srcRowBytes = srcRowBytes;
    args.dstRowBytes = dstRowBytes;
    args.width = srcBounds.x2 - srcBounds.x1;
    args.height = srcBounds.y2 - srcBounds.y1;
    args.channels = channels;
    args.time = time;

    // Fetch snapshot of parameters at render time using safe paramGetValueAtTime
    args.convLut = FetchParamInt(inst->pConvLut, time, 0);
    args.convOut = FetchParamInt(inst->pConvOut, time, 0);
    args.creativeLut = FetchParamInt(inst->pCreatLut, time, 0);
    args.lutInt = static_cast<float>(FetchParamDouble(inst->pLutInt, time, 100.0));

    args.basicEnable = FetchParamBool(inst->pBasicEnable, time, true);
    args.exp = static_cast<float>(FetchParamDouble(inst->pExp, time, 0.0));
    args.temp = static_cast<float>(FetchParamDouble(inst->pTemp, time, 0.0));
    args.tint = static_cast<float>(FetchParamDouble(inst->pTint, time, 0.0));
    args.sat = static_cast<float>(FetchParamDouble(inst->pSat, time, 1.0));
    args.cont = static_cast<float>(FetchParamDouble(inst->pCont, time, 1.0));
    args.high = static_cast<float>(FetchParamDouble(inst->pHigh, time, 0.0));
    args.fade = static_cast<float>(FetchParamDouble(inst->pFade, time, 0.0));
    args.rich = static_cast<float>(FetchParamDouble(inst->pRich, time, 0.0));
    args.bleach = static_cast<float>(FetchParamDouble(inst->pBleach, time, 0.0));
    args.basicInt = static_cast<float>(FetchParamDouble(inst->pBasicInt, time, 100.0));

    args.bwEnable = FetchParamBool(inst->pBWEnable, time, true);
    args.bwPreset = FetchParamInt(inst->pBWPreset, time, 0);
    args.bp = static_cast<float>(FetchParamDouble(inst->pBP, time, 0.0));
    args.wp = static_cast<float>(FetchParamDouble(inst->pWP, time, 0.0));
    args.colorMode = FetchParamInt(inst->pColorMode, time, 0);
    args.bwInt = static_cast<float>(FetchParamDouble(inst->pBWInt, time, 100.0));

    args.finEnable = FetchParamBool(inst->pFinEnable, time, true);
    args.finProfile = FetchParamInt(inst->pFinProfile, time, 0);
    args.finInt = static_cast<float>(FetchParamDouble(inst->pFinInt, time, 100.0));

    args.splitEnable = FetchParamBool(inst->pSplitEnable, time, true);
    args.splitHHue = static_cast<float>(FetchParamDouble(inst->pSplitHighHue, time, 40.0));
    args.splitHSat = static_cast<float>(FetchParamDouble(inst->pSplitHighSat, time, 0.0));
    args.splitSHue = static_cast<float>(FetchParamDouble(inst->pSplitShadowHue, time, 210.0));
    args.splitSSat = static_cast<float>(FetchParamDouble(inst->pSplitShadowSat, time, 0.0));
    args.splitBal = static_cast<float>(FetchParamDouble(inst->pSplitBalance, time, 0.0));
    args.splitInt = static_cast<float>(FetchParamDouble(inst->pSplitInt, time, 100.0));

    args.skinEnable = FetchParamBool(inst->pSkinEnable, time, true);
    args.skinPreset = FetchParamInt(inst->pSkinPreset, time, 0);
    args.skinProtect = static_cast<float>(FetchParamDouble(inst->pSkinProtect, time, 0.0));
    args.skinHueShift = static_cast<float>(FetchParamDouble(inst->pSkinHueShift, time, 0.0));
    args.skinSmooth = static_cast<float>(FetchParamDouble(inst->pSkinSmooth, time, 0.0));
    args.skinInt = static_cast<float>(FetchParamDouble(inst->pSkinInt, time, 100.0));

    args.punchEnable = FetchParamBool(inst->pPunchEnable, time, true);
    args.punchPreset = FetchParamInt(inst->pPunchPreset, time, 0);
    args.rBoost = static_cast<float>(FetchParamDouble(inst->pRedBoost, time, 0.0));
    args.gBoost = static_cast<float>(FetchParamDouble(inst->pGreenBoost, time, 0.0));
    args.bBoost = static_cast<float>(FetchParamDouble(inst->pBlueBoost, time, 0.0));
    args.cBoost = static_cast<float>(FetchParamDouble(inst->pCyanBoost, time, 0.0));
    args.mBoost = static_cast<float>(FetchParamDouble(inst->pMagBoost, time, 0.0));
    args.yBoost = static_cast<float>(FetchParamDouble(inst->pYelBoost, time, 0.0));
    args.punchInt = static_cast<float>(FetchParamDouble(inst->pPunchInt, time, 100.0));

    args.vigEnable = FetchParamBool(inst->pVigEnable, time, true);
    args.vigAmount = static_cast<float>(FetchParamDouble(inst->pVigAmount, time, 0.0));
    args.vigSize = static_cast<float>(FetchParamDouble(inst->pVigSize, time, 1.0));
    args.vigFeather = static_cast<float>(FetchParamDouble(inst->pVigFeather, time, 0.5));
    args.vigRound = static_cast<float>(FetchParamDouble(inst->pVigRound, time, 1.0));
    args.vigCX = static_cast<float>(FetchParamDouble(inst->pVigCX, time, 0.5));
    args.vigCY = static_cast<float>(FetchParamDouble(inst->pVigCY, time, 0.5));

    args.grainEnable = FetchParamBool(inst->pGrainEnable, time, true);
    args.grainPreset = FetchParamInt(inst->pGrainPreset, time, 0);
    args.grainSize = static_cast<float>(FetchParamDouble(inst->pGrainSize, time, 1.0));
    args.grainRough = static_cast<float>(FetchParamDouble(inst->pGrainRough, time, 50.0));
    args.grainShad = static_cast<float>(FetchParamDouble(inst->pGrainShad, time, 50.0));
    args.grainMid = static_cast<float>(FetchParamDouble(inst->pGrainMid, time, 70.0));
    args.grainHigh = static_cast<float>(FetchParamDouble(inst->pGrainHigh, time, 30.0));
    args.grainInt = static_cast<float>(FetchParamDouble(inst->pGrainInt, time, 0.0));

    args.haloEnable = FetchParamBool(inst->pHaloEnable, time, true);
    args.haloPreset = FetchParamInt(inst->pHaloPreset, time, 0);
    args.haloThresh = static_cast<float>(FetchParamDouble(inst->pHaloThresh, time, 80.0));
    args.haloSpread = static_cast<float>(FetchParamDouble(inst->pHaloSpread, time, 10.0));
    args.haloSmooth = static_cast<float>(FetchParamDouble(inst->pHaloSmooth, time, 50.0));
    args.haloInner = static_cast<float>(FetchParamDouble(inst->pHaloInner, time, 50.0));
    args.haloInt = static_cast<float>(FetchParamDouble(inst->pHaloInt, time, 0.0));

    // Fetch Custom LUT file path and intensity
    char *customPath = nullptr;
    if (inst->pCustomFile && gParamSuite) {
        gParamSuite->paramGetValue(inst->pCustomFile, &customPath);
    }
    args.customInt = static_cast<float>(FetchParamDouble(inst->pCustomInt, time, 100.0));

    // Pre-fetch 3D LUT pointers once for frame (guaranteed non-null via procedural cache)
    if (args.convLut > 0) {
        auto convPtr = Chroma::LutManager::Instance().GetConversionLut(args.convLut, args.convOut);
        if (convPtr) args.convLutPtr = convPtr.get();
    }
    if (args.creativeLut > 0 && args.lutInt > 1e-3f) {
        auto lutPtr = Chroma::LutManager::Instance().GetCreativeLut(args.creativeLut);
        if (lutPtr) args.creatLut = lutPtr.get();
    }
    if (args.finEnable && args.finProfile > 0 && args.finInt > 1e-3f) {
        auto finPtr = Chroma::LutManager::Instance().GetFinishingLut(args.finProfile);
        if (finPtr) args.finLut = finPtr.get();
    }
    if (customPath && customPath[0] != '\0' && args.customInt > 1e-3f) {
        auto customPtr = Chroma::LutManager::Instance().LoadCustomLut(customPath);
        if (customPtr) args.customLut = customPtr.get();
    }

    // Active execution flags (Zero overhead for untouched modules, instant activation on adjustment)
    bool basicAdjusted = (std::abs(args.exp) > 1e-4f || std::abs(args.temp) > 1e-4f ||
                          std::abs(args.tint) > 1e-4f || std::abs(args.sat - 1.0f) > 1e-4f ||
                          std::abs(args.cont - 1.0f) > 1e-4f || std::abs(args.high) > 1e-4f ||
                          std::abs(args.fade) > 1e-4f || std::abs(args.rich) > 1e-4f ||
                          std::abs(args.bleach) > 1e-4f);
    args.doBasic = args.basicEnable && basicAdjusted && (args.basicInt > 1e-3f);

    bool bwAdjusted = (std::abs(args.bp) > 1e-4f || std::abs(args.wp) > 1e-4f || args.bwPreset > 0);
    args.doBW = args.bwEnable && bwAdjusted && (args.bwInt > 1e-3f);

    args.doCreative = (args.creativeLut > 0) && (args.lutInt > 1e-3f) && (args.creatLut != nullptr);
    args.doFinishing = args.finEnable && (args.finProfile > 0) && (args.finInt > 1e-3f) && (args.finLut != nullptr);

    bool splitAdjusted = (args.splitHSat > 1e-4f || args.splitSSat > 1e-4f);
    args.doSplit = args.splitEnable && splitAdjusted && (args.splitInt > 1e-3f);

    bool skinAdjusted = (args.skinProtect > 1e-4f || std::abs(args.skinHueShift) > 1e-4f || args.skinSmooth > 1e-4f);
    args.doSkin = args.skinEnable && skinAdjusted && (args.skinInt > 1e-3f);

    bool punchAdjusted = (args.punchPreset > 0 || std::abs(args.rBoost) > 1e-4f ||
                          std::abs(args.gBoost) > 1e-4f || std::abs(args.bBoost) > 1e-4f ||
                          std::abs(args.cBoost) > 1e-4f || std::abs(args.mBoost) > 1e-4f ||
                          std::abs(args.yBoost) > 1e-4f);
    args.doPunch = args.punchEnable && punchAdjusted && (args.punchInt > 1e-3f);

    args.doVig = args.vigEnable && (std::abs(args.vigAmount) > 1e-3f);
    args.doGrain = args.grainEnable && (args.grainInt > 1e-3f);
    args.doHalo = args.haloEnable && (args.haloInt > 1e-3f);
    args.doCustom = (args.customLut != nullptr) && (args.customInt > 1e-3f);

    // Multithread render across available cores
    unsigned int nCPUs = 1;
    if (gThreadSuite && gThreadSuite->multiThreadNumCPUs) {
        gThreadSuite->multiThreadNumCPUs(&nCPUs);
    }
    if (gThreadSuite && gThreadSuite->multiThread && nCPUs > 1) {
        gThreadSuite->multiThread(MultiThreadRender, nCPUs, &args);
    } else {
        MultiThreadRender(0, 1, &args);
    }

    gEffectSuite->clipReleaseImage(srcImg);
    gEffectSuite->clipReleaseImage(dstImg);

    return kOfxStatOK;
}

// ---------------------------------------------------------------------
// OpenFX Main Entry Point
// ---------------------------------------------------------------------

static OfxStatus PluginMainEntry(
    const char *action,
    const void *handle,
    OfxPropertySetHandle inArgs,
    OfxPropertySetHandle outArgs
) {
    if (std::strcmp(action, kOfxActionLoad) == 0) {
        return kOfxStatOK;
    } else if (std::strcmp(action, kOfxActionUnload) == 0) {
        return kOfxStatOK;
    } else if (std::strcmp(action, kOfxActionDescribe) == 0) {
        return ActionDescribe((OfxImageEffectHandle)handle);
    } else if (std::strcmp(action, kOfxImageEffectActionDescribeInContext) == 0) {
        return ActionDescribeInContext((OfxImageEffectHandle)handle, inArgs);
    } else if (std::strcmp(action, kOfxActionCreateInstance) == 0) {
        return ActionCreateInstance((OfxImageEffectHandle)handle);
    } else if (std::strcmp(action, kOfxActionDestroyInstance) == 0) {
        return ActionDestroyInstance((OfxImageEffectHandle)handle);
    } else if (std::strcmp(action, kOfxActionInstanceChanged) == 0) {
        return ActionInstanceChanged((OfxImageEffectHandle)handle, inArgs);
    } else if (std::strcmp(action, kOfxImageEffectActionRender) == 0) {
        return ActionRender((OfxImageEffectHandle)handle, inArgs);
    } else if (std::strcmp(action, kOfxActionPurgeCaches) == 0) {
        return kOfxStatOK;
    } else if (std::strcmp(action, kOfxActionSyncPrivateData) == 0) {
        return kOfxStatOK;
    }
    return kOfxStatReplyDefault;
}

static void PluginSetHost(OfxHost *host) {
    gHost = host;
    if (gHost) {
        gPropSuite = (OfxPropertySuiteV1*)gHost->fetchSuite(gHost->host, kOfxPropertySuite, 1);
        gParamSuite = (OfxParameterSuiteV1*)gHost->fetchSuite(gHost->host, kOfxParameterSuite, 1);
        gEffectSuite = (OfxImageEffectSuiteV1*)gHost->fetchSuite(gHost->host, kOfxImageEffectSuite, 1);
        gThreadSuite = (OfxMultiThreadSuiteV1*)gHost->fetchSuite(gHost->host, kOfxMultiThreadSuite, 1);
        gMemorySuite = (OfxMemorySuiteV1*)gHost->fetchSuite(gHost->host, kOfxMemorySuite, 1);
    }
}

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
    gHost = const_cast<OfxHost*>(host);
    if (gHost) {
        gPropSuite = (OfxPropertySuiteV1*)gHost->fetchSuite(gHost->host, kOfxPropertySuite, 1);
        gParamSuite = (OfxParameterSuiteV1*)gHost->fetchSuite(gHost->host, kOfxParameterSuite, 1);
        gEffectSuite = (OfxImageEffectSuiteV1*)gHost->fetchSuite(gHost->host, kOfxImageEffectSuite, 1);
        gThreadSuite = (OfxMultiThreadSuiteV1*)gHost->fetchSuite(gHost->host, kOfxMultiThreadSuite, 1);
        gMemorySuite = (OfxMemorySuiteV1*)gHost->fetchSuite(gHost->host, kOfxMemorySuite, 1);
    }
    return kOfxStatOK;
}

OfxExport int OfxGetNumberOfPlugins(void) {
    return 1;
}

OfxExport OfxPlugin *OfxGetPlugin(int nth) {
    if (nth == 0) return &s_plugin;
    return nullptr;
}

#ifdef __cplusplus
}
#endif
