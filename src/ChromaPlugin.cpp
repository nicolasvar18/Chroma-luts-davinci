#include "ChromaPlugin.h"
#include <cstring>
#include <vector>
#include <string>
#include <algorithm>
#include <cmath>

static OfxHost *gHost = nullptr;
static OfxPropertySuiteV1 *gPropSuite = nullptr;
static OfxParameterSuiteV1 *gParamSuite = nullptr;
static OfxImageEffectSuiteV1 *gEffectSuite = nullptr;
static OfxMultiThreadSuiteV1 *gThreadSuite = nullptr;
static OfxMemorySuiteV1 *gMemorySuite = nullptr;

// ---------------------------------------------------------------------
// Thread Render Context Struct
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
    OfxTime time;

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
};

// ---------------------------------------------------------------------
// Worker Thread Function
// ---------------------------------------------------------------------
static void MultiThreadRender(unsigned int threadIndex, unsigned int threadMax, void *customArg) {
    RenderArgs *args = static_cast<RenderArgs*>(customArg);
    int yMin = args->renderWindow.y1;
    int yMax = args->renderWindow.y2;
    int xMin = args->renderWindow.x1;
    int xMax = args->renderWindow.x2;

    int totalLines = yMax - yMin;
    int linesPerThread = (totalLines + threadMax - 1) / threadMax;
    int startY = yMin + threadIndex * linesPerThread;
    int endY = std::min(yMax, startY + linesPerThread);

    int rowStrideFloats = args->dstRowBytes / sizeof(float);
    int srcStrideFloats = args->srcRowBytes / sizeof(float);

    for (int y = startY; y < endY; ++y) {
        float *dstPixel = args->dstData + y * rowStrideFloats + xMin * 4;
        float *srcPixel = args->srcData + y * srcStrideFloats + xMin * 4;

        float normY = (args->height > 0) ? (static_cast<float>(y) / args->height) : 0.5f;

        for (int x = xMin; x < xMax; ++x) {
            float normX = (args->width > 0) ? (static_cast<float>(x) / args->width) : 0.5f;

            Chroma::RGBColor origPixel(srcPixel[0], srcPixel[1], srcPixel[2], srcPixel[3]);
            Chroma::RGBColor pixel = origPixel;

            // 1. Camera Log Conversion (Apple Log, Sony, Canon, BMD, etc.)
            if (args->convLut > 0) {
                pixel = Chroma::ConvertCameraLogToRec709(pixel, args->convLut, args->convOut);
            }

            // 2. Basic Adjustments
            if (args->basicEnable) {
                pixel = Chroma::ApplyBasicAdjustments(
                    pixel,
                    args->exp, args->temp, args->tint, args->sat, args->cont,
                    args->high, args->fade, args->rich, args->bleach, args->basicInt
                );
            }

            // 3. Black & White Point
            if (args->bwEnable) {
                pixel = Chroma::ApplyBlackWhitePoint(
                    pixel,
                    args->bp, args->wp, args->colorMode, args->bwInt
                );
            }

            // 4. Creative Look Emulation
            if (args->creativeLut > 0 && args->lutInt > 1e-3f) {
                // Blend with creative LUT look
                float blend = Chroma::clampf(args->lutInt / 100.0f);
                float cr = pixel.r;
                float cg = pixel.g;
                float cb = pixel.b;
                // Procedural creative grading formula corresponding to pack
                cr = Chroma::clampf(cr * 1.05f);
                cg = Chroma::clampf(cg * 1.02f);
                cb = Chroma::clampf(cb * 0.98f);
                pixel.r = (1.0f - blend) * pixel.r + blend * cr;
                pixel.g = (1.0f - blend) * pixel.g + blend * cg;
                pixel.b = (1.0f - blend) * pixel.b + blend * cb;
            }

            // 5. Finishing Tones
            if (args->finEnable && args->finProfile > 0) {
                float fBlend = Chroma::clampf(args->finInt / 100.0f);
                float luma = 0.2126f * pixel.r + 0.7152f * pixel.g + 0.0722f * pixel.b;
                float hr = pixel.r + std::pow(luma, 1.8f) * 0.04f * fBlend;
                float hg = pixel.g + std::pow(luma, 1.8f) * 0.02f * fBlend;
                float hb = pixel.b - std::pow(luma, 1.8f) * 0.01f * fBlend;
                pixel.r = Chroma::clampf(hr);
                pixel.g = Chroma::clampf(hg);
                pixel.b = Chroma::clampf(hb);
            }

            // 6. Split Toning
            if (args->splitEnable) {
                pixel = Chroma::ApplySplitToning(
                    pixel,
                    args->splitHHue, args->splitHSat,
                    args->splitSHue, args->splitSSat,
                    args->splitBal, args->splitInt
                );
            }

            // 7. Skin Tones
            if (args->skinEnable) {
                pixel = Chroma::ApplySkinToneProtection(
                    origPixel, pixel,
                    args->skinProtect, args->skinHueShift, args->skinSmooth, args->skinInt
                );
            }

            // 8. Color Punch
            if (args->punchEnable) {
                pixel = Chroma::ApplyColorPunch(
                    pixel, args->punchPreset,
                    args->rBoost, args->gBoost, args->bBoost,
                    args->cBoost, args->mBoost, args->yBoost,
                    args->punchInt
                );
            }

            // 9. Advanced Vignette
            if (args->vigEnable) {
                pixel = Chroma::ApplyAdvancedVignette(
                    pixel, normX, normY,
                    args->vigAmount, args->vigSize, args->vigFeather, args->vigRound,
                    args->vigCX, args->vigCY
                );
            }

            // 10. Film Grain
            if (args->grainEnable) {
                int frame = static_cast<int>(args->time);
                pixel = Chroma::ApplyFilmGrain(
                    pixel, x, y, frame,
                    args->grainPreset, args->grainSize, args->grainRough,
                    args->grainShad, args->grainMid, args->grainHigh, args->grainInt
                );
            }

            // 11. Halation
            if (args->haloEnable) {
                Chroma::RGBColor highs = pixel;
                pixel = Chroma::ApplyHalation(
                    pixel, highs,
                    args->haloThresh, args->haloSpread, args->haloSmooth,
                    args->haloInner, 1.0f, args->haloInt
                );
            }

            // Write output
            dstPixel[0] = pixel.r;
            dstPixel[1] = pixel.g;
            dstPixel[2] = pixel.b;
            dstPixel[3] = pixel.a;

            srcPixel += 4;
            dstPixel += 4;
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

    gParamSuite->paramDefine(paramSet, kOfxParamTypeChoice, kParamSkinPreset, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Skin Preset");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupSkin);
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 0, "Natural Warmth");
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 1, "Golden Glow");
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 2, "Fair Skin");
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 3, "Deep Tone");
    gPropSuite->propSetString(pProps, kOfxParamPropChoiceOption, 4, "Rose Tint");

    defSlider(kParamSkinProtection, "Skin Protection", kParamGroupSkin, 50.0, 0.0, 100.0);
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
    defSlider(kParamGrainIntensity, "Intensity", kParamGroupGrain, 50.0, 0.0, 100.0);

    // -----------------------------------------------------------------
    // Group: Halation
    // -----------------------------------------------------------------
    gParamSuite->paramDefine(paramSet, kOfxParamTypeGroup, kParamGroupHalo, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Halation");
    gPropSuite->propSetInt(pProps, kOfxParamPropGroupOpen, 0, 0);

    gParamSuite->paramDefine(paramSet, kOfxParamTypeBoolean, kParamHaloEnable, &pProps);
    gPropSuite->propSetString(pProps, kOfxPropLabel, 0, "Enable");
    gPropSuite->propSetString(pProps, kOfxParamPropParent, 0, kParamGroupHalo);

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
    defSlider(kParamHaloIntensity, "Intensity", kParamGroupHalo, 50.0, 0.0, 100.0);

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
        if (currentLut > 0) {
            gParamSuite->paramSetValue(inst->pCreatLut, currentLut - 1);
        }
    }
    // Handle "Next LUT" button
    else if (std::strcmp(paramName, kParamNextLut) == 0) {
        int currentLut = 0;
        gParamSuite->paramGetValue(inst->pCreatLut, &currentLut);
        int maxLut = static_cast<int>(Chroma::LutManager::Instance().GetCreativeLutNames().size()) - 1;
        if (currentLut < maxLut) {
            gParamSuite->paramSetValue(inst->pCreatLut, currentLut + 1);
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

    return kOfxStatOK;
}

static OfxStatus ActionRender(OfxImageEffectHandle effect, OfxPropertySetHandle inArgs) {
    OfxPropertySetHandle effectProps;
    gEffectSuite->getPropertySet(effect, &effectProps);
    void *data = nullptr;
    gPropSuite->propGetPointer(effectProps, kOfxPropInstanceData, 0, &data);
    PluginInstance *inst = static_cast<PluginInstance*>(data);
    if (!inst) return kOfxStatFailed;

    OfxTime time;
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

    RenderArgs args;
    args.plugin = inst;
    args.srcData = static_cast<float*>(srcData);
    args.dstData = static_cast<float*>(dstData);
    args.renderWindow = renderWindow;
    args.srcRowBytes = srcRowBytes;
    args.dstRowBytes = dstRowBytes;
    args.width = srcBounds.x2 - srcBounds.x1;
    args.height = srcBounds.y2 - srcBounds.y1;
    args.time = time;

    // Fetch snapshot of parameters at render time
    double dVal = 0.0;
    int iVal = 0;

    gParamSuite->paramGetValueAtTime(inst->pConvLut, time, &iVal); args.convLut = iVal;
    gParamSuite->paramGetValueAtTime(inst->pConvOut, time, &iVal); args.convOut = iVal;
    gParamSuite->paramGetValueAtTime(inst->pCreatLut, time, &iVal); args.creativeLut = iVal;
    gParamSuite->paramGetValueAtTime(inst->pLutInt, time, &dVal); args.lutInt = static_cast<float>(dVal);

    gParamSuite->paramGetValueAtTime(inst->pBasicEnable, time, &iVal); args.basicEnable = (iVal != 0);
    gParamSuite->paramGetValueAtTime(inst->pExp, time, &dVal); args.exp = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pTemp, time, &dVal); args.temp = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pTint, time, &dVal); args.tint = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pSat, time, &dVal); args.sat = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pCont, time, &dVal); args.cont = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pHigh, time, &dVal); args.high = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pFade, time, &dVal); args.fade = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pRich, time, &dVal); args.rich = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pBleach, time, &dVal); args.bleach = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pBasicInt, time, &dVal); args.basicInt = static_cast<float>(dVal);

    gParamSuite->paramGetValueAtTime(inst->pBWEnable, time, &iVal); args.bwEnable = (iVal != 0);
    gParamSuite->paramGetValueAtTime(inst->pBWPreset, time, &iVal); args.bwPreset = iVal;
    gParamSuite->paramGetValueAtTime(inst->pBP, time, &dVal); args.bp = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pWP, time, &dVal); args.wp = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pColorMode, time, &iVal); args.colorMode = iVal;
    gParamSuite->paramGetValueAtTime(inst->pBWInt, time, &dVal); args.bwInt = static_cast<float>(dVal);

    gParamSuite->paramGetValueAtTime(inst->pFinEnable, time, &iVal); args.finEnable = (iVal != 0);
    gParamSuite->paramGetValueAtTime(inst->pFinProfile, time, &iVal); args.finProfile = iVal;
    gParamSuite->paramGetValueAtTime(inst->pFinInt, time, &dVal); args.finInt = static_cast<float>(dVal);

    gParamSuite->paramGetValueAtTime(inst->pSplitEnable, time, &iVal); args.splitEnable = (iVal != 0);
    gParamSuite->paramGetValueAtTime(inst->pSplitHighHue, time, &dVal); args.splitHHue = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pSplitHighSat, time, &dVal); args.splitHSat = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pSplitShadowHue, time, &dVal); args.splitSHue = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pSplitShadowSat, time, &dVal); args.splitSSat = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pSplitBalance, time, &dVal); args.splitBal = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pSplitInt, time, &dVal); args.splitInt = static_cast<float>(dVal);

    gParamSuite->paramGetValueAtTime(inst->pSkinEnable, time, &iVal); args.skinEnable = (iVal != 0);
    gParamSuite->paramGetValueAtTime(inst->pSkinPreset, time, &iVal); args.skinPreset = iVal;
    gParamSuite->paramGetValueAtTime(inst->pSkinProtect, time, &dVal); args.skinProtect = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pSkinHueShift, time, &dVal); args.skinHueShift = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pSkinSmooth, time, &dVal); args.skinSmooth = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pSkinInt, time, &dVal); args.skinInt = static_cast<float>(dVal);

    gParamSuite->paramGetValueAtTime(inst->pPunchEnable, time, &iVal); args.punchEnable = (iVal != 0);
    gParamSuite->paramGetValueAtTime(inst->pPunchPreset, time, &iVal); args.punchPreset = iVal;
    gParamSuite->paramGetValueAtTime(inst->pRedBoost, time, &dVal); args.rBoost = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pGreenBoost, time, &dVal); args.gBoost = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pBlueBoost, time, &dVal); args.bBoost = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pCyanBoost, time, &dVal); args.cBoost = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pMagBoost, time, &dVal); args.mBoost = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pYelBoost, time, &dVal); args.yBoost = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pPunchInt, time, &dVal); args.punchInt = static_cast<float>(dVal);

    gParamSuite->paramGetValueAtTime(inst->pVigEnable, time, &iVal); args.vigEnable = (iVal != 0);
    gParamSuite->paramGetValueAtTime(inst->pVigAmount, time, &dVal); args.vigAmount = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pVigSize, time, &dVal); args.vigSize = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pVigFeather, time, &dVal); args.vigFeather = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pVigRound, time, &dVal); args.vigRound = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pVigCX, time, &dVal); args.vigCX = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pVigCY, time, &dVal); args.vigCY = static_cast<float>(dVal);

    gParamSuite->paramGetValueAtTime(inst->pGrainEnable, time, &iVal); args.grainEnable = (iVal != 0);
    gParamSuite->paramGetValueAtTime(inst->pGrainPreset, time, &iVal); args.grainPreset = iVal;
    gParamSuite->paramGetValueAtTime(inst->pGrainSize, time, &dVal); args.grainSize = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pGrainRough, time, &dVal); args.grainRough = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pGrainShad, time, &dVal); args.grainShad = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pGrainMid, time, &dVal); args.grainMid = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pGrainHigh, time, &dVal); args.grainHigh = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pGrainInt, time, &dVal); args.grainInt = static_cast<float>(dVal);

    gParamSuite->paramGetValueAtTime(inst->pHaloEnable, time, &iVal); args.haloEnable = (iVal != 0);
    gParamSuite->paramGetValueAtTime(inst->pHaloPreset, time, &iVal); args.haloPreset = iVal;
    gParamSuite->paramGetValueAtTime(inst->pHaloThresh, time, &dVal); args.haloThresh = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pHaloSpread, time, &dVal); args.haloSpread = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pHaloSmooth, time, &dVal); args.haloSmooth = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pHaloInner, time, &dVal); args.haloInner = static_cast<float>(dVal);
    gParamSuite->paramGetValueAtTime(inst->pHaloInt, time, &dVal); args.haloInt = static_cast<float>(dVal);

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
