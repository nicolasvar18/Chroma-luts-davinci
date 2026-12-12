// Performance benchmark for the hot paths that decide how fluid grading feels:
//  - baking the pipeline LUT (runs on every slider change)
//  - CPU LUT sampling of a UHD frame
//  - the AI frame snapshot
#include "ColorPipeline.h"
#include "AiAssistant.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <functional>
#include <thread>
#include <vector>

using namespace Chroma;
using Clock = std::chrono::steady_clock;
static double Ms(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); }

static void StdParallel(const std::function<void(int, int)>& fn) {
    unsigned n = std::max(1u, std::thread::hardware_concurrency());
    std::vector<std::thread> pool;
    for (unsigned i = 0; i < n; ++i) pool.emplace_back([&fn, i, n]() { fn((int)i, (int)n); });
    for (auto& t : pool) t.join();
}

template <class F> static double Best(int reps, F f) {
    double best = 1e30;
    for (int i = 0; i < reps; ++i) { auto t0 = Clock::now(); f(); best = std::min(best, Ms(t0, Clock::now())); }
    return best;
}

int main() {
    Lut3D::Parallel par = StdParallel;
    struct Case { const char* name; ColorPipelineParams p; };
    std::vector<Case> cases;
    { Case c{"look only", {}}; c.p.creativeLook = 12; cases.push_back(c); }
    { Case c{"slog3 + look", {}}; c.p.cameraProfile = CAM_SONY_SLOG3; c.p.creativeLook = 60; cases.push_back(c); }
    { Case c{"basic sliders", {}}; c.p.basic.exposure = 0.4f; c.p.basic.contrast = 1.2f; c.p.basic.temperature = 12; c.p.basic.highlights = -20; c.p.basic.shadows = 15; cases.push_back(c); }
    { Case c{"everything", {}}; c.p.cameraProfile = CAM_SONY_SLOG3; c.p.creativeLook = 60; c.p.movieReference = 3; c.p.finishingProfile = 3;
      c.p.basic.exposure = 0.4f; c.p.basic.contrast = 1.2f; c.p.basic.temperature = 12; c.p.basic.colourRichness = 30;
      c.p.blackPoint = 5; c.p.whitePoint = 5; c.p.splitHighSat = 20; c.p.splitShadowSat = 20; c.p.filmDensity = 30;
      c.p.skinProtection = 50; c.p.skinSmoothness = 30; c.p.redBoost = 20; c.p.cyanBoost = -10; cases.push_back(c); }

    std::printf("LUT bake (ms, best of 5)        65^3 1T   65^3 MT   33^3 MT\n");
    for (Case& c : cases) {
        double a = Best(3, [&] { BakePipelineLut(c.p, 65, nullptr); });
        double b = Best(5, [&] { BakePipelineLut(c.p, 65, &par); });
        double d = Best(5, [&] { BakePipelineLut(c.p, 33, &par); });
        std::printf("  %-28s %8.1f  %8.1f  %8.1f\n", c.name, a, b, d);
    }

    // What a colourist actually does: drag one control while the rest of the grade stays put.
    std::printf("Slider drag with cache (ms per tick, mean of 20 ticks)\n");
    auto drag = [&](const char* name, ColorPipelineParams p, const std::function<void(ColorPipelineParams&, int)>& tick) {
        BakeCache::Instance().Clear();
        BakeCache::Instance().GetOrBake(p, 65, &par);
        tick(p, 0); BakeCache::Instance().GetOrBake(p, 65, &par); // first tick discovers the dragged stage
        auto t0 = Clock::now();
        for (int i = 1; i <= 20; ++i) { tick(p, i); BakeCache::Instance().GetOrBake(p, 65, &par); }
        std::printf("  %-44s %6.1f\n", name, Ms(t0, Clock::now()) / 20.0);
    };
    drag("slog3+look: look intensity", cases[1].p, [](ColorPipelineParams& p, int i) { p.creativeIntensity = 60.0f + i; });
    drag("slog3+look: exposure", cases[1].p, [](ColorPipelineParams& p, int i) { p.basic.exposure = 0.01f * (i + 1); });
    drag("slog3+look: switch look", cases[1].p, [](ColorPipelineParams& p, int i) { p.creativeLook = 1 + i; });
    drag("everything: exposure", cases[3].p, [](ColorPipelineParams& p, int i) { p.basic.exposure = 0.01f * (i + 1); });
    drag("everything: look intensity", cases[3].p, [](ColorPipelineParams& p, int i) { p.creativeIntensity = 60.0f + i; });
    drag("everything: movie intensity", cases[3].p, [](ColorPipelineParams& p, int i) { p.movieIntensity = 60.0f + i; });
    drag("everything: split tone", cases[3].p, [](ColorPipelineParams& p, int i) { p.splitHighSat = 20.0f + i; });
    drag("everything: colour punch", cases[3].p, [](ColorPipelineParams& p, int i) { p.redBoost = 20.0f + i; });

    const int W = 3840, H = 2160;
    std::vector<float> src((size_t)W * H * 4), dst((size_t)W * H * 4);
    for (size_t i = 0; i < src.size(); ++i) src[i] = (float)((i * 2654435761u) & 0xffff) / 65535.0f;
    auto lut = BakePipelineLut(cases[1].p, 65, &par);
    double t = Best(5, [&] {
        StdParallel([&](int task, int count) {
            int per = (H + count - 1) / count, y0 = task * per, y1 = std::min(H, y0 + per);
            for (int y = y0; y < y1; ++y) {
                const float* s = &src[(size_t)y * W * 4]; float* d = &dst[(size_t)y * W * 4];
                for (int x = 0; x < W; ++x, s += 4, d += 4) {
                    lut->SampleUnit(s[0], s[1], s[2], d);
                    d[3] = s[3];
                }
            }
        });
    });
    std::printf("CPU UHD tetrahedral LUT frame:  %.1f ms\n", t);

    FrameSnapshot snap;
    double s = Best(5, [&] { BuildSnapshot(src.data(), W, H, W * 4, 4, true, 320, snap); });
    std::printf("AI snapshot of UHD frame:       %.1f ms\n", s);
    std::vector<float> copy;
    double m = Best(5, [&] { copy.assign(src.begin(), src.end()); });
    std::printf("UHD frame copy (GPU readback):  %.1f ms\n", m);
    return 0;
}
