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
#include "LutEngine.h"

#define kPluginIdentifier "com.chromalab.chromapro"
#define kPluginVersionMajor 1
#define kPluginVersionMinor 0

// Parameter Names
#define kParamGroupLuts "GroupLUTs"
#define kParamConversionLut "ConversionLUT"
#define kParamConversionOutput "ConversionOutput"
#define kParamCreativeLut "CreativeLUT"
#define kParamPrevLut "PrevLUT"
#define kParamNextLut "NextLUT"
#define kParamLutIntensity "LutIntensity"

#define kParamGroupBasic "GroupBasicAdjustments"
#define kParamBasicEnable "BasicEnable"
#define kParamExposure "Exposure"
#define kParamTemperature "Temperature"
#define kParamTint "Tint"
#define kParamSaturation "Saturation"
#define kParamContrast "Contrast"
#define kParamHighlights "Highlights"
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
#define kParamCustomLut "CustomLUTChoice"
#define kParamCustomLutFile "CustomLUTFile"
#define kParamLoadCustomLut "LoadCustomLUT"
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
#define kParamSplitShadowHue "SplitShadowHue"
#define kParamSplitShadowSat "SplitShadowSat"
#define kParamSplitBalance "SplitBalance"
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
#define kParamHaloIntensity "HaloIntensity"

struct PluginInstance {
    OfxImageEffectHandle handle;
    OfxParamSetHandle paramSet;
    OfxImageClipHandle srcClip;
    OfxImageClipHandle dstClip;

    // Cached parameter handles
    OfxParamHandle pConvLut, pConvOut, pCreatLut, pLutInt;
    OfxParamHandle pBasicEnable, pExp, pTemp, pTint, pSat, pCont, pHigh, pFade, pRich, pBleach, pBasicInt;
    OfxParamHandle pBWEnable, pBWPreset, pBP, pWP, pColorMode, pBWInt;
    OfxParamHandle pCustomLut, pCustomFile, pCustomInt;
    OfxParamHandle pFinEnable, pFinProfile, pFinInt;
    OfxParamHandle pSplitEnable, pSplitHighHue, pSplitHighSat, pSplitShadowHue, pSplitShadowSat, pSplitBalance, pSplitInt;
    OfxParamHandle pSkinEnable, pSkinPreset, pSkinProtect, pSkinHueShift, pSkinSmooth, pSkinInt;
    OfxParamHandle pPunchEnable, pPunchPreset, pRedBoost, pGreenBoost, pBlueBoost, pCyanBoost, pMagBoost, pYelBoost, pPunchInt;
    OfxParamHandle pVigEnable, pVigAmount, pVigSize, pVigFeather, pVigRound, pVigCX, pVigCY;
    OfxParamHandle pGrainEnable, pGrainPreset, pGrainSize, pGrainRough, pGrainShad, pGrainMid, pGrainHigh, pGrainInt;
    OfxParamHandle pHaloEnable, pHaloPreset, pHaloThresh, pHaloSpread, pHaloSmooth, pHaloInner, pHaloInt;
};

#endif
