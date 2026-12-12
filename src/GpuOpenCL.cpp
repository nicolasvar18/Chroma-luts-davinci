// =============================================================================
// OpenCL back end (Windows / Linux; also used for testing on macOS).
// Images arrive as cl_mem buffers together with the host's cl_command_queue.
// =============================================================================
#include "GpuRender.h"
#include "MiniCL.h"

#include <mutex>
#include <map>
#include <vector>
#include <string>
#include <cmath>
#include <algorithm>
#include <cstring>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace Chroma {
namespace cl {

static void* LoadSym(void* lib, const char* name) {
#if defined(_WIN32)
    return (void*)GetProcAddress((HMODULE)lib, name);
#else
    return dlsym(lib, name);
#endif
}

const Api* LoadApi() {
    static Api api;
    static bool attempted = false;
    static std::mutex m;
    std::lock_guard<std::mutex> lock(m);
    if (attempted) return api.loaded ? &api : nullptr;
    attempted = true;

    void* lib = nullptr;
#if defined(_WIN32)
    lib = (void*)LoadLibraryA("OpenCL.dll");
#elif defined(__APPLE__)
    lib = dlopen("/System/Library/Frameworks/OpenCL.framework/OpenCL", RTLD_NOW);
#else
    lib = dlopen("libOpenCL.so.1", RTLD_NOW);
    if (!lib) lib = dlopen("libOpenCL.so", RTLD_NOW);
#endif
    if (!lib) return nullptr;

#define CHROMA_LOAD(name) api.name = (decltype(api.name))LoadSym(lib, #name); if (!api.name) return nullptr;
    CHROMA_LOAD(clGetCommandQueueInfo)
    CHROMA_LOAD(clGetContextInfo)
    CHROMA_LOAD(clCreateProgramWithSource)
    CHROMA_LOAD(clBuildProgram)
    CHROMA_LOAD(clGetProgramBuildInfo)
    CHROMA_LOAD(clCreateKernel)
    CHROMA_LOAD(clSetKernelArg)
    CHROMA_LOAD(clEnqueueNDRangeKernel)
    CHROMA_LOAD(clCreateBuffer)
    CHROMA_LOAD(clReleaseMemObject)
    CHROMA_LOAD(clReleaseKernel)
    CHROMA_LOAD(clReleaseProgram)
    CHROMA_LOAD(clFinish)
    CHROMA_LOAD(clRetainContext)
    CHROMA_LOAD(clGetPlatformIDs)
    CHROMA_LOAD(clGetDeviceIDs)
    CHROMA_LOAD(clCreateContext)
    CHROMA_LOAD(clCreateCommandQueue)
    CHROMA_LOAD(clEnqueueReadBuffer)
    CHROMA_LOAD(clReleaseCommandQueue)
    CHROMA_LOAD(clReleaseContext)
#undef CHROMA_LOAD
    api.loaded = true;
    return &api;
}

} // namespace cl

namespace {

using namespace cl;

// Must match the ChromaParams struct in the kernel source (all 32-bit members)
struct KernelParams {
    int srcX1, srcY1, srcW, srcH;
    int dstX1, dstY1;
    int winX1, winY1, winX2, winY2;
    int srcRowFloats, dstRowFloats;
    int srcChannels, dstChannels;
    int useLut, lutSize;
    int doVig;
    float vigAmount, vigSize, vigFeather, vigRound, vigCX, vigCY, aspect;
    int doGrain, grainMono, frame;
    float grainSize, grainRough, grainShad, grainMid, grainHigh, grainInt, grainScale;
    int doHalo;
    float haloThresh, haloSoft, haloRadiusPx, haloInner, haloAmount, haloDiff;
};

struct ContextState {
    cl_context context = nullptr;
    cl_program program = nullptr;
    cl_kernel kMain = nullptr, kExtract = nullptr, kBlur = nullptr, kComposite = nullptr;
    struct LutEntry { std::uint64_t key; cl_mem mem; };
    std::vector<LutEntry> luts;
    struct HaloPair { cl_mem a = nullptr, b = nullptr; size_t bytes = 0; bool inUse = false; };
    std::vector<HaloPair> haloPool;
    bool ok = false;
    std::string error;
};

std::mutex gMutex;
std::map<cl_context, ContextState*> gContexts;

ContextState* GetContextState(const Api* api, cl_command_queue queue) {
    cl_context ctx = nullptr;
    if (api->clGetCommandQueueInfo(queue, CL_QUEUE_CONTEXT, sizeof(ctx), &ctx, nullptr) != CL_SUCCESS || !ctx) return nullptr;
    cl_device_id dev = nullptr;
    api->clGetCommandQueueInfo(queue, CL_QUEUE_DEVICE, sizeof(dev), &dev, nullptr);

    std::lock_guard<std::mutex> lock(gMutex);
    auto it = gContexts.find(ctx);
    if (it != gContexts.end()) return it->second;

    ContextState* st = new ContextState();
    st->context = ctx;
    api->clRetainContext(ctx);
    gContexts[ctx] = st;

    std::string src = kGpuOpenCLSource;
    size_t pos = src.find("__COMMON__");
    if (pos != std::string::npos) src.replace(pos, 10, kGpuCommonSource);
    const char* csrc = src.c_str();
    size_t len = src.size();
    cl_int err = 0;
    st->program = api->clCreateProgramWithSource(ctx, 1, &csrc, &len, &err);
    if (!st->program || err != CL_SUCCESS) { st->error = "clCreateProgramWithSource failed"; return st; }
    err = api->clBuildProgram(st->program, dev ? 1 : 0, dev ? &dev : nullptr, "-cl-fast-relaxed-math", nullptr, nullptr);
    if (err != CL_SUCCESS) {
        char log[8192] = {0};
        if (dev) api->clGetProgramBuildInfo(st->program, dev, CL_PROGRAM_BUILD_LOG, sizeof(log) - 1, log, nullptr);
        st->error = std::string("OpenCL build failed: ") + log;
        return st;
    }
    st->kMain = api->clCreateKernel(st->program, "chromaMain", &err);
    st->kExtract = api->clCreateKernel(st->program, "chromaHaloExtract", &err);
    st->kBlur = api->clCreateKernel(st->program, "chromaBoxBlur", &err);
    st->kComposite = api->clCreateKernel(st->program, "chromaHaloComposite", &err);
    st->ok = st->kMain && st->kExtract && st->kBlur && st->kComposite;
    if (!st->ok) st->error = "clCreateKernel failed";
    return st;
}

cl_mem GetLutMem(const Api* api, ContextState* st, const Lut3D* lut, std::uint64_t key) {
    std::lock_guard<std::mutex> lock(gMutex);
    for (auto& e : st->luts) if (e.key == key) return e.mem;
    int n = lut->GetSize();
    // The table is already RGBA float with r fastest (index = r + g*n + b*n*n), exactly what the
    // kernel reads, so it is uploaded as-is instead of being resampled point by point.
    std::vector<float> data((size_t)n * n * n * 4);
    if (lut->IsUnit3D()) {
        std::memcpy(data.data(), lut->Data(), data.size() * sizeof(float));
    } else {
        for (int b = 0; b < n; ++b)
            for (int g = 0; g < n; ++g)
                for (int r = 0; r < n; ++r) {
                    size_t i = (size_t)r + (size_t)g * n + (size_t)b * n * n;
                    RGBColor c = lut->SampleTetrahedral((float)r / (n - 1), (float)g / (n - 1), (float)b / (n - 1));
                    data[i * 4 + 0] = c.r; data[i * 4 + 1] = c.g; data[i * 4 + 2] = c.b; data[i * 4 + 3] = 1.0f;
                }
    }
    cl_int err = 0;
    cl_mem mem = api->clCreateBuffer(st->context, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR, data.size() * sizeof(float), data.data(), &err);
    if (!mem) return nullptr;
    if (st->luts.size() >= 6) {
        api->clReleaseMemObject(st->luts.front().mem);
        st->luts.erase(st->luts.begin());
    }
    st->luts.push_back({key, mem});
    return mem;
}

bool Enqueue(const Api* api, cl_command_queue q, cl_kernel k, int w, int h) {
    size_t local[2] = {16, 16};
    size_t global[2] = {(size_t)((w + 15) / 16) * 16, (size_t)((h + 15) / 16) * 16};
    return api->clEnqueueNDRangeKernel(q, k, 2, nullptr, global, local, 0, nullptr, nullptr) == CL_SUCCESS;
}

} // namespace

bool OpenCLAvailable() { return LoadApi() != nullptr; }

bool OpenCLReadBuffer(void* commandQueue, const void* mem, size_t bytes, std::vector<float>& out) {
    const Api* api = LoadApi();
    if (!api || !commandQueue || !mem || bytes == 0) return false;
    out.resize(bytes / sizeof(float));
    cl_int err = api->clEnqueueReadBuffer((cl_command_queue)commandQueue, (cl_mem)mem, CL_TRUE, 0, out.size() * sizeof(float),
                                          out.data(), 0, nullptr, nullptr);
    return err == CL_SUCCESS;
}

bool OpenCLRenderFrame(void* commandQueue, const void* srcMem, void* dstMem, const GpuRenderParams& p,
                       const Lut3D* lut, std::uint64_t lutKey, std::string* error) {
    const Api* api = LoadApi();
    if (!api) { if (error) *error = "OpenCL runtime not available"; return false; }
    cl_command_queue queue = (cl_command_queue)commandQueue;
    cl_mem src = (cl_mem)srcMem, dst = (cl_mem)dstMem;
    if (!queue || !src || !dst) { if (error) *error = "null OpenCL handles"; return false; }

    ContextState* st = GetContextState(api, queue);
    if (!st) { if (error) *error = "cannot query OpenCL context"; return false; }
    if (!st->ok) { if (error) *error = st->error; return false; }

    KernelParams kp;
    std::memset(&kp, 0, sizeof(kp));
    kp.srcX1 = p.srcX1; kp.srcY1 = p.srcY1; kp.srcW = p.srcW; kp.srcH = p.srcH;
    kp.dstX1 = p.dstX1; kp.dstY1 = p.dstY1;
    kp.winX1 = p.winX1; kp.winY1 = p.winY1; kp.winX2 = p.winX2; kp.winY2 = p.winY2;
    kp.srcRowFloats = p.srcRowFloats; kp.dstRowFloats = p.dstRowFloats;
    kp.srcChannels = p.srcChannels; kp.dstChannels = p.dstChannels;
    kp.useLut = p.useLut; kp.lutSize = p.lutSize;
    kp.doVig = p.doVig; kp.vigAmount = p.vigAmount; kp.vigSize = p.vigSize; kp.vigFeather = p.vigFeather;
    kp.vigRound = p.vigRound; kp.vigCX = p.vigCX; kp.vigCY = p.vigCY; kp.aspect = p.aspect;
    kp.doGrain = p.doGrain; kp.grainMono = p.grainMono; kp.frame = p.frame;
    kp.grainSize = p.grainSize; kp.grainRough = p.grainRough; kp.grainShad = p.grainShad; kp.grainMid = p.grainMid;
    kp.grainHigh = p.grainHigh; kp.grainInt = p.grainInt; kp.grainScale = p.grainScale;
    kp.doHalo = p.doHalo; kp.haloThresh = p.haloThresh; kp.haloSoft = p.haloSoft; kp.haloRadiusPx = p.haloRadiusPx;
    kp.haloInner = p.haloInner; kp.haloAmount = p.haloAmount; kp.haloDiff = p.haloDiff;

    cl_mem lutMem = nullptr;
    if (p.useLut && lut && lut->IsLoaded()) {
        lutMem = GetLutMem(api, st, lut, lutKey);
        kp.lutSize = lut->GetSize();
        if (!lutMem) kp.useLut = 0;
    } else {
        kp.useLut = 0;
    }
    if (!lutMem) lutMem = dst; // any valid buffer; unused when useLut == 0

    int W = p.winX2 - p.winX1, H = p.winY2 - p.winY1;
    if (W <= 0 || H <= 0) return true;

    bool ok = true;
    ok &= api->clSetKernelArg(st->kMain, 0, sizeof(cl_mem), &src) == CL_SUCCESS;
    ok &= api->clSetKernelArg(st->kMain, 1, sizeof(cl_mem), &dst) == CL_SUCCESS;
    ok &= api->clSetKernelArg(st->kMain, 2, sizeof(cl_mem), &lutMem) == CL_SUCCESS;
    ok &= api->clSetKernelArg(st->kMain, 3, sizeof(kp), &kp) == CL_SUCCESS;
    ok &= Enqueue(api, queue, st->kMain, W, H);

    int haloPoolIdx = -1;
    if (ok && p.doHalo && W >= 4 && H >= 4) {
        int ds = std::max(1, std::min(8, (int)std::lround(p.haloRadiusPx / 6.0f)));
        int sw = std::max(2, (W + ds - 1) / ds), sh = std::max(2, (H + ds - 1) / ds);
        int rLow = std::max(1, (int)std::lround(p.haloRadiusPx / ds / 2.0f));
        size_t bytes = (size_t)sw * sh * sizeof(float) * 4;
        cl_mem A = nullptr, B = nullptr;
        {
            std::lock_guard<std::mutex> lock(gMutex);
            for (size_t i = 0; i < st->haloPool.size(); ++i) {
                if (!st->haloPool[i].inUse && st->haloPool[i].bytes >= bytes) {
                    st->haloPool[i].inUse = true;
                    haloPoolIdx = (int)i;
                    A = st->haloPool[i].a; B = st->haloPool[i].b;
                    break;
                }
            }
            if (haloPoolIdx < 0) {
                for (size_t i = 0; i < st->haloPool.size(); ++i) {
                    if (!st->haloPool[i].inUse) {
                        if (st->haloPool[i].a) api->clReleaseMemObject(st->haloPool[i].a);
                        if (st->haloPool[i].b) api->clReleaseMemObject(st->haloPool[i].b);
                        cl_int err = 0;
                        st->haloPool[i].a = api->clCreateBuffer(st->context, CL_MEM_READ_WRITE, bytes, nullptr, &err);
                        st->haloPool[i].b = api->clCreateBuffer(st->context, CL_MEM_READ_WRITE, bytes, nullptr, &err);
                        st->haloPool[i].bytes = bytes;
                        st->haloPool[i].inUse = true;
                        haloPoolIdx = (int)i;
                        A = st->haloPool[i].a; B = st->haloPool[i].b;
                        break;
                    }
                }
            }
            if (haloPoolIdx < 0) {
                cl_int err = 0;
                ContextState::HaloPair hp;
                hp.a = api->clCreateBuffer(st->context, CL_MEM_READ_WRITE, bytes, nullptr, &err);
                hp.b = api->clCreateBuffer(st->context, CL_MEM_READ_WRITE, bytes, nullptr, &err);
                hp.bytes = bytes;
                hp.inUse = true;
                st->haloPool.push_back(hp);
                haloPoolIdx = (int)st->haloPool.size() - 1;
                A = hp.a; B = hp.b;
            }
        }
        if (!A || !B) {
            std::lock_guard<std::mutex> lock(gMutex);
            if (haloPoolIdx >= 0) st->haloPool[haloPoolIdx].inUse = false;
            if (error) *error = "halation buffer allocation failed";
            return false;
        }

        api->clSetKernelArg(st->kExtract, 0, sizeof(cl_mem), &dst);
        api->clSetKernelArg(st->kExtract, 1, sizeof(cl_mem), &A);
        api->clSetKernelArg(st->kExtract, 2, sizeof(kp), &kp);
        api->clSetKernelArg(st->kExtract, 3, sizeof(int), &ds);
        api->clSetKernelArg(st->kExtract, 4, sizeof(int), &sw);
        api->clSetKernelArg(st->kExtract, 5, sizeof(int), &sh);
        ok &= Enqueue(api, queue, st->kExtract, sw, sh);

        int one = 1, zero = 0;
        for (int pass = 0; pass < 2 && ok; ++pass) {
            api->clSetKernelArg(st->kBlur, 0, sizeof(cl_mem), &A);
            api->clSetKernelArg(st->kBlur, 1, sizeof(cl_mem), &B);
            api->clSetKernelArg(st->kBlur, 2, sizeof(int), &sw);
            api->clSetKernelArg(st->kBlur, 3, sizeof(int), &sh);
            api->clSetKernelArg(st->kBlur, 4, sizeof(int), &rLow);
            api->clSetKernelArg(st->kBlur, 5, sizeof(int), &one);
            ok &= Enqueue(api, queue, st->kBlur, sw, sh);
            api->clSetKernelArg(st->kBlur, 0, sizeof(cl_mem), &B);
            api->clSetKernelArg(st->kBlur, 1, sizeof(cl_mem), &A);
            api->clSetKernelArg(st->kBlur, 5, sizeof(int), &zero);
            ok &= Enqueue(api, queue, st->kBlur, sw, sh);
        }

        api->clSetKernelArg(st->kComposite, 0, sizeof(cl_mem), &dst);
        api->clSetKernelArg(st->kComposite, 1, sizeof(cl_mem), &A);
        api->clSetKernelArg(st->kComposite, 2, sizeof(kp), &kp);
        api->clSetKernelArg(st->kComposite, 3, sizeof(int), &ds);
        api->clSetKernelArg(st->kComposite, 4, sizeof(int), &sw);
        api->clSetKernelArg(st->kComposite, 5, sizeof(int), &sh);
        ok &= Enqueue(api, queue, st->kComposite, W, H);
        api->clFinish(queue);
        {
            std::lock_guard<std::mutex> lock(gMutex);
            st->haloPool[haloPoolIdx].inUse = false;
        }
    }

    if (!ok && error) *error = "OpenCL kernel enqueue failed";
    return ok;
}

} // namespace Chroma
