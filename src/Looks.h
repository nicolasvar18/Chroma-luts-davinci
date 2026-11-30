#ifndef _CHROMA_LOOKS_H_
#define _CHROMA_LOOKS_H_

#include "ColorScience.h"
#include <string>
#include <vector>

namespace Chroma {

// A parametric, fully smooth colour look. Every creative LUT and finishing profile
// is described by one of these so the OpenFX plugin, the .cube export and the DCTL
// all produce exactly the same picture.
struct HueWindow {
    float center = 0.0f;    // degrees (HSV hue)
    float width = 30.0f;    // degrees (window half width)
    float hueShift = 0.0f;  // degrees to rotate hue inside the window
    float satScale = 1.0f;  // saturation multiplier inside the window
    float lumaScale = 1.0f; // luminance multiplier inside the window (Hue vs Luma)
};

struct LookParams {
    // Per-channel ASC-CDL style primaries, applied after matrix: out = (in * slope + offset) ^ power
    float slope[3]  = {1.0f, 1.0f, 1.0f};
    float offset[3] = {0.0f, 0.0f, 0.0f};
    float power[3]  = {1.0f, 1.0f, 1.0f};
    // 3x3 photochemical dye crosstalk matrix applied in display-linear light (row sums = 1.0)
    float matrix[3][3] = {
        {1.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f},
        {0.0f, 0.0f, 1.0f}
    };
    // Tone
    float gammaMid = 1.0f;      // midtone brightness: < 1 brighter, > 1 darker
    float contrast = 1.0f;      // pivoted S-curve, 1.0 = neutral
    float pivot = 0.435f;
    float lift = 0.0f;          // black lift (matte)      -0.05 .. 0.08
    float gainWhite = 1.0f;     // white multiplier
    float toe = 0.0f;           // smooth film toe         0 .. 1
    float shoulder = 0.0f;      // highlight roll-off      0 .. 1
    // Colour balance (RGB offsets, luminance preserving, weighted by tonal zone)
    float shadowTint[3] = {0.0f, 0.0f, 0.0f};
    float midTint[3]    = {0.0f, 0.0f, 0.0f};
    float highTint[3]   = {0.0f, 0.0f, 0.0f};
    // Hue vs hue / hue vs sat / hue vs luma windows + global hue rotation
    int numWindows = 0;
    HueWindow windows[6];
    float hueRotate = 0.0f;
    // Global chroma
    float saturation = 1.0f;
    float satShadows = 1.0f;     // extra saturation multiplier in shadows
    float satHighs = 1.0f;       // extra saturation multiplier in highlights
    float vibrance = 0.0f;
    float density = 0.0f;        // subtractive film density (darkens saturated colours)
    float highlightDesat = 0.0f; // desaturate towards white in highlights
    float mono = 0.0f;           // blend to monochrome
    float neutralProtect = 0.25f;// fraction of cast removed from neutral pixels
};

// Apply a look to a display referred Rec.709 pixel (0..1)
RGBColor ApplyLook(const RGBColor& in, const LookParams& p);

// Creative looks: index 1..65 (0 = none). Finishing profiles: 1..13 (0 = none).
// Movie references: 1..16 (0 = none).
int   CreativeLookCount();                       // 65
int   FinishingProfileCount();                   // 13
int   MovieReferenceCount();                     // 16
LookParams GetCreativeLook(int index);
LookParams GetFinishingLook(int index);
LookParams GetMovieReferenceLook(int index);
const std::vector<std::string>& CreativeLookNames();    // 66 entries incl. "None"
const std::vector<std::string>& FinishingProfileNames(); // 14 entries incl. "None"
const std::vector<std::string>& MovieReferenceNames();  // 17 entries incl. "None"
// Relative .cube path for the standalone LUT pack, e.g. "Creative/Commercial/Commercial_01_Clean_Daylight"
std::string CreativeLookRelativePath(int index);
std::string FinishingProfileRelativePath(int index);
std::string MovieReferenceRelativePath(int index);

} // namespace Chroma

#endif
