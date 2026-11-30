#ifndef _CHROMA_GPU_RENDER_H_
#define _CHROMA_GPU_RENDER_H_

#include "LutEngine.h"
#include <cstdint>
#include <string>
#include <vector>

namespace Chroma {

// Everything the GPU kernels need for one frame. Layout is mirrored 1:1 in the
// kernel sources (see GpuKernels.h), keep the two in sync.
struct GpuRenderParams {
    int srcX1 = 0, srcY1 = 0, srcW = 0, srcH = 0;      // source bounds
    int dstX1 = 0, dstY1 = 0;                          // destination bounds origin
    int winX1 = 0, winY1 = 0, winX2 = 0, winY2 = 0;    // render window (absolute)
    int srcRowFloats = 0, dstRowFloats = 0;            // row stride in floats
    int srcChannels = 4, dstChannels = 4;
    int useLut = 0, lutSize = 65;

    int doVig = 0;
    float vigAmount = 0, vigSize = 1, vigFeather = 0.5f, vigRound = 1, vigCX = 0.5f, vigCY = 0.5f, aspect = 1.0f;

    int doGrain = 0, grainMono = 1, frame = 0;
    float grainSize = 1.5f, grainRough = 50, grainShad = 25, grainMid = 80, grainHigh = 30, grainInt = 0, grainScale = 1;

    int doHalo = 0;
    float haloThresh = 0.85f, haloSoft = 0.1f, haloRadiusPx = 10, haloInner = 0.5f, haloAmount = 0, haloDiff = 0;
};

// Shared GPU kernel source (common body in a C subset valid for both OpenCL C and Metal)
extern const char* kGpuCommonSource;
extern const char* kGpuMetalSource;    // Metal entry points (prefixed with the common source at build time)
extern const char* kGpuOpenCLSource;   // OpenCL entry points

#if defined(__APPLE__)
void* MetalTestCreateQueue();
void* MetalTestCreateBuffer(void* queue, size_t bytes, const void* data);
void MetalTestReadBuffer(void* buffer, void* out, size_t bytes);
void MetalTestRelease(void* obj);
bool MetalRenderFrame(void* commandQueue, const void* srcBuffer, void* dstBuffer, const GpuRenderParams& p,
                      const Lut3D* lut, std::uint64_t lutKey, std::string* error);
// Copies up to 'bytes' of a Metal buffer back to host memory (used for the AI frame snapshot).
bool MetalReadBuffer(void* commandQueue, const void* buffer, size_t bytes, std::vector<float>& out);
#endif
// Blocking read of an OpenCL buffer back to host memory.
bool OpenCLReadBuffer(void* commandQueue, const void* mem, size_t bytes, std::vector<float>& out);

// OpenCL (buffers). Available when the OpenCL runtime library could be loaded.
bool OpenCLAvailable();
bool OpenCLRenderFrame(void* commandQueue, const void* srcMem, void* dstMem, const GpuRenderParams& p,
                       const Lut3D* lut, std::uint64_t lutKey, std::string* error);

} // namespace Chroma

#endif
