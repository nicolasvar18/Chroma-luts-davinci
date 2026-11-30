#ifndef _CHROMA_PLUGIN_H_
#define _CHROMA_PLUGIN_H_

#include "ofx/ofxCore.h"
#include "ofx/ofxImageEffect.h"
#include "ofx/ofxParam.h"
#include "ofx/ofxProperty.h"
#include "ofx/ofxMultiThread.h"
#include "ofx/ofxMemory.h"
#include "ofx/ofxMessage.h"
#include "ColorScience.h"
#include "Looks.h"
#include "LutEngine.h"
#include "ColorPipeline.h"

#include <mutex>
#include <vector>
#include <memory>
#include <cstdint>

#define kPluginIdentifier "com.chromalab.chromapro"
#define kPluginVersionMajor 1
#define kPluginVersionMinor 5

// Parameter Names (kept stable so existing projects keep their values)
#define kParamGroupLuts "GroupLUTs"
#define kParamConversionLut "ConversionLUT"
#define kParamConversionOutput "ConversionOutput"
#define kParamCreativeLut "CreativeLUT"
#define kParamPrevLut "PrevLUT"
#define kParamNextLut "NextLUT"
#define kParamLutIntensity "LutIntensity"

#define kParamGroupMovie "GroupMovieReferences"
#define kParamMovieEnable "MovieEnable"
#define kParamMovieRef "MovieReference"
#define kParamMovieIntensity "MovieIntensity"
#define kParamMovieWarmth "MovieWarmth"
#define kParamMovieSkinProtect "MovieSkinProtect"
#define kParamMovieHighlightRoll "MovieHighlightRoll"
#define kParamMovieShadowLift "MovieShadowLift"
#define kParamMovieAutoMatch "MovieAutoMatch"

#define kParamGroupBasic "GroupBasicAdjustments"
#define kParamBasicEnable "BasicEnable"
#define kParamExposure "Exposure"
#define kParamTemperature "Temperature"
#define kParamTint "Tint"
#define kParamSaturation "Saturation"
#define kParamContrast "Contrast"
#define kParamHighlights "Highlights"
#define kParamShadows "Shadows"
#define kParamMidtones "Midtones"
#define kParamFade "Fade"
#define kParamColourRichness "ColourRichness"
#define kParamBleachBypass "BleachBypass"
#define kParamBasicIntensity "BasicIntensity"
#define kParamResetBasic "ResetBasicAdjustments"

#define kParamGroupBW "GroupBlackWhitePoint"
#define kParamBWEnable "BWEnable"
#define kParamBWPreset "BWPreset"
#define kParamBlackPoint "BlackPoint"
#define kParamWhitePoint "WhitePoint"
#define kParamColorMode "ColorMode"
#define kParamBWIntensity "BWIntensity"
#define kParamResetBW "ResetBlackWhitePoint"

#define kParamGroupCustom "GroupCustomLUT"
#define kParamCustomLutFolder "CustomLUTFolder"
#define kParamCustomLutBrowse "CustomLUTBrowse"
#define kParamCustomLutIndex "CustomLUTIndex"
#define kParamCustomLutFile "CustomLUTFile"
#define kParamCustomPrevLut "CustomPrevLUT"
#define kParamCustomNextLut "CustomNextLUT"
#define kParamCustomIntensity "CustomIntensity"

#define kParamGroupFinishing "GroupFinishingTones"
#define kParamFinishingEnable "FinishingEnable"
#define kParamFinishingProfile "FinishingProfile"
#define kParamFinishingIntensity "FinishingIntensity"

#define kParamGroupSplit "GroupSplitTone"
#define kParamSplitEnable "SplitEnable"
#define kParamSplitHighHue "SplitHighHue"
#define kParamSplitHighSat "SplitHighSat"
#define kParamSplitMidHue "SplitMidHue"
#define kParamSplitMidSat "SplitMidSat"
#define kParamSplitShadowHue "SplitShadowHue"
#define kParamSplitShadowSat "SplitShadowSat"
#define kParamSplitBalance "SplitBalance"
#define kParamFilmDensity "FilmDensity"
#define kParamSplitIntensity "SplitIntensity"

#define kParamGroupSkin "GroupSkinTones"
#define kParamSkinEnable "SkinEnable"
#define kParamSkinPreset "SkinPreset"
#define kParamSkinProtection "SkinProtection"
#define kParamSkinHueShift "SkinHueShift"
#define kParamSkinSmoothness "SkinSmoothness"
#define kParamSkinIntensity "SkinIntensity"

#define kParamGroupPunch "GroupColorPunch"
#define kParamPunchEnable "PunchEnable"
#define kParamPunchPreset "PunchPreset"
#define kParamRedBoost "RedBoost"
#define kParamGreenBoost "GreenBoost"
#define kParamBlueBoost "BlueBoost"
#define kParamCyanBoost "CyanBoost"
#define kParamMagentaBoost "MagentaBoost"
#define kParamYellowBoost "YellowBoost"
#define kParamPunchIntensity "PunchIntensity"

#define kParamGroupVig "GroupAdvancedVignette"
#define kParamVigEnable "VigEnable"
#define kParamVigAmount "VigAmount"
#define kParamVigSize "VigSize"
#define kParamVigFeather "VigFeather"
#define kParamVigRoundness "VigRoundness"
#define kParamVigCenterX "VigCenterX"
#define kParamVigCenterY "VigCenterY"

#define kParamGroupGrain "GroupFilmGrain"
#define kParamGrainEnable "GrainEnable"
#define kParamGrainPreset "GrainPreset"
#define kParamGrainSize "GrainSize"
#define kParamGrainRoughness "GrainRoughness"
#define kParamGrainShadows "GrainShadows"
#define kParamGrainMidtones "GrainMidtones"
#define kParamGrainHighlights "GrainHighlights"
#define kParamGrainIntensity "GrainIntensity"

#define kParamGroupHalo "GroupHalation"
#define kParamHaloEnable "HaloEnable"
#define kParamHaloPreset "HaloPreset"
#define kParamHaloThreshold "HaloThreshold"
#define kParamHaloSpread "HaloSpread"
#define kParamHaloSmoothness "HaloSmoothness"
#define kParamHaloInnerGlow "HaloInnerGlow"
#define kParamHaloDiffusion "HaloDiffusion"
#define kParamHaloIntensity "HaloIntensity"

#define kParamGroupAi "GroupAiAssistant"
#define kParamAiProvider "AiProvider"
#define kParamAiKey "AiApiKey"
#define kParamAiBaseUrl "AiBaseUrl"
#define kParamAiModel "AiModel"
#define kParamAiStyle "AiStyle"
#define kParamAiContext "AiContext"
#define kParamAiPreview "AiSendPreview"
#define kParamAiTest "AiTestConnection"
#define kParamAiAnalyze "AiAnalyze"
#define kParamAiGeneratePrompt "AiGeneratePrompt"
#define kParamAiSaveKey "AiSaveKey"
#define kParamAiStatus "AiStatus"

#include "AiAssistant.h"

struct PluginInstance {
    OfxImageEffectHandle handle = nullptr;
    OfxParamSetHandle paramSet = nullptr;
    OfxImageClipHandle srcClip = nullptr;
    OfxImageClipHandle dstClip = nullptr;

    // Cached parameter handles
    OfxParamHandle pConvLut = nullptr, pConvOut = nullptr, pCreatLut = nullptr, pLutInt = nullptr;
    OfxParamHandle pMovieEnable = nullptr, pMovieRef = nullptr, pMovieInt = nullptr, pMovieWarmth = nullptr,
                   pMovieSkinProtect = nullptr, pMovieHighlightRoll = nullptr, pMovieShadowLift = nullptr;
    OfxParamHandle pBasicEnable = nullptr, pExp = nullptr, pTemp = nullptr, pTint = nullptr, pSat = nullptr, pCont = nullptr,
                   pHigh = nullptr, pShadows = nullptr, pMidtones = nullptr, pFade = nullptr, pRich = nullptr, pBleach = nullptr, pBasicInt = nullptr;
    OfxParamHandle pBWEnable = nullptr, pBWPreset = nullptr, pBP = nullptr, pWP = nullptr, pColorMode = nullptr, pBWInt = nullptr;
    OfxParamHandle pCustomFolder = nullptr, pCustomIndex = nullptr, pCustomFile = nullptr, pCustomInt = nullptr;
    OfxParamHandle pFinEnable = nullptr, pFinProfile = nullptr, pFinInt = nullptr;
    OfxParamHandle pSplitEnable = nullptr, pSplitHighHue = nullptr, pSplitHighSat = nullptr, pSplitMidHue = nullptr, pSplitMidSat = nullptr,
                   pSplitShadowHue = nullptr, pSplitShadowSat = nullptr, pSplitBalance = nullptr, pFilmDensity = nullptr, pSplitInt = nullptr;
    OfxParamHandle pSkinEnable = nullptr, pSkinPreset = nullptr, pSkinProtect = nullptr, pSkinHueShift = nullptr,
                   pSkinSmooth = nullptr, pSkinInt = nullptr;
    OfxParamHandle pPunchEnable = nullptr, pPunchPreset = nullptr, pRedBoost = nullptr, pGreenBoost = nullptr, pBlueBoost = nullptr,
                   pCyanBoost = nullptr, pMagBoost = nullptr, pYelBoost = nullptr, pPunchInt = nullptr;
    OfxParamHandle pVigEnable = nullptr, pVigAmount = nullptr, pVigSize = nullptr, pVigFeather = nullptr, pVigRound = nullptr,
                   pVigCX = nullptr, pVigCY = nullptr;
    OfxParamHandle pGrainEnable = nullptr, pGrainPreset = nullptr, pGrainSize = nullptr, pGrainRough = nullptr, pGrainShad = nullptr,
                   pGrainMid = nullptr, pGrainHigh = nullptr, pGrainInt = nullptr;
    OfxParamHandle pHaloEnable = nullptr, pHaloPreset = nullptr, pHaloThresh = nullptr, pHaloSpread = nullptr, pHaloSmooth = nullptr,
                   pHaloInner = nullptr, pHaloDiff = nullptr, pHaloInt = nullptr;

    OfxParamHandle pAiProvider = nullptr, pAiKey = nullptr, pAiBaseUrl = nullptr, pAiModel = nullptr, pAiStyle = nullptr, pAiContext = nullptr, pAiPreview = nullptr,
                   pAiStatus = nullptr;

    // AI frame snapshot captured during render (captures automatically on new frames)
    std::mutex aiMutex;
    Chroma::FrameSnapshot aiSnapshot;
    OfxTime aiSnapshotTime = -1e12;
    bool aiCaptureWanted = true;

    // Baked colour LUT cache (keyed by parameter hash)
    struct BakedEntry {
        std::uint64_t key = 0;
        std::shared_ptr<Chroma::Lut3D> lut;
    };
    std::mutex cacheMutex;
    std::vector<BakedEntry> bakedCache;
};

#endif
