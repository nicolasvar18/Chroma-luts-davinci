#include "LutEngine.h"
#include <fstream>
#include <sstream>
#include <iostream>
#include <cmath>
#include <filesystem>
#include <algorithm>
#include <cctype>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace Chroma {

Lut3D::Lut3D() : m_size(0), m_loaded(false) {}

Lut3D::~Lut3D() {}

static inline std::string TrimQuotesAndSpaces(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n' || s[start] == '\"' || s[start] == '\'')) {
        start++;
    }
    size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n' || s[end - 1] == '\"' || s[end - 1] == '\'')) {
        end--;
    }
    return s.substr(start, end - start);
}

static inline bool FastParseFloatTriplet(const char* p, float& r, float& g, float& b) {
    auto parseFloat = [](const char*& ptr, float& val) -> bool {
        while (*ptr == ' ' || *ptr == '\t') ptr++;
        if (!*ptr || *ptr == '#') return false;
        char* endPtr = nullptr;
        val = std::strtof(ptr, &endPtr);
        if (endPtr == ptr) {
            double sign = 1.0;
            if (*ptr == '-') { sign = -1.0; ptr++; }
            else if (*ptr == '+') { ptr++; }
            double intPart = 0.0;
            while (*ptr >= '0' && *ptr <= '9') {
                intPart = intPart * 10.0 + (*ptr - '0');
                ptr++;
            }
            double fracPart = 0.0;
            double divisor = 1.0;
            if (*ptr == '.' || *ptr == ',') {
                ptr++;
                while (*ptr >= '0' && *ptr <= '9') {
                    fracPart = fracPart * 10.0 + (*ptr - '0');
                    divisor *= 10.0;
                    ptr++;
                }
            }
            val = static_cast<float>(sign * (intPart + fracPart / divisor));
            return true;
        }
        ptr = endPtr;
        return true;
    };
    return parseFloat(p, r) && parseFloat(p, g) && parseFloat(p, b);
}

bool Lut3D::LoadFromCubeFile(const std::string& rawFilepath) {
    std::string filepath = TrimQuotesAndSpaces(rawFilepath);
    if (filepath.empty()) return false;

#if defined(_WIN32)
    int len = MultiByteToWideChar(CP_UTF8, 0, filepath.c_str(), -1, NULL, 0);
    std::ifstream file;
    if (len > 0) {
        std::wstring wpath(len, 0);
        MultiByteToWideChar(CP_UTF8, 0, filepath.c_str(), -1, &wpath[0], len);
        file.open(wpath.c_str());
    }
    if (!file.is_open()) {
        file.open(filepath);
    }
#else
    std::ifstream file(filepath);
#endif

    if (!file.is_open()) {
        return false;
    }

    std::string line;
    int size = 0;
    std::vector<RGBColor> table;

    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t first = line.find_first_not_of(" \t");
        if (first == std::string::npos) continue;
        if (line[first] == '#') continue;

        std::string token = line.substr(first);
        if (token.rfind("TITLE", 0) == 0) {
            size_t q1 = token.find('\"');
            size_t q2 = token.rfind('\"');
            if (q1 != std::string::npos && q2 != std::string::npos && q2 > q1) {
                m_title = token.substr(q1 + 1, q2 - q1 - 1);
            }
        } else if (token.rfind("LUT_3D_SIZE", 0) == 0) {
            const char* p = token.c_str() + 11;
            while (*p == ' ' || *p == '\t') p++;
            size = std::atoi(p);
            if (size > 1) {
                table.reserve(size * size * size);
            }
        } else if (token.rfind("DOMAIN_MIN", 0) == 0 || token.rfind("DOMAIN_MAX", 0) == 0 ||
                   token.rfind("LUT_1D_SIZE", 0) == 0 || token.rfind("LUT_3D_INPUT_RANGE", 0) == 0) {
            continue;
        } else {
            float r, g, b;
            if (FastParseFloatTriplet(token.c_str(), r, g, b)) {
                table.emplace_back(r, g, b, 1.0f);
            }
        }
    }

    if (size > 1 && static_cast<int>(table.size()) == size * size * size) {
        m_size = size;
        m_table = std::move(table);
        m_loaded = true;
        return true;
    }

    return false;
}

void Lut3D::BuildProcedural(int size, const std::function<RGBColor(float, float, float)>& generator) {
    if (size < 2) size = 33;
    m_size = size;
    m_table.clear();
    m_table.reserve(size * size * size);
    float inv = 1.0f / static_cast<float>(size - 1);
    for (int b = 0; b < size; ++b) {
        float f_b = b * inv;
        for (int g = 0; g < size; ++g) {
            float f_g = g * inv;
            for (int r = 0; r < size; ++r) {
                float f_r = r * inv;
                m_table.push_back(generator(f_r, f_g, f_b));
            }
        }
    }
    m_loaded = true;
}

RGBColor Lut3D::SampleTetrahedral(float r, float g, float b) const {
    if (!m_loaded || m_size < 2) return RGBColor(r, g, b);

    // Clamp coordinates to [0, 1]
    r = clampf(r, 0.0f, 1.0f);
    g = clampf(g, 0.0f, 1.0f);
    b = clampf(b, 0.0f, 1.0f);

    float maxIndex = static_cast<float>(m_size - 1);
    float rx = r * maxIndex;
    float gx = g * maxIndex;
    float bx = b * maxIndex;

    int r0 = std::min(static_cast<int>(rx), m_size - 2);
    int g0 = std::min(static_cast<int>(gx), m_size - 2);
    int b0 = std::min(static_cast<int>(bx), m_size - 2);

    int r1 = r0 + 1;
    int g1 = g0 + 1;
    int b1 = b0 + 1;

    float fx = rx - r0;
    float fy = gx - g0;
    float fz = bx - b0;

    // Base point C000
    const RGBColor& c000 = m_table[Index(r0, g0, b0)];
    // Opposite point C111
    const RGBColor& c111 = m_table[Index(r1, g1, b1)];

    float out_r, out_g, out_b;

    // Tetrahedral sub-division into 6 tetrahedra
    if (fx > fy) {
        if (fy > fz) {
            // fx > fy > fz
            const RGBColor& c100 = m_table[Index(r1, g0, b0)];
            const RGBColor& c110 = m_table[Index(r1, g1, b0)];
            out_r = (1.0f - fx) * c000.r + (fx - fy) * c100.r + (fy - fz) * c110.r + fz * c111.r;
            out_g = (1.0f - fx) * c000.g + (fx - fy) * c100.g + (fy - fz) * c110.g + fz * c111.g;
            out_b = (1.0f - fx) * c000.b + (fx - fy) * c100.b + (fy - fz) * c110.b + fz * c111.b;
        } else if (fx > fz) {
            // fx > fz >= fy
            const RGBColor& c100 = m_table[Index(r1, g0, b0)];
            const RGBColor& c101 = m_table[Index(r1, g0, b1)];
            out_r = (1.0f - fx) * c000.r + (fx - fz) * c100.r + (fz - fy) * c101.r + fy * c111.r;
            out_g = (1.0f - fx) * c000.g + (fx - fz) * c100.g + (fz - fy) * c101.g + fy * c111.g;
            out_b = (1.0f - fx) * c000.b + (fx - fz) * c100.b + (fz - fy) * c101.b + fy * c111.b;
        } else {
            // fz >= fx > fy
            const RGBColor& c001 = m_table[Index(r0, g0, b1)];
            const RGBColor& c101 = m_table[Index(r1, g0, b1)];
            out_r = (1.0f - fz) * c000.r + (fz - fx) * c001.r + (fx - fy) * c101.r + fy * c111.r;
            out_g = (1.0f - fz) * c000.g + (fz - fx) * c001.g + (fx - fy) * c101.g + fy * c111.g;
            out_b = (1.0f - fz) * c000.b + (fz - fx) * c001.b + (fx - fy) * c101.b + fy * c111.b;
        }
    } else {
        if (fz > fy) {
            // fz > fy >= fx
            const RGBColor& c001 = m_table[Index(r0, g0, b1)];
            const RGBColor& c011 = m_table[Index(r0, g1, b1)];
            out_r = (1.0f - fz) * c000.r + (fz - fy) * c001.r + (fy - fx) * c011.r + fx * c111.r;
            out_g = (1.0f - fz) * c000.g + (fz - fy) * c001.g + (fy - fx) * c011.g + fx * c111.g;
            out_b = (1.0f - fz) * c000.b + (fz - fy) * c001.b + (fy - fx) * c011.b + fx * c111.b;
        } else if (fz > fx) {
            // fy >= fz > fx
            const RGBColor& c010 = m_table[Index(r0, g1, b0)];
            const RGBColor& c011 = m_table[Index(r0, g1, b1)];
            out_r = (1.0f - fy) * c000.r + (fy - fz) * c010.r + (fz - fx) * c011.r + fx * c111.r;
            out_g = (1.0f - fy) * c000.g + (fy - fz) * c010.g + (fz - fx) * c011.g + fx * c111.g;
            out_b = (1.0f - fy) * c000.b + (fy - fz) * c010.b + (fz - fx) * c011.b + fx * c111.b;
        } else {
            // fy >= fx >= fz
            const RGBColor& c010 = m_table[Index(r0, g1, b0)];
            const RGBColor& c110 = m_table[Index(r1, g1, b0)];
            out_r = (1.0f - fy) * c000.r + (fy - fx) * c010.r + (fx - fz) * c110.r + fz * c111.r;
            out_g = (1.0f - fy) * c000.g + (fy - fx) * c010.g + (fx - fz) * c110.g + fz * c111.g;
            out_b = (1.0f - fy) * c000.b + (fy - fx) * c010.b + (fx - fz) * c110.b + fz * c111.b;
        }
    }

    return RGBColor(clampf(out_r), clampf(out_g), clampf(out_b));
}

RGBColor Lut3D::SampleTrilinear(float r, float g, float b) const {
    if (!m_loaded || m_size < 2) return RGBColor(r, g, b);

    r = clampf(r, 0.0f, 1.0f);
    g = clampf(g, 0.0f, 1.0f);
    b = clampf(b, 0.0f, 1.0f);

    float maxIndex = static_cast<float>(m_size - 1);
    float rx = r * maxIndex;
    float gx = g * maxIndex;
    float bx = b * maxIndex;

    int r0 = std::min(static_cast<int>(rx), m_size - 2);
    int g0 = std::min(static_cast<int>(gx), m_size - 2);
    int b0 = std::min(static_cast<int>(bx), m_size - 2);

    int r1 = r0 + 1;
    int g1 = g0 + 1;
    int b1 = b0 + 1;

    float fx = rx - r0;
    float fy = gx - g0;
    float fz = bx - b0;

    const RGBColor& c000 = m_table[Index(r0, g0, b0)];
    const RGBColor& c100 = m_table[Index(r1, g0, b0)];
    const RGBColor& c010 = m_table[Index(r0, g1, b0)];
    const RGBColor& c110 = m_table[Index(r1, g1, b0)];
    const RGBColor& c001 = m_table[Index(r0, g0, b1)];
    const RGBColor& c101 = m_table[Index(r1, g0, b1)];
    const RGBColor& c011 = m_table[Index(r0, g1, b1)];
    const RGBColor& c111 = m_table[Index(r1, g1, b1)];

    auto lerp = [](float a, float b, float t) { return a + t * (b - a); };

    float r00 = lerp(c000.r, c100.r, fx);
    float r10 = lerp(c010.r, c110.r, fx);
    float r01 = lerp(c001.r, c101.r, fx);
    float r11 = lerp(c011.r, c111.r, fx);
    float r0_ = lerp(r00, r10, fy);
    float r1_ = lerp(r01, r11, fy);
    float out_r = lerp(r0_, r1_, fz);

    float g00 = lerp(c000.g, c100.g, fx);
    float g10 = lerp(c010.g, c110.g, fx);
    float g01 = lerp(c001.g, c101.g, fx);
    float g11 = lerp(c011.g, c111.g, fx);
    float g0_ = lerp(g00, g10, fy);
    float g1_ = lerp(g01, g11, fy);
    float out_g = lerp(g0_, g1_, fz);

    float b00 = lerp(c000.b, c100.b, fx);
    float b10 = lerp(c010.b, c110.b, fx);
    float b01 = lerp(c001.b, c101.b, fx);
    float b11 = lerp(c011.b, c111.b, fx);
    float b0_ = lerp(b00, b10, fy);
    float b1_ = lerp(b01, b11, fy);
    float out_b = lerp(b0_, b1_, fz);

    return RGBColor(clampf(out_r), clampf(out_g), clampf(out_b));
}

// ---------------------------------------------------------------------
// LutManager Singleton Implementation
// ---------------------------------------------------------------------

LutManager& LutManager::Instance() {
    static LutManager s_instance;
    return s_instance;
}

LutManager::LutManager() {
    // Populate the 65 Creative Look names matching ToneLab Chroma catalog
    m_creativeNames.push_back("None");
    for (int i = 1; i <= 12; ++i) {
        m_creativeNames.push_back("Commercial " + std::to_string(i));
    }
    for (int i = 1; i <= 5; ++i) {
        m_creativeNames.push_back("Ethereal Green " + std::to_string(i));
    }
    for (int i = 1; i <= 10; ++i) {
        m_creativeNames.push_back("Cinema Warm " + std::to_string(i));
    }
    for (int i = 1; i <= 10; ++i) {
        m_creativeNames.push_back("Cinema Blue " + std::to_string(i));
    }
    for (int i = 1; i <= 13; ++i) {
        m_creativeNames.push_back("Terra Tones " + std::to_string(i));
    }
    for (int i = 1; i <= 15; ++i) {
        m_creativeNames.push_back("Signature Creative " + std::to_string(i));
    }

    // Populate the 13 Finishing profiles
    m_finishingNames.push_back("None");
    m_finishingNames.push_back("01 Hollywood Glow");
    m_finishingNames.push_back("02 Gold Mist");
    m_finishingNames.push_back("03 Deep Teal & Orange");
    m_finishingNames.push_back("04 Vintage Print Kodak 2383");
    m_finishingNames.push_back("05 Pastel Dream");
    m_finishingNames.push_back("06 Fuji Film Stock 3510");
    m_finishingNames.push_back("07 Silverscreen Mono");
    m_finishingNames.push_back("08 High Fashion Editorial");
    m_finishingNames.push_back("09 Nordic Cold Grade");
    m_finishingNames.push_back("10 Desert Sun Warmth");
    m_finishingNames.push_back("11 Moody Shadow Balance");
    m_finishingNames.push_back("12 Clean Commercial Pop");
    m_finishingNames.push_back("13 Cinematic Soft Rolloff");
}

void LutManager::Initialize(const std::string& resourcesDir) {
    std::lock_guard<std::mutex> lock(m_lutMutex);
    m_baseDir = resourcesDir;
}

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#include <windows.h>
static std::string GetBundleResourcesPath() {
    char path[MAX_PATH] = {0};
    HMODULE hm = NULL;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | 
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCSTR)&GetBundleResourcesPath, &hm)) {
        GetModuleFileNameA(hm, path, sizeof(path));
        std::string p(path);
        size_t lastSlash = p.find_last_of("\\/");
        if (lastSlash != std::string::npos) {
            std::string dir = p.substr(0, lastSlash);
            size_t secondSlash = dir.find_last_of("\\/");
            if (secondSlash != std::string::npos) {
                std::string contents = dir.substr(0, secondSlash);
                return contents + "/Resources/LUTs";
            }
        }
    }
    return "";
}
#elif defined(__APPLE__) || defined(__linux__)
#include <dlfcn.h>
static std::string GetBundleResourcesPath() {
    Dl_info info;
    if (dladdr((const void*)&GetBundleResourcesPath, &info) && info.dli_fname) {
        std::string p(info.dli_fname);
        size_t lastSlash = p.find_last_of('/');
        if (lastSlash != std::string::npos) {
            std::string dir = p.substr(0, lastSlash);
            size_t secondSlash = dir.find_last_of('/');
            if (secondSlash != std::string::npos) {
                std::string contents = dir.substr(0, secondSlash);
                return contents + "/Resources/LUTs";
            }
        }
    }
    return "";
}
#endif

std::string LutManager::FindLutPath(const std::string& relPath) const {
    if (relPath.empty()) return "";

    std::vector<std::string> searchBases;
    if (!m_baseDir.empty()) {
        searchBases.push_back(m_baseDir);
    }

#if defined(_WIN32) || defined(__APPLE__) || defined(__linux__)
    std::string bundleRes = GetBundleResourcesPath();
    if (!bundleRes.empty()) {
        searchBases.push_back(bundleRes);
        size_t last = bundleRes.find_last_of("/\\");
        if (last != std::string::npos) {
            searchBases.push_back(bundleRes.substr(0, last));
        }
    }
#endif

    searchBases.push_back("./Resources/LUTs");
    searchBases.push_back("../Resources/LUTs");
    searchBases.push_back("../../Resources/LUTs");
    searchBases.push_back("./assets/LUTs");
    searchBases.push_back("../assets/LUTs");
    searchBases.push_back("../../assets/LUTs");
    searchBases.push_back("./dist/DaVinci_Resolve_Pack/LUT/ChromaPro");
    searchBases.push_back("../dist/DaVinci_Resolve_Pack/LUT/ChromaPro");
    searchBases.push_back("../../dist/DaVinci_Resolve_Pack/LUT/ChromaPro");

#if defined(__APPLE__)
    const char *home = getenv("HOME");
    if (home) {
        searchBases.push_back(std::string(home) + "/Library/Application Support/Blackmagic Design/DaVinci Resolve/LUT/ChromaPro");
        searchBases.push_back(std::string(home) + "/Library/Application Support/Blackmagic Design/DaVinci Resolve/LUT");
        searchBases.push_back(std::string(home) + "/Library/OFX/Plugins/ChromaPro.ofx.bundle/Contents/Resources/LUTs");
    }
    searchBases.push_back("/Library/Application Support/Blackmagic Design/DaVinci Resolve/LUT/ChromaPro");
    searchBases.push_back("/Library/Application Support/Blackmagic Design/DaVinci Resolve/LUT");
    searchBases.push_back("/Library/OFX/Plugins/ChromaPro.ofx.bundle/Contents/Resources/LUTs");
#elif defined(_WIN32)
    const char *appdata = getenv("APPDATA");
    if (appdata) {
        searchBases.push_back(std::string(appdata) + "/Blackmagic Design/DaVinci Resolve/Support/LUT/ChromaPro");
        searchBases.push_back(std::string(appdata) + "/Blackmagic Design/DaVinci Resolve/Support/LUT");
    }
    searchBases.push_back("C:/ProgramData/Blackmagic Design/DaVinci Resolve/Support/LUT/ChromaPro");
    searchBases.push_back("C:/ProgramData/Blackmagic Design/DaVinci Resolve/Support/LUT");
    searchBases.push_back("C:/Program Files/Blackmagic Design/DaVinci Resolve/LUT/ChromaPro");
    searchBases.push_back("C:/Program Files/Blackmagic Design/DaVinci Resolve/LUT");
    searchBases.push_back("C:/Program Files/Common Files/OFX/Plugins/ChromaPro.ofx.bundle/Contents/Resources/LUTs");
    searchBases.push_back("C:/Program Files/Common Files/OFX/Plugins/ChromaPro.ofx.bundle/Contents/Resources");
#else
    const char *home = getenv("HOME");
    if (home) {
        searchBases.push_back(std::string(home) + "/.local/share/DaVinciResolve/LUT/ChromaPro");
        searchBases.push_back(std::string(home) + "/.local/share/DaVinciResolve/LUT");
    }
    searchBases.push_back("/opt/resolve/OFX/Plugins/ChromaPro.ofx.bundle/Contents/Resources/LUTs");
#endif

    std::error_code ec;
    for (const auto& base : searchBases) {
        if (base.empty()) continue;

        // 1. Base + "/" + relPath
        std::string cand1 = base + "/" + relPath;
        if (std::filesystem::exists(cand1, ec) && !std::filesystem::is_directory(cand1, ec)) {
            return cand1;
        }

        // 2. Base + "/ChromaPro/" + relPath
        std::string cand2 = base + "/ChromaPro/" + relPath;
        if (std::filesystem::exists(cand2, ec) && !std::filesystem::is_directory(cand2, ec)) {
            return cand2;
        }

        // 3. Category prefix strip
        if (relPath.rfind("Creative/", 0) == 0) {
            std::string sub = relPath.substr(9);
            std::string a1 = base + "/" + sub;
            if (std::filesystem::exists(a1, ec) && !std::filesystem::is_directory(a1, ec)) return a1;
            std::string a2 = base + "/ChromaPro/" + sub;
            if (std::filesystem::exists(a2, ec) && !std::filesystem::is_directory(a2, ec)) return a2;
        } else if (relPath.rfind("Finishing/", 0) == 0) {
            std::string sub = relPath.substr(10);
            std::string a1 = base + "/" + sub;
            if (std::filesystem::exists(a1, ec) && !std::filesystem::is_directory(a1, ec)) return a1;
            std::string a2 = base + "/ChromaPro/" + sub;
            if (std::filesystem::exists(a2, ec) && !std::filesystem::is_directory(a2, ec)) return a2;
        } else if (relPath.rfind("Conversion/", 0) == 0) {
            std::string sub = relPath.substr(11);
            std::string a1 = base + "/" + sub;
            if (std::filesystem::exists(a1, ec) && !std::filesystem::is_directory(a1, ec)) return a1;
            std::string a2 = base + "/ChromaPro/" + sub;
            if (std::filesystem::exists(a2, ec) && !std::filesystem::is_directory(a2, ec)) return a2;
        }
    }
    return "";
}

std::shared_ptr<Lut3D> LutManager::GetConversionLut(int convIndex, int outGamma) {
    if (convIndex <= 0) return nullptr;
    int cacheKey = (convIndex << 4) | (outGamma & 0xF);

    std::lock_guard<std::mutex> lock(m_lutMutex);
    auto it = m_conversionCache.find(cacheKey);
    if (it != m_conversionCache.end()) {
        return it->second;
    }

    const char* convFiles[] = {
        "",
        "Conversion/Apple_iPhone_Log_to_Rec709.cube",
        "Conversion/Sony_SLog3_SGamut3Cine_to_Rec709.cube",
        "Conversion/Sony_SLog2_to_Rec709.cube",
        "Conversion/Canon_CLog_to_Rec709.cube",
        "Conversion/Canon_CLog2_CinemaGamut_to_Rec709.cube",
        "Conversion/Canon_CLog3_CinemaGamut_to_Rec709.cube",
        "Conversion/Panasonic_VLog_VGamut_to_Rec709.cube",
        "Conversion/BMD_Film_Gen5_to_Rec709.cube",
        "Conversion/BMD_Film_Gen4_to_Rec709.cube",
        "Conversion/Fujifilm_FLog_to_Rec709.cube",
        "Conversion/Fujifilm_FLog2_to_Rec709.cube",
        "Conversion/DJI_DLog_to_Rec709.cube",
        "Conversion/DJI_DLog_M_to_Rec709.cube",
        "Conversion/ARRI_LogC3_to_Rec709.cube",
        "Conversion/ARRI_LogC4_to_Rec709.cube",
        "Conversion/RED_Log3G10_RWG_to_Rec709.cube",
        "Conversion/Nikon_NLog_to_Rec709.cube"
    };

    if (convIndex >= 1 && convIndex <= 17) {
        std::string fullPath = FindLutPath(convFiles[convIndex]);
        if (!fullPath.empty()) {
            auto lut = std::make_shared<Lut3D>();
            if (lut->LoadFromCubeFile(fullPath)) {
                m_conversionCache[cacheKey] = lut;
                return lut;
            }
        }
    }

    // Procedural Fallback 33x33x33 3D LUT (Fast 60+ FPS preview)
    auto procConvLut = std::make_shared<Lut3D>();
    procConvLut->BuildProcedural(33, [convIndex, outGamma](float r, float g, float b) {
        RGBColor in(r, g, b);
        return ConvertCameraLogToRec709(in, convIndex, outGamma);
    });
    m_conversionCache[cacheKey] = procConvLut;
    return procConvLut;
}

std::shared_ptr<Lut3D> LutManager::GetCreativeLut(int lutIndex) {
    if (lutIndex <= 0) return nullptr;

    std::lock_guard<std::mutex> lock(m_lutMutex);
    auto it = m_creativeCache.find(lutIndex);
    if (it != m_creativeCache.end()) {
        return it->second;
    }

    std::string relPath;
    char buf[128];
    if (lutIndex >= 1 && lutIndex <= 12) {
        snprintf(buf, sizeof(buf), "Creative/Commercial/Commercial_%02d.cube", lutIndex);
        relPath = buf;
    } else if (lutIndex >= 13 && lutIndex <= 17) {
        snprintf(buf, sizeof(buf), "Creative/Ethereal_Green/Ethereal_Green_%02d.cube", lutIndex - 12);
        relPath = buf;
    } else if (lutIndex >= 18 && lutIndex <= 27) {
        snprintf(buf, sizeof(buf), "Creative/Cinema_Warm/Cinema_Warm_%02d.cube", lutIndex - 17);
        relPath = buf;
    } else if (lutIndex >= 28 && lutIndex <= 37) {
        snprintf(buf, sizeof(buf), "Creative/Cinema_Blue/Cinema_Blue_%02d.cube", lutIndex - 27);
        relPath = buf;
    } else if (lutIndex >= 38 && lutIndex <= 50) {
        snprintf(buf, sizeof(buf), "Creative/Terra_Tones/Terra_Tones_%02d.cube", lutIndex - 37);
        relPath = buf;
    } else if (lutIndex >= 51 && lutIndex <= 65) {
        snprintf(buf, sizeof(buf), "Creative/Signature/Signature_Creative_%02d.cube", lutIndex - 50);
        relPath = buf;
    }

    std::string fullPath = FindLutPath(relPath);
    if (!fullPath.empty()) {
        auto lut = std::make_shared<Lut3D>();
        if (lut->LoadFromCubeFile(fullPath)) {
            m_creativeCache[lutIndex] = lut;
            return lut;
        }
    }

    // Procedural Fallback 33x33x33 3D LUT (Fast 60+ FPS preview)
    auto procLut = std::make_shared<Lut3D>();
    procLut->BuildProcedural(33, [this, lutIndex](float r, float g, float b) {
        return this->ProceduralCreativeGrade(RGBColor(r, g, b), lutIndex);
    });
    m_creativeCache[lutIndex] = procLut;
    return procLut;
}

std::shared_ptr<Lut3D> LutManager::GetCreativeLut(int packIndex, int lutIndex) {
    return GetCreativeLut(lutIndex);
}

std::shared_ptr<Lut3D> LutManager::GetFinishingLut(int profileIndex) {
    if (profileIndex <= 0) return nullptr;

    std::lock_guard<std::mutex> lock(m_lutMutex);
    auto it = m_finishingCache.find(profileIndex);
    if (it != m_finishingCache.end()) {
        return it->second;
    }

    const char* finFiles[] = {
        "",
        "Finishing/01_Hollywood_Glow.cube",
        "Finishing/02_Gold_Mist.cube",
        "Finishing/03_Deep_Teal_Orange.cube",
        "Finishing/04_Vintage_Print_Kodak2383.cube",
        "Finishing/05_Pastel_Dream.cube",
        "Finishing/06_Fuji_Film_Stock_3510.cube",
        "Finishing/07_Silverscreen_Mono.cube",
        "Finishing/08_High_Fashion_Editorial.cube",
        "Finishing/09_Nordic_Cold_Grade.cube",
        "Finishing/10_Desert_Sun_Warmth.cube",
        "Finishing/11_Moody_Shadow_Balance.cube",
        "Finishing/12_Clean_Commercial_Pop.cube",
        "Finishing/13_Cinematic_Soft_Rolloff.cube"
    };

    if (profileIndex >= 1 && profileIndex <= 13) {
        std::string fullPath = FindLutPath(finFiles[profileIndex]);
        if (!fullPath.empty()) {
            auto lut = std::make_shared<Lut3D>();
            if (lut->LoadFromCubeFile(fullPath)) {
                m_finishingCache[profileIndex] = lut;
                return lut;
            }
        }
    }

    // Procedural Fallback 33x33x33 3D LUT (Fast 60+ FPS preview)
    auto procFinLut = std::make_shared<Lut3D>();
    procFinLut->BuildProcedural(33, [this, profileIndex](float r, float g, float b) {
        return this->ProceduralFinishingGrade(RGBColor(r, g, b), profileIndex);
    });
    m_finishingCache[profileIndex] = procFinLut;
    return procFinLut;
}

RGBColor LutManager::ProceduralCreativeGrade(const RGBColor& in, int lutIndex) const {
    if (lutIndex <= 0) return in;

    float r = in.r;
    float g = in.g;
    float b = in.b;
    float luma = 0.2126f * r + 0.7152f * g + 0.0722f * b;

    // Commercial 1..12
    if (lutIndex >= 1 && lutIndex <= 12) {
        float variant = static_cast<float>(lutIndex - 1) / 11.0f;
        float c = 1.08f + variant * 0.12f;
        auto sc = [](float x, float cont) {
            return (x <= 0.5f) ? (0.5f * std::pow(2.0f * x, cont)) : (1.0f - 0.5f * std::pow(2.0f * (1.0f - x), cont));
        };
        r = sc(clampf(r), c);
        g = sc(clampf(g), c);
        b = sc(clampf(b), c);
        r += 0.02f * std::pow(luma, 1.2f);
        b += 0.015f * std::pow(1.0f - luma, 2.0f);
    }
    // Ethereal Green 1..5
    else if (lutIndex >= 13 && lutIndex <= 17) {
        float variant = static_cast<float>(lutIndex - 13) / 4.0f;
        float greenLift = (0.025f + variant * 0.025f) * std::pow(luma, 1.3f);
        g += greenLift;
        r += 0.015f * std::pow(1.0f - luma, 1.8f);
        b -= 0.02f * std::pow(luma, 1.5f);
    }
    // Cinema Warm 1..10
    else if (lutIndex >= 18 && lutIndex <= 27) {
        float variant = static_cast<float>(lutIndex - 18) / 9.0f;
        float warm = 0.035f + variant * 0.045f;
        r += warm * std::sqrt(std::max(0.0f, luma));
        g += warm * 0.45f * std::sqrt(std::max(0.0f, luma));
        b -= warm * 0.85f * std::sqrt(std::max(0.0f, luma));
    }
    // Cinema Blue 1..10
    else if (lutIndex >= 28 && lutIndex <= 37) {
        float variant = static_cast<float>(lutIndex - 28) / 9.0f;
        float cool = 0.04f + variant * 0.04f;
        b += cool * std::pow(1.0f - luma, 1.4f);
        r -= cool * 0.5f * std::pow(1.0f - luma, 1.4f);
        g += cool * 0.15f * std::pow(luma, 1.8f);
    }
    // Terra Tones 1..13
    else if (lutIndex >= 38 && lutIndex <= 50) {
        float variant = static_cast<float>(lutIndex - 38) / 12.0f;
        float terra = 0.03f + variant * 0.04f;
        r += terra * (0.8f - luma * 0.3f);
        g += terra * 0.25f * (0.8f - luma * 0.3f);
        b -= terra * 0.6f * (0.8f - luma * 0.3f);
    }
    // Signature Creative 1..15
    else if (lutIndex >= 51 && lutIndex <= 65) {
        float variant = static_cast<float>(lutIndex - 51) / 14.0f;
        float c = 1.14f + variant * 0.08f;
        auto sc = [](float x, float cont) {
            return (x <= 0.45f) ? (0.45f * std::pow(x / 0.45f, cont)) : (1.0f - 0.55f * std::pow((1.0f - x) / 0.55f, cont));
        };
        r = sc(clampf(r), c);
        g = sc(clampf(g), c);
        b = sc(clampf(b), c);
        r += 0.03f * std::pow(luma, 1.6f);
        b += 0.035f * std::pow(1.0f - luma, 2.0f);
    }

    return RGBColor(clampf(r), clampf(g), clampf(b), in.a);
}

RGBColor LutManager::ProceduralFinishingGrade(const RGBColor& in, int profileIndex) const {
    if (profileIndex <= 0) return in;

    float r = in.r;
    float g = in.g;
    float b = in.b;
    float luma = 0.2126f * r + 0.7152f * g + 0.0722f * b;

    switch (profileIndex) {
        case 1: // Hollywood Glow
            r += 0.04f * std::pow(luma, 1.8f);
            g += 0.02f * std::pow(luma, 1.8f);
            break;
        case 2: // Gold Mist
            r += 0.045f * std::pow(luma, 1.5f);
            g += 0.030f * std::pow(luma, 1.5f);
            b -= 0.020f * std::pow(luma, 1.5f);
            break;
        case 3: // Deep Teal & Orange
            r += 0.04f * std::pow(luma, 1.6f) - 0.03f * std::pow(1.0f - luma, 1.6f);
            b += 0.05f * std::pow(1.0f - luma, 1.6f) - 0.04f * std::pow(luma, 1.6f);
            break;
        case 4: // Vintage Print Kodak 2383
            r = std::pow(clampf(r), 1.08f) + 0.02f * std::pow(luma, 1.8f);
            g = std::pow(clampf(g), 1.06f);
            b = std::pow(clampf(b), 1.04f) + 0.03f * std::pow(1.0f - luma, 2.0f);
            break;
        case 5: // Pastel Dream
            r = 0.06f + 0.90f * r;
            g = 0.06f + 0.90f * g;
            b = 0.07f + 0.88f * b;
            break;
        case 6: // Fuji Film Stock 3510
            g += 0.02f * std::pow(luma, 1.4f);
            b += 0.03f * std::pow(1.0f - luma, 1.8f);
            break;
        case 7: // Silverscreen Mono
            r = g = b = luma;
            r = std::pow(clampf(r), 1.15f);
            g = std::pow(clampf(g), 1.15f);
            b = std::pow(clampf(b), 1.15f);
            break;
        case 8: // High Fashion Editorial
            r += 0.03f * (r - luma);
            g += 0.03f * (g - luma);
            b += 0.03f * (b - luma);
            break;
        case 9: // Nordic Cold Grade
            b += 0.04f * std::pow(1.0f - luma, 1.5f);
            r -= 0.02f * std::pow(1.0f - luma, 1.5f);
            break;
        case 10: // Desert Sun Warmth
            r += 0.05f * std::pow(luma, 1.4f);
            g += 0.025f * std::pow(luma, 1.4f);
            break;
        case 11: // Moody Shadow Balance
            r = std::pow(clampf(r), 1.12f);
            g = std::pow(clampf(g), 1.12f);
            b = std::pow(clampf(b), 1.12f);
            break;
        case 12: // Clean Commercial Pop
            r = luma + 1.15f * (r - luma);
            g = luma + 1.15f * (g - luma);
            b = luma + 1.15f * (b - luma);
            break;
        case 13: // Cinematic Soft Rolloff
            r = r / (1.0f + r * 0.15f);
            g = g / (1.0f + g * 0.15f);
            b = b / (1.0f + b * 0.15f);
            break;
        default:
            break;
    }

    return RGBColor(clampf(r), clampf(g), clampf(b), in.a);
}

std::shared_ptr<Lut3D> LutManager::LoadCustomLut(const std::string& rawFilepath) {
    std::string filepath = TrimQuotesAndSpaces(rawFilepath);
    if (filepath.empty()) return nullptr;

    std::lock_guard<std::mutex> lock(m_lutMutex);
    if (filepath == m_customLutPath && m_customLut != nullptr) {
        return m_customLut;
    }
    auto lut = std::make_shared<Lut3D>();
    if (lut->LoadFromCubeFile(filepath)) {
        m_customLut = lut;
        m_customLutPath = filepath;
        return m_customLut;
    }
    // Try finding via FindLutPath if relative path or filename
    std::string found = FindLutPath(filepath);
    if (!found.empty() && lut->LoadFromCubeFile(found)) {
        m_customLut = lut;
        m_customLutPath = found;
        return m_customLut;
    }
    return nullptr;
}

std::string LutManager::GetNextCustomLutPath(const std::string& rawCurrentPath, int direction) {
    std::string currentPath = TrimQuotesAndSpaces(rawCurrentPath);
    std::error_code ec;
    std::filesystem::path dir;

    if (!currentPath.empty() && std::filesystem::exists(currentPath, ec)) {
        std::filesystem::path p(currentPath);
        if (std::filesystem::is_directory(p, ec)) {
            dir = p;
        } else {
            dir = p.parent_path();
        }
    }

    if (dir.empty()) {
        std::string sample = FindLutPath("Creative/Commercial/Commercial_01.cube");
        if (!sample.empty()) {
            dir = std::filesystem::path(sample).parent_path();
        }
    }

    if (dir.empty() || !std::filesystem::exists(dir, ec)) {
        return currentPath;
    }

    std::vector<std::string> cubeFiles;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (entry.is_regular_file(ec)) {
            std::string ext = entry.path().extension().string();
            std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (ext == ".cube") {
                cubeFiles.push_back(entry.path().string());
            }
        }
    }

    if (cubeFiles.empty()) return currentPath;

    std::sort(cubeFiles.begin(), cubeFiles.end());

    int curIdx = -1;
    for (size_t i = 0; i < cubeFiles.size(); ++i) {
        if (cubeFiles[i] == currentPath) {
            curIdx = static_cast<int>(i);
            break;
        }
    }

    if (curIdx < 0) {
        return cubeFiles[0];
    }

    int n = static_cast<int>(cubeFiles.size());
    int nextIdx = (curIdx + direction + n) % n;
    return cubeFiles[nextIdx];
}

} // namespace Chroma
