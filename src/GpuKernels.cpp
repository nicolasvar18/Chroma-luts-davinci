// =============================================================================
// GPU kernel sources shared by the Metal and OpenCL back ends.
// The common body is written in the intersection of OpenCL C and Metal and is
// parameterised with a handful of macros (GLOBAL, MK3, MK4).
// =============================================================================
#include "GpuRender.h"

namespace Chroma {

const char* kGpuCommonSource = R"CL(
typedef struct {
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
} ChromaParams;

static inline float cp_clamp01(float v) { return fmin(1.0f, fmax(0.0f, v)); }
static inline float cp_luma(float r, float g, float b) { return 0.2126f * r + 0.7152f * g + 0.0722f * b; }
static inline float cp_smoothstep(float e0, float e1, float x) {
    float t = cp_clamp01((x - e0) / (e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}
static inline float cp_lerp(float a, float b, float t) { return a + (b - a) * t; }

// ---- tetrahedral 3D LUT (table stored as float4, r fastest) ---------------
static inline float3 cp_lut_sample(GLOBAL const float4* lut, int n, float r, float g, float b) {
    r = cp_clamp01(r); g = cp_clamp01(g); b = cp_clamp01(b);
    float mx = (float)(n - 1);
    float rx = r * mx, gx = g * mx, bx = b * mx;
    int r0 = min((int)rx, n - 2), g0 = min((int)gx, n - 2), b0 = min((int)bx, n - 2);
    float fx = rx - (float)r0, fy = gx - (float)g0, fz = bx - (float)b0;
    int n2 = n * n;
    int i000 = r0 + g0 * n + b0 * n2;
    float4 c000 = lut[i000];
    float4 c111 = lut[i000 + 1 + n + n2];
    float4 o;
    if (fx > fy) {
        if (fy > fz) {
            float4 c100 = lut[i000 + 1], c110 = lut[i000 + 1 + n];
            o = (1.0f - fx) * c000 + (fx - fy) * c100 + (fy - fz) * c110 + fz * c111;
        } else if (fx > fz) {
            float4 c100 = lut[i000 + 1], c101 = lut[i000 + 1 + n2];
            o = (1.0f - fx) * c000 + (fx - fz) * c100 + (fz - fy) * c101 + fy * c111;
        } else {
            float4 c001 = lut[i000 + n2], c101 = lut[i000 + 1 + n2];
            o = (1.0f - fz) * c000 + (fz - fx) * c001 + (fx - fy) * c101 + fy * c111;
        }
    } else {
        if (fz > fy) {
            float4 c001 = lut[i000 + n2], c011 = lut[i000 + n + n2];
            o = (1.0f - fz) * c000 + (fz - fy) * c001 + (fy - fx) * c011 + fx * c111;
        } else if (fz > fx) {
            float4 c010 = lut[i000 + n], c011 = lut[i000 + n + n2];
            o = (1.0f - fy) * c000 + (fy - fz) * c010 + (fz - fx) * c011 + fx * c111;
        } else {
            float4 c010 = lut[i000 + n], c110 = lut[i000 + 1 + n];
            o = (1.0f - fy) * c000 + (fy - fx) * c010 + (fx - fz) * c110 + fz * c111;
        }
    }
    return MK3(o.x, o.y, o.z);
}

// ---- vignette ---------------------------------------------------------------
static inline float3 cp_vignette(float3 c, float xn, float yn, float aspect, float amount, float size, float feather,
                                 float roundness, float cx, float cy) {
    float dx = (xn - cx) * aspect;
    float dy = (yn - cy) / fmax(0.1f, roundness);
    float dist = sqrt(dx * dx + dy * dy);
    float innerR = fmax(0.0f, size) * 0.5f;
    float outerR = innerR + fmax(0.02f, feather * 0.7f);
    float vig = 0.0f;
    if (dist > innerR) {
        vig = cp_clamp01((dist - innerR) / (outerR - innerR));
        vig = vig * vig * (3.0f - 2.0f * vig);
    }
    float a = amount / 100.0f;
    if (a < 0.0f) {
        float f = 1.0f + a * vig;
        return MK3(cp_clamp01(c.x * f), cp_clamp01(c.y * f), cp_clamp01(c.z * f));
    }
    float t = a * 0.5f * vig;
    return MK3(cp_clamp01(cp_lerp(c.x, 1.0f, t)), cp_clamp01(cp_lerp(c.y, 1.0f, t)), cp_clamp01(cp_lerp(c.z, 1.0f, t)));
}

// ---- film grain (bit-exact with ColorScience.cpp) ---------------------------
static inline uint cp_hash_u(uint x) {
    x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
    return x;
}
static inline float cp_hash3(int x, int y, int z) {
    uint h = cp_hash_u((uint)x * 0x9E3779B1U ^ cp_hash_u((uint)y * 0x85EBCA77U ^ cp_hash_u((uint)z * 0xC2B2AE3DU)));
    return (float)(h & 0x00FFFFFFU) / (float)0x00FFFFFFU;
}
static inline float cp_value_noise(float fx, float fy, int frame, int seed) {
    int ix = (int)floor(fx), iy = (int)floor(fy);
    float tx = fx - (float)ix, ty = fy - (float)iy;
    tx = tx * tx * (3.0f - 2.0f * tx);
    ty = ty * ty * (3.0f - 2.0f * ty);
    int z = frame * 131 + seed;
    float n00 = cp_hash3(ix, iy, z), n10 = cp_hash3(ix + 1, iy, z);
    float n01 = cp_hash3(ix, iy + 1, z), n11 = cp_hash3(ix + 1, iy + 1, z);
    return cp_lerp(cp_lerp(n00, n10, tx), cp_lerp(n01, n11, tx), ty) - 0.5f;
}
static inline float3 cp_grain(float3 c, int px, int py, int frame, float size, float rough, float shad, float mid, float high,
                              float intensity, float scale, int mono) {
    float y = cp_clamp01(cp_luma(c.x, c.y, c.z));
    float response = ((1.0f - y) * (1.0f - y) * shad + 4.0f * y * (1.0f - y) * mid + y * y * high) / 100.0f;
    float cell = fmax(0.75f, size * scale);
    float fx = (float)px / cell, fy = (float)py / cell;
    float soft = cp_value_noise(fx, fy, frame, 11) * 1.9f + cp_value_noise(fx * 2.1f + 7.3f, fy * 2.1f + 3.1f, frame, 29) * 0.9f;
    int cx = (int)floor(fx), cy = (int)floor(fy);
    float hard = (cp_hash3(cx, cy, frame * 131 + 5) - 0.5f) * 1.6f;
    float n = cp_lerp(soft, hard, cp_clamp01(rough / 100.0f));
    float nr = n, ng = n, nb = n;
    if (mono == 0) {
        float cr = (cp_hash3(cx, cy, frame * 131 + 71) - 0.5f) * 0.35f;
        float cb = (cp_hash3(cx, cy, frame * 131 + 97) - 0.5f) * 0.35f;
        nr += cr; nb += cb; ng -= 0.5f * (cr + cb);
    }
    float amp = response * (intensity / 100.0f) * 0.10f;
    return MK3(cp_clamp01(c.x + nr * amp), cp_clamp01(c.y + ng * amp), cp_clamp01(c.z + nb * amp));
}

// ---- pass bodies --------------------------------------------------------------
static inline void cp_main_pixel(GLOBAL const float* src, GLOBAL float* dst, GLOBAL const float4* lut, ChromaParams p, int x, int y) {
    float r = 0.0f, g = 0.0f, b = 0.0f, a = 1.0f;
    int sx = x - p.srcX1, sy = y - p.srcY1;
    if (sx >= 0 && sy >= 0 && sx < p.srcW && sy < p.srcH) {
        GLOBAL const float* s = src + (int)sy * p.srcRowFloats + (int)sx * p.srcChannels;
        r = s[0]; g = s[1]; b = s[2];
        if (p.srcChannels == 4) a = s[3];
    } else {
        a = 0.0f;
    }
    float3 c = MK3(r, g, b);
    if (p.useLut) c = cp_lut_sample(lut, p.lutSize, c.x, c.y, c.z);
    if (p.doVig) {
        float xn = ((float)sx + 0.5f) / (float)p.srcW;
        float yn = 1.0f - ((float)sy + 0.5f) / (float)p.srcH;
        c = cp_vignette(c, xn, yn, p.aspect, p.vigAmount, p.vigSize, p.vigFeather, p.vigRound, p.vigCX, p.vigCY);
    }
    if (p.doGrain) {
        c = cp_grain(c, sx, sy, p.frame, p.grainSize, p.grainRough, p.grainShad, p.grainMid, p.grainHigh, p.grainInt, p.grainScale, p.grainMono);
    }
    GLOBAL float* d = dst + (int)(y - p.dstY1) * p.dstRowFloats + (int)(x - p.dstX1) * p.dstChannels;
    d[0] = c.x; d[1] = c.y; d[2] = c.z;
    if (p.dstChannels == 4) d[3] = a;
}

// Highlight extraction into a (W/ds, H/ds) float4 buffer
static inline void cp_halo_extract_pixel(GLOBAL const float* dst, GLOBAL float4* high, ChromaParams p, int ds, int sw, int sh, int xx, int yy) {
    float acc0 = 0.0f, acc1 = 0.0f, acc2 = 0.0f; int n = 0;
    for (int sy = 0; sy < ds; ++sy) {
        int y = p.winY1 + yy * ds + sy;
        if (y >= p.winY2) break;
        for (int sx = 0; sx < ds; ++sx) {
            int x = p.winX1 + xx * ds + sx;
            if (x >= p.winX2) break;
            GLOBAL const float* d = dst + (int)(y - p.dstY1) * p.dstRowFloats + (int)(x - p.dstX1) * p.dstChannels;
            float luma = cp_luma(d[0], d[1], d[2]);
            float m = cp_smoothstep(p.haloThresh - p.haloSoft, p.haloThresh + p.haloSoft * 0.5f, luma);
            acc0 += d[0] * m; acc1 += d[1] * m; acc2 += d[2] * m; ++n;
        }
    }
    float inv = (n > 0) ? 1.0f / (float)n : 0.0f;
    high[yy * sw + xx] = MK4(acc0 * inv, acc1 * inv, acc2 * inv, 0.0f);
}

static inline void cp_box_blur_pixel(GLOBAL const float4* src, GLOBAL float4* dst, int w, int h, int r, int horizontal, int x, int y) {
    float4 sum = MK4(0.0f, 0.0f, 0.0f, 0.0f);
    if (horizontal) {
        for (int k = -r; k <= r; ++k) {
            int xc = min(w - 1, max(0, x + k));
            sum += src[y * w + xc];
        }
    } else {
        for (int k = -r; k <= r; ++k) {
            int yc = min(h - 1, max(0, y + k));
            sum += src[yc * w + x];
        }
    }
    dst[y * w + x] = sum * (1.0f / (float)(2 * r + 1));
}

static inline void cp_halo_composite_pixel(GLOBAL float* dst, GLOBAL const float4* high, ChromaParams p, int ds, int sw, int sh, int xx, int yy) {
    int x = p.winX1 + xx, y = p.winY1 + yy;
    float fy = ((float)yy + 0.5f) / (float)ds - 0.5f;
    int iy0 = max(0, min(sh - 1, (int)floor(fy)));
    int iy1 = min(sh - 1, iy0 + 1);
    float ty = cp_clamp01(fy - (float)iy0);
    float fx = ((float)xx + 0.5f) / (float)ds - 0.5f;
    int ix0 = max(0, min(sw - 1, (int)floor(fx)));
    int ix1 = min(sw - 1, ix0 + 1);
    float tx = cp_clamp01(fx - (float)ix0);
    float4 a = high[iy0 * sw + ix0], b = high[iy0 * sw + ix1], c = high[iy1 * sw + ix0], d = high[iy1 * sw + ix1];
    float4 top = a + (b - a) * tx, bot = c + (d - c) * tx;
    float4 glow = top + (bot - top) * ty;
    GLOBAL float* px = dst + (int)(y - p.dstY1) * p.dstRowFloats + (int)(x - p.dstX1) * p.dstChannels;
    float luma = cp_luma(px[0], px[1], px[2]);
    float localMask = cp_smoothstep(p.haloThresh - p.haloSoft, p.haloThresh + p.haloSoft * 0.5f, luma);
    float tint[3]; tint[0] = 1.0f; tint[1] = 0.30f; tint[2] = 0.08f;
    float diffTint[3]; diffTint[0] = 1.0f; diffTint[1] = 0.96f; diffTint[2] = 0.90f;
    float gl[3]; gl[0] = glow.x; gl[1] = glow.y; gl[2] = glow.z;
    for (int ch = 0; ch < 3; ++ch) {
        float g = gl[ch] * (1.0f - 0.5f * p.haloInner) + p.haloInner * 0.5f * fmax(gl[ch], px[ch] * localMask);
        float add = cp_clamp01(g * p.haloAmount * tint[ch] + gl[ch] * p.haloDiff * diffTint[ch]);
        px[ch] = cp_clamp01(1.0f - (1.0f - px[ch]) * (1.0f - add));
    }
}
)CL";

const char* kGpuMetalSource = R"MTL(
#include <metal_stdlib>
using namespace metal;
#define GLOBAL device
#define MK3(a,b,c) float3((a),(b),(c))
#define MK4(a,b,c,d) float4((a),(b),(c),(d))
__COMMON__
struct HaloArgs { int ds, sw, sh, radius, horizontal; };

kernel void chromaMain(device const float* src [[buffer(0)]], device float* dst [[buffer(1)]],
                       device const float4* lut [[buffer(2)]], constant ChromaParams& p [[buffer(3)]],
                       uint2 gid [[thread_position_in_grid]]) {
    int x = p.winX1 + (int)gid.x, y = p.winY1 + (int)gid.y;
    if (x >= p.winX2 || y >= p.winY2) return;
    cp_main_pixel(src, dst, lut, p, x, y);
}
kernel void chromaHaloExtract(device const float* dst [[buffer(0)]], device float4* high [[buffer(1)]],
                              constant ChromaParams& p [[buffer(2)]], constant HaloArgs& h [[buffer(3)]],
                              uint2 gid [[thread_position_in_grid]]) {
    if ((int)gid.x >= h.sw || (int)gid.y >= h.sh) return;
    cp_halo_extract_pixel(dst, high, p, h.ds, h.sw, h.sh, (int)gid.x, (int)gid.y);
}
kernel void chromaBoxBlur(device const float4* src [[buffer(0)]], device float4* dst [[buffer(1)]],
                          constant HaloArgs& h [[buffer(2)]], uint2 gid [[thread_position_in_grid]]) {
    if ((int)gid.x >= h.sw || (int)gid.y >= h.sh) return;
    cp_box_blur_pixel(src, dst, h.sw, h.sh, h.radius, h.horizontal, (int)gid.x, (int)gid.y);
}
kernel void chromaHaloComposite(device float* dst [[buffer(0)]], device const float4* high [[buffer(1)]],
                                constant ChromaParams& p [[buffer(2)]], constant HaloArgs& h [[buffer(3)]],
                                uint2 gid [[thread_position_in_grid]]) {
    int W = p.winX2 - p.winX1, H = p.winY2 - p.winY1;
    if ((int)gid.x >= W || (int)gid.y >= H) return;
    cp_halo_composite_pixel(dst, high, p, h.ds, h.sw, h.sh, (int)gid.x, (int)gid.y);
}
)MTL";

const char* kGpuOpenCLSource = R"OCL(
#define GLOBAL __global
#define MK3(a,b,c) ((float3)((a),(b),(c)))
#define MK4(a,b,c,d) ((float4)((a),(b),(c),(d)))
__COMMON__
__kernel void chromaMain(__global const float* src, __global float* dst, __global const float4* lut, ChromaParams p) {
    int x = p.winX1 + get_global_id(0), y = p.winY1 + get_global_id(1);
    if (x >= p.winX2 || y >= p.winY2) return;
    cp_main_pixel(src, dst, lut, p, x, y);
}
__kernel void chromaHaloExtract(__global const float* dst, __global float4* high, ChromaParams p, int ds, int sw, int sh) {
    int xx = get_global_id(0), yy = get_global_id(1);
    if (xx >= sw || yy >= sh) return;
    cp_halo_extract_pixel(dst, high, p, ds, sw, sh, xx, yy);
}
__kernel void chromaBoxBlur(__global const float4* src, __global float4* dst, int w, int h, int r, int horizontal) {
    int x = get_global_id(0), y = get_global_id(1);
    if (x >= w || y >= h) return;
    cp_box_blur_pixel(src, dst, w, h, r, horizontal, x, y);
}
__kernel void chromaHaloComposite(__global float* dst, __global const float4* high, ChromaParams p, int ds, int sw, int sh) {
    int xx = get_global_id(0), yy = get_global_id(1);
    int W = p.winX2 - p.winX1, H = p.winY2 - p.winY1;
    if (xx >= W || yy >= H) return;
    cp_halo_composite_pixel(dst, high, p, ds, sw, sh, xx, yy);
}
)OCL";

} // namespace Chroma
