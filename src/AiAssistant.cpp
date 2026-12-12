#include "AiAssistant.h"
#include "ColorScience.h"
#include "Looks.h"
#include "MiniJson.h"
#include "HttpClient.h"
#include "PngEncoder.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <filesystem>
#include <sstream>

namespace Chroma {

// ---------------------------------------------------------------------
// Config file
// ---------------------------------------------------------------------
std::string AiConfigPath() {
#if defined(_WIN32)
    const char* base = std::getenv("APPDATA");
    return std::string(base ? base : ".") + "\\ChromaPro\\ai.json";
#elif defined(__APPLE__)
    const char* home = std::getenv("HOME");
    return std::string(home ? home : ".") + "/Library/Application Support/ChromaPro/ai.json";
#else
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    if (xdg && *xdg) return std::string(xdg) + "/ChromaPro/ai.json";
    const char* home = std::getenv("HOME");
    return std::string(home ? home : ".") + "/.config/ChromaPro/ai.json";
#endif
}

AiConfig LoadAiConfig() {
    AiConfig cfg;
    std::ifstream f(AiConfigPath());
    if (!f.is_open()) return cfg;
    std::stringstream ss; ss << f.rdbuf();
    Json j;
    if (!Json::Parse(ss.str(), j)) return cfg;
    if (j["api_key"].isString()) cfg.apiKey = j["api_key"].asString();
    if (j["base_url"].isString() && !j["base_url"].asString().empty()) cfg.baseUrl = j["base_url"].asString();
    if (j["model"].isString() && !j["model"].asString().empty()) cfg.model = j["model"].asString();
    if (j["reasoning_effort"].isString()) cfg.reasoningEffort = j["reasoning_effort"].asString();
    if (j["send_preview"].isBool()) cfg.sendPreview = j["send_preview"].asBool();
    if (j["timeout_seconds"].isNumber()) cfg.timeoutSeconds = (int)j["timeout_seconds"].asNumber();
    return cfg;
}

bool SaveAiConfig(const AiConfig& cfg, std::string* error) {
    std::error_code ec;
    std::filesystem::path p(AiConfigPath());
    std::filesystem::create_directories(p.parent_path(), ec);
    Json j = Json::Object();
    j.set("api_key", Json::String(cfg.apiKey));
    j.set("base_url", Json::String(cfg.baseUrl));
    j.set("model", Json::String(cfg.model));
    j.set("reasoning_effort", Json::String(cfg.reasoningEffort));
    j.set("send_preview", Json::Bool(cfg.sendPreview));
    j.set("timeout_seconds", Json::Number(cfg.timeoutSeconds));
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    if (!f.is_open()) { if (error) *error = "cannot write " + p.string(); return false; }
    f << j.dump();
    return true;
}

// ---------------------------------------------------------------------
// Snapshot & statistics
// ---------------------------------------------------------------------
void BuildSnapshot(const float* data, int width, int height, int rowFloats, int channels, bool bottomUp,
                   int targetWidth, FrameSnapshot& out) {
    out = FrameSnapshot();
    if (!data || width <= 0 || height <= 0) return;
    int ds = std::max(1, (width + targetWidth - 1) / targetWidth);
    int w = std::max(1, width / ds), h = std::max(1, height / ds);
    out.width = w; out.height = h;
    out.rgb.assign((size_t)w * h * 3, 0.0f);
    // A thumbnail for analysis does not need every source pixel: at most 4x4 evenly spaced taps
    // per cell keeps this well under a millisecond even for 8K frames.
    const int step = std::max(1, ds / 4);
    const int taps = (ds + step - 1) / step;
    float inv = 1.0f / (float)(taps * taps);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float acc[3] = {0, 0, 0};
            for (int sy = 0; sy < ds; sy += step) {
                int row = y * ds + sy;
                if (bottomUp) row = height - 1 - row;
                const float* line = data + (size_t)row * rowFloats;
                for (int sx = 0; sx < ds; sx += step) {
                    const float* p = line + (size_t)(x * ds + sx) * channels;
                    acc[0] += p[0]; acc[1] += p[1]; acc[2] += p[2];
                }
            }
            float* o = &out.rgb[((size_t)y * w + x) * 3];
            o[0] = acc[0] * inv; o[1] = acc[1] * inv; o[2] = acc[2] * inv;
        }
    }
}

FrameStats ComputeFrameStats(const FrameSnapshot& snap) {
    FrameStats s;
    if (!snap.Valid()) return s;
    size_t n = (size_t)snap.width * snap.height;
    std::vector<float> lumas(n);
    double sumR = 0, sumG = 0, sumB = 0, sumSat = 0, sumSkin = 0, sumLuma = 0;
    double hueW[12] = {0};
    double hueTotal = 0;
    size_t clipped = 0, crushed = 0;
    double sumRg = 0, sumYb = 0, sumRg2 = 0, sumYb2 = 0;
    for (size_t i = 0; i < n; ++i) {
        float r = clampf(snap.rgb[i * 3]), g = clampf(snap.rgb[i * 3 + 1]), b = clampf(snap.rgb[i * 3 + 2]);
        float y = Luma709(r, g, b);
        lumas[i] = y;
        sumLuma += y; sumR += r; sumG += g; sumB += b;
        float h, sat, v;
        RGBtoHSV(r, g, b, h, sat, v);
        sumSat += sat;
        if (y > 0.98f) ++clipped;
        if (y < 0.02f) ++crushed;
        sumSkin += SkinMask(r, g, b);
        if (sat > 0.08f) {
            int bin = std::min(11, (int)(h / 30.0f));
            hueW[bin] += sat; hueTotal += sat;
        }
        double rg = r - g, yb = 0.5 * (r + g) - b;
        sumRg += rg; sumYb += yb; sumRg2 += rg * rg; sumYb2 += yb * yb;
    }
    // White balance cast: neutral-ish midtones (low saturation) averaged
    {
        double sRB = 0, sGM = 0; size_t cnt = 0;
        for (size_t i = 0; i < n; ++i) {
            float r = clampf(snap.rgb[i * 3]), g = clampf(snap.rgb[i * 3 + 1]), b = clampf(snap.rgb[i * 3 + 2]);
            float y = lumas[i];
            float mx = std::max(r, std::max(g, b)), mn = std::min(r, std::min(g, b));
            float sat = (mx > 1e-4f) ? (mx - mn) / mx : 0.0f;
            if (y < 0.2f || y > 0.85f || sat > 0.35f) continue;
            sRB += (r - b) / std::max(0.05f, y);
            sGM += (g - 0.5f * (r + b)) / std::max(0.05f, y);
            ++cnt;
        }
        if (cnt > n / 50) {
            s.castRB = (float)(sRB / cnt);
            s.castGM = (float)(sGM / cnt);
            // Temperature t/100 scales R by 1+0.3t and B by 1-0.3t, so (R-B)/Y ~= 0.6t
            s.neutralizeTemperature = clampf(-100.0f * s.castRB / 0.6f, -40.0f, 40.0f);
            // Tint q/100 scales G by 1+0.25q and R,B by 1-0.12q -> (G-(R+B)/2)/Y ~= 0.37q
            s.neutralizeTint = clampf(-100.0f * s.castGM / 0.37f, -40.0f, 40.0f);
        }
    }
    std::sort(lumas.begin(), lumas.end());
    auto pct = [&](double p) { return lumas[std::min(n - 1, (size_t)(p * (n - 1)))]; };
    s.meanLuma = (float)(sumLuma / n);
    s.p1 = pct(0.01); s.p5 = pct(0.05); s.p50 = pct(0.5); s.p95 = pct(0.95); s.p99 = pct(0.99);
    s.contrast = s.p95 - s.p5;
    s.meanR = (float)(sumR / n); s.meanG = (float)(sumG / n); s.meanB = (float)(sumB / n);
    s.meanSat = (float)(sumSat / n);
    s.clippedHighs = (float)clipped / n;
    s.crushedShadows = (float)crushed / n;
    s.skinCoverage = (float)(sumSkin / n);
    for (int i = 0; i < 12; ++i) s.hueHistogram[i] = hueTotal > 0 ? (float)(hueW[i] / hueTotal) : 0.0f;
    double mRg = sumRg / n, mYb = sumYb / n;
    double sdRg = std::sqrt(std::max(0.0, sumRg2 / n - mRg * mRg)), sdYb = std::sqrt(std::max(0.0, sumYb2 / n - mYb * mYb));
    s.colourfulness = (float)(std::sqrt(sdRg * sdRg + sdYb * sdYb) + 0.3 * std::sqrt(mRg * mRg + mYb * mYb));
    // Log footage: flat contrast, lifted blacks, little saturation, nothing near white
    s.looksLikeLog = (s.contrast < 0.45f && s.p1 > 0.06f && s.p99 < 0.85f && s.meanSat < 0.25f);
    return s;
}

std::string FrameStatsToText(const FrameStats& s) {
    static const char* hueNames[12] = {"red", "orange", "yellow", "yellow-green", "green", "green-cyan", "cyan", "sky blue", "blue", "violet", "magenta", "pink"};
    char buf[1024];
    std::snprintf(buf, sizeof(buf),
        "luma mean %.3f | percentiles p1 %.3f p5 %.3f p50 %.3f p95 %.3f p99 %.3f | contrast(p95-p5) %.3f | "
        "mean RGB %.3f %.3f %.3f | mean saturation %.3f | colourfulness %.3f | clipped highlights %.1f%% | crushed shadows %.1f%% | "
        "skin-tone coverage %.1f%%",
        s.meanLuma, s.p1, s.p5, s.p50, s.p95, s.p99, s.contrast, s.meanR, s.meanG, s.meanB, s.meanSat, s.colourfulness,
        s.clippedHighs * 100.0f, s.crushedShadows * 100.0f, s.skinCoverage * 100.0f);
    std::string out = buf;
    out += " | dominant hues:";
    std::vector<int> idx(12);
    for (int i = 0; i < 12; ++i) idx[i] = i;
    std::sort(idx.begin(), idx.end(), [&](int a, int b) { return s.hueHistogram[a] > s.hueHistogram[b]; });
    for (int k = 0; k < 4; ++k) {
        if (s.hueHistogram[idx[k]] < 0.03f) break;
        std::snprintf(buf, sizeof(buf), " %s %.0f%%", hueNames[idx[k]], s.hueHistogram[idx[k]] * 100.0f);
        out += buf;
    }
    out += s.looksLikeLog ? " | flat/low-contrast: probably LOG footage" : " | contrast looks display-referred";
    std::snprintf(buf, sizeof(buf), " | white balance of neutral midtones: %s (R-B %+.3f, G-M %+.3f); a Temperature of %+.0f and Tint of %+.0f would neutralise it",
                  (s.castRB > 0.03f) ? "WARM/YELLOW cast" : (s.castRB < -0.03f ? "COOL/BLUE cast" : "neutral"), s.castRB, s.castGM,
                  s.neutralizeTemperature, s.neutralizeTint);
    out += buf;
    return out;
}

std::string SnapshotToPngDataUrl(const FrameSnapshot& snap) {
    if (!snap.Valid()) return "";
    std::vector<std::uint8_t> rgb8((size_t)snap.width * snap.height * 3);
    for (size_t i = 0; i < rgb8.size(); ++i) rgb8[i] = (std::uint8_t)std::lround(clampf(snap.rgb[i]) * 255.0f);
    std::vector<std::uint8_t> png = EncodePngRgb8(rgb8.data(), snap.width, snap.height);
    return "data:image/png;base64," + Base64Encode(png.data(), png.size());
}

// ---------------------------------------------------------------------
// Prompt
// ---------------------------------------------------------------------
const char* AiStyleName(AiStyle s) {
    switch (s) {
        case AiStyle::Auto: return "Auto (let the AI decide)";
        case AiStyle::Cinematic: return "Cinematic";
        case AiStyle::CleanNatural: return "Clean & Natural";
        case AiStyle::SocialVibrant: return "Social / Vibrant";
        case AiStyle::FilmEmulation: return "Film Emulation";
        case AiStyle::Moody: return "Moody / Dark";
        case AiStyle::Interview: return "Interview / Talking Head";
        case AiStyle::Travel: return "Travel / Vlog";
        default: return "Auto";
    }
}

std::string BuildSystemPrompt() {
    std::string p =
        "You are a senior colourist configuring the 'Chroma Pro' DaVinci Resolve plugin for one shot. "
        "You receive a small preview of the frame (already converted to Rec.709 when a camera conversion is active) "
        "and image statistics. Reply with ONE JSON object only, no prose, no markdown fences.\n\n"
        "Goal: make the shot look professionally graded for the requested style while keeping skin natural, whites clean "
        "and blacks rich. Be decisive but tasteful: a strong look, not a gimmick. Use the parameters below; omit any you want left at default.\n\n"
        "JSON keys (all optional):\n"
        "  looks_like_log (bool): true if the preview still looks like flat LOG footage that needs a camera conversion.\n"
        "  camera_profile (int 0-17): when the footage is LOG and no conversion is active, the profile to apply: "
        "1 Apple iPhone Log, 2 Sony S-Log3, 3 Sony S-Log2, 4 Canon C-Log, 5 Canon C-Log2, 6 Canon C-Log3, 7 Panasonic V-Log, "
        "8 Blackmagic Film Gen 5, 9 Blackmagic Film Gen 4, 10 Fujifilm F-Log, 11 Fujifilm F-Log2, 12 DJI D-Log, 13 DJI D-Log M, "
        "14 ARRI LogC3, 15 ARRI LogC4, 16 RED Log3G10, 17 Nikon N-Log. Use the user's context (camera model) first; "
        "an iPhone or 'ProRes Log' means 1. 0 = footage is already Rec.709.\n"
        "  camera_guess (string): short reason for camera_profile, else null.\n"
        "  creative_look (int 0-65): 0 = none. Pick ONE from the catalogue below that fits the content and style.\n"
        "  look_intensity (0-200): 100 = full look, 60-80 for subtle, up to 140 for a strong stylised push.\n"
        "  movie_reference (int 0-16): optional cinema grade (0 none): 1 Oppenheimer, 2 Dune, 3 Blade Runner 2049, 4 The Matrix, "
        "5 The Batman, 6 Joker, 7 Top Gun Maverick, 8 Mad Max Fury Road, 9 The Godfather, 10 Grand Budapest Hotel, 11 Fight Club, "
        "12 La La Land, 13 Interstellar, 14 Amelie, 15 Drive, 16 Euphoria. Use 0 unless a cinema film stock/movie palette is desired.\n"
        "  movie_intensity (0-200), movie_warmth (-50..50), movie_skin_protect (0..100), movie_highlight_roll (0..100), movie_shadow_lift (-50..50).\n"
        "  finishing_profile (int 0-13): optional second pass: 1 Hollywood Glow, 2 Gold Mist, 3 Deep Teal & Orange, 4 Vintage Print Kodak 2383, "
        "5 Pastel Dream, 6 Fuji Film Stock 3510, 7 Silverscreen Mono, 8 High Fashion Editorial, 9 Nordic Cold Grade, 10 Desert Sun Warmth, "
        "11 Moody Shadow Balance, 12 Clean Commercial Pop, 13 Cinematic Soft Rolloff. Use 0 unless it clearly helps.\n"
        "  finishing_intensity (0-100).\n"
        "  exposure (-2..2 stops), temperature (-100..100, + warmer), tint (-100..100, + greener), saturation (0.5..1.6, 1 = unchanged), "
        "contrast (0.7..1.5, 1 = unchanged, pivoted S-curve), highlights (-100..100, - recovers), shadows (-100..100, + lifts shadows), "
        "midtones (-100..100), fade (0..100 matte blacks), colour_richness (0..100 vibrance), bleach_bypass (0..100).\n"
        "  black_point (-50..50, + crushes blacks), white_point (-50..50, + compresses whites).\n"
        "  split_high_hue (0..360), split_high_sat (0..100), split_mid_hue (0..360), split_mid_sat (0..100), "
        "split_shadow_hue (0..360), split_shadow_sat (0..100), split_balance (-100..100), film_density (0..100 subtractive dye depth).\n"
        "  skin_protection (0..100), skin_hue_shift (-50..50, + golden), skin_smoothness (0..100).\n"
        "  punch: object with red, yellow, green, cyan, blue, magenta (-100..100 selective saturation boosts).\n"
        "  vignette_amount (-100..100, - darkens edges), vignette_size (0..2), vignette_feather (0..1).\n"
        "  grain_preset (0 8mm Vintage, 1 16mm Indie, 2 35mm Fine, 3 35mm Dirty, 4 65mm Ultra-Clean, 5 Documentary Raw, 6 B&W Film, 7 Custom), grain_intensity (0..100).\n"
        "  halation_preset (0 Subtle 35mm, 1 Classic Kodak 2383, 2 16mm Red Glow, 3 Dream Bleed, 4 Custom), halation_intensity (0..100), halation_diffusion (0..100 Pro-Mist highlight bloom).\n"
        "  notes (string, max 60 words): what you did and why, in the user's language.\n\n"
        "Colour discipline (very important): never give the whole image a yellow or warm cast. Sky, concrete, asphalt, white walls and "
        "grey surfaces must stay neutral or naturally cool. The statistics tell you the measured white balance cast and the exact "
        "Temperature/Tint values that neutralise it: start from those values (a Temperature of +10 is already visibly warm; never go "
        "more than 8 units warmer than the neutralising value). Warmth, when wanted, comes from the look, skin and highlight tints, not from "
        "temperature. Daylight exteriors, streets and overcast scenes with style Auto get neutral or slightly cool looks (Commercial, "
        "Cinema Blue, Signature Kodak/Vision3/Modern Streaming), never Cinema Warm, Terra Tones or Desert looks unless the user's context "
        "asks for warm. Prefer rich, deep blacks and real saturation (saturation 1.05-1.3, colour_richness 15-40) over flat, lifted images "
        "unless the style asks for matte.\n"
        "Guidance: fix technical problems first (exposure, white balance cast from mean RGB, clipped highlights, crushed shadows), "
        "then pick the look, then subtle polish (skin protection 30-60 whenever skin is present, vignette -20..-45 for cinematic/moody, "
        "grain 15-35 only for film styles, halation 20-40 only for film/night). Never set saturation above 1.3 together with a vibrant look. "
        "For interviews keep contrast <= 1.2 and skin_protection >= 50.\n\n"
        "Creative look catalogue (index: family name - look, intended use):\n";
    const auto& names = CreativeLookNames();
    static const char* uses[6] = {
        "interviews, product, YouTube, social", "nature, parks, forests, travel greenery", "golden hour, travel, sunsets, cosy interiors",
        "thriller, moody city, tech, night, cold", "lifestyle, influencer, documentary, earthy", "film stock and cinema print emulation"};
    static const int famSizes[6] = {12, 5, 10, 10, 13, 15};
    int idx = 1;
    for (int f = 0; f < 6; ++f) {
        p += "  [" + std::string(uses[f]) + "]";
        for (int i = 0; i < famSizes[f]; ++i, ++idx) {
            p += " " + std::to_string(idx) + ": " + names[idx] + ";";
        }
        p += "\n";
    }
    return p;
}

std::string BuildUserPrompt(const FrameStats& stats, AiStyle style, int currentConversion, const std::string& uiLanguage,
                            const std::string& userContext, int frameCount) {
    std::string p = "Requested style: " + std::string(AiStyleName(style)) + ".\n";
    if (!userContext.empty()) p += "User context about this video and what they want: " + userContext + "\n";
    p += "Camera conversion currently selected in the plugin: " + std::string(CameraProfileName(currentConversion)) +
         (currentConversion > 0 ? " (the preview is already converted to Rec.709).\n"
                                : " (none: the preview is the raw clip; if it is LOG, return camera_profile).\n");
    if (frameCount > 1) p += "The preview image shows " + std::to_string(frameCount) + " frames of the clip side by side (earlier to later).\n";
    p += "Frame statistics: " + FrameStatsToText(stats) + "\n";
    p += "Answer language for 'notes': " + (uiLanguage == "es" ? std::string("Spanish") : std::string("English")) + ".\n";
    p += "Return the JSON object now.";
    return p;
}

FrameSnapshot JoinSnapshots(const std::vector<FrameSnapshot>& frames) {
    std::vector<const FrameSnapshot*> valid;
    for (const auto& f : frames) if (f.Valid()) valid.push_back(&f);
    if (valid.empty()) return FrameSnapshot();
    if (valid.size() == 1) return *valid[0];
    int h = valid[0]->height;
    int w = 0;
    for (const auto* f : valid) w += (f->height == h) ? f->width : 0;
    FrameSnapshot out;
    out.width = w; out.height = h;
    out.rgb.assign((size_t)w * h * 3, 0.0f);
    int x0 = 0;
    for (const auto* f : valid) {
        if (f->height != h) continue;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < f->width; ++x)
                for (int c = 0; c < 3; ++c)
                    out.rgb[((size_t)y * w + x0 + x) * 3 + c] = f->rgb[((size_t)y * f->width + x) * 3 + c];
        x0 += f->width;
    }
    return out;
}

// ---------------------------------------------------------------------
// Response parsing
// ---------------------------------------------------------------------
namespace {

std::string ExtractJsonObject(const std::string& content) {
    size_t a = content.find('{');
    size_t b = content.rfind('}');
    if (a == std::string::npos || b == std::string::npos || b <= a) return "";
    return content.substr(a, b - a + 1);
}

void PutClamped(AiSuggestion& out, const Json& j, const char* key, const char* param, double lo, double hi, bool integer = false) {
    const Json& v = j.find(key);
    if (v.isNull()) return;
    if (!v.isNumber() && !v.isString() && !v.isBool()) return;
    double d = v.asNumber(std::nan(""));
    if (std::isnan(d)) return;
    d = std::max(lo, std::min(hi, d));
    if (integer) d = std::round(d);
    out.params[param] = d;
}

int IndexFromName(const std::vector<std::string>& names, const std::string& name) {
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    for (size_t i = 1; i < names.size(); ++i) {
        std::string c = names[i];
        std::transform(c.begin(), c.end(), c.begin(), [](unsigned char ch) { return (char)std::tolower(ch); });
        if (c == n || c.find(n) != std::string::npos) return (int)i;
    }
    return -1;
}

} // namespace

bool ParseSuggestion(const std::string& content, AiSuggestion& out, std::string* error) {
    std::string text = ExtractJsonObject(content);
    if (text.empty()) { if (error) *error = "no JSON object in the reply"; return false; }
    Json j;
    std::string perr;
    if (!Json::Parse(text, j, &perr) || !j.isObject()) { if (error) *error = "invalid JSON: " + perr; return false; }

    out = AiSuggestion();
    out.looksLikeLog = j.find("looks_like_log").asBool(false);
    if (j.find("camera_guess").isString()) out.cameraGuess = j.find("camera_guess").asString();
    {
        const Json& cpj = j.find("camera_profile");
        if (cpj.isNumber() || cpj.isString()) {
            double d = cpj.asNumber(-1);
            if (d >= 0 && d <= 17) out.cameraProfile = (int)std::round(d);
        }
    }
    if (j.find("notes").isString()) out.notes = j.find("notes").asString();

    const Json& look = j.find("creative_look");
    if (look.isString()) {
        int li = IndexFromName(CreativeLookNames(), look.asString());
        if (li >= 0) out.params["CreativeLUT"] = li;
    } else {
        PutClamped(out, j, "creative_look", "CreativeLUT", 0, (double)CreativeLookCount(), true);
    }
    PutClamped(out, j, "look_intensity", "LutIntensity", 0, 200);
    PutClamped(out, j, "finishing_profile", "FinishingProfile", 0, 13, true);
    PutClamped(out, j, "finishing_intensity", "FinishingIntensity", 0, 100);
    PutClamped(out, j, "exposure", "Exposure", -3, 3);
    PutClamped(out, j, "temperature", "Temperature", -100, 100);
    PutClamped(out, j, "tint", "Tint", -100, 100);
    PutClamped(out, j, "saturation", "Saturation", 0, 2);
    PutClamped(out, j, "contrast", "Contrast", 0, 2);
    PutClamped(out, j, "highlights", "Highlights", -100, 100);
    PutClamped(out, j, "shadows", "Shadows", -100, 100);
    PutClamped(out, j, "midtones", "Midtones", -100, 100);
    PutClamped(out, j, "fade", "Fade", 0, 100);
    PutClamped(out, j, "colour_richness", "ColourRichness", 0, 100);
    PutClamped(out, j, "color_richness", "ColourRichness", 0, 100);
    PutClamped(out, j, "bleach_bypass", "BleachBypass", 0, 100);
    PutClamped(out, j, "black_point", "BlackPoint", -50, 50);
    PutClamped(out, j, "white_point", "WhitePoint", -50, 50);
    PutClamped(out, j, "split_high_hue", "SplitHighHue", 0, 360);
    PutClamped(out, j, "split_high_sat", "SplitHighSat", 0, 100);
    PutClamped(out, j, "split_mid_hue", "SplitMidHue", 0, 360);
    PutClamped(out, j, "split_mid_sat", "SplitMidSat", 0, 100);
    PutClamped(out, j, "split_shadow_hue", "SplitShadowHue", 0, 360);
    PutClamped(out, j, "split_shadow_sat", "SplitShadowSat", 0, 100);
    PutClamped(out, j, "split_balance", "SplitBalance", -100, 100);
    PutClamped(out, j, "film_density", "FilmDensity", 0, 100);
    PutClamped(out, j, "split_intensity", "SplitIntensity", 0, 100);
    PutClamped(out, j, "skin_protection", "SkinProtection", 0, 100);
    PutClamped(out, j, "skin_hue_shift", "SkinHueShift", -50, 50);
    PutClamped(out, j, "skin_smoothness", "SkinSmoothness", 0, 100);
    const Json& punch = j.find("punch");
    if (punch.isObject()) {
        PutClamped(out, punch, "red", "RedBoost", -100, 100);
        PutClamped(out, punch, "yellow", "YellowBoost", -100, 100);
        PutClamped(out, punch, "green", "GreenBoost", -100, 100);
        PutClamped(out, punch, "cyan", "CyanBoost", -100, 100);
        PutClamped(out, punch, "blue", "BlueBoost", -100, 100);
        PutClamped(out, punch, "magenta", "MagentaBoost", -100, 100);
    }
    PutClamped(out, j, "vignette_amount", "VigAmount", -100, 100);
    PutClamped(out, j, "vignette_size", "VigSize", 0, 2);
    PutClamped(out, j, "vignette_feather", "VigFeather", 0, 1);
    PutClamped(out, j, "grain_preset", "GrainPreset", 0, 7, true);
    PutClamped(out, j, "grain_intensity", "GrainIntensity", 0, 100);
    PutClamped(out, j, "halation_preset", "HaloPreset", 0, 4, true);
    PutClamped(out, j, "halation_intensity", "HaloIntensity", 0, 100);
    PutClamped(out, j, "halation_diffusion", "HaloDiffusion", 0, 100);
    const Json& mref = j.find("movie_reference");
    if (mref.isString()) {
        int mi = IndexFromName(MovieReferenceNames(), mref.asString());
        if (mi >= 0) out.params["MovieReference"] = mi;
    } else {
        PutClamped(out, j, "movie_reference", "MovieReference", 0, (double)MovieReferenceCount(), true);
    }
    PutClamped(out, j, "movie_intensity", "MovieIntensity", 0, 200);
    PutClamped(out, j, "movie_warmth", "MovieWarmth", -50, 50);
    PutClamped(out, j, "movie_skin_protect", "MovieSkinProtect", 0, 100);
    PutClamped(out, j, "movie_highlight_roll", "MovieHighlightRoll", 0, 100);
    PutClamped(out, j, "movie_shadow_lift", "MovieShadowLift", -50, 50);
    return true;
}

// ---------------------------------------------------------------------
// Requests
// ---------------------------------------------------------------------
namespace {

std::string ChatUrl(const AiConfig& cfg) {
    std::string base = cfg.baseUrl;
    while (!base.empty() && base.back() == '/') base.pop_back();
    if (base.size() >= 17 && base.compare(base.size() - 17, 17, "/chat/completions") == 0) return base;
    return base + "/chat/completions";
}

AiResult SendChat(const AiConfig& cfg, const Json& messages, int maxTokens, double temperature) {
    AiResult res;
    if (cfg.apiKey.empty()) { res.error = "API key is empty"; return res; }

    auto makeBody = [&](bool withEffort) {
        Json body = Json::Object();
        body.set("model", Json::String(cfg.model));
        body.set("messages", messages);
        body.set("max_tokens", Json::Number(maxTokens));
        body.set("temperature", Json::Number(temperature));
        if (withEffort && !cfg.reasoningEffort.empty()) body.set("reasoning_effort", Json::String(cfg.reasoningEffort));
        return body.dump();
    };
    std::vector<std::pair<std::string, std::string>> headers = {{"Authorization", "Bearer " + cfg.apiKey}, {"Accept", "application/json"}};

    auto t0 = std::chrono::steady_clock::now();
    HttpResponse http = HttpPostJson(ChatUrl(cfg), headers, makeBody(true), cfg.timeoutSeconds);
    if (http.ok && http.status == 400 && !cfg.reasoningEffort.empty()) {
        // Provider may not know reasoning_effort: retry without it
        http = HttpPostJson(ChatUrl(cfg), headers, makeBody(false), cfg.timeoutSeconds);
    }
    res.latencyMs = (int)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    if (!http.ok) { res.error = "network: " + http.error; return res; }

    Json reply;
    std::string perr;
    bool parsed = Json::Parse(http.body, reply, &perr);
    if (http.status < 200 || http.status >= 300) {
        std::string msg;
        if (parsed) {
            const Json& e = reply["error"];
            if (e.isObject() && e["message"].isString()) msg = e["message"].asString();
            else if (reply["base_resp"].isObject() && reply["base_resp"]["status_msg"].isString()) msg = reply["base_resp"]["status_msg"].asString();
        }
        if (msg.empty()) msg = http.body.substr(0, 200);
        if (http.status == 402 || msg.find("insufficient balance") != std::string::npos || msg.find("1008") != std::string::npos) {
            res.error = "HTTP 402: Saldo insuficiente en tu cuenta de API (1008). Cambia de proveedor en 'AI Provider' o recarga saldo.";
        } else {
            res.error = "HTTP " + std::to_string(http.status) + ": " + msg;
        }
        return res;
    }
    if (!parsed) { res.error = "invalid JSON reply: " + perr; return res; }
    // MiniMax reports API-level errors with HTTP 200 + base_resp.status_code != 0
    const Json& baseResp = reply["base_resp"];
    if (baseResp.isObject() && baseResp["status_code"].asNumber(0) != 0) {
        res.error = "API error " + std::to_string((int)baseResp["status_code"].asNumber()) + ": " + baseResp["status_msg"].asString();
        return res;
    }
    const Json& choice = reply["choices"].at(0);
    const Json& message = choice["message"];
    std::string content = message["content"].asString();
    if (content.empty() && choice["text"].isString()) content = choice["text"].asString();
    if (content.empty()) { res.error = "empty reply from the model"; return res; }
    res.rawContent = content;
    res.modelUsed = reply["model"].isString() ? reply["model"].asString() : cfg.model;
    res.ok = true;
    return res;
}

} // namespace

AiSuggestion GeneratePromptGrade(const std::string& prompt, const FrameStats* stats, AiStyle style, int currentConversion) {
    AiSuggestion s;
    std::string p = prompt;
    std::transform(p.begin(), p.end(), p.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    auto has = [&](const char* kw) { return p.find(kw) != std::string::npos; };

    // 1. Camera Log profile detection using exact ColorScience.h CameraProfile enum indices
    int cam = 0;
    bool explicitRec709 = has("rec709") || has("rec.709") || has("rec 709") || has("sdr");
    if (explicitRec709) cam = 0;
    else if (has("apple") || has("iphone") || has("prores")) cam = CAM_APPLE_LOG_IPHONE; // 1
    else if (has("slog3") || has("s-log3") || has("s log3") || has("sony")) cam = CAM_SONY_SLOG3; // 2
    else if (has("slog2") || has("s-log2") || has("s log2")) cam = CAM_SONY_SLOG2; // 3
    else if (has("clog3") || has("c-log3") || has("c log3")) cam = CAM_CANON_CLOG3; // 6
    else if (has("clog2") || has("c-log2") || has("c log2") || has("canon")) cam = CAM_CANON_CLOG2; // 5
    else if (has("clog") || has("c-log")) cam = CAM_CANON_CLOG; // 4
    else if (has("vlog") || has("v-log") || has("panasonic") || has("lumix")) cam = CAM_PANASONIC_VLOG; // 7
    else if (has("gen4") || has("gen 4") || has("pocket 4k")) cam = CAM_BMD_FILM_GEN4; // 9
    else if (has("blackmagic") || has("bmd") || has("braw") || has("gen5")) cam = CAM_BMD_FILM_GEN5; // 8
    else if (has("flog2") || has("f-log2")) cam = CAM_FUJI_FLOG2; // 11
    else if (has("flog") || has("f-log") || has("fuji")) cam = CAM_FUJI_FLOG; // 10
    else if (has("dlog-m") || has("dlog m") || has("d-log m") || has("d-logm")) cam = CAM_DJI_DLOG_M; // 13
    else if (has("dlog") || has("d-log") || has("dji")) cam = CAM_DJI_DLOG; // 12
    else if (has("logc4") || has("log c4")) cam = CAM_ARRI_LOGC4; // 15
    else if (has("logc3") || has("logc") || has("arri") || has("alexa")) cam = CAM_ARRI_LOGC3; // 14
    else if (has("red") || has("log3g10") || has("ipp2") || has("komodo") || has("v-raptor")) cam = CAM_RED_LOG3G10; // 16
    else if (has("nikon") || has("nlog") || has("n-log")) cam = CAM_NIKON_NLOG; // 17
    else if (stats && stats->looksLikeLog && currentConversion == 0) cam = CAM_APPLE_LOG_IPHONE;

    if (explicitRec709) {
        s.cameraProfile = 0;
        s.looksLikeLog = false;
    } else if (cam > 0) {
        s.cameraProfile = cam;
        s.looksLikeLog = true;
    }

    // 2. Movie Reference detection (explicit prompt mention first)
    int movie = 0;
    double warmth = 0.0, skinProt = 78.0, hiRoll = 35.0, shLift = 0.0;
    std::string appliedLabel;

    if (has("oppenheimer")) { movie = 1; warmth = 2.0; skinProt = 82.0; hiRoll = 40.0; shLift = 0.0; }
    else if (has("dune") || has("arrakis") || has("desierto") || has("arena")) { movie = 2; warmth = 6.0; skinProt = 82.0; hiRoll = 42.0; shLift = 6.0; }
    else if (has("blade runner") || has("cyberpunk")) { movie = 3; warmth = -3.0; skinProt = 75.0; hiRoll = 35.0; shLift = 0.0; }
    else if (has("matrix") || has("emerald")) { movie = 4; warmth = -4.0; skinProt = 70.0; hiRoll = 30.0; shLift = 0.0; }
    else if (has("batman") || has("gotham") || has("noir")) { movie = 5; warmth = 3.0; skinProt = 82.0; hiRoll = 38.0; shLift = -4.0; }
    else if (has("joker") || has("oliva")) { movie = 6; warmth = -2.0; skinProt = 78.0; hiRoll = 32.0; shLift = 4.0; }
    else if (has("top gun") || has("maverick") || has("golden hour") || has("atardecer")) { movie = 7; warmth = 5.0; skinProt = 85.0; hiRoll = 38.0; shLift = 0.0; }
    else if (has("mad max") || has("turquesa")) { movie = 8; warmth = 4.0; skinProt = 80.0; hiRoll = 40.0; shLift = 0.0; }
    else if (has("godfather") || has("padrino")) { movie = 9; warmth = 5.0; skinProt = 84.0; hiRoll = 35.0; shLift = -4.0; }
    else if (has("budapest") || has("pastel") || has("wes anderson")) { movie = 10; warmth = 2.0; skinProt = 80.0; hiRoll = 45.0; shLift = 12.0; }
    else if (has("fight club") || has("pelea")) { movie = 11; warmth = -4.0; skinProt = 72.0; hiRoll = 30.0; shLift = 2.0; }
    else if (has("la la land") || has("musical") || has("romance")) { movie = 12; warmth = 3.0; skinProt = 85.0; hiRoll = 35.0; shLift = 4.0; }
    else if (has("interstellar") || has("cosmos")) { movie = 13; warmth = -2.0; skinProt = 80.0; hiRoll = 38.0; shLift = 2.0; }
    else if (has("amelie") || has("paris")) { movie = 14; warmth = 4.0; skinProt = 85.0; hiRoll = 35.0; shLift = 8.0; }
    else if (has("drive")) { movie = 15; warmth = -2.0; skinProt = 76.0; hiRoll = 35.0; shLift = 2.0; }
    else if (has("euphoria") || has("glamour") || has("purpura")) { movie = 16; warmth = 0.0; skinProt = 80.0; hiRoll = 38.0; shLift = 6.0; }

    // 3. Choose Creative LUT + Finishing Profile + Texture according to prompt, style & frame stats
    int creative = 0;
    double creativeInt = 90.0;
    int finishing = 0;
    double finishingInt = 45.0;
    double filmDensity = 12.0;
    double vigAmount = -12.0;
    double grainInt = 0.0;
    int grainPreset = 2; // 35mm Fine
    double haloInt = 0.0, haloDiff = 0.0;
    int haloPreset = 1; // Classic Kodak 2383

    bool wantBW = has("blanco y negro") || has("black & white") || has("black and white") || has("monocrom") || has("b&w");
    bool warmPrompt = has("calido") || has("warm") || has("dorado") || has("sunset") || has("sol");
    bool coolPrompt = has("frio") || has("cold") || has("azul") || has("blue") || has("arctic") || has("ciudad") || has("tech");
    bool greenPrompt = has("bosque") || has("naturaleza") || has("forest") || has("nature") || has("jungle") || has("selva") || has("verde");
    bool darkPrompt = has("oscuro") || has("dark") || has("noche") || has("night") || has("moody") || has("sombrio") || has("dramat");
    bool tealPrompt = has("teal") || has("blockbuster") || has("cinema") || has("pelicula");

    if (wantBW) {
        movie = 0;
        creative = 62; // Black & White Noir
        creativeInt = 100.0;
        finishing = 7; // Silverscreen Mono
        finishingInt = 40.0;
        grainPreset = 6; grainInt = 42.0;
        vigAmount = -22.0;
        appliedLabel = "Black & White Noir";
    } else if (movie > 0) {
        s.params["MovieReference"] = (double)movie;
        s.params["MovieIntensity"] = 95.0;
        s.params["MovieWarmth"] = warmth;
        s.params["MovieSkinProtect"] = skinProt;
        s.params["MovieHighlightRoll"] = hiRoll;
        s.params["MovieShadowLift"] = shLift;
        finishing = 13; finishingInt = 30.0;
        filmDensity = 15.0;
        grainPreset = 2; grainInt = 28.0;
        haloPreset = 1; haloInt = 22.0; haloDiff = 14.0;
        vigAmount = -18.0;
        appliedLabel = (movie <= MovieReferenceCount()) ? MovieReferenceNames()[movie] : "Movie Reference";
    } else if (has("kodak") || has("2383")) {
        creative = 51; creativeInt = 95.0; finishing = 4; finishingInt = 35.0; filmDensity = 20.0;
        grainPreset = 2; grainInt = 32.0; haloPreset = 1; haloInt = 28.0; haloDiff = 12.0; vigAmount = -16.0;
    } else if (has("fuji") || has("3513") || has("3510")) {
        creative = 54; creativeInt = 95.0; finishing = 6; finishingInt = 35.0; filmDensity = 18.0;
        grainPreset = 2; grainInt = 30.0; haloPreset = 0; haloInt = 20.0; haloDiff = 10.0; vigAmount = -14.0;
    } else if (has("portra")) {
        creative = 57; creativeInt = 95.0; finishing = 5; finishingInt = 30.0; filmDensity = 10.0;
        grainPreset = 2; grainInt = 26.0; haloPreset = 3; haloInt = 15.0; haloDiff = 22.0; vigAmount = -10.0;
    } else if (has("cinestill") || has("800t")) {
        creative = 59; creativeInt = 95.0; filmDensity = 18.0;
        grainPreset = 1; grainInt = 36.0; haloPreset = 2; haloInt = 42.0; haloDiff = 18.0; vigAmount = -20.0;
    } else if (has("ektachrome") || has("slide")) {
        creative = 58; creativeInt = 92.0; finishing = 12; finishingInt = 25.0; filmDensity = 18.0;
        grainPreset = 4; grainInt = 18.0; vigAmount = -12.0;
    } else if (has("bleach")) {
        creative = 60; creativeInt = 95.0; finishing = 11; finishingInt = 35.0; filmDensity = 24.0;
        grainPreset = 3; grainInt = 35.0; vigAmount = -24.0;
    } else if (has("entrevista") || has("interview") || has("busto") || has("beauty") || has("portrait") || has("retrato") || style == AiStyle::Interview) {
        creative = warmPrompt ? 4 : (has("soft") || has("suave") || has("beauty") ? 2 : 1);
        creativeInt = 85.0;
        finishing = 1; finishingInt = 32.0; // Hollywood Glow
        filmDensity = 8.0; haloPreset = 0; haloInt = 0.0; haloDiff = 20.0; vigAmount = -12.0;
    } else if (has("social") || has("youtube") || has("product") || has("commercial") || style == AiStyle::SocialVibrant) {
        creative = has("product") ? 9 : 6; // Rich Product / Punchy Social
        creativeInt = 88.0; finishing = 12; finishingInt = 40.0; filmDensity = 12.0; vigAmount = -8.0;
    } else if (style == AiStyle::CleanNatural || has("natural") || has("limpio") || has("clean")) {
        creative = 1; // Clean Daylight
        creativeInt = 82.0; finishing = 13; finishingInt = 35.0; filmDensity = 10.0; vigAmount = -8.0;
    } else if (greenPrompt) {
        creative = darkPrompt ? 17 : 13; // Teal Jungle / Emerald Forest
        creativeInt = 92.0; finishing = 6; finishingInt = 30.0; filmDensity = 20.0;
        grainPreset = 2; grainInt = 22.0; haloDiff = 14.0; vigAmount = -15.0;
    } else if (style == AiStyle::Moody || darkPrompt) {
        creative = warmPrompt ? 26 : 29; // Tungsten Night / Teal Noir
        creativeInt = 95.0; finishing = 11; finishingInt = 40.0; filmDensity = 24.0;
        grainPreset = 2; grainInt = 28.0; haloPreset = 1; haloInt = 25.0; haloDiff = 14.0; vigAmount = -25.0;
    } else if (style == AiStyle::FilmEmulation) {
        creative = 51; // Kodak 2383
        creativeInt = 95.0; finishing = 4; finishingInt = 35.0; filmDensity = 22.0;
        grainPreset = 2; grainInt = 32.0; haloPreset = 1; haloInt = 26.0; haloDiff = 14.0; vigAmount = -16.0;
    } else if (style == AiStyle::Travel || has("travel") || has("viaje") || has("vlog") || has("playa") || has("beach") || has("mar")) {
        creative = warmPrompt ? 18 : 34; // Golden Hour / Ocean Travel
        creativeInt = 90.0; finishing = 13; finishingInt = 35.0; filmDensity = 15.0; haloDiff = 12.0; vigAmount = -10.0;
    } else if (tealPrompt || style == AiStyle::Cinematic) {
        creative = 64; // Teal & Orange Blockbuster
        creativeInt = 88.0; finishing = 13; finishingInt = 38.0; filmDensity = 20.0;
        grainPreset = 2; grainInt = 24.0; haloPreset = 0; haloInt = 18.0; haloDiff = 14.0; vigAmount = -18.0;
    } else {
        // AiStyle::Auto guided cleanly by converted image statistics & hints
        bool statGreen = stats && (stats->hueHistogram[3] + stats->hueHistogram[4] + stats->hueHistogram[5] > 0.28f);
        bool statCool = stats && (stats->castRB < -0.025f);
        if (warmPrompt) { creative = 18; finishing = 10; finishingInt = 32.0; }       // Golden Hour + Desert Warmth
        else if (coolPrompt) { creative = 28; finishing = 9; finishingInt = 30.0; }   // Steel Blue + Nordic Cold
        else if (statGreen) { creative = 13; finishing = 6; finishingInt = 28.0; }    // Emerald Forest + Fuji 3510
        else if (statCool) { creative = 65; finishing = 13; finishingInt = 35.0; }    // Modern Streaming
        else { creative = 51; finishing = 13; finishingInt = 32.0; }                  // Kodak 2383 + Soft Rolloff
        creativeInt = 86.0; filmDensity = 16.0; vigAmount = -12.0;
        if (style != AiStyle::CleanNatural) { haloDiff = 10.0; }
    }

    if (creative > 0) {
        s.params["CreativeLUT"] = (double)creative;
        s.params["LutIntensity"] = creativeInt;
        if (creative <= CreativeLookCount()) appliedLabel = CreativeLookNames()[creative];
    }
    if (finishing > 0) {
        s.params["FinishingProfile"] = (double)finishing;
        s.params["FinishingIntensity"] = finishingInt;
    }

    // 4. Primary Exposure / Tonal Zones / White Balance from image statistics & prompt
    double exp = 0.0;
    if (darkPrompt) exp = -0.25;
    else if (has("brillante") || has("bright") || has("high key")) exp = +0.25;
    else if (stats && stats->p50 > 0.05f && stats->p50 < 0.95f && !(cam > 0 && currentConversion == 0)) {
        exp = std::log2(0.42 / (double)stats->p50) * 0.60;
        exp = std::max(-1.8, std::min(1.8, exp));
    }
    s.params["Exposure"] = exp;

    double cont = 1.06;
    if (has("alto contraste") || has("punch") || has("fuerte")) cont = 1.18;
    else if (has("suave") || has("soft") || style == AiStyle::CleanNatural) cont = 1.00;
    else if (stats && stats->contrast < 0.42f && !(cam > 0 && currentConversion == 0)) cont = 1.14;
    s.params["Contrast"] = cont;

    double shadowsAdj = 0.0, midAdj = 0.0, hiAdj = -15.0;
    if (stats) {
        if (stats->p99 > 0.94f) hiAdj = -28.0;
        if (stats->p1 < 0.03f && stats->p50 < 0.32f && !darkPrompt) shadowsAdj = 16.0;
    }
    if (darkPrompt) { shadowsAdj = -14.0; midAdj = -8.0; }
    s.params["Highlights"] = hiAdj;
    s.params["Shadows"] = shadowsAdj;
    s.params["Midtones"] = midAdj;

    double temp = (stats ? std::max(-25.0, std::min(25.0, (double)stats->neutralizeTemperature)) : 0.0);
    if (warmPrompt) temp += 8.0;
    else if (coolPrompt) temp -= 8.0;
    s.params["Temperature"] = std::max(-50.0, std::min(50.0, temp));
    double tint = (stats ? std::max(-18.0, std::min(18.0, (double)stats->neutralizeTint)) : 0.0);
    s.params["Tint"] = tint;

    double sat = 1.03;
    if (wantBW) sat = 1.0;
    else if (has("desaturado") || has("muted")) sat = 0.85;
    else if (has("vibrante") || has("saturado") || has("colorido")) sat = 1.16;
    s.params["Saturation"] = sat;
    s.params["ColourRichness"] = wantBW ? 0.0 : 12.0;

    // 5. Split toning / subtractive film density / Color Punch / B&W depth
    s.params["FilmDensity"] = filmDensity;
    if (!wantBW && movie == 0) {
        s.params["SplitHighHue"] = coolPrompt ? 205.0 : 36.0;
        s.params["SplitHighSat"] = (warmPrompt || style == AiStyle::FilmEmulation) ? 14.0 : 8.0;
        s.params["SplitMidHue"] = warmPrompt ? 28.0 : 40.0;
        s.params["SplitMidSat"] = 6.0;
        s.params["SplitShadowHue"] = (coolPrompt || tealPrompt || darkPrompt) ? 202.0 : 210.0;
        s.params["SplitShadowSat"] = (tealPrompt || coolPrompt || darkPrompt) ? 18.0 : 10.0;
        s.params["SplitIntensity"] = 85.0;
    } else if (filmDensity > 1.0) {
        s.params["SplitIntensity"] = 85.0;
    }

    if (greenPrompt && !wantBW) s.params["GreenBoost"] = 12.0;
    if ((coolPrompt || has("mar") || has("cielo") || has("ocean")) && !wantBW) s.params["BlueBoost"] = 15.0;

    // 6. Skin protection
    if (!wantBW) {
        bool portrait = has("piel") || has("skin") || has("retrato") || has("entrevista") || style == AiStyle::Interview;
        s.params["SkinPreset"] = 1.0;
        s.params["SkinProtection"] = portrait ? 68.0 : 48.0;
        s.params["SkinSmoothness"] = portrait ? 24.0 : 14.0;
        s.params["SkinIntensity"] = 85.0;
    }

    // 7. Finishing layers (Vignette, Grain, Halation + Pro-Mist Glow)
    s.params["VigAmount"] = vigAmount;
    s.params["VigSize"] = 1.05;
    s.params["VigFeather"] = 0.65;

    if (grainInt > 1.0) {
        s.params["GrainPreset"] = (double)grainPreset;
        s.params["GrainIntensity"] = grainInt;
    }
    if (haloInt > 1.0 || haloDiff > 1.0) {
        s.params["HaloPreset"] = (double)haloPreset;
        s.params["HaloIntensity"] = haloInt;
        s.params["HaloDiffusion"] = haloDiff;
    }

    std::string camLabel = (cam > 0) ? CameraProfileName(cam) : (currentConversion > 0 ? CameraProfileName(currentConversion) : "Rec.709");
    s.notes = "Chroma Pro (" + appliedLabel + ", " + camLabel + "): gradacion multicapa completa aplicada.";
    return s;
}

AiResult AiTestConnection(const AiConfig& cfg) {
    Json messages = Json::Array();
    Json user = Json::Object();
    user.set("role", Json::String("user"));
    user.set("content", Json::String("Reply with exactly the word OK."));
    messages.push(user);
    AiResult r = SendChat(cfg, messages, 16, 0.0);
    if (r.ok && r.rawContent.find("OK") == std::string::npos && r.rawContent.find("ok") == std::string::npos) {
        // Still a working connection; just note the odd reply
        r.rawContent = "connected (reply: " + r.rawContent.substr(0, 40) + ")";
    }
    return r;
}

AiResult AiAnalyzeFrame(const AiConfig& cfg, const std::vector<FrameSnapshot>& frames, AiStyle style, int currentConversion,
                        const std::string& uiLanguage, const std::string& userContext) {
    AiResult res;
    FrameSnapshot strip = JoinSnapshots(frames);
    if (!strip.Valid()) { res.error = "no frame available"; return res; }
    FrameStats stats = ComputeFrameStats(strip);
    int frameCount = 0;
    for (const auto& f : frames) if (f.Valid()) ++frameCount;

    Json messages = Json::Array();
    Json sys = Json::Object();
    sys.set("role", Json::String("system"));
    sys.set("content", Json::String(BuildSystemPrompt()));
    messages.push(sys);

    Json user = Json::Object();
    user.set("role", Json::String("user"));
    Json parts = Json::Array();
    Json text = Json::Object();
    text.set("type", Json::String("text"));
    text.set("text", Json::String(BuildUserPrompt(stats, style, currentConversion, uiLanguage, userContext, frameCount)));
    parts.push(text);
    if (cfg.sendPreview) {
        Json img = Json::Object();
        img.set("type", Json::String("image_url"));
        Json url = Json::Object();
        url.set("url", Json::String(SnapshotToPngDataUrl(strip)));
        img.set("image_url", url);
        parts.push(img);
    }
    user.set("content", parts);
    messages.push(user);

    res = SendChat(cfg, messages, 2500, 0.3);
    if (!res.ok) {
        // Intelligent offline fallback: parses the user prompt and computes the exact color grading
        // without leaving the user stranded or crashing due to API balance/network issues.
        std::string origErr = res.error;
        res.suggestion = GeneratePromptGrade(userContext, &stats, style, currentConversion);
        res.ok = true;
        res.error.clear();
        res.modelUsed = "ChromaPro-SmartEngine (Offline Fallback)";
        res.suggestion.notes += " [Nota API: " + origErr + "]";
        return res;
    }
    std::string perr;
    if (!ParseSuggestion(res.rawContent, res.suggestion, &perr)) {
        res.suggestion = GeneratePromptGrade(userContext, &stats, style, currentConversion);
        res.ok = true;
        res.error.clear();
        res.modelUsed = "ChromaPro-SmartEngine (Parse Fallback)";
        res.suggestion.notes += " [Nota parse: " + perr + "]";
        return res;
    }
    if (!res.suggestion.looksLikeLog && stats.looksLikeLog && currentConversion == 0) res.suggestion.looksLikeLog = true;
    // Safety clamps against global casts
    auto clampParam = [&](const char* k, double lo, double hi) {
        auto it = res.suggestion.params.find(k);
        if (it != res.suggestion.params.end()) it->second = std::max(lo, std::min(hi, it->second));
    };
    {
        double base = stats.neutralizeTemperature, baseT = stats.neutralizeTint;
        auto it = res.suggestion.params.find("Temperature");
        if (it != res.suggestion.params.end()) it->second = std::max(base - 12.0, std::min(base + 8.0, it->second));
        auto jt = res.suggestion.params.find("Tint");
        if (jt != res.suggestion.params.end()) jt->second = std::max(baseT - 10.0, std::min(baseT + 10.0, jt->second));
    }
    clampParam("Saturation", 0.6, 1.5);
    if (res.suggestion.cameraProfile == 0 && !userContext.empty()) {
        AiSuggestion hint = GeneratePromptGrade(userContext, &stats, style, currentConversion);
        if (hint.cameraProfile > 0) res.suggestion.cameraProfile = hint.cameraProfile;
    }
    return res;
}

} // namespace Chroma
