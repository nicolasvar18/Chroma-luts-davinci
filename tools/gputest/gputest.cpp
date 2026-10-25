// =============================================================================
// chroma_gputest - renders a frame through the Metal (macOS) and OpenCL back ends
// and compares the result against the CPU reference path.
// =============================================================================
#include "GpuRender.h"
#include "ColorPipeline.h"
#include "MiniCL.h"

#include <cstdio>
#include <cmath>
#include <vector>
#include <string>
#include <chrono>

using namespace Chroma;

static const int W = 640, H = 360;

static void MakeSource(std::vector<float>& img) {
    img.assign((size_t)W * H * 4, 0.0f);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            float* p = &img[((size_t)y * W + x) * 4];
            p[0] = (float)x / (W - 1); p[1] = (float)y / (H - 1); p[2] = 0.5f + 0.5f * std::sin(x * 0.05f); p[3] = 1.0f;
            if (x > W / 2 - 20 && x < W / 2 + 20 && y > H / 2 - 20 && y < H / 2 + 20) { p[0] = p[1] = p[2] = 1.0f; }
        }
}

// CPU reference: identical maths to the plugin's CPU path (LUT + vignette + grain; halation checked loosely)
static void CpuReference(const std::vector<float>& src, std::vector<float>& dst, const GpuRenderParams& gp, const Lut3D* lut) {
    dst.assign(src.size(), 0.0f);
    GrainParams g; g.size = gp.grainSize; g.roughness = gp.grainRough; g.shadows = gp.grainShad; g.midtones = gp.grainMid;
    g.highlights = gp.grainHigh; g.intensity = gp.grainInt; g.monochrome = gp.grainMono != 0;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const float* s = &src[((size_t)y * W + x) * 4];
            RGBColor c(s[0], s[1], s[2], s[3]);
            if (gp.useLut) c = lut->SampleTetrahedral(c.r, c.g, c.b);
            if (gp.doVig) c = ApplyAdvancedVignette(c, (x + 0.5f) / W, 1.0f - (y + 0.5f) / H, gp.aspect, gp.vigAmount, gp.vigSize, gp.vigFeather, gp.vigRound, gp.vigCX, gp.vigCY);
            if (gp.doGrain) c = ApplyFilmGrain(c, x, y, gp.frame, g, gp.grainScale);
            float* d = &dst[((size_t)y * W + x) * 4];
            d[0] = c.r; d[1] = c.g; d[2] = c.b; d[3] = s[3];
        }
}

static float MaxDiff(const std::vector<float>& a, const std::vector<float>& b, double* mean = nullptr) {
    float m = 0.0f; double sum = 0.0;
    for (size_t i = 0; i < a.size(); ++i) { float d = std::fabs(a[i] - b[i]); m = std::max(m, d); sum += d; }
    if (mean) *mean = sum / a.size();
    return m;
}

static GpuRenderParams BaseParams(bool lut) {
    GpuRenderParams gp;
    gp.srcX1 = 0; gp.srcY1 = 0; gp.srcW = W; gp.srcH = H; gp.dstX1 = 0; gp.dstY1 = 0;
    gp.winX1 = 0; gp.winY1 = 0; gp.winX2 = W; gp.winY2 = H;
    gp.srcRowFloats = W * 4; gp.dstRowFloats = W * 4; gp.srcChannels = 4; gp.dstChannels = 4;
    gp.useLut = lut ? 1 : 0; gp.lutSize = 65; gp.aspect = (float)W / H; gp.grainScale = std::max(0.5f, (float)H / 1080.0f);
    return gp;
}

int main() {
    int failures = 0;
    std::vector<float> src; MakeSource(src);
    ColorPipelineParams cp; cp.cameraProfile = CAM_SONY_SLOG3; cp.creativeLook = 60; cp.finishingProfile = 3;
    auto lut = BakePipelineLut(cp, 65);
    std::uint64_t key = cp.Hash();

    struct Case { const char* name; GpuRenderParams gp; float tol; };
    std::vector<Case> cases;
    { Case c{"passthrough", BaseParams(false), 1e-6f}; cases.push_back(c); }
    { Case c{"lut", BaseParams(true), 2e-3f}; cases.push_back(c); }
    { Case c{"lut+vignette", BaseParams(true), 2e-3f}; c.gp.doVig = 1; c.gp.vigAmount = -70; cases.push_back(c); }
    { Case c{"lut+grain", BaseParams(true), 3e-3f}; c.gp.doGrain = 1; c.gp.grainInt = 60; c.gp.frame = 12; c.gp.grainMono = 0; cases.push_back(c); }

#if defined(__APPLE__)
    {
        std::printf("Metal:\n");
        void* queue = MetalTestCreateQueue();
        if (!queue) { std::printf("  no Metal device\n"); ++failures; }
        else {
            for (Case& c : cases) {
                void* sb = MetalTestCreateBuffer(queue, src.size() * sizeof(float), src.data());
                void* db = MetalTestCreateBuffer(queue, src.size() * sizeof(float), nullptr);
                std::string err;
                auto t0 = std::chrono::steady_clock::now();
                bool ok = MetalRenderFrame(queue, sb, db, c.gp, lut.get(), key, &err);
                auto t1 = std::chrono::steady_clock::now();
                std::vector<float> out(src.size()), ref;
                MetalTestReadBuffer(db, out.data(), out.size() * sizeof(float));
                CpuReference(src, ref, c.gp, lut.get());
                double mean = 0; float md = MaxDiff(out, ref, &mean);
                bool pass = ok && md <= c.tol;
                std::printf("  %-14s %s max diff %.5f mean %.6f (%.2f ms) %s\n", c.name, ok ? "ok" : "ERROR", md, mean,
                            std::chrono::duration<double, std::milli>(t1 - t0).count(), pass ? "PASS" : "FAIL");
                if (!ok) std::printf("    %s\n", err.c_str());
                if (!pass) ++failures;
                MetalTestRelease(sb); MetalTestRelease(db);
            }
            // halation: glow must spread outside the white square
            {
                GpuRenderParams gp = BaseParams(false);
                gp.doHalo = 1; gp.haloThresh = 0.7f; gp.haloSoft = 0.1f; gp.haloRadiusPx = 12; gp.haloInner = 0.5f; gp.haloAmount = 0.6f;
                void* sb = MetalTestCreateBuffer(queue, src.size() * sizeof(float), src.data());
                void* db = MetalTestCreateBuffer(queue, src.size() * sizeof(float), nullptr);
                std::string err;
                bool ok = MetalRenderFrame(queue, sb, db, gp, nullptr, 0, &err);
                std::vector<float> out(src.size());
                MetalTestReadBuffer(db, out.data(), out.size() * sizeof(float));
                int x = W / 2 + 24, y = H / 2;
                float before = src[((size_t)y * W + x) * 4], after = out[((size_t)y * W + x) * 4];
                bool pass = ok && after > before + 0.01f && std::isfinite(after);
                std::printf("  %-14s %s pixel next to highlight %.3f -> %.3f %s\n", "halation", ok ? "ok" : "ERROR", before, after, pass ? "PASS" : "FAIL");
                if (!ok) std::printf("    %s\n", err.c_str());
                if (!pass) ++failures;
                MetalTestRelease(sb); MetalTestRelease(db);
            }
            // timing at 4K
            {
                const int W4 = 3840, H4 = 2160;
                std::vector<float> big((size_t)W4 * H4 * 4, 0.3f);
                GpuRenderParams gp = BaseParams(true);
                gp.srcW = W4; gp.srcH = H4; gp.winX2 = W4; gp.winY2 = H4; gp.srcRowFloats = gp.dstRowFloats = W4 * 4;
                gp.doVig = 1; gp.vigAmount = -50; gp.doGrain = 1; gp.grainInt = 40; gp.doHalo = 1; gp.haloAmount = 0.5f; gp.haloRadiusPx = 30; gp.haloThresh = 0.8f; gp.haloSoft = 0.1f;
                void* sb = MetalTestCreateBuffer(queue, big.size() * sizeof(float), big.data());
                void* db = MetalTestCreateBuffer(queue, big.size() * sizeof(float), nullptr);
                std::string err;
                MetalRenderFrame(queue, sb, db, gp, lut.get(), key, &err); // warm up
                auto t0 = std::chrono::steady_clock::now();
                for (int i = 0; i < 10; ++i) MetalRenderFrame(queue, sb, db, gp, lut.get(), key, &err);
                auto t1 = std::chrono::steady_clock::now();
                std::printf("  4K frame, all modules + halation: %.2f ms/frame\n", std::chrono::duration<double, std::milli>(t1 - t0).count() / 10.0);
                MetalTestRelease(sb); MetalTestRelease(db);
            }
            MetalTestRelease(queue);
        }
    }
#endif

    // OpenCL (whatever device is available; on macOS this validates the kernel source compiles)
    {
        std::printf("OpenCL:\n");
        const cl::Api* api = cl::LoadApi();
        if (!api) { std::printf("  runtime not available (skipped)\n"); }
        else {
            cl::cl_platform_id plat = nullptr; cl::cl_uint n = 0;
            api->clGetPlatformIDs(1, &plat, &n);
            cl::cl_device_id dev = nullptr;
            if (n && api->clGetDeviceIDs(plat, cl::CL_DEVICE_TYPE_GPU, 1, &dev, nullptr) != cl::CL_SUCCESS)
                api->clGetDeviceIDs(plat, cl::CL_DEVICE_TYPE_ALL, 1, &dev, nullptr);
            if (!dev) { std::printf("  no OpenCL device (skipped)\n"); }
            else {
                cl::cl_int err = 0;
                cl::cl_context ctx = api->clCreateContext(nullptr, 1, &dev, nullptr, nullptr, &err);
                cl::cl_command_queue q = api->clCreateCommandQueue(ctx, dev, 0, &err);
                for (Case& c : cases) {
                    cl::cl_mem sb = api->clCreateBuffer(ctx, cl::CL_MEM_READ_ONLY | cl::CL_MEM_COPY_HOST_PTR, src.size() * sizeof(float), (void*)src.data(), &err);
                    cl::cl_mem db = api->clCreateBuffer(ctx, cl::CL_MEM_READ_WRITE, src.size() * sizeof(float), nullptr, &err);
                    std::string e;
                    bool ok = OpenCLRenderFrame(q, sb, db, c.gp, lut.get(), key, &e);
                    api->clFinish(q);
                    std::vector<float> out(src.size()), ref;
                    api->clEnqueueReadBuffer(q, db, cl::CL_TRUE, 0, out.size() * sizeof(float), out.data(), 0, nullptr, nullptr);
                    CpuReference(src, ref, c.gp, lut.get());
                    double mean = 0; float md = MaxDiff(out, ref, &mean);
                    bool pass = ok && md <= std::max(c.tol, 5e-3f);
                    std::printf("  %-14s %s max diff %.5f mean %.6f %s\n", c.name, ok ? "ok" : "ERROR", md, mean, pass ? "PASS" : "FAIL");
                    if (!ok) std::printf("    %s\n", e.c_str());
                    if (!pass) ++failures;
                    api->clReleaseMemObject(sb); api->clReleaseMemObject(db);
                }
                api->clReleaseCommandQueue(q);
                api->clReleaseContext(ctx);
            }
        }
    }

    std::printf(failures ? "%d FAILURE(S)\n" : "ALL GPU TESTS PASSED\n", failures);
    return failures ? 1 : 0;
}
