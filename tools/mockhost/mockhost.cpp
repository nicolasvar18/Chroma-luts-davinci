// =============================================================================
// Chroma Pro - mock OpenFX host
//
// Loads the real ChromaPro.ofx binary with dlopen, implements the minimal
// OpenFX host suites the plugin fetches (property, parameter, image effect,
// multi-thread, memory) and drives the plugin through load / describe /
// describe-in-context / create instance / render / instance changed / destroy
// against synthetic RGBA float images. Exits non-zero if any case fails.
//
// Usage: chroma_mockhost [path/to/ChromaPro.ofx]
// =============================================================================
#include "ofx/ofxCore.h"
#include "ofx/ofxProperty.h"
#include "ofx/ofxParam.h"
#include "ofx/ofxImageEffect.h"
#include "ofx/ofxMultiThread.h"
#include "ofx/ofxMemory.h"

#include <cstdio>
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#define RTLD_NOW 0
#define RTLD_LOCAL 0
static void *dlopen(const char *path, int) { return (void *)LoadLibraryA(path); }
static void *dlsym(void *lib, const char *name) { return (void *)GetProcAddress((HMODULE)lib, name); }
static int dlclose(void *lib) { return FreeLibrary((HMODULE)lib) ? 0 : 1; }
static const char *dlerror() {
    static char buf[64];
    std::snprintf(buf, sizeof(buf), "win32 error %lu", (unsigned long)GetLastError());
    return buf;
}
#else
#include <dlfcn.h>
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// -----------------------------------------------------------------------------
// Property sets
// -----------------------------------------------------------------------------
struct PropValue {
    int i = 0;
    double d = 0.0;
    std::string s;
    void *p = nullptr;
};

struct OfxPropertySetStruct {
    std::map<std::string, std::vector<PropValue>> props;

    std::vector<PropValue> &slot(const char *name, int index) {
        auto &v = props[name];
        if ((int)v.size() <= index) v.resize(index + 1);
        return v;
    }
    const std::vector<PropValue> *find(const char *name) const {
        auto it = props.find(name);
        return (it == props.end()) ? nullptr : &it->second;
    }
    // Convenience setters used by the host itself
    void setInt(const char *n, int v, int idx = 0) { slot(n, idx)[idx].i = v; }
    void setDouble(const char *n, double v, int idx = 0) { slot(n, idx)[idx].d = v; }
    void setString(const char *n, const std::string &v, int idx = 0) { slot(n, idx)[idx].s = v; }
    void setPointer(const char *n, void *v, int idx = 0) { slot(n, idx)[idx].p = v; }
};
using PropSet = OfxPropertySetStruct;

static bool gVerbose = false;

#define VLOG(...) do { if (gVerbose) { std::fprintf(stderr, __VA_ARGS__); } } while (0)

static OfxStatus propSetPointer(OfxPropertySetHandle h, const char *n, int idx, void *v) {
    if (!h || !n || idx < 0) return kOfxStatErrBadHandle;
    h->slot(n, idx)[idx].p = v; return kOfxStatOK;
}
static OfxStatus propSetString(OfxPropertySetHandle h, const char *n, int idx, const char *v) {
    if (!h || !n || idx < 0) return kOfxStatErrBadHandle;
    h->slot(n, idx)[idx].s = v ? v : ""; return kOfxStatOK;
}
static OfxStatus propSetDouble(OfxPropertySetHandle h, const char *n, int idx, double v) {
    if (!h || !n || idx < 0) return kOfxStatErrBadHandle;
    h->slot(n, idx)[idx].d = v; return kOfxStatOK;
}
static OfxStatus propSetInt(OfxPropertySetHandle h, const char *n, int idx, int v) {
    if (!h || !n || idx < 0) return kOfxStatErrBadHandle;
    h->slot(n, idx)[idx].i = v; return kOfxStatOK;
}
static OfxStatus propSetPointerN(OfxPropertySetHandle h, const char *n, int count, void *const *v) {
    if (!h || !n || count < 0) return kOfxStatErrBadHandle;
    auto &s = h->props[n]; s.resize(count);
    for (int i = 0; i < count; ++i) s[i].p = v[i];
    return kOfxStatOK;
}
static OfxStatus propSetStringN(OfxPropertySetHandle h, const char *n, int count, const char *const *v) {
    if (!h || !n || count < 0) return kOfxStatErrBadHandle;
    auto &s = h->props[n]; s.resize(count);
    for (int i = 0; i < count; ++i) s[i].s = v[i] ? v[i] : "";
    return kOfxStatOK;
}
static OfxStatus propSetDoubleN(OfxPropertySetHandle h, const char *n, int count, const double *v) {
    if (!h || !n || count < 0) return kOfxStatErrBadHandle;
    auto &s = h->props[n]; s.resize(count);
    for (int i = 0; i < count; ++i) s[i].d = v[i];
    return kOfxStatOK;
}
static OfxStatus propSetIntN(OfxPropertySetHandle h, const char *n, int count, const int *v) {
    if (!h || !n || count < 0) return kOfxStatErrBadHandle;
    auto &s = h->props[n]; s.resize(count);
    for (int i = 0; i < count; ++i) s[i].i = v[i];
    return kOfxStatOK;
}

static OfxStatus propGetPointer(OfxPropertySetHandle h, const char *n, int idx, void **v) {
    if (!h || !n || !v) return kOfxStatErrBadHandle;
    auto *s = h->find(n);
    if (!s) { VLOG("[host] propGetPointer: unknown property %s\n", n); return kOfxStatErrUnknown; }
    if (idx < 0 || idx >= (int)s->size()) return kOfxStatErrBadIndex;
    *v = (*s)[idx].p; return kOfxStatOK;
}
static OfxStatus propGetString(OfxPropertySetHandle h, const char *n, int idx, char **v) {
    if (!h || !n || !v) return kOfxStatErrBadHandle;
    auto *s = h->find(n);
    if (!s) { VLOG("[host] propGetString: unknown property %s\n", n); return kOfxStatErrUnknown; }
    if (idx < 0 || idx >= (int)s->size()) return kOfxStatErrBadIndex;
    *v = const_cast<char*>((*s)[idx].s.c_str()); return kOfxStatOK;
}
static OfxStatus propGetDouble(OfxPropertySetHandle h, const char *n, int idx, double *v) {
    if (!h || !n || !v) return kOfxStatErrBadHandle;
    auto *s = h->find(n);
    if (!s) { VLOG("[host] propGetDouble: unknown property %s\n", n); return kOfxStatErrUnknown; }
    if (idx < 0 || idx >= (int)s->size()) return kOfxStatErrBadIndex;
    *v = (*s)[idx].d; return kOfxStatOK;
}
static OfxStatus propGetInt(OfxPropertySetHandle h, const char *n, int idx, int *v) {
    if (!h || !n || !v) return kOfxStatErrBadHandle;
    auto *s = h->find(n);
    if (!s) { VLOG("[host] propGetInt: unknown property %s\n", n); return kOfxStatErrUnknown; }
    if (idx < 0 || idx >= (int)s->size()) return kOfxStatErrBadIndex;
    *v = (*s)[idx].i; return kOfxStatOK;
}
static OfxStatus propGetPointerN(OfxPropertySetHandle h, const char *n, int count, void **v) {
    if (!h || !n || !v) return kOfxStatErrBadHandle;
    auto *s = h->find(n);
    if (!s) return kOfxStatErrUnknown;
    if (count < 0 || count > (int)s->size()) return kOfxStatErrBadIndex;
    for (int i = 0; i < count; ++i) v[i] = (*s)[i].p;
    return kOfxStatOK;
}
static OfxStatus propGetStringN(OfxPropertySetHandle h, const char *n, int count, char **v) {
    if (!h || !n || !v) return kOfxStatErrBadHandle;
    auto *s = h->find(n);
    if (!s) return kOfxStatErrUnknown;
    if (count < 0 || count > (int)s->size()) return kOfxStatErrBadIndex;
    for (int i = 0; i < count; ++i) v[i] = const_cast<char*>((*s)[i].s.c_str());
    return kOfxStatOK;
}
static OfxStatus propGetDoubleN(OfxPropertySetHandle h, const char *n, int count, double *v) {
    if (!h || !n || !v) return kOfxStatErrBadHandle;
    auto *s = h->find(n);
    if (!s) return kOfxStatErrUnknown;
    if (count < 0 || count > (int)s->size()) return kOfxStatErrBadIndex;
    for (int i = 0; i < count; ++i) v[i] = (*s)[i].d;
    return kOfxStatOK;
}
static OfxStatus propGetIntN(OfxPropertySetHandle h, const char *n, int count, int *v) {
    if (!h || !n || !v) return kOfxStatErrBadHandle;
    auto *s = h->find(n);
    if (!s) return kOfxStatErrUnknown;
    if (count < 0 || count > (int)s->size()) return kOfxStatErrBadIndex;
    for (int i = 0; i < count; ++i) v[i] = (*s)[i].i;
    return kOfxStatOK;
}
static OfxStatus propReset(OfxPropertySetHandle h, const char *n) {
    if (!h || !n) return kOfxStatErrBadHandle;
    h->props.erase(n); return kOfxStatOK;
}
static OfxStatus propGetDimension(OfxPropertySetHandle h, const char *n, int *count) {
    if (!h || !n || !count) return kOfxStatErrBadHandle;
    auto *s = h->find(n);
    *count = s ? (int)s->size() : 0;
    return s ? kOfxStatOK : kOfxStatErrUnknown;
}

static OfxPropertySuiteV1 gPropSuite = {
    propSetPointer, propSetString, propSetDouble, propSetInt,
    propSetPointerN, propSetStringN, propSetDoubleN, propSetIntN,
    propGetPointer, propGetString, propGetDouble, propGetInt,
    propGetPointerN, propGetStringN, propGetDoubleN, propGetIntN,
    propReset, propGetDimension
};

// -----------------------------------------------------------------------------
// Parameters
// -----------------------------------------------------------------------------
enum class ParamKind { Int, Double, String, None };

struct ParamTypeInfo {
    ParamKind kind = ParamKind::None;
    int dims = 0;
};

static ParamTypeInfo ParamTypeInfoFor(const std::string &type) {
    if (type == kOfxParamTypeInteger)   return {ParamKind::Int, 1};
    if (type == kOfxParamTypeBoolean)   return {ParamKind::Int, 1};
    if (type == kOfxParamTypeChoice)    return {ParamKind::Int, 1};
    if (type == kOfxParamTypeInteger2D) return {ParamKind::Int, 2};
    if (type == kOfxParamTypeInteger3D) return {ParamKind::Int, 3};
    if (type == kOfxParamTypeDouble)    return {ParamKind::Double, 1};
    if (type == kOfxParamTypeDouble2D)  return {ParamKind::Double, 2};
    if (type == kOfxParamTypeDouble3D)  return {ParamKind::Double, 3};
    if (type == kOfxParamTypeRGB)       return {ParamKind::Double, 3};
    if (type == kOfxParamTypeRGBA)      return {ParamKind::Double, 4};
    if (type == kOfxParamTypeString)    return {ParamKind::String, 1};
    if (type == kOfxParamTypeCustom)    return {ParamKind::String, 1};
    return {ParamKind::None, 0}; // Group, Page, PushButton
}

struct ParamDescriptor {
    std::string name;
    std::string type;
    PropSet props;
};

struct OfxParamStruct {
    std::string name;
    std::string type;
    ParamTypeInfo info;
    PropSet props;            // copy of the descriptor properties
    std::vector<int> ivals;
    std::vector<double> dvals;
    std::string sval;

    void InitFromDefault() {
        ivals.assign(std::max(1, info.dims), 0);
        dvals.assign(std::max(1, info.dims), 0.0);
        sval.clear();
        auto *def = props.find(kOfxParamPropDefault);
        if (!def) return;
        for (int i = 0; i < info.dims && i < (int)def->size(); ++i) {
            ivals[i] = (*def)[i].i;
            dvals[i] = (*def)[i].d;
        }
        if (info.kind == ParamKind::String && !def->empty()) sval = (*def)[0].s;
    }
};

struct OfxParamSetStruct {
    std::vector<ParamDescriptor> descriptors;                      // describe phase
    std::map<std::string, std::unique_ptr<OfxParamStruct>> params;  // instance phase
    std::vector<std::string> order;
    PropSet *effectProps = nullptr;
};

static OfxStatus paramDefine(OfxParamSetHandle set, const char *type, const char *name, OfxPropertySetHandle *propsOut) {
    if (!set || !type || !name) return kOfxStatErrBadHandle;
    if (ParamTypeInfoFor(type).kind == ParamKind::None &&
        std::strcmp(type, kOfxParamTypeGroup) != 0 && std::strcmp(type, kOfxParamTypePage) != 0 &&
        std::strcmp(type, kOfxParamTypePushButton) != 0) {
        std::fprintf(stderr, "[host] paramDefine: unknown param type %s\n", type);
        return kOfxStatErrUnknown;
    }
    for (auto &d : set->descriptors) {
        if (d.name == name) { std::fprintf(stderr, "[host] paramDefine: %s already exists\n", name); return kOfxStatErrExists; }
    }
    set->descriptors.push_back(ParamDescriptor{});
    ParamDescriptor &d = set->descriptors.back();
    d.name = name; d.type = type;
    d.props.setString(kOfxPropType, kOfxTypeParameter);
    d.props.setString(kOfxPropName, name);
    d.props.setString(kOfxParamPropType, type);
    d.props.setInt(kOfxParamPropSecret, 0);
    d.props.setInt(kOfxParamPropEnabled, 1);
    d.props.setInt(kOfxParamPropAnimates, 1);
    if (propsOut) *propsOut = &d.props;
    return kOfxStatOK;
}

static OfxStatus paramGetHandle(OfxParamSetHandle set, const char *name, OfxParamHandle *param, OfxPropertySetHandle *propsOut) {
    if (!set || !name || !param) return kOfxStatErrBadHandle;
    auto it = set->params.find(name);
    if (it == set->params.end()) {
        std::fprintf(stderr, "[host] paramGetHandle: unknown parameter '%s'\n", name);
        *param = nullptr;
        return kOfxStatErrUnknown;
    }
    *param = it->second.get();
    if (propsOut) *propsOut = &it->second->props;
    return kOfxStatOK;
}

static OfxStatus paramSetGetPropertySet(OfxParamSetHandle set, OfxPropertySetHandle *out) {
    if (!set || !out) return kOfxStatErrBadHandle;
    *out = set->effectProps;
    return kOfxStatOK;
}

static OfxStatus paramGetPropertySet(OfxParamHandle p, OfxPropertySetHandle *out) {
    if (!p || !out) return kOfxStatErrBadHandle;
    *out = &p->props;
    return kOfxStatOK;
}

static OfxStatus ReadValueVa(OfxParamStruct *p, va_list &ap) {
    switch (p->info.kind) {
        case ParamKind::Int:
            for (int i = 0; i < p->info.dims; ++i) { int *o = va_arg(ap, int*); if (o) *o = p->ivals[i]; }
            return kOfxStatOK;
        case ParamKind::Double:
            for (int i = 0; i < p->info.dims; ++i) { double *o = va_arg(ap, double*); if (o) *o = p->dvals[i]; }
            return kOfxStatOK;
        case ParamKind::String: {
            char **o = va_arg(ap, char**);
            if (o) *o = const_cast<char*>(p->sval.c_str());
            return kOfxStatOK;
        }
        default:
            return kOfxStatErrUnsupported;
    }
}

static OfxStatus WriteValueVa(OfxParamStruct *p, va_list &ap) {
    switch (p->info.kind) {
        case ParamKind::Int:
            for (int i = 0; i < p->info.dims; ++i) p->ivals[i] = va_arg(ap, int);
            return kOfxStatOK;
        case ParamKind::Double:
            for (int i = 0; i < p->info.dims; ++i) p->dvals[i] = va_arg(ap, double);
            return kOfxStatOK;
        case ParamKind::String: {
            const char *s = va_arg(ap, const char*);
            p->sval = s ? s : "";
            return kOfxStatOK;
        }
        default:
            return kOfxStatErrUnsupported;
    }
}

static OfxStatus paramGetValue(OfxParamHandle p, ...) {
    if (!p) return kOfxStatErrBadHandle;
    va_list ap; va_start(ap, p);
    OfxStatus st = ReadValueVa(p, ap);
    va_end(ap);
    return st;
}
// No animation in the mock host: the value at any time is the current value.
static OfxStatus paramGetValueAtTime(OfxParamHandle p, OfxTime t, ...) {
    if (!p) return kOfxStatErrBadHandle;
    va_list ap; va_start(ap, t);
    OfxStatus st = ReadValueVa(p, ap);
    va_end(ap);
    return st;
}
static OfxStatus paramGetDerivative(OfxParamHandle p, OfxTime t, ...) {
    (void)p; (void)t; return kOfxStatErrUnsupported;
}
static OfxStatus paramGetIntegral(OfxParamHandle p, OfxTime t1, OfxTime t2, ...) {
    (void)p; (void)t1; (void)t2; return kOfxStatErrUnsupported;
}
static OfxStatus paramSetValue(OfxParamHandle p, ...) {
    if (!p) return kOfxStatErrBadHandle;
    va_list ap; va_start(ap, p);
    OfxStatus st = WriteValueVa(p, ap);
    va_end(ap);
    return st;
}
static OfxStatus paramSetValueAtTime(OfxParamHandle p, OfxTime t, ...) {
    if (!p) return kOfxStatErrBadHandle;
    va_list ap; va_start(ap, t);
    OfxStatus st = WriteValueVa(p, ap);
    va_end(ap);
    return st;
}
static OfxStatus paramGetNumKeys(OfxParamHandle p, unsigned int *n) {
    if (!p || !n) return kOfxStatErrBadHandle;
    *n = 0; return kOfxStatOK;
}
static OfxStatus paramGetKeyTime(OfxParamHandle, unsigned int, OfxTime *) { return kOfxStatErrBadIndex; }
static OfxStatus paramGetKeyIndex(OfxParamHandle, OfxTime, int, int *index) { if (index) *index = -1; return kOfxStatFailed; }
static OfxStatus paramDeleteKey(OfxParamHandle, OfxTime) { return kOfxStatErrBadIndex; }
static OfxStatus paramDeleteAllKeys(OfxParamHandle p) { return p ? kOfxStatOK : kOfxStatErrBadHandle; }
static OfxStatus paramCopy(OfxParamHandle to, OfxParamHandle from, OfxTime, const OfxRangeD *) {
    if (!to || !from) return kOfxStatErrBadHandle;
    if (to->info.kind != from->info.kind || to->info.dims != from->info.dims) return kOfxStatErrUnsupported;
    to->ivals = from->ivals; to->dvals = from->dvals; to->sval = from->sval;
    return kOfxStatOK;
}
static OfxStatus paramEditBegin(OfxParamSetHandle set, const char *) { return set ? kOfxStatOK : kOfxStatErrBadHandle; }
static OfxStatus paramEditEnd(OfxParamSetHandle set) { return set ? kOfxStatOK : kOfxStatErrBadHandle; }

static OfxParameterSuiteV1 gParamSuite = {
    paramDefine, paramGetHandle, paramSetGetPropertySet, paramGetPropertySet,
    paramGetValue, paramGetValueAtTime, paramGetDerivative, paramGetIntegral,
    paramSetValue, paramSetValueAtTime,
    paramGetNumKeys, paramGetKeyTime, paramGetKeyIndex, paramDeleteKey, paramDeleteAllKeys,
    paramCopy, paramEditBegin, paramEditEnd
};

// -----------------------------------------------------------------------------
// Images, clips, effects
// -----------------------------------------------------------------------------
struct HostImage {
    int w = 0, h = 0;
    std::vector<float> px; // RGBA float, bottom-up, row y at px[y*w*4]
    void Alloc(int W, int H) { w = W; h = H; px.assign((size_t)W * H * 4, 0.0f); }
    float *At(int x, int y) { return &px[((size_t)y * w + x) * 4]; }
    const float *At(int x, int y) const { return &px[((size_t)y * w + x) * 4]; }
    int RowBytes() const { return w * 4 * (int)sizeof(float); }
};

struct OfxImageClipStruct {
    std::string name;
    PropSet props;
    HostImage *image = nullptr; // host-owned, set per render
};

struct OfxImageEffectStruct {
    PropSet props;
    OfxParamSetStruct paramSet;
    std::map<std::string, std::unique_ptr<OfxImageClipStruct>> clips;
    std::vector<std::string> clipOrder;
    bool isDescriptor = true;
    std::atomic<int> liveImages{0};
    unsigned long imageSerial = 0;
};

struct OfxImageMemoryStruct {
    void *ptr = nullptr;
    size_t bytes = 0;
    int locks = 0;
};

static OfxStatus effGetPropertySet(OfxImageEffectHandle e, OfxPropertySetHandle *out) {
    if (!e || !out) return kOfxStatErrBadHandle;
    *out = &e->props; return kOfxStatOK;
}
static OfxStatus effGetParamSet(OfxImageEffectHandle e, OfxParamSetHandle *out) {
    if (!e || !out) return kOfxStatErrBadHandle;
    e->paramSet.effectProps = &e->props;
    *out = &e->paramSet; return kOfxStatOK;
}
static OfxStatus effClipDefine(OfxImageEffectHandle e, const char *name, OfxPropertySetHandle *out) {
    if (!e || !name) return kOfxStatErrBadHandle;
    auto it = e->clips.find(name);
    if (it == e->clips.end()) {
        auto clip = std::make_unique<OfxImageClipStruct>();
        clip->name = name;
        clip->props.setString(kOfxPropType, kOfxTypeClip);
        clip->props.setString(kOfxPropName, name);
        clip->props.setString(kOfxPropLabel, name);
        clip->props.setInt(kOfxImageClipPropOptional, 0);
        clip->props.setInt(kOfxImageClipPropIsMask, 0);
        clip->props.setInt(kOfxImageEffectPropTemporalClipAccess, 0);
        clip->props.setInt(kOfxImageEffectPropSupportsTiles, 1);
        clip->props.setString(kOfxImageClipPropFieldExtraction, kOfxImageFieldDoubled);
        it = e->clips.emplace(name, std::move(clip)).first;
        e->clipOrder.push_back(name);
    }
    if (out) *out = &it->second->props;
    return kOfxStatOK;
}
static OfxStatus effClipGetHandle(OfxImageEffectHandle e, const char *name, OfxImageClipHandle *clip, OfxPropertySetHandle *propsOut) {
    if (!e || !name || !clip) return kOfxStatErrBadHandle;
    auto it = e->clips.find(name);
    if (it == e->clips.end()) { std::fprintf(stderr, "[host] clipGetHandle: unknown clip '%s'\n", name); *clip = nullptr; return kOfxStatErrUnknown; }
    *clip = it->second.get();
    if (propsOut) *propsOut = &it->second->props;
    return kOfxStatOK;
}
static OfxStatus effClipGetPropertySet(OfxImageClipHandle c, OfxPropertySetHandle *out) {
    if (!c || !out) return kOfxStatErrBadHandle;
    *out = &c->props; return kOfxStatOK;
}

static std::mutex gImageMutex;
static std::map<OfxPropertySetStruct*, OfxImageClipStruct*> gLiveImages;

static OfxStatus effClipGetImage(OfxImageClipHandle c, OfxTime time, const OfxRectD * /*region*/, OfxPropertySetHandle *out) {
    if (!c || !out) return kOfxStatErrBadHandle;
    *out = nullptr;
    if (!c->image || c->image->w <= 0 || c->image->h <= 0) {
        std::fprintf(stderr, "[host] clipGetImage: clip '%s' has no image\n", c->name.c_str());
        return kOfxStatFailed;
    }
    HostImage *img = c->image;
    auto *ps = new OfxPropertySetStruct();
    ps->setString(kOfxPropType, kOfxTypeImage);
    ps->setPointer(kOfxImagePropData, img->px.data());
    ps->setInt(kOfxImagePropRowBytes, img->RowBytes());
    int bounds[4] = {0, 0, img->w, img->h};
    propSetIntN(ps, kOfxImagePropBounds, 4, bounds);
    propSetIntN(ps, kOfxImagePropRegionOfDefinition, 4, bounds);
    ps->setString(kOfxImageEffectPropComponents, kOfxImageComponentRGBA);
    ps->setString(kOfxImageEffectPropPixelDepth, kOfxBitDepthFloat);
    ps->setString(kOfxImageEffectPropPreMultiplication, kOfxImageOpaque);
    double rs[2] = {1.0, 1.0};
    propSetDoubleN(ps, kOfxImageEffectPropRenderScale, 2, rs);
    ps->setDouble(kOfxImagePropPixelAspectRatio, 1.0);
    ps->setString(kOfxImagePropField, kOfxImageFieldNone);
    char uid[128];
    std::snprintf(uid, sizeof(uid), "%s@%.3f#%p", c->name.c_str(), time, (void*)img);
    ps->setString(kOfxImagePropUniqueIdentifier, uid);
    {
        std::lock_guard<std::mutex> lock(gImageMutex);
        gLiveImages[ps] = c;
    }
    *out = ps;
    return kOfxStatOK;
}
static OfxStatus effClipReleaseImage(OfxPropertySetHandle img) {
    if (!img) return kOfxStatErrBadHandle;
    std::lock_guard<std::mutex> lock(gImageMutex);
    auto it = gLiveImages.find(img);
    if (it == gLiveImages.end()) { std::fprintf(stderr, "[host] clipReleaseImage: unknown image handle\n"); return kOfxStatErrBadHandle; }
    gLiveImages.erase(it);
    delete img;
    return kOfxStatOK;
}
static OfxStatus effClipGetRegionOfDefinition(OfxImageClipHandle c, OfxTime, OfxRectD *b) {
    if (!c || !b) return kOfxStatErrBadHandle;
    if (!c->image) return kOfxStatFailed;
    b->x1 = 0; b->y1 = 0; b->x2 = c->image->w; b->y2 = c->image->h;
    return kOfxStatOK;
}
static int effAbort(OfxImageEffectHandle) { return 0; }
static OfxStatus effImageMemoryAlloc(OfxImageEffectHandle, size_t n, OfxImageMemoryHandle *out) {
    if (!out) return kOfxStatErrBadHandle;
    auto *m = new OfxImageMemoryStruct();
    m->ptr = std::malloc(n ? n : 1); m->bytes = n;
    if (!m->ptr) { delete m; *out = nullptr; return kOfxStatErrMemory; }
    *out = m; return kOfxStatOK;
}
static OfxStatus effImageMemoryFree(OfxImageMemoryHandle m) {
    if (!m) return kOfxStatErrBadHandle;
    std::free(m->ptr); delete m; return kOfxStatOK;
}
static OfxStatus effImageMemoryLock(OfxImageMemoryHandle m, void **p) {
    if (!m || !p) return kOfxStatErrBadHandle;
    m->locks++; *p = m->ptr; return kOfxStatOK;
}
static OfxStatus effImageMemoryUnlock(OfxImageMemoryHandle m) {
    if (!m) return kOfxStatErrBadHandle;
    if (m->locks > 0) m->locks--; return kOfxStatOK;
}

static OfxImageEffectSuiteV1 gEffectSuite = {
    effGetPropertySet, effGetParamSet, effClipDefine, effClipGetHandle, effClipGetPropertySet,
    effClipGetImage, effClipReleaseImage, effClipGetRegionOfDefinition, effAbort,
    effImageMemoryAlloc, effImageMemoryFree, effImageMemoryLock, effImageMemoryUnlock
};

// -----------------------------------------------------------------------------
// Multi-thread suite
// -----------------------------------------------------------------------------
static const unsigned int kHostCPUs = 4;
static thread_local unsigned int tThreadIndex = 0;
static thread_local bool tSpawned = false;
static std::atomic<int> gMultiThreadDepth{0};

static OfxStatus mtMultiThread(OfxThreadFunctionV1 func, unsigned int n, void *arg) {
    if (!func) return kOfxStatFailed;
    if (tSpawned) return kOfxStatErrExists; // no recursion
    if (n == 0) n = kHostCPUs;
    gMultiThreadDepth++;
    std::vector<std::thread> pool;
    pool.reserve(n);
    for (unsigned int i = 0; i < n; ++i) {
        pool.emplace_back([=]() {
            tThreadIndex = i; tSpawned = true;
            func(i, n, arg);
        });
    }
    for (auto &t : pool) t.join();
    gMultiThreadDepth--;
    return kOfxStatOK;
}
static OfxStatus mtNumCPUs(unsigned int *n) { if (!n) return kOfxStatFailed; *n = kHostCPUs; return kOfxStatOK; }
static OfxStatus mtIndex(unsigned int *i) { if (!i) return kOfxStatFailed; *i = tThreadIndex; return kOfxStatOK; }
static int mtIsSpawned() { return tSpawned ? 1 : 0; }

struct MutexImpl { std::mutex m; int count = 0; };
static OfxStatus mtMutexCreate(OfxMutexHandle *h, int lockCount) {
    if (!h) return kOfxStatErrBadHandle;
    auto *m = new MutexImpl();
    for (int i = 0; i < lockCount; ++i) m->m.lock();
    *h = reinterpret_cast<OfxMutexHandle>(m); return kOfxStatOK;
}
static OfxStatus mtMutexDestroy(const OfxMutexHandle h) { delete reinterpret_cast<MutexImpl*>(h); return kOfxStatOK; }
static OfxStatus mtMutexLock(const OfxMutexHandle h) { if (!h) return kOfxStatErrBadHandle; reinterpret_cast<MutexImpl*>(h)->m.lock(); return kOfxStatOK; }
static OfxStatus mtMutexUnLock(const OfxMutexHandle h) { if (!h) return kOfxStatErrBadHandle; reinterpret_cast<MutexImpl*>(h)->m.unlock(); return kOfxStatOK; }
static OfxStatus mtMutexTryLock(const OfxMutexHandle h) { if (!h) return kOfxStatErrBadHandle; return reinterpret_cast<MutexImpl*>(h)->m.try_lock() ? kOfxStatOK : kOfxStatFailed; }

static OfxMultiThreadSuiteV1 gThreadSuite = {
    mtMultiThread, mtNumCPUs, mtIndex, mtIsSpawned,
    mtMutexCreate, mtMutexDestroy, mtMutexLock, mtMutexUnLock, mtMutexTryLock
};

// -----------------------------------------------------------------------------
// Memory suite
// -----------------------------------------------------------------------------
static OfxStatus memAlloc(void *, size_t n, void **out) {
    if (!out) return kOfxStatErrBadHandle;
    *out = std::malloc(n ? n : 1);
    return *out ? kOfxStatOK : kOfxStatErrMemory;
}
static OfxStatus memFree(void *p) { std::free(p); return kOfxStatOK; }
static OfxMemorySuiteV1 gMemorySuite = { memAlloc, memFree };

// -----------------------------------------------------------------------------
// Host
// -----------------------------------------------------------------------------
static PropSet gHostProps;

static const void *hostFetchSuite(OfxPropertySetHandle host, const char *name, int version) {
    (void)host;
    VLOG("[host] fetchSuite(%s, %d)\n", name, version);
    if (std::strcmp(name, kOfxPropertySuite) == 0 && version == 1) return &gPropSuite;
    if (std::strcmp(name, kOfxParameterSuite) == 0 && version == 1) return &gParamSuite;
    if (std::strcmp(name, kOfxImageEffectSuite) == 0 && version == 1) return &gEffectSuite;
    if (std::strcmp(name, kOfxMultiThreadSuite) == 0 && version == 1) return &gThreadSuite;
    if (std::strcmp(name, kOfxMemorySuite) == 0 && version == 1) return &gMemorySuite;
    return nullptr;
}

static void InitHostProps() {
    gHostProps.setString(kOfxPropType, kOfxTypeImageEffectHost);
    gHostProps.setString(kOfxPropName, "MockHost");
    gHostProps.setString(kOfxPropLabel, "Chroma Mock OFX Host");
    gHostProps.setInt(kOfxPropVersion, 1, 0);
    gHostProps.setInt(kOfxPropVersion, 0, 1);
    gHostProps.setString(kOfxPropVersionLabel, "1.0");
    gHostProps.setInt(kOfxPropAPIVersion, 1, 0);
    gHostProps.setInt(kOfxPropAPIVersion, 4, 1);
    gHostProps.setInt(kOfxImageEffectHostPropIsBackground, 0);
    gHostProps.setInt(kOfxImageEffectPropSupportsOverlays, 0);
    gHostProps.setInt(kOfxImageEffectPropSupportsMultiResolution, 0);
    gHostProps.setInt(kOfxImageEffectPropSupportsTiles, 0);
    gHostProps.setInt(kOfxImageEffectPropTemporalClipAccess, 0);
    gHostProps.setString(kOfxImageEffectPropSupportedComponents, kOfxImageComponentRGBA, 0);
    gHostProps.setString(kOfxImageEffectPropSupportedContexts, kOfxImageEffectContextFilter, 0);
    gHostProps.setString(kOfxImageEffectPropSupportedContexts, kOfxImageEffectContextGeneral, 1);
    gHostProps.setString(kOfxImageEffectPropSupportedPixelDepths, kOfxBitDepthFloat, 0);
    gHostProps.setInt(kOfxImageEffectPropSupportsMultipleClipDepths, 0);
    gHostProps.setInt(kOfxImageEffectPropSupportsMultipleClipPARs, 0);
    gHostProps.setInt(kOfxImageEffectPropSetableFrameRate, 0);
    gHostProps.setInt(kOfxImageEffectPropSetableFielding, 0);
    gHostProps.setInt(kOfxParamHostPropSupportsCustomInteract, 0);
    gHostProps.setInt(kOfxParamHostPropSupportsStringAnimation, 0);
    gHostProps.setInt(kOfxParamHostPropSupportsChoiceAnimation, 0);
    gHostProps.setInt(kOfxParamHostPropSupportsBooleanAnimation, 0);
    gHostProps.setInt(kOfxParamHostPropSupportsCustomAnimation, 0);
    gHostProps.setInt(kOfxParamHostPropMaxParameters, -1);
    gHostProps.setInt(kOfxParamHostPropMaxPages, 0);
    gHostProps.setInt(kOfxParamHostPropPageRowColumnCount, 0, 0);
    gHostProps.setInt(kOfxParamHostPropPageRowColumnCount, 0, 1);
    gHostProps.setPointer(kOfxPropHostOSHandle, nullptr);
}

static OfxHost gHost = { &gHostProps, hostFetchSuite };

// -----------------------------------------------------------------------------
// Test harness helpers
// -----------------------------------------------------------------------------
static const int kW = 256, kH = 144;
static int gFailures = 0;
static int gPasses = 0;

static void Report(const char *name, bool ok, const std::string &detail = "") {
    std::printf("%s  %s%s%s\n", ok ? "PASS" : "FAIL", name, detail.empty() ? "" : " -- ", detail.c_str());
    if (ok) ++gPasses; else ++gFailures;
}

static const char *StatName(OfxStatus s) {
    switch (s) {
        case kOfxStatOK: return "kOfxStatOK";
        case kOfxStatFailed: return "kOfxStatFailed";
        case kOfxStatErrFatal: return "kOfxStatErrFatal";
        case kOfxStatErrUnknown: return "kOfxStatErrUnknown";
        case kOfxStatErrMissingHostFeature: return "kOfxStatErrMissingHostFeature";
        case kOfxStatErrUnsupported: return "kOfxStatErrUnsupported";
        case kOfxStatErrExists: return "kOfxStatErrExists";
        case kOfxStatErrFormat: return "kOfxStatErrFormat";
        case kOfxStatErrMemory: return "kOfxStatErrMemory";
        case kOfxStatErrBadHandle: return "kOfxStatErrBadHandle";
        case kOfxStatErrBadIndex: return "kOfxStatErrBadIndex";
        case kOfxStatErrValue: return "kOfxStatErrValue";
        case kOfxStatReplyYes: return "kOfxStatReplyYes";
        case kOfxStatReplyNo: return "kOfxStatReplyNo";
        case kOfxStatReplyDefault: return "kOfxStatReplyDefault";
        case kOfxStatErrImageFormat: return "kOfxStatErrImageFormat";
        default: return "?";
    }
}

struct Plugin {
    void *dl = nullptr;
    OfxPlugin *plugin = nullptr;
};

static OfxStatus Call(Plugin &pl, const char *action, OfxImageEffectHandle h, PropSet *in, PropSet *out) {
    VLOG("[host] -> %s\n", action);
    OfxStatus st = pl.plugin->mainEntry(action, h, in, out);
    VLOG("[host] <- %s : %s\n", action, StatName(st));
    return st;
}

static std::unique_ptr<OfxImageEffectStruct> MakeInstance(const OfxImageEffectStruct &desc) {
    auto inst = std::make_unique<OfxImageEffectStruct>();
    inst->isDescriptor = false;
    inst->props = desc.props; // plugin-set descriptor props carry over (label etc.)
    inst->props.setString(kOfxPropType, kOfxTypeImageEffectInstance);
    inst->props.setString(kOfxImageEffectPropContext, kOfxImageEffectContextFilter);
    inst->props.setPointer(kOfxPropInstanceData, nullptr);
    inst->props.setDouble(kOfxImageEffectPropProjectSize, kW, 0);
    inst->props.setDouble(kOfxImageEffectPropProjectSize, kH, 1);
    inst->props.setDouble(kOfxImageEffectPropProjectExtent, kW, 0);
    inst->props.setDouble(kOfxImageEffectPropProjectExtent, kH, 1);
    inst->props.setDouble(kOfxImageEffectPropProjectOffset, 0.0, 0);
    inst->props.setDouble(kOfxImageEffectPropProjectOffset, 0.0, 1);
    inst->props.setDouble(kOfxImageEffectPropFrameRate, 24.0);
    inst->props.setDouble(kOfxImagePropPixelAspectRatio, 1.0);
    inst->props.setInt(kOfxImageEffectInstancePropSequentialRender, 0);
    inst->props.setInt(kOfxPropIsInteractive, 0);
    inst->props.setDouble(kOfxImageEffectInstancePropEffectDuration, 100.0);

    // Instance parameters from descriptors
    for (const auto &d : desc.paramSet.descriptors) {
        auto p = std::make_unique<OfxParamStruct>();
        p->name = d.name; p->type = d.type; p->info = ParamTypeInfoFor(d.type);
        p->props = d.props;
        p->InitFromDefault();
        inst->paramSet.order.push_back(d.name);
        inst->paramSet.params.emplace(d.name, std::move(p));
    }
    inst->paramSet.effectProps = &inst->props;

    // Instance clips from descriptors
    for (const auto &name : desc.clipOrder) {
        const auto &dc = *desc.clips.at(name);
        auto c = std::make_unique<OfxImageClipStruct>();
        c->name = name;
        c->props = dc.props;
        c->props.setString(kOfxImageEffectPropComponents, kOfxImageComponentRGBA);
        c->props.setString(kOfxImageEffectPropPixelDepth, kOfxBitDepthFloat);
        c->props.setString(kOfxImageClipPropUnmappedComponents, kOfxImageComponentRGBA);
        c->props.setString(kOfxImageClipPropUnmappedPixelDepth, kOfxBitDepthFloat);
        c->props.setString(kOfxImageEffectPropPreMultiplication, kOfxImageOpaque);
        c->props.setDouble(kOfxImagePropPixelAspectRatio, 1.0);
        c->props.setDouble(kOfxImageEffectPropFrameRate, 24.0);
        c->props.setDouble(kOfxImageEffectPropFrameRange, 0.0, 0);
        c->props.setDouble(kOfxImageEffectPropFrameRange, 99.0, 1);
        c->props.setDouble(kOfxImageEffectPropUnmappedFrameRate, 24.0);
        c->props.setDouble(kOfxImageEffectPropUnmappedFrameRange, 0.0, 0);
        c->props.setDouble(kOfxImageEffectPropUnmappedFrameRange, 99.0, 1);
        c->props.setString(kOfxImageClipPropFieldOrder, kOfxImageFieldNone);
        c->props.setInt(kOfxImageClipPropConnected, 1);
        c->props.setInt(kOfxImageClipPropContinuousSamples, 0);
        inst->clipOrder.push_back(name);
        inst->clips.emplace(name, std::move(c));
    }
    return inst;
}

static OfxParamStruct *Param(OfxImageEffectStruct *inst, const char *name) {
    auto it = inst->paramSet.params.find(name);
    if (it == inst->paramSet.params.end()) { std::fprintf(stderr, "[harness] no such param '%s'\n", name); return nullptr; }
    return it->second.get();
}
static bool SetParamD(OfxImageEffectStruct *inst, const char *name, double v) {
    OfxParamStruct *p = Param(inst, name);
    if (!p) return false;
    if (p->info.kind != ParamKind::Double) { std::fprintf(stderr, "[harness] %s is not a double param\n", name); return false; }
    return gParamSuite.paramSetValue(p, v) == kOfxStatOK;
}
static bool SetParamI(OfxImageEffectStruct *inst, const char *name, int v) {
    OfxParamStruct *p = Param(inst, name);
    if (!p) return false;
    if (p->info.kind != ParamKind::Int) { std::fprintf(stderr, "[harness] %s is not an int-like param\n", name); return false; }
    return gParamSuite.paramSetValue(p, v) == kOfxStatOK;
}
static int GetParamI(OfxImageEffectStruct *inst, const char *name) {
    OfxParamStruct *p = Param(inst, name);
    int v = -999999; if (p) gParamSuite.paramGetValue(p, &v); return v;
}
static double GetParamD(OfxImageEffectStruct *inst, const char *name) {
    OfxParamStruct *p = Param(inst, name);
    double v = -999999.0; if (p) gParamSuite.paramGetValue(p, &v); return v;
}
static void ResetParams(OfxImageEffectStruct *inst) {
    for (auto &kv : inst->paramSet.params) kv.second->InitFromDefault();
}

static OfxStatus InstanceChanged(Plugin &pl, OfxImageEffectStruct *inst, const char *paramName, const char *reason = kOfxChangeUserEdited) {
    PropSet in;
    in.setString(kOfxPropType, kOfxTypeParameter);
    in.setString(kOfxPropName, paramName);
    in.setString(kOfxPropChangeReason, reason);
    in.setDouble(kOfxPropTime, 0.0);
    in.setDouble(kOfxImageEffectPropRenderScale, 1.0, 0);
    in.setDouble(kOfxImageEffectPropRenderScale, 1.0, 1);
    return Call(pl, kOfxActionInstanceChanged, inst, &in, nullptr);
}

static void FillRenderArgs(PropSet &in, int W, int H) {
    in.setDouble(kOfxPropTime, 0.0);
    int win[4] = {0, 0, W, H};
    propSetIntN(&in, kOfxImageEffectPropRenderWindow, 4, win);
    double rs[2] = {1.0, 1.0};
    propSetDoubleN(&in, kOfxImageEffectPropRenderScale, 2, rs);
    in.setString(kOfxImageEffectPropFieldToRender, kOfxImageFieldNone);
    in.setInt(kOfxImageEffectPropSequentialRenderStatus, 0);
    in.setInt(kOfxImageEffectPropInteractiveRenderStatus, 0);
    in.setInt(kOfxImageEffectPropRenderQualityDraft, 0);
}

// Returns the plugin's IsIdentity status (kOfxStatOK means "identity, use Source")
static OfxStatus IsIdentity(Plugin &pl, OfxImageEffectStruct *inst, const HostImage &src) {
    PropSet in, out;
    FillRenderArgs(in, src.w, src.h);
    return Call(pl, kOfxImageEffectActionIsIdentity, inst, &in, &out);
}

static OfxStatus Render(Plugin &pl, OfxImageEffectStruct *inst, HostImage &src, HostImage &dst) {
    dst.Alloc(src.w, src.h);
    std::fill(dst.px.begin(), dst.px.end(), -7.0f); // sentinel: plugin must overwrite every pixel
    inst->clips.at(kOfxImageEffectSimpleSourceClipName)->image = &src;
    inst->clips.at(kOfxImageEffectOutputClipName)->image = &dst;
    PropSet in;
    FillRenderArgs(in, src.w, src.h);
    OfxStatus st = Call(pl, kOfxImageEffectActionRender, inst, &in, nullptr);
    inst->clips.at(kOfxImageEffectSimpleSourceClipName)->image = nullptr;
    inst->clips.at(kOfxImageEffectOutputClipName)->image = nullptr;
    size_t leaked;
    { std::lock_guard<std::mutex> lock(gImageMutex); leaked = gLiveImages.size(); }
    if (leaked) {
        std::fprintf(stderr, "[harness] %zu image handle(s) not released after render\n", leaked);
    }
    return st;
}

// Synthetic images -------------------------------------------------------------
static HostImage MakeGradient(int W, int H) {
    HostImage img; img.Alloc(W, H);
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
        float *p = img.At(x, y);
        float r = (float)x / (float)(W - 1);
        float g = (float)y / (float)(H - 1);
        p[0] = r; p[1] = g; p[2] = 0.5f * (r + g); p[3] = 1.0f;
    }
    return img;
}
static HostImage MakeFlat(int W, int H, float v) {
    HostImage img; img.Alloc(W, H);
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
        float *p = img.At(x, y); p[0] = p[1] = p[2] = v; p[3] = 1.0f;
    }
    return img;
}
static HostImage MakeSquareOnDark(int W, int H, float bg, float fg, int side) {
    HostImage img = MakeFlat(W, H, bg);
    int x0 = (W - side) / 2, y0 = (H - side) / 2;
    for (int y = y0; y < y0 + side; ++y) for (int x = x0; x < x0 + side; ++x) {
        float *p = img.At(x, y); p[0] = p[1] = p[2] = fg;
    }
    return img;
}

// Image statistics -----------------------------------------------------------
struct Stats {
    bool finite = true, inRange = true;
    float minV = 1e9f, maxV = -1e9f;
    double meanAbsDiff = 0.0, maxAbsDiff = 0.0;
    size_t differing = 0;
};
static Stats Compare(const HostImage &a, const HostImage &b) {
    Stats s;
    size_t n = (size_t)a.w * a.h;
    for (size_t i = 0; i < n; ++i) {
        const float *pa = &a.px[i * 4], *pb = &b.px[i * 4];
        bool diff = false;
        for (int c = 0; c < 3; ++c) {
            float v = pb[c];
            if (!std::isfinite(v)) { s.finite = false; continue; }
            s.minV = std::min(s.minV, v); s.maxV = std::max(s.maxV, v);
            if (v < -1e-6f || v > 1.0f + 1e-6f) s.inRange = false;
            double d = std::fabs((double)v - (double)pa[c]);
            s.meanAbsDiff += d; s.maxAbsDiff = std::max(s.maxAbsDiff, d);
            if (d > 1e-6) diff = true;
        }
        if (!std::isfinite(pb[3])) s.finite = false;
        if (diff) s.differing++;
    }
    s.meanAbsDiff /= (double)(n * 3);
    return s;
}
static float Luma(const float *p) { return 0.2126f * p[0] + 0.7152f * p[1] + 0.0722f * p[2]; }
static float BlockMeanLuma(const HostImage &img, int x0, int y0, int w, int h) {
    double acc = 0; int n = 0;
    for (int y = y0; y < y0 + h; ++y) for (int x = x0; x < x0 + w; ++x) { acc += Luma(img.At(x, y)); ++n; }
    return (float)(acc / std::max(1, n));
}
static std::string Fmt(const char *fmt, ...) {
    char buf[512];
    va_list ap; va_start(ap, fmt); std::vsnprintf(buf, sizeof(buf), fmt, ap); va_end(ap);
    return buf;
}

// -----------------------------------------------------------------------------
// main
// -----------------------------------------------------------------------------
int main(int argc, char **argv) {
    std::string path = "build/ChromaPro.ofx";
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "-v") == 0 || std::strcmp(argv[i], "--verbose") == 0) gVerbose = true;
        else path = argv[i];
    }
    InitHostProps();

    // --- load binary -----------------------------------------------------
    Plugin pl;
    pl.dl = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!pl.dl) {
        std::fprintf(stderr, "dlopen(%s) failed: %s\n", path.c_str(), dlerror());
        return 2;
    }
    auto getNum = (int (*)(void))dlsym(pl.dl, "OfxGetNumberOfPlugins");
    auto getPlugin = (OfxPlugin *(*)(int))dlsym(pl.dl, "OfxGetPlugin");
    auto setHost = (OfxStatus (*)(const OfxHost *))dlsym(pl.dl, "OfxSetHost");
    if (!getNum || !getPlugin) {
        std::fprintf(stderr, "missing OfxGetNumberOfPlugins/OfxGetPlugin symbols\n");
        return 2;
    }
    if (setHost) {
        OfxStatus st = setHost(&gHost);
        Report("OfxSetHost", st == kOfxStatOK, StatName(st));
    } else {
        Report("OfxSetHost", true, "not exported (optional)");
    }
    int n = getNum();
    Report("OfxGetNumberOfPlugins == 1", n == 1, Fmt("%d", n));
    pl.plugin = getPlugin(0);
    if (!pl.plugin) { Report("OfxGetPlugin(0)", false, "null"); return 1; }
    {
        bool ok = std::strcmp(pl.plugin->pluginApi, kOfxImageEffectPluginApi) == 0 && pl.plugin->apiVersion == 1;
        Report("plugin API", ok, Fmt("%s v%d id=%s %u.%u", pl.plugin->pluginApi, pl.plugin->apiVersion,
                                     pl.plugin->pluginIdentifier, pl.plugin->pluginVersionMajor, pl.plugin->pluginVersionMinor));
    }
    pl.plugin->setHost(&gHost);

    // --- load / describe --------------------------------------------------
    {
        OfxStatus st = Call(pl, kOfxActionLoad, nullptr, nullptr, nullptr);
        Report("kOfxActionLoad", st == kOfxStatOK || st == kOfxStatReplyDefault, StatName(st));
    }

    OfxImageEffectStruct desc;
    desc.props.setString(kOfxPropType, kOfxTypeImageEffect);
    {
        OfxStatus st = Call(pl, kOfxActionDescribe, &desc, nullptr, nullptr);
        char *label = nullptr;
        propGetString(&desc.props, kOfxPropLabel, 0, &label);
        int nctx = 0; propGetDimension(&desc.props, kOfxImageEffectPropSupportedContexts, &nctx);
        Report("kOfxActionDescribe", st == kOfxStatOK && label && *label,
               Fmt("%s label='%s' contexts=%d", StatName(st), label ? label : "", nctx));
    }
    {
        PropSet in;
        in.setString(kOfxImageEffectPropContext, kOfxImageEffectContextFilter);
        OfxStatus st = Call(pl, kOfxImageEffectActionDescribeInContext, &desc, &in, nullptr);
        bool hasSrc = desc.clips.count(kOfxImageEffectSimpleSourceClipName) > 0;
        bool hasDst = desc.clips.count(kOfxImageEffectOutputClipName) > 0;
        Report("kOfxImageEffectActionDescribeInContext", st == kOfxStatOK && hasSrc && hasDst,
               Fmt("%s params=%zu clips=%zu", StatName(st), desc.paramSet.descriptors.size(), desc.clips.size()));
        if (gVerbose) {
            for (const auto &d : desc.paramSet.descriptors) std::fprintf(stderr, "    param %-28s %s\n", d.name.c_str(), d.type.c_str());
        }
    }

    // --- create instance -------------------------------------------------
    auto inst = MakeInstance(desc);
    {
        OfxStatus st = Call(pl, kOfxActionCreateInstance, inst.get(), nullptr, nullptr);
        void *data = nullptr;
        propGetPointer(&inst->props, kOfxPropInstanceData, 0, &data);
        Report("kOfxActionCreateInstance", st == kOfxStatOK && data != nullptr,
               Fmt("%s instanceData=%p", StatName(st), data));
        if (st != kOfxStatOK || !data) {
            std::printf("\n%d passed, %d failed\n", gPasses, gFailures);
            return 1;
        }
    }

    HostImage gradient = MakeGradient(kW, kH);
    HostImage out;

    // (a) defaults -> identity -----------------------------------------------
    {
        ResetParams(inst.get());
        OfxStatus idSt = IsIdentity(pl, inst.get(), gradient);
        if (idSt == kOfxStatOK) {
            Report("(a) defaults: IsIdentity", true, "plugin reports identity (Source passthrough)");
        } else {
            OfxStatus st = Render(pl, inst.get(), gradient, out);
            Stats s = Compare(gradient, out);
            Report("(a) defaults: output == input", st == kOfxStatOK && s.differing == 0 && s.finite,
                   Fmt("render=%s isIdentity=%s differing=%zu maxAbsDiff=%.3g", StatName(st), StatName(idSt), s.differing, s.maxAbsDiff));
        }
        // Even when identity is reported, render must still pass the image through untouched
        OfxStatus st = Render(pl, inst.get(), gradient, out);
        Stats s = Compare(gradient, out);
        Report("(a) defaults: render passthrough", st == kOfxStatOK && s.differing == 0 && s.finite,
               Fmt("render=%s differing=%zu maxAbsDiff=%.3g", StatName(st), s.differing, s.maxAbsDiff));
    }

    // (b) ConversionLUT = 1 (Apple Log) ----------------------------------------
    {
        ResetParams(inst.get());
        SetParamI(inst.get(), "ConversionLUT", 1);
        InstanceChanged(pl, inst.get(), "ConversionLUT");
        OfxStatus idSt = IsIdentity(pl, inst.get(), gradient);
        OfxStatus st = Render(pl, inst.get(), gradient, out);
        Stats s = Compare(gradient, out);
        bool ok = st == kOfxStatOK && idSt != kOfxStatOK && s.finite && s.inRange && s.differing > 0;
        Report("(b) Apple Log conversion: differs, finite, in [0,1]", ok,
               Fmt("render=%s isIdentity=%s differing=%zu min=%.4f max=%.4f finite=%d", StatName(st), StatName(idSt),
                   s.differing, s.minV, s.maxV, (int)s.finite));

        HostImage grey = MakeFlat(kW, kH, 0.488f), greyOut;
        st = Render(pl, inst.get(), grey, greyOut);
        const float *c = greyOut.At(kW / 2, kH / 2);
        float v = Luma(c);
        bool greyOk = st == kOfxStatOK && std::fabs(v - 0.42f) <= 0.03f && std::fabs(c[0] - c[2]) < 0.02f;
        Report("(b) Apple Log mid grey 0.488 -> ~0.42", greyOk,
               Fmt("render=%s rgb=(%.4f, %.4f, %.4f) luma=%.4f", StatName(st), c[0], c[1], c[2], v));
    }

    // (c) CreativeLUT = 20, LutIntensity 100 -----------------------------------
    {
        ResetParams(inst.get());
        SetParamI(inst.get(), "CreativeLUT", 20);
        SetParamD(inst.get(), "LutIntensity", 100.0);
        InstanceChanged(pl, inst.get(), "CreativeLUT");
        OfxStatus st = Render(pl, inst.get(), gradient, out);
        Stats s = Compare(gradient, out);
        bool ok = st == kOfxStatOK && s.finite && s.inRange && s.differing > 0;
        Report("(c) CreativeLUT 20 @100%: differs, finite, in [0,1]", ok,
               Fmt("render=%s differing=%zu min=%.4f max=%.4f meanAbsDiff=%.4f", StatName(st), s.differing, s.minV, s.maxV, s.meanAbsDiff));
    }

    // (d) VigAmount = -80 -------------------------------------------------------
    {
        ResetParams(inst.get());
        SetParamD(inst.get(), "VigAmount", -80.0);
        InstanceChanged(pl, inst.get(), "VigAmount");
        HostImage flat = MakeFlat(kW, kH, 0.5f);
        OfxStatus st = Render(pl, inst.get(), flat, out);
        Stats s = Compare(flat, out);
        const int B = 8;
        float centre = BlockMeanLuma(out, kW / 2 - B / 2, kH / 2 - B / 2, B, B);
        float c00 = BlockMeanLuma(out, 0, 0, B, B);
        float c10 = BlockMeanLuma(out, kW - B, 0, B, B);
        float c01 = BlockMeanLuma(out, 0, kH - B, B, B);
        float c11 = BlockMeanLuma(out, kW - B, kH - B, B, B);
        float cornerMax = std::max(std::max(c00, c10), std::max(c01, c11));
        bool ok = st == kOfxStatOK && s.finite && s.inRange && cornerMax < centre - 0.02f;
        Report("(d) Vignette -80: corners darker than centre", ok,
               Fmt("render=%s centre=%.4f corners=(%.4f, %.4f, %.4f, %.4f)", StatName(st), centre, c00, c10, c01, c11));
    }

    // (e) GrainIntensity = 60 ---------------------------------------------------
    {
        ResetParams(inst.get());
        SetParamD(inst.get(), "GrainIntensity", 60.0);
        InstanceChanged(pl, inst.get(), "GrainIntensity");
        OfxStatus st = Render(pl, inst.get(), gradient, out);
        Stats s = Compare(gradient, out);
        bool ok = st == kOfxStatOK && s.finite && s.differing > 0 && s.meanAbsDiff < 0.1;
        Report("(e) Grain 60: differs, mean abs diff < 0.1", ok,
               Fmt("render=%s differing=%zu meanAbsDiff=%.4f maxAbsDiff=%.4f min=%.4f max=%.4f", StatName(st),
                   s.differing, s.meanAbsDiff, s.maxAbsDiff, s.minV, s.maxV));
    }

    // (f) Halation --------------------------------------------------------------
    {
        ResetParams(inst.get());
        SetParamD(inst.get(), "HaloIntensity", 70.0);
        SetParamD(inst.get(), "HaloThreshold", 60.0);
        InstanceChanged(pl, inst.get(), "HaloIntensity");
        const int side = 40;
        HostImage sq = MakeSquareOnDark(kW, kH, 0.1f, 1.0f, side);
        OfxStatus st = Render(pl, inst.get(), sq, out);
        Stats s = Compare(sq, out);
        // Ring 2..4 px outside the square's edge
        int x0 = (kW - side) / 2, y0 = (kH - side) / 2, x1 = x0 + side, y1 = y0 + side;
        double ringOut = 0, ringIn = 0; int nOut = 0;
        for (int y = y0 - 4; y < y1 + 4; ++y) for (int x = x0 - 4; x < x1 + 4; ++x) {
            bool inside = x >= x0 && x < x1 && y >= y0 && y < y1;
            bool nearEdge = x >= x0 - 4 && x < x1 + 4 && y >= y0 - 4 && y < y1 + 4;
            if (inside || !nearEdge) continue;
            int d = std::max(std::max(x0 - x, x - (x1 - 1)), std::max(y0 - y, y - (y1 - 1)));
            if (d < 2) continue; // skip the very first pixel row to avoid anti-aliasing ambiguity
            ringOut += Luma(out.At(x, y)); ringIn += Luma(sq.At(x, y)); ++nOut;
        }
        ringOut /= std::max(1, nOut); ringIn /= std::max(1, nOut);
        float farBg = Luma(out.At(4, 4));
        bool ok = st == kOfxStatOK && s.finite && s.inRange && ringOut > ringIn + 0.005;
        Report("(f) Halation 70/thr 60: glow spreads outside bright square", ok,
               Fmt("render=%s ring(no halo)=%.4f ring(halo)=%.4f farCorner=%.4f min=%.4f max=%.4f", StatName(st),
                   ringIn, ringOut, farBg, s.minV, s.maxV));
    }

    // (g) Push buttons / presets via InstanceChanged --------------------------
    {
        ResetParams(inst.get());
        SetParamI(inst.get(), "CreativeLUT", 0);
        OfxStatus st = InstanceChanged(pl, inst.get(), "NextLUT");
        int v = GetParamI(inst.get(), "CreativeLUT");
        Report("(g) NextLUT: CreativeLUT 0 -> 1", st == kOfxStatOK && v == 1, Fmt("%s value=%d", StatName(st), v));

        SetParamI(inst.get(), "CreativeLUT", 0);
        st = InstanceChanged(pl, inst.get(), "PrevLUT");
        v = GetParamI(inst.get(), "CreativeLUT");
        Report("(g) PrevLUT: CreativeLUT 0 wraps to 65", st == kOfxStatOK && v == 65, Fmt("%s value=%d", StatName(st), v));

        SetParamI(inst.get(), "CreativeLUT", 65);
        st = InstanceChanged(pl, inst.get(), "NextLUT");
        v = GetParamI(inst.get(), "CreativeLUT");
        Report("(g) NextLUT: CreativeLUT 65 wraps to 0", st == kOfxStatOK && v == 0, Fmt("%s value=%d", StatName(st), v));

        SetParamI(inst.get(), "PunchPreset", 2);
        st = InstanceChanged(pl, inst.get(), "PunchPreset");
        double rb = GetParamD(inst.get(), "RedBoost");
        double mb = GetParamD(inst.get(), "MagentaBoost");
        Report("(g) PunchPreset 2 (Deep Reds): RedBoost -> 35", st == kOfxStatOK && std::fabs(rb - 35.0) < 1e-9,
               Fmt("%s RedBoost=%.1f MagentaBoost=%.1f", StatName(st), rb, mb));

        SetParamD(inst.get(), "Exposure", 2.0);
        double before = GetParamD(inst.get(), "Exposure");
        st = InstanceChanged(pl, inst.get(), "ResetBasicAdjustments");
        double after = GetParamD(inst.get(), "Exposure");
        Report("(g) ResetBasicAdjustments: Exposure 2 -> 0", st == kOfxStatOK && before == 2.0 && after == 0.0,
               Fmt("%s before=%.2f after=%.2f", StatName(st), before, after));

        // A change the plugin does not care about should return ReplyDefault, not an error
        st = InstanceChanged(pl, inst.get(), "Saturation");
        Report("(g) InstanceChanged on unhandled param returns ReplyDefault", st == kOfxStatReplyDefault, StatName(st));
    }

    // (i) parameter sweep: every slider / toggle / choice must change the picture ---------
    {
        auto applyBaseline = [&]() {
            ResetParams(inst.get());
            for (const char *en : {"MovieEnable", "BasicEnable", "BWEnable", "FinishingEnable", "SplitEnable", "SkinEnable", "PunchEnable", "VigEnable", "GrainEnable", "HaloEnable"})
                SetParamI(inst.get(), en, 1);
            SetParamI(inst.get(), "ConversionLUT", 2);
            SetParamI(inst.get(), "MovieReference", 1);
            SetParamD(inst.get(), "Contrast", 1.1);
            SetParamD(inst.get(), "BlackPoint", 10.0);
            SetParamI(inst.get(), "CreativeLUT", 5);
            SetParamI(inst.get(), "FinishingProfile", 2);
            SetParamD(inst.get(), "SplitHighSat", 30.0);
            SetParamD(inst.get(), "SplitMidSat", 25.0);
            SetParamD(inst.get(), "SplitShadowSat", 30.0);
            SetParamD(inst.get(), "SkinProtection", 30.0);
            SetParamD(inst.get(), "SkinHueShift", 10.0);
            SetParamD(inst.get(), "SkinSmoothness", 20.0);
            SetParamD(inst.get(), "RedBoost", 20.0);
            SetParamD(inst.get(), "VigAmount", -50.0);
            SetParamD(inst.get(), "GrainIntensity", 30.0);
            SetParamD(inst.get(), "HaloIntensity", 40.0);
        };
        // chart: gradient + skin patches + saturated patches + white square
        HostImage chart = MakeGradient(kW, kH);
        const float patches[][3] = {{0.86f, 0.66f, 0.56f}, {0.62f, 0.42f, 0.32f}, {0.45f, 0.28f, 0.20f}, {0.9f, 0.1f, 0.1f},
                                    {0.1f, 0.8f, 0.2f}, {0.1f, 0.3f, 0.9f}, {0.2f, 0.8f, 0.8f}, {0.9f, 0.9f, 0.1f}, {0.8f, 0.2f, 0.8f}, {0.5f, 0.5f, 0.5f}};
        int pw = kW / 10;
        for (int i = 0; i < 10; ++i)
            for (int y = kH / 2; y < kH / 2 + kH / 5; ++y)
                for (int x = i * pw; x < (i + 1) * pw; ++x) { float *q = chart.At(x, y); q[0] = patches[i][0]; q[1] = patches[i][1]; q[2] = patches[i][2]; }
        for (int y = 8; y < 28; ++y) for (int x = 8; x < 28; ++x) { float *q = chart.At(x, y); q[0] = q[1] = q[2] = 1.0f; }

        applyBaseline();
        HostImage base;
        OfxStatus st0 = Render(pl, inst.get(), chart, base);
        std::vector<std::string> dead, errors;
        int checked = 0;
        for (const auto &d : desc.paramSet.descriptors) {
            if (d.type == kOfxParamTypeGroup || d.type == kOfxParamTypePushButton || d.type == kOfxParamTypeString) continue;
            if (d.name == "CustomIntensity" || d.name == "CustomLUTIndex") continue; // need an actual .cube file
            if (d.name.rfind("Ai", 0) == 0) continue; // AI assistant settings do not touch the picture by themselves
            applyBaseline();
            OfxParamStruct *prm = Param(inst.get(), d.name.c_str());
            if (!prm) continue;
            std::string how;
            if (prm->info.kind == ParamKind::Double) {
                double cur = GetParamD(inst.get(), d.name.c_str());
                double mx = 0, mn = 0;
                propGetDouble(const_cast<PropSet*>(&d.props), kOfxParamPropDisplayMax, 0, &mx);
                propGetDouble(const_cast<PropSet*>(&d.props), kOfxParamPropDisplayMin, 0, &mn);
                double v = (std::fabs(mx - cur) > 1e-9) ? mx : mn;
                SetParamD(inst.get(), d.name.c_str(), v);
                how = Fmt("%g -> %g", cur, v);
            } else {
                int cur = GetParamI(inst.get(), d.name.c_str());
                int v = 0;
                if (d.type == kOfxParamTypeBoolean) v = cur ? 0 : 1;
                else if (d.type == kOfxParamTypeChoice) {
                    int count = 0; propGetDimension(const_cast<PropSet*>(&d.props), kOfxParamPropChoiceOption, &count);
                    v = (cur + 1) % std::max(1, count);
                    if (v == cur) v = (cur == 0) ? 1 : 0;
                } else v = cur + 1;
                SetParamI(inst.get(), d.name.c_str(), v);
                how = Fmt("%d -> %d", cur, v);
            }
            InstanceChanged(pl, inst.get(), d.name.c_str());
            HostImage o2;
            OfxStatus st = Render(pl, inst.get(), chart, o2);
            Stats s = Compare(base, o2);
            ++checked;
            if (st != kOfxStatOK || !s.finite || !s.inRange) errors.push_back(d.name + " (" + StatName(st) + ")");
            else if (s.differing == 0) dead.push_back(d.name + " [" + how + "]");
            VLOG("    sweep %-24s %s differing=%zu maxAbsDiff=%.4f\n", d.name.c_str(), how.c_str(), s.differing, s.maxAbsDiff);
        }
        std::string detail = Fmt("%d params checked", checked);
        if (!dead.empty()) { detail += "; NO EFFECT: "; for (auto &n : dead) detail += n + " "; }
        if (!errors.empty()) { detail += "; ERRORS: "; for (auto &n : errors) detail += n + " "; }
        Report("(i) parameter sweep: every control changes the picture", st0 == kOfxStatOK && dead.empty() && errors.empty(), detail);
        ResetParams(inst.get());
    }

    // (j) AI assistant buttons without network access -----------------------------
    {
        auto getS = [&](const char *name) -> std::string {
            OfxParamStruct *p = Param(inst.get(), name);
            char *v = nullptr;
            if (p) gParamSuite.paramGetValue(p, &v);
            return v ? std::string(v) : std::string();
        };
        auto setS = [&](const char *name, const char *v) {
            OfxParamStruct *p = Param(inst.get(), name);
            if (p) gParamSuite.paramSetValue(p, v);
        };
        ResetParams(inst.get());
        setS("AiApiKey", "");
        setS("AiBaseUrl", "http://127.0.0.1:9/v1");   // a saved key on this machine must never reach a real server from the test
        OfxStatus st = InstanceChanged(pl, inst.get(), "AiTestConnection");
        std::string status = getS("AiStatus");
        bool noKeyMsg = status.find("key") != std::string::npos || status.find("clave") != std::string::npos ||
                        status.find("failed") != std::string::npos || status.find("Fallo") != std::string::npos;
        Report("(j) AiTestConnection without key reports missing key (or fails offline)", st == kOfxStatOK && noKeyMsg, status);

        setS("AiApiKey", "test-key-not-real");
        setS("AiBaseUrl", "http://127.0.0.1:9/v1");   // nothing listens here: must fail fast and cleanly
        st = InstanceChanged(pl, inst.get(), "AiTestConnection");
        status = getS("AiStatus");
        bool failedMsg = status.find("failed") != std::string::npos || status.find("Fallo") != std::string::npos;
        Report("(j) AiTestConnection against a closed port fails cleanly", st == kOfxStatOK && failedMsg, status);

        st = InstanceChanged(pl, inst.get(), "AiAnalyze");
        status = getS("AiStatus");
        bool analyzeHandled = status.find("failed") != std::string::npos || status.find("Fallo") != std::string::npos ||
                              status.find("frame") != std::string::npos;
        Report("(j) AiAnalyze against a closed port fails cleanly (frame grabbed via clipGetImage)", st == kOfxStatOK && analyzeHandled, status);
        setS("AiApiKey", "");
        ResetParams(inst.get());
    }

    // (h) teardown ----------------------------------------------------------------
    {
        OfxStatus st = Call(pl, kOfxActionDestroyInstance, inst.get(), nullptr, nullptr);
        void *data = (void*)1;
        propGetPointer(&inst->props, kOfxPropInstanceData, 0, &data);
        Report("(h) kOfxActionDestroyInstance", st == kOfxStatOK && data == nullptr, Fmt("%s instanceData=%p", StatName(st), data));
        inst.reset();
        st = Call(pl, kOfxActionUnload, nullptr, nullptr, nullptr);
        Report("(h) kOfxActionUnload", st == kOfxStatOK || st == kOfxStatReplyDefault, StatName(st));
        size_t leaked;
        { std::lock_guard<std::mutex> lock(gImageMutex); leaked = gLiveImages.size(); }
        Report("(h) all image handles released", leaked == 0, Fmt("%zu outstanding", leaked));
        int rc = dlclose(pl.dl);
        Report("(h) dlclose", rc == 0, rc == 0 ? "ok" : dlerror());
    }

    std::printf("\n%d passed, %d failed\n", gPasses, gFailures);
    return gFailures ? 1 : 0;
}
