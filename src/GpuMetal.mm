// =============================================================================
// Metal back end (macOS). Resolve hands us an id<MTLCommandQueue> and the images
// as id<MTLBuffer>; we encode the LUT pass + spatial passes and wait for completion.
// =============================================================================
#import <Metal/Metal.h>
#import <Foundation/Foundation.h>
#include "GpuRender.h"

#include <cstring>
#include <mutex>
#include <map>
#include <vector>
#include <string>
#include <cmath>
#include <algorithm>

namespace Chroma {

namespace {

struct HaloArgs { int ds, sw, sh, radius, horizontal; };

struct DeviceState {
    id<MTLLibrary> library = nil;
    id<MTLComputePipelineState> mainPso = nil, extractPso = nil, blurPso = nil, compositePso = nil;
    struct LutEntry { std::uint64_t key; id<MTLBuffer> buffer; };
    std::vector<LutEntry> luts;
    struct HaloPair { id<MTLBuffer> a = nil, b = nil; size_t bytes = 0; bool inUse = false; };
    std::vector<HaloPair> haloPool;
    bool ok = false;
    std::string error;
};

std::mutex gMutex;
std::map<void*, DeviceState*> gDevices;   // keyed by device pointer

DeviceState* GetDeviceState(id<MTLDevice> device) {
    std::lock_guard<std::mutex> lock(gMutex);
    void* key = (__bridge void*)device;
    auto it = gDevices.find(key);
    if (it != gDevices.end()) return it->second;

    DeviceState* st = new DeviceState();
    gDevices[key] = st;

    std::string src = kGpuMetalSource;
    size_t pos = src.find("__COMMON__");
    if (pos != std::string::npos) src.replace(pos, 10, kGpuCommonSource);

    NSError* err = nil;
    MTLCompileOptions* opts = [MTLCompileOptions new];
    opts.fastMathEnabled = YES;
    id<MTLLibrary> lib = [device newLibraryWithSource:[NSString stringWithUTF8String:src.c_str()] options:opts error:&err];
    if (!lib) {
        st->error = std::string("Metal compile failed: ") + (err ? [[err localizedDescription] UTF8String] : "unknown");
        return st;
    }
    st->library = lib;
    auto makePso = [&](const char* name) -> id<MTLComputePipelineState> {
        id<MTLFunction> fn = [lib newFunctionWithName:[NSString stringWithUTF8String:name]];
        if (!fn) { st->error = std::string("missing kernel ") + name; return nil; }
        NSError* e2 = nil;
        id<MTLComputePipelineState> pso = [device newComputePipelineStateWithFunction:fn error:&e2];
        if (!pso) st->error = std::string("pipeline failed for ") + name + ": " + (e2 ? [[e2 localizedDescription] UTF8String] : "");
        return pso;
    };
    st->mainPso = makePso("chromaMain");
    st->extractPso = makePso("chromaHaloExtract");
    st->blurPso = makePso("chromaBoxBlur");
    st->compositePso = makePso("chromaHaloComposite");
    st->ok = st->mainPso && st->extractPso && st->blurPso && st->compositePso;
    return st;
}

id<MTLBuffer> GetLutBuffer(id<MTLDevice> device, DeviceState* st, const Lut3D* lut, std::uint64_t key) {
    std::lock_guard<std::mutex> lock(gMutex);
    for (auto& e : st->luts) {
        if (e.key == key) return e.buffer;
    }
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
    id<MTLBuffer> buf = [device newBufferWithBytes:data.data() length:data.size() * sizeof(float) options:MTLResourceStorageModeShared];
    if (st->luts.size() >= 6) st->luts.erase(st->luts.begin());
    st->luts.push_back({key, buf});
    return buf;
}

void Dispatch(id<MTLComputeCommandEncoder> enc, id<MTLComputePipelineState> pso, int w, int h) {
    NSUInteger tw = pso.threadExecutionWidth;
    NSUInteger th = std::max<NSUInteger>(1, pso.maxTotalThreadsPerThreadgroup / tw);
    th = std::min<NSUInteger>(th, 16);
    MTLSize tg = MTLSizeMake(tw, th, 1);
    MTLSize grid = MTLSizeMake((w + tw - 1) / tw, (h + th - 1) / th, 1);
    [enc dispatchThreadgroups:grid threadsPerThreadgroup:tg];
}

} // namespace

bool MetalRenderFrame(void* commandQueue, const void* srcBuffer, void* dstBuffer, const GpuRenderParams& p,
                      const Lut3D* lut, std::uint64_t lutKey, std::string* error) {
    @autoreleasepool {
        id<MTLCommandQueue> queue = (__bridge id<MTLCommandQueue>)commandQueue;
        id<MTLBuffer> src = (__bridge id<MTLBuffer>)srcBuffer;
        id<MTLBuffer> dst = (__bridge id<MTLBuffer>)dstBuffer;
        if (!queue || !src || !dst) { if (error) *error = "null Metal handles"; return false; }
        id<MTLDevice> device = queue.device;
        DeviceState* st = GetDeviceState(device);
        if (!st->ok) { if (error) *error = st->error; return false; }

        id<MTLBuffer> lutBuf = nil;
        GpuRenderParams params = p;
        if (p.useLut && lut && lut->IsLoaded()) {
            lutBuf = GetLutBuffer(device, st, lut, lutKey);
            params.lutSize = lut->GetSize();
        } else {
            params.useLut = 0;
        }

        int W = p.winX2 - p.winX1, H = p.winY2 - p.winY1;
        if (W <= 0 || H <= 0) return true;

        id<MTLCommandBuffer> cmd = [queue commandBuffer];
        id<MTLComputeCommandEncoder> enc = [cmd computeCommandEncoder];

        [enc setComputePipelineState:st->mainPso];
        [enc setBuffer:src offset:0 atIndex:0];
        [enc setBuffer:dst offset:0 atIndex:1];
        if (lutBuf) [enc setBuffer:lutBuf offset:0 atIndex:2]; else [enc setBuffer:dst offset:0 atIndex:2];
        [enc setBytes:&params length:sizeof(params) atIndex:3];
        Dispatch(enc, st->mainPso, W, H);

        int haloPoolIdx = -1;
        if (p.doHalo && W >= 4 && H >= 4) {
            int ds = std::max(1, std::min(8, (int)std::lround(p.haloRadiusPx / 6.0f)));
            int sw = std::max(2, (W + ds - 1) / ds), sh = std::max(2, (H + ds - 1) / ds);
            int rLow = std::max(1, (int)std::lround(p.haloRadiusPx / ds / 2.0f));
            size_t bytes = (size_t)sw * sh * sizeof(float) * 4;
            id<MTLBuffer> A = nil, B = nil;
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
                            st->haloPool[i].a = [device newBufferWithLength:bytes options:MTLResourceStorageModePrivate];
                            st->haloPool[i].b = [device newBufferWithLength:bytes options:MTLResourceStorageModePrivate];
                            st->haloPool[i].bytes = bytes;
                            st->haloPool[i].inUse = true;
                            haloPoolIdx = (int)i;
                            A = st->haloPool[i].a; B = st->haloPool[i].b;
                            break;
                        }
                    }
                }
                if (haloPoolIdx < 0) {
                    DeviceState::HaloPair hp;
                    hp.a = [device newBufferWithLength:bytes options:MTLResourceStorageModePrivate];
                    hp.b = [device newBufferWithLength:bytes options:MTLResourceStorageModePrivate];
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
                if (error) *error = "Metal halation buffer allocation failed";
                return false;
            }
            HaloArgs ha{ds, sw, sh, rLow, 1};

            [enc setComputePipelineState:st->extractPso];
            [enc setBuffer:dst offset:0 atIndex:0];
            [enc setBuffer:A offset:0 atIndex:1];
            [enc setBytes:&params length:sizeof(params) atIndex:2];
            [enc setBytes:&ha length:sizeof(ha) atIndex:3];
            Dispatch(enc, st->extractPso, sw, sh);

            for (int pass = 0; pass < 2; ++pass) {
                ha.horizontal = 1;
                [enc setComputePipelineState:st->blurPso];
                [enc setBuffer:A offset:0 atIndex:0];
                [enc setBuffer:B offset:0 atIndex:1];
                [enc setBytes:&ha length:sizeof(ha) atIndex:2];
                Dispatch(enc, st->blurPso, sw, sh);
                ha.horizontal = 0;
                [enc setBuffer:B offset:0 atIndex:0];
                [enc setBuffer:A offset:0 atIndex:1];
                [enc setBytes:&ha length:sizeof(ha) atIndex:2];
                Dispatch(enc, st->blurPso, sw, sh);
            }

            [enc setComputePipelineState:st->compositePso];
            [enc setBuffer:dst offset:0 atIndex:0];
            [enc setBuffer:A offset:0 atIndex:1];
            [enc setBytes:&params length:sizeof(params) atIndex:2];
            [enc setBytes:&ha length:sizeof(ha) atIndex:3];
            Dispatch(enc, st->compositePso, W, H);
        }

        [enc endEncoding];
        [cmd commit];
        [cmd waitUntilCompleted];
        if (haloPoolIdx >= 0) {
            std::lock_guard<std::mutex> lock(gMutex);
            st->haloPool[haloPoolIdx].inUse = false;
        }
        if (cmd.error) {
            if (error) *error = [[cmd.error localizedDescription] UTF8String];
            return false;
        }
        return true;
    }
}

bool MetalReadBuffer(void* commandQueue, const void* buffer, size_t bytes, std::vector<float>& out) {
    @autoreleasepool {
        id<MTLCommandQueue> queue = (__bridge id<MTLCommandQueue>)commandQueue;
        id<MTLBuffer> buf = (__bridge id<MTLBuffer>)buffer;
        if (!queue || !buf) return false;
        bytes = std::min(bytes, (size_t)buf.length);
        if (bytes == 0) return false;
        id<MTLBuffer> readable = buf;
        if (buf.storageMode == MTLStorageModePrivate) {
            readable = [queue.device newBufferWithLength:bytes options:MTLResourceStorageModeShared];
            if (!readable) return false;
            id<MTLCommandBuffer> cmd = [queue commandBuffer];
            id<MTLBlitCommandEncoder> blit = [cmd blitCommandEncoder];
            [blit copyFromBuffer:buf sourceOffset:0 toBuffer:readable destinationOffset:0 size:bytes];
            [blit endEncoding];
            [cmd commit];
            [cmd waitUntilCompleted];
        }
#if !TARGET_OS_IPHONE
        else if (buf.storageMode == MTLStorageModeManaged) {
            id<MTLCommandBuffer> cmd = [queue commandBuffer];
            id<MTLBlitCommandEncoder> blit = [cmd blitCommandEncoder];
            [blit synchronizeResource:buf];
            [blit endEncoding];
            [cmd commit];
            [cmd waitUntilCompleted];
        }
#endif
        out.resize(bytes / sizeof(float));
        memcpy(out.data(), [readable contents], out.size() * sizeof(float));
        return true;
    }
}

// ---- helpers for the GPU test tool -------------------------------------------
void* MetalTestCreateQueue() {
    id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
    if (!dev) return nullptr;
    id<MTLCommandQueue> q = [dev newCommandQueue];
    return (__bridge_retained void*)q;
}
void* MetalTestCreateBuffer(void* queue, size_t bytes, const void* data) {
    id<MTLCommandQueue> q = (__bridge id<MTLCommandQueue>)queue;
    id<MTLBuffer> b = data ? [q.device newBufferWithBytes:data length:bytes options:MTLResourceStorageModeShared]
                           : [q.device newBufferWithLength:bytes options:MTLResourceStorageModeShared];
    return (__bridge_retained void*)b;
}
void MetalTestReadBuffer(void* buffer, void* out, size_t bytes) {
    id<MTLBuffer> b = (__bridge id<MTLBuffer>)buffer;
    memcpy(out, [b contents], bytes);
}
void MetalTestRelease(void* obj) {
    if (obj) { id tmp = (__bridge_transfer id)obj; (void)tmp; }
}

} // namespace Chroma
