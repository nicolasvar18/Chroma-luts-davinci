// =============================================================================
// chroma_selftest - numerical checks for the colour engine + optional test chart
//
//   chroma_selftest [--chart <out_dir>]
// =============================================================================
#include "ColorScience.h"
#include "Looks.h"
#include "LutEngine.h"
#include "ColorPipeline.h"
#include "AiAssistant.h"
#include "MiniJson.h"
#include "PngEncoder.h"

#include <cstdio>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>
#include <filesystem>

using namespace Chroma;

static int gFailures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { std::printf("  FAIL: %s\n", msg); ++gFailures; } } while (0)

// Find the code value that decodes to 'target' (decoders are monotonic)
static float EncodeByBisection(int profile, float target) {
    float lo = 0.0f, hi = 1.0f;
    for (int i = 0; i < 60; ++i) {
        float mid = 0.5f * (lo + hi);
        if (DecodeCameraLog(profile, mid) < target) lo = mid; else hi = mid;
    }
    return 0.5f * (lo + hi);
}

static void TestDecoders() {
    std::printf("Camera decoders (code value of 18%% grey / 90%% white, output code value):\n");
    // Published mid-grey code values (approx.)
    struct Ref { int p; float grey; float tol; };
    const Ref refs[] = {
        {CAM_APPLE_LOG_IPHONE, 0.488f, 0.01f},
        {CAM_SONY_SLOG3, 0.410f, 0.01f},
        {CAM_SONY_SLOG2, 0.323f, 0.01f},
        {CAM_CANON_CLOG, 0.328f, 0.01f},
        {CAM_CANON_CLOG2, 0.398f, 0.01f},
        {CAM_CANON_CLOG3, 0.343f, 0.01f},
        {CAM_PANASONIC_VLOG, 0.423f, 0.01f},
        {CAM_BMD_FILM_GEN5, 0.384f, 0.01f},
        {CAM_FUJI_FLOG, 0.459f, 0.01f},
        {CAM_FUJI_FLOG2, 0.391f, 0.01f},
        {CAM_DJI_DLOG, 0.399f, 0.01f},
        {CAM_ARRI_LOGC3, 0.391f, 0.01f},
        {CAM_ARRI_LOGC4, 0.278f, 0.01f},
        {CAM_RED_LOG3G10, 0.333f, 0.01f},
        {CAM_NIKON_NLOG, 0.354f, 0.01f},
    };
    for (int p = 1; p < CAM_COUNT; ++p) {
        float cvGrey = EncodeByBisection(p, 0.18f);
        float cvWhite = EncodeByBisection(p, 0.90f);
        RGBColor outGrey = ConvertCameraLogToRec709(RGBColor(cvGrey, cvGrey, cvGrey), p, OUT_REC709_GAMMA_24);
        RGBColor outWhite = ConvertCameraLogToRec709(RGBColor(cvWhite, cvWhite, cvWhite), p, OUT_REC709_GAMMA_24);
        RGBColor outBlack = ConvertCameraLogToRec709(RGBColor(0.0f, 0.0f, 0.0f), p, OUT_REC709_GAMMA_24);
        std::printf("  %-32s grey cv %.3f -> %.3f | white cv %.3f -> %.3f | black -> %.3f\n",
                    CameraProfileName(p), cvGrey, outGrey.g, cvWhite, outWhite.g, outBlack.g);
        CHECK(std::fabs(outGrey.g - 0.42f) < 0.015f, "grey should land on ~42% Rec.709");
        CHECK(outWhite.g > 0.73f && outWhite.g < 0.90f, "90% white should land between 73% and 90%");
        CHECK(outBlack.g < 0.06f, "camera black should stay near black");
        // monotonic
        float prev = -1.0f;
        bool mono = true;
        for (int i = 0; i <= 200; ++i) {
            float v = DecodeCameraLog(p, i / 200.0f);
            if (v < prev) mono = false;
            prev = v;
        }
        CHECK(mono, "decoder must be monotonic");
        for (const Ref& r : refs) {
            if (r.p == p) CHECK(std::fabs(cvGrey - r.grey) < r.tol, "mid grey code value differs from the published value");
        }
    }
    // Matrices: white must map to white; DJI D-Log M must use Rec.709 identity matrix; BMD Gen 4 differs from Gen 5
    for (int p = 1; p < CAM_COUNT; ++p) {
        float r = 1, g = 1, b = 1;
        MulMat3(CameraToRec709Matrix(p), r, g, b);
        CHECK(std::fabs(r - 1) < 2e-3f && std::fabs(g - 1) < 2e-3f && std::fabs(b - 1) < 2e-3f, "camera->709 matrix must preserve D65 white");
    }
    CHECK(std::fabs(CameraToRec709Matrix(CAM_DJI_DLOG_M).m[0][0] - 1.0f) < 1e-5f, "DJI D-Log M must use Rec.709 primaries");
    CHECK(std::fabs(DecodeCameraLog(CAM_BMD_FILM_GEN4, 0.7f) - DecodeCameraLog(CAM_BMD_FILM_GEN5, 0.7f)) > 0.05f, "BMD Gen 4 curve must be distinct from Gen 5");
}

static void TestLut() {
    std::printf("LUT engine:\n");
    // identity bake
    ColorPipelineParams p;
    CHECK(p.IsIdentity(), "default params must be identity");
    Lut3D ident;
    ident.BuildProcedural(17, [](float r, float g, float b) { return RGBColor(r, g, b); });
    float maxErr = 0.0f;
    for (int i = 0; i < 1000; ++i) {
        float r = (i * 0.618f) - std::floor(i * 0.618f);
        float g = (i * 0.414f) - std::floor(i * 0.414f);
        float b = (i * 0.732f) - std::floor(i * 0.732f);
        RGBColor o = ident.SampleTetrahedral(r, g, b);
        maxErr = std::max(maxErr, std::max(std::fabs(o.r - r), std::max(std::fabs(o.g - g), std::fabs(o.b - b))));
    }
    CHECK(maxErr < 1e-4f, "tetrahedral interpolation of identity must be exact");

    // Bake a conversion + look and compare against direct evaluation
    p.cameraProfile = CAM_APPLE_LOG_IPHONE;
    p.creativeLook = 55;
    p.finishingProfile = 4;
    p.splitHighSat = 20.0f; p.splitShadowSat = 20.0f;
    p.skinProtection = 50.0f;
    p.redBoost = 20.0f;
    ColorPipeline pipe(p);
    auto baked = BakePipelineLut(p, 65);
    float maxDiff = 0.0f;
    int over = 0;
    const int N = 4000;
    for (int i = 0; i < N; ++i) {
        float r = 0.05f + 0.9f * ((i * 0.618f) - std::floor(i * 0.618f));
        float g = 0.05f + 0.9f * ((i * 0.414f) - std::floor(i * 0.414f));
        float b = 0.05f + 0.9f * ((i * 0.732f) - std::floor(i * 0.732f));
        RGBColor a = pipe.Evaluate(RGBColor(r, g, b));
        RGBColor c = baked->SampleTetrahedral(r, g, b);
        float d = std::max(std::fabs(a.r - c.r), std::max(std::fabs(a.g - c.g), std::fabs(a.b - c.b)));
        maxDiff = std::max(maxDiff, d);
        if (d > 0.02f) ++over;
    }
    std::printf("  baked 65^3 vs direct evaluation: max abs diff = %.4f, %.2f%% of samples above 0.02\n", maxDiff, 100.0 * over / N);
    CHECK(maxDiff < 0.16f, "65^3 bake max error (extreme out-of-gamut log colours) should stay below 0.16");
    CHECK(over * 100 < N * 2, "less than 2% of samples may deviate more than 0.02 from direct evaluation");

    // .cube round trip
    std::error_code ec;
    std::filesystem::path tmp = std::filesystem::temp_directory_path(ec) / "chroma_selftest_roundtrip.cube";
    CHECK(baked->SaveToCubeFile(tmp.string(), "roundtrip"), "SaveToCubeFile");
    Lut3D loaded;
    std::string err;
    CHECK(loaded.LoadFromCubeFile(tmp.string(), &err), "LoadFromCubeFile");
    if (loaded.IsLoaded()) {
        float d = 0.0f;
        for (int i = 0; i < 500; ++i) {
            float r = (i * 0.618f) - std::floor(i * 0.618f), g = (i * 0.414f) - std::floor(i * 0.414f), b = (i * 0.732f) - std::floor(i * 0.732f);
            RGBColor a = baked->SampleTetrahedral(r, g, b), c = loaded.SampleTetrahedral(r, g, b);
            d = std::max(d, std::fabs(a.r - c.r) + std::fabs(a.g - c.g) + std::fabs(a.b - c.b));
        }
        CHECK(d < 1e-4f, ".cube round trip must be lossless to 6 decimals");
    }
    std::filesystem::remove(tmp, ec);
}


static void TestAi() {
    std::printf("AI assistant (offline):\n");
    // JSON round trip
    Json j;
    std::string err;
    CHECK(Json::Parse("{\"a\":[1,2.5,\"x\\u00e9\",true,null],\"b\":{\"c\":-3e2}}", j, &err), "json parse");
    CHECK(j["a"].size() == 5 && j["a"].at(1).asNumber() == 2.5 && j["a"].at(2).asString() == "x\xc3\xa9", "json values");
    CHECK(j["b"]["c"].asNumber() == -300.0, "json nested number");
    Json back; CHECK(Json::Parse(j.dump(), back, &err) && back["b"]["c"].asNumber() == -300.0, "json dump/parse");
    CHECK(!Json::Parse("{\"a\":}", j, &err), "json rejects garbage");

    // PNG + base64
    std::uint8_t px[12] = {255, 0, 0, 0, 255, 0, 0, 0, 255, 255, 255, 255};
    std::vector<std::uint8_t> png = EncodePngRgb8(px, 2, 2);
    CHECK(png.size() > 60 && png[1] == 'P' && png[2] == 'N' && png[3] == 'G', "png signature");
    CHECK(Base64Encode((const std::uint8_t*)"Man", 3) == "TWFu" && Base64Encode((const std::uint8_t*)"Ma", 2) == "TWE=", "base64");

    // Snapshot + stats on a synthetic frame (bottom-up RGBA like OpenFX)
    const int W = 64, H = 36;
    std::vector<float> img((size_t)W * H * 4);
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
        float* p = &img[((size_t)y * W + x) * 4];
        float v = (float)x / (W - 1);
        p[0] = v; p[1] = v * 0.9f; p[2] = v * 0.8f; p[3] = 1.0f;
    }
    FrameSnapshot snap;
    BuildSnapshot(img.data(), W, H, W * 4, 4, true, 32, snap);
    CHECK(snap.Valid() && snap.width == 32 && snap.height == 18, "snapshot downsample");
    FrameStats st = ComputeFrameStats(snap);
    CHECK(st.meanLuma > 0.4f && st.meanLuma < 0.55f && st.p99 > 0.9f && st.p1 < 0.1f, "frame stats percentiles");
    CHECK(st.meanR > st.meanB, "frame stats colour means");
    CHECK(!FrameStatsToText(st).empty() && SnapshotToPngDataUrl(snap).rfind("data:image/png;base64,", 0) == 0, "stats text + data url");

    // Prompt mentions every look and the style
    std::string sys = BuildSystemPrompt();
    CHECK(sys.find("65:") != std::string::npos && sys.find("Kodak 2383") != std::string::npos, "system prompt lists the catalogue");
    std::string usr = BuildUserPrompt(st, AiStyle::Cinematic, CAM_SONY_SLOG3, "es", "entrevista en estudio", 3);
    CHECK(usr.find("Cinematic") != std::string::npos && usr.find("S-Log3") != std::string::npos && usr.find("Spanish") != std::string::npos && usr.find("entrevista") != std::string::npos && usr.find("3 frames") != std::string::npos, "user prompt");

    // Reply parsing: fences, prose, clamping, name lookup, punch object
    std::string reply = "Sure! Here is the grade:\n```json\n{\"looks_like_log\": true, \"camera_profile\": 1, \"creative_look\": \"Golden Hour\", \"look_intensity\": 250, "
                        "\"contrast\": 1.15, \"exposure\": \"0.3\", \"punch\": {\"red\": 20, \"blue\": -10}, \"grain_preset\": 2, "
                        "\"grain_intensity\": 25, \"vignette_amount\": -35, \"skin_protection\": 50, \"notes\": \"Calido y cinematografico\"}\n```";
    AiSuggestion sg;
    CHECK(ParseSuggestion(reply, sg, &err), "parse suggestion");
    CHECK(sg.params["CreativeLUT"] == 18.0, "look resolved by name (Golden Hour = 18)");
    CHECK(sg.cameraProfile == 1 && sg.looksLikeLog, "camera profile parsed");
    CHECK(sg.params["LutIntensity"] == 200.0, "intensity clamped to 200");
    CHECK(std::fabs(sg.params["Exposure"] - 0.3) < 1e-9 && sg.params["RedBoost"] == 20.0 && sg.params["BlueBoost"] == -10.0, "numbers and punch object");
    CHECK(sg.params["GrainPreset"] == 2.0 && sg.params["VigAmount"] == -35.0 && sg.notes == "Calido y cinematografico", "presets, vignette, notes");
    CHECK(!ParseSuggestion("no json here", sg, &err), "parse rejects non-json");

    // Config file round trip (temp path through env override is not available; just check the path is absolute)
    CHECK(!AiConfigPath().empty() && AiConfigPath().find("ChromaPro") != std::string::npos, "config path");

    // Offline prompt engine camera ID mapping & MovieReference clamp
    CHECK(GeneratePromptGrade("ARRI LogC3 cinema", &st, AiStyle::Cinematic, 0).cameraProfile == CAM_ARRI_LOGC3, "ARRI LogC3 prompt index");
    CHECK(GeneratePromptGrade("RED Log3G10 Dune", &st, AiStyle::Cinematic, 0).cameraProfile == CAM_RED_LOG3G10, "RED Log3G10 prompt index");
    CHECK(GeneratePromptGrade("Nikon N-Log forest", &st, AiStyle::Travel, 0).cameraProfile == CAM_NIKON_NLOG, "Nikon N-Log prompt index");
    CHECK(GeneratePromptGrade("Rec.709 clean interview", &st, AiStyle::Interview, 0).cameraProfile == 0, "Rec.709 must not set log conversion");
    AiSuggestion negLift;
    CHECK(ParseSuggestion("{\"movie_reference\": 2, \"movie_shadow_lift\": -35, \"shadows\": 20}", negLift, &err), "parse negative movie shadow lift");
    CHECK(negLift.params["MovieShadowLift"] == -35.0 && negLift.params["Shadows"] == 20.0, "negative movie shadow lift & shadows parsed");
}

static void TestLooks() {
    std::printf("Looks (smoothness & neutrality):\n");
    for (int i = 1; i <= CreativeLookCount(); ++i) {
        LookParams lp = GetCreativeLook(i);
        // greys must stay (nearly) neutral unless the look is intentionally tinted
        RGBColor g = ApplyLook(RGBColor(0.5f, 0.5f, 0.5f), lp);
        float chroma = std::max(std::fabs(g.r - g.g), std::max(std::fabs(g.g - g.b), std::fabs(g.r - g.b)));
        CHECK(chroma < 0.09f, "mid grey must not pick up a strong cast");
        // smooth along a hue sweep: neighbouring hues must not jump
        float prevR = -1, prevG = -1, prevB = -1;
        bool smooth = true;
        for (int h = 0; h <= 720; ++h) {
            float r, gg, b;
            HSVtoRGB(h * 0.5f, 0.6f, 0.6f, r, gg, b);
            RGBColor o = ApplyLook(RGBColor(r, gg, b), lp);
            if (prevR >= 0.0f) {
                float jump = std::fabs(o.r - prevR) + std::fabs(o.g - prevG) + std::fabs(o.b - prevB);
                if (jump > 0.03f) smooth = false;
            }
            prevR = o.r; prevG = o.g; prevB = o.b;
        }
        CHECK(smooth, "look must be smooth across hues (no banding)");
        // monotonic grey ramp
        float prev = -1.0f;
        bool mono = true;
        for (int k = 0; k <= 256; ++k) {
            float v = k / 256.0f;
            RGBColor o = ApplyLook(RGBColor(v, v, v), lp);
            float y = Luma709(o);
            if (y < prev - 1e-4f) mono = false;
            prev = y;
        }
        CHECK(mono, "grey ramp must stay monotonic");
    }
    for (int i = 1; i <= FinishingProfileCount(); ++i) {
        LookParams lp = GetFinishingLook(i);
        float prev = -1.0f;
        bool mono = true;
        for (int k = 0; k <= 256; ++k) {
            float v = k / 256.0f;
            RGBColor o = ApplyLook(RGBColor(v, v, v), lp);
            float y = Luma709(o);
            if (y < prev - 1e-4f) mono = false;
            prev = y;
        }
        CHECK(mono, "finishing grey ramp must stay monotonic");
    }
    for (int i = 1; i <= MovieReferenceCount(); ++i) {
        LookParams lp = GetMovieReferenceLook(i);
        float prev = -1.0f;
        bool mono = true;
        for (int k = 0; k <= 256; ++k) {
            float v = k / 256.0f;
            RGBColor o = ApplyLook(RGBColor(v, v, v), lp);
            float y = Luma709(o);
            if (y < prev - 1e-4f) mono = false;
            prev = y;
        }
        CHECK(mono, "movie reference grey ramp must stay monotonic");
    }

    // Calibration against professional Rec.709 LUT packs: deep toe, neutral greys, real saturation
    for (int i = 1; i <= CreativeLookCount(); ++i) {
        LookParams lp = GetCreativeLook(i);
        double greyChroma = 0; int n = 0;
        for (int k = 1; k <= 19; ++k) {
            float v = k / 20.0f;
            RGBColor o = ApplyLook(RGBColor(v, v, v), lp);
            greyChroma += std::max(o.r, std::max(o.g, o.b)) - std::min(o.r, std::min(o.g, o.b));
            ++n;
        }
        greyChroma /= n;
        float toe = Luma709(ApplyLook(RGBColor(0.1f, 0.1f, 0.1f), lp));
        float mid = Luma709(ApplyLook(RGBColor(0.5f, 0.5f, 0.5f), lp));
        double satRatio = 0; int m = 0;
        for (int h = 0; h < 360; h += 30) {
            float r, g, b; HSVtoRGB((float)h, 0.6f, 0.6f, r, g, b);
            RGBColor o = ApplyLook(RGBColor(r, g, b), lp);
            float oh, os, ov; RGBtoHSV(o.r, o.g, o.b, oh, os, ov);
            satRatio += os / 0.6f; ++m;
        }
        satRatio /= m;
        bool mono = lp.mono > 0.5f;
        bool washed = lp.saturation <= 1.05f; // intentionally muted looks
        bool matte = lp.lift >= 0.015f || lp.gammaMid <= 0.95f; // intentionally lifted / airy looks
        if (greyChroma > 0.05) { std::printf("  look %d grey chroma %.3f\n", i, greyChroma); }
        CHECK(greyChroma <= 0.05, "neutral greys must stay (nearly) neutral");
        CHECK(matte || toe <= 0.08f, "blacks must be deep (0.1 -> <= 0.08)");
        CHECK(mid > 0.35f && mid < 0.60f, "mid grey must stay in the mids");
        CHECK(mono || washed || satRatio >= 0.98, "colours must gain saturation like professional LUTs");
    }
    CHECK(CreativeLookNames().size() == 66, "66 creative names incl. None");
    CHECK(FinishingProfileNames().size() == 14, "14 finishing names incl. None");
}

// ---------------------------------------------------------------------
// Test chart (PPM) for visual inspection
// ---------------------------------------------------------------------
static void WritePPM(const std::string& path, int w, int h, const std::vector<float>& rgb) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    std::fprintf(f, "P6\n%d %d\n255\n", w, h);
    std::vector<unsigned char> row(w * 3);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            for (int c = 0; c < 3; ++c) {
                float v = rgb[((size_t)y * w + x) * 3 + c];
                row[x * 3 + c] = (unsigned char)std::lround(clampf(v) * 255.0f);
            }
        }
        std::fwrite(row.data(), 1, row.size(), f);
    }
    std::fclose(f);
}

// Synthetic chart: grey ramp, saturation ramps for 12 hues, skin patches, colour checker-ish patches
static void MakeChart(int w, int h, std::vector<float>& img) {
    img.assign((size_t)w * h * 3, 0.0f);
    auto put = [&](int x, int y, float r, float g, float b) {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        float* p = &img[((size_t)y * w + x) * 3];
        p[0] = r; p[1] = g; p[2] = b;
    };
    int rampH = h / 5;
    for (int y = 0; y < rampH; ++y)
        for (int x = 0; x < w; ++x) { float v = (float)x / (w - 1); put(x, y, v, v, v); }
    // hue x saturation sweep
    for (int y = rampH; y < 3 * rampH; ++y) {
        float sat = (float)(y - rampH) / (2 * rampH - 1);
        for (int x = 0; x < w; ++x) {
            float hue = 360.0f * x / (float)w;
            float r, g, b;
            HSVtoRGB(hue, sat, 0.75f, r, g, b);
            put(x, y, r, g, b);
        }
    }
    // patches: skin tones + primaries
    const float patches[][3] = {
        {0.86f, 0.66f, 0.56f}, {0.78f, 0.56f, 0.44f}, {0.62f, 0.42f, 0.32f}, {0.45f, 0.28f, 0.20f}, {0.30f, 0.18f, 0.13f},
        {0.72f, 0.12f, 0.10f}, {0.92f, 0.70f, 0.12f}, {0.18f, 0.55f, 0.22f}, {0.12f, 0.45f, 0.75f}, {0.55f, 0.20f, 0.60f},
        {0.20f, 0.65f, 0.65f}, {0.95f, 0.95f, 0.95f}, {0.60f, 0.60f, 0.60f}, {0.30f, 0.30f, 0.30f}, {0.08f, 0.08f, 0.08f},
    };
    int n = (int)(sizeof(patches) / sizeof(patches[0]));
    int pw = w / n;
    for (int i = 0; i < n; ++i)
        for (int y = 3 * rampH; y < 4 * rampH; ++y)
            for (int x = i * pw; x < (i + 1) * pw; ++x) put(x, y, patches[i][0], patches[i][1], patches[i][2]);
    // bottom: luminance x hue gradient (value ramp for 6 hues)
    for (int y = 4 * rampH; y < h; ++y) {
        float val = (float)(y - 4 * rampH) / (h - 4 * rampH - 1);
        for (int x = 0; x < w; ++x) {
            float hue = 60.0f * (x * 6 / w);
            float r, g, b;
            HSVtoRGB(hue, 0.7f, 0.1f + 0.9f * val, r, g, b);
            put(x, y, r, g, b);
        }
    }
}

static void RenderChart(const std::string& outDir) {
    std::error_code ec;
    std::filesystem::create_directories(outDir, ec);
    const int w = 720, h = 400;
    std::vector<float> chart;
    MakeChart(w, h, chart);
    WritePPM(outDir + "/00_source.ppm", w, h, chart);

    struct Case { const char* name; ColorPipelineParams p; };
    std::vector<Case> cases;
    for (int look : {1, 6, 12, 13, 15, 18, 27, 28, 37, 38, 50, 51, 58, 65}) {
        Case c; c.name = nullptr; c.p.creativeLook = look; cases.push_back(c);
    }
    for (int fin = 1; fin <= 13; ++fin) {
        Case c; c.name = nullptr; c.p.finishingProfile = fin; cases.push_back(c);
    }
    int idx = 1;
    for (Case& c : cases) {
        ColorPipeline pipe(c.p);
        std::vector<float> out(chart.size());
        for (size_t i = 0; i < chart.size(); i += 3) {
            RGBColor o = pipe.Evaluate(RGBColor(chart[i], chart[i + 1], chart[i + 2]));
            out[i] = o.r; out[i + 1] = o.g; out[i + 2] = o.b;
        }
        std::string name = c.p.creativeLook ? CreativeLookNames()[c.p.creativeLook] : FinishingProfileNames()[c.p.finishingProfile];
        for (char& ch : name) if (ch == ' ' || ch == '&') ch = '_';
        char buf[512];
        std::snprintf(buf, sizeof(buf), "%s/%02d_%s.ppm", outDir.c_str(), idx++, name.c_str());
        WritePPM(buf, w, h, out);
    }
    // Apple Log conversion of a synthetic log ramp: encode scene linear sweep -3..+5 stops
    {
        std::vector<float> logImg((size_t)w * h * 3, 0.0f);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                float stops = -6.0f + 11.0f * x / (float)(w - 1);
                float lin = 0.18f * std::pow(2.0f, stops);
                float hue = 360.0f * y / (float)h;
                float r, g, b;
                HSVtoRGB(hue, (y < h / 4) ? 0.0f : 0.5f, 1.0f, r, g, b);
                // scene linear colour then encode to Apple Log via bisection (slow but fine for a chart)
                float cr = EncodeByBisection(CAM_APPLE_LOG_IPHONE, lin * r);
                float cg = EncodeByBisection(CAM_APPLE_LOG_IPHONE, lin * g);
                float cb = EncodeByBisection(CAM_APPLE_LOG_IPHONE, lin * b);
                float* p = &logImg[((size_t)y * w + x) * 3];
                p[0] = cr; p[1] = cg; p[2] = cb;
            }
        }
        WritePPM(outDir + "/90_applelog_source.ppm", w, h, logImg);
        ColorPipelineParams p; p.cameraProfile = CAM_APPLE_LOG_IPHONE;
        ColorPipeline pipe(p);
        std::vector<float> out(logImg.size());
        for (size_t i = 0; i < logImg.size(); i += 3) {
            RGBColor o = pipe.Evaluate(RGBColor(logImg[i], logImg[i + 1], logImg[i + 2]));
            out[i] = o.r; out[i + 1] = o.g; out[i + 2] = o.b;
        }
        WritePPM(outDir + "/91_applelog_to_rec709.ppm", w, h, out);
    }
    std::printf("Chart images written to %s\n", outDir.c_str());
}

// The interactive bake cache must be invisible: whatever sequence of edits a colourist makes,
// the cached/staged bake has to equal an uncached bake bit for bit.
static void TestBakeCache() {
    std::printf("Bake cache\n");
    BakeCache cache;
    ColorPipelineParams p;
    unsigned seed = 12345u;
    auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return (float)((seed >> 8) & 0xffff) / 65535.0f; };
    int mismatches = 0, bakes = 0;
    const int n = 17;
    for (int step = 0; step < 220; ++step) {
        // Either keep dragging the same control (most steps) or jump to another one
        static int control = 0;
        if (step % 6 == 0) control = (int)(rnd() * 15.99f);
        switch (control) {
            case 0: p.cameraProfile = (int)(rnd() * 5.99f); break;
            case 1: p.basic.exposure = rnd() - 0.5f; break;
            case 2: p.basic.contrast = 0.8f + 0.5f * rnd(); break;
            case 3: p.blackPoint = 10.0f * rnd(); p.whitePoint = 10.0f * rnd(); break;
            case 4: p.movieReference = (int)(rnd() * 16.99f); break;
            case 5: p.movieIntensity = 150.0f * rnd(); break;
            case 6: p.movieSkinProtect = 100.0f * rnd(); break;
            case 7: p.creativeLook = (int)(rnd() * 65.99f); break;
            case 8: p.creativeIntensity = 200.0f * rnd(); break;
            case 9: p.finishingProfile = (int)(rnd() * 13.99f); break;
            case 10: p.finishingIntensity = 100.0f * rnd(); break;
            case 11: p.splitHighSat = 40.0f * rnd(); p.filmDensity = 40.0f * rnd(); break;
            case 12: p.skinProtection = 100.0f * rnd(); p.skinSmoothness = 50.0f * rnd(); break;
            case 13: p.redBoost = 60.0f * rnd() - 30.0f; break;
            case 14: p.movieHighlightRoll = 100.0f * rnd(); p.movieWarmth = 40.0f * rnd() - 20.0f; break;
            default: p.punchIntensity = 100.0f * rnd(); break;
        }
        if (p.IsIdentity()) continue;
        auto cached = BakePipelineLut(p, n, nullptr, &cache);
        auto direct = BakePipelineLut(p, n);
        ++bakes;
        if (std::memcmp(cached->Data(), direct->Data(), sizeof(RGBColor) * n * n * n) != 0) ++mismatches;
        // and the staged evaluation must agree with the plain per-pixel entry point
        ColorPipeline pipe(p);
        RGBColor a = pipe.Evaluate(RGBColor(0.25f, 0.5f, 0.75f));
        RGBColor c = direct->Data()[4 + 8 * n + 12 * n * n];
        if (a.r != c.r || a.g != c.g || a.b != c.b) ++mismatches;
    }
    std::printf("  %d edit steps baked with and without the cache: %d mismatches\n", bakes, mismatches);
    CHECK(bakes > 150, "bake cache test must exercise many states");
    CHECK(mismatches == 0, "cached bake must be bit-identical to an uncached bake");

    // GetOrBake returns the same finished LUT for the same parameters
    ColorPipelineParams q; q.creativeLook = 3;
    auto l1 = cache.GetOrBake(q, n, nullptr), l2 = cache.GetOrBake(q, n, nullptr);
    CHECK(l1 && l1 == l2, "finished LUTs must be reused");
    CHECK(cache.GetOrBake(ColorPipelineParams(), n, nullptr) == nullptr, "identity pipeline needs no LUT");

    // The inlined render sampler matches the reference sampler
    float maxd = 0.0f;
    for (int i = 0; i < 5000; ++i) {
        float r = rnd() * 1.2f - 0.1f, g = rnd() * 1.2f - 0.1f, b = rnd() * 1.2f - 0.1f, o[3];
        l1->SampleUnit(r, g, b, o);
        RGBColor ref = l1->SampleTetrahedral(r, g, b);
        maxd = std::max(maxd, std::max(std::fabs(o[0] - ref.r), std::max(std::fabs(o[1] - ref.g), std::fabs(o[2] - ref.b))));
    }
    // Same formula, but compilers may round the last bit differently between the two code paths
    std::printf("  inlined render sampler vs reference sampler: max abs diff = %.2e\n", maxd);
    CHECK(maxd <= 1e-6f, "SampleUnit must match SampleTetrahedral");

    // The row grain used by the CPU render must equal the per-pixel reference (which the GPU kernels mirror)
    float maxg = 0.0f;
    for (int variant = 0; variant < 6; ++variant) {
        GrainParams gp; gp.intensity = 70.0f; gp.size = 1.0f + variant * 0.7f; gp.roughness = 20.0f * variant;
        gp.monochrome = (variant % 2) == 0;
        const int count = 257, px0 = -5 + variant * 3, py = 13 * variant - 7, frame = 3 + variant;
        const float scale = 0.5f + 0.6f * variant;
        std::vector<float> row((size_t)count * 4), ref((size_t)count * 4);
        for (size_t i = 0; i < row.size(); ++i) row[i] = ref[i] = rnd();
        ApplyFilmGrainRow(row.data(), 4, count, px0, py, frame, gp, scale);
        for (int i = 0; i < count; ++i) {
            RGBColor c = ApplyFilmGrain(RGBColor(ref[i * 4], ref[i * 4 + 1], ref[i * 4 + 2]), px0 + i, py, frame, gp, scale);
            maxg = std::max(maxg, std::max(std::fabs(c.r - row[i * 4]), std::max(std::fabs(c.g - row[i * 4 + 1]), std::fabs(c.b - row[i * 4 + 2]))));
        }
    }
    std::printf("  row film grain vs per-pixel reference: max abs diff = %.2e\n", maxg);
    CHECK(maxg <= 1e-6f, "ApplyFilmGrainRow must match ApplyFilmGrain");
}

int main(int argc, char** argv) {
    TestDecoders();
    TestLut();
    TestBakeCache();
    TestLooks();
    TestAi();
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--chart") == 0 && i + 1 < argc) RenderChart(argv[++i]);
    }
    if (gFailures == 0) {
        std::printf("ALL TESTS PASSED\n");
        return 0;
    }
    std::printf("%d FAILURE(S)\n", gFailures);
    return 1;
}
