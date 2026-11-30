#ifndef _CHROMA_AI_ASSISTANT_H_
#define _CHROMA_AI_ASSISTANT_H_

// AI grading assistant: sends a preview of the current frame plus image statistics to an
// OpenAI-compatible chat model (MiniMax-M3.1-Flash by default) and turns the reply into
// plugin parameter values.
#include <string>
#include <vector>
#include <map>

namespace Chroma {

struct AiConfig {
    std::string apiKey;
    std::string baseUrl = "https://api.minimax.io/v1";
    std::string model = "MiniMax-M3.1-Flash";
    std::string reasoningEffort = "low";   // "" to omit the parameter
    bool sendPreview = true;
    int timeoutSeconds = 90;
};

std::string AiConfigPath();
AiConfig LoadAiConfig();                 // missing file -> defaults
bool SaveAiConfig(const AiConfig& cfg, std::string* error = nullptr);

// Small RGB float preview of a frame (top-down rows, values as delivered by the host)
struct FrameSnapshot {
    int width = 0, height = 0;
    std::vector<float> rgb;  // width*height*3
    bool Valid() const { return width > 0 && height > 0 && rgb.size() == (size_t)width * height * 3; }
};
// Box-downsample an interleaved float image (3 or 4 channels, rowFloats stride) to ~targetWidth pixels wide.
void BuildSnapshot(const float* data, int width, int height, int rowFloats, int channels, bool bottomUp,
                   int targetWidth, FrameSnapshot& out);

struct FrameStats {
    float meanLuma = 0, p1 = 0, p5 = 0, p50 = 0, p95 = 0, p99 = 0;
    float contrast = 0;            // p95 - p5
    float meanR = 0, meanG = 0, meanB = 0;
    float meanSat = 0;             // mean HSV saturation
    float clippedHighs = 0;        // fraction of pixels > 0.98
    float crushedShadows = 0;      // fraction of pixels < 0.02
    float skinCoverage = 0;        // fraction of pixels in the skin mask
    float hueHistogram[12] = {0};  // saturation weighted, 30 degree bins
    float colourfulness = 0;
    bool looksLikeLog = false;
    float castRB = 0;              // mean (R - B) over neutral-ish midtones: + warm/yellow, - cool/blue
    float castGM = 0;              // mean (G - (R+B)/2) over neutral-ish midtones: + green, - magenta
    float neutralizeTemperature = 0; // Temperature slider value that would cancel the cast
    float neutralizeTint = 0;        // Tint slider value that would cancel the cast
};
FrameStats ComputeFrameStats(const FrameSnapshot& snap);
std::string FrameStatsToText(const FrameStats& s);
std::string SnapshotToPngDataUrl(const FrameSnapshot& snap);

enum class AiStyle { Auto = 0, Cinematic, CleanNatural, SocialVibrant, FilmEmulation, Moody, Interview, Travel, Count };
const char* AiStyleName(AiStyle s);

struct AiSuggestion {
    std::map<std::string, double> params;   // keyed by OpenFX parameter script name
    std::string notes;
    bool looksLikeLog = false;
    std::string cameraGuess;
    int cameraProfile = -1;                 // 0..17 when the model identified the log profile, -1 = not given
};

struct AiResult {
    bool ok = false;
    std::string error;
    std::string modelUsed;
    int latencyMs = 0;
    std::string rawContent;
    AiSuggestion suggestion;
};

// Prompt pieces (exposed for tests)
std::string BuildSystemPrompt();
std::string BuildUserPrompt(const FrameStats& stats, AiStyle style, int currentConversion, const std::string& uiLanguage,
                            const std::string& userContext, int frameCount);
// Puts several snapshots side by side (same height) for a single multi-frame preview image.
FrameSnapshot JoinSnapshots(const std::vector<FrameSnapshot>& frames);
// Parses the model's JSON reply (tolerates code fences / surrounding prose) into parameter values.
bool ParseSuggestion(const std::string& content, AiSuggestion& out, std::string* error = nullptr);

// Generates an offline professional grade from user prompt text and optional frame stats
AiSuggestion GeneratePromptGrade(const std::string& prompt, const FrameStats* stats = nullptr,
                                 AiStyle style = AiStyle::Auto, int currentConversion = 0);

AiResult AiTestConnection(const AiConfig& cfg);
AiResult AiAnalyzeFrame(const AiConfig& cfg, const std::vector<FrameSnapshot>& frames, AiStyle style, int currentConversion,
                        const std::string& uiLanguage, const std::string& userContext);

} // namespace Chroma

#endif
