#include "LutEngine.h"
#include <fstream>
#include <sstream>
#include <cmath>
#include <filesystem>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstdio>
#include <chrono>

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

namespace fs = std::filesystem;

namespace Chroma {

// ---------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------
std::string TrimQuotesAndSpaces(const std::string& s) {
    auto isJunk = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\"' || c == '\''; };
    size_t start = 0;
    while (start < s.size() && isJunk(s[start])) start++;
    size_t end = s.size();
    while (end > start && isJunk(s[end - 1])) end--;
    return s.substr(start, end - start);
}

static bool ParseFloats(const char* p, float* out, int count) {
    for (int i = 0; i < count; ++i) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p || *p == '#') return false;
        char* endPtr = nullptr;
        out[i] = std::strtof(p, &endPtr);
        if (endPtr == p) return false;
        p = endPtr;
    }
    return true;
}

static std::ifstream OpenUtf8(const std::string& filepath) {
#if defined(_WIN32)
    int len = MultiByteToWideChar(CP_UTF8, 0, filepath.c_str(), -1, NULL, 0);
    if (len > 0) {
        std::wstring wpath(len, 0);
        MultiByteToWideChar(CP_UTF8, 0, filepath.c_str(), -1, &wpath[0], len);
        std::ifstream f(wpath.c_str(), std::ios::in | std::ios::binary);
        if (f.is_open()) return f;
    }
#endif
    return std::ifstream(filepath, std::ios::in | std::ios::binary);
}

// ---------------------------------------------------------------------
// Lut3D
// ---------------------------------------------------------------------
Lut3D::Lut3D() : m_size(0), m_loaded(false), m_is3D(true) {
    for (int i = 0; i < 3; ++i) { m_domainMin[i] = 0.0f; m_domainMax[i] = 1.0f; }
}

bool Lut3D::LoadFromCubeFile(const std::string& rawFilepath, std::string* error) {
    std::string filepath = TrimQuotesAndSpaces(rawFilepath);
    if (filepath.empty()) { if (error) *error = "empty path"; return false; }

    std::ifstream file = OpenUtf8(filepath);
    if (!file.is_open()) { if (error) *error = "cannot open file"; return false; }

    std::string line;
    int size3D = 0, size1D = 0;
    std::vector<RGBColor> table;
    float dmin[3] = {0.0f, 0.0f, 0.0f}, dmax[3] = {1.0f, 1.0f, 1.0f};
    std::string title;

    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t first = line.find_first_not_of(" \t");
        if (first == std::string::npos) continue;
        if (line[first] == '#') continue;
        std::string token = line.substr(first);

        if (token.rfind("TITLE", 0) == 0) {
            size_t q1 = token.find('\"'), q2 = token.rfind('\"');
            if (q1 != std::string::npos && q2 != std::string::npos && q2 > q1) title = token.substr(q1 + 1, q2 - q1 - 1);
        } else if (token.rfind("LUT_3D_SIZE", 0) == 0) {
            size3D = std::atoi(token.c_str() + 11);
            if (size3D > 1) table.reserve((size_t)size3D * size3D * size3D);
        } else if (token.rfind("LUT_1D_SIZE", 0) == 0) {
            size1D = std::atoi(token.c_str() + 11);
            if (size1D > 1) table.reserve((size_t)size1D);
        } else if (token.rfind("DOMAIN_MIN", 0) == 0) {
            ParseFloats(token.c_str() + 10, dmin, 3);
        } else if (token.rfind("DOMAIN_MAX", 0) == 0) {
            ParseFloats(token.c_str() + 10, dmax, 3);
        } else if (token.rfind("LUT_3D_INPUT_RANGE", 0) == 0 || token.rfind("LUT_1D_INPUT_RANGE", 0) == 0) {
            float rng[2];
            if (ParseFloats(token.c_str() + 18, rng, 2)) {
                for (int i = 0; i < 3; ++i) { dmin[i] = rng[0]; dmax[i] = rng[1]; }
            }
        } else if (std::isdigit((unsigned char)token[0]) || token[0] == '-' || token[0] == '+' || token[0] == '.') {
            float v[3];
            if (ParseFloats(token.c_str(), v, 3)) table.emplace_back(v[0], v[1], v[2], 1.0f);
        }
    }

    for (int i = 0; i < 3; ++i) {
        if (dmax[i] - dmin[i] < 1e-6f) { dmin[i] = 0.0f; dmax[i] = 1.0f; }
    }

    if (size3D > 1 && table.size() == (size_t)size3D * size3D * size3D) {
        m_size = size3D; m_is3D = true;
    } else if (size3D <= 1 && size1D > 1 && table.size() == (size_t)size1D) {
        m_size = size1D; m_is3D = false;
    } else {
        if (error) *error = "unsupported or truncated .cube (needs LUT_3D_SIZE or LUT_1D_SIZE with matching data)";
        return false;
    }
    m_table = std::move(table);
    m_title = title;
    for (int i = 0; i < 3; ++i) { m_domainMin[i] = dmin[i]; m_domainMax[i] = dmax[i]; }
    m_loaded = true;
    return true;
}

bool Lut3D::SaveToCubeFile(const std::string& filepath, const std::string& title) const {
    if (!m_loaded || !m_is3D) return false;
    std::error_code ec;
    fs::create_directories(fs::path(filepath).parent_path(), ec);
    FILE* f = std::fopen(filepath.c_str(), "wb");
    if (!f) return false;
    std::fprintf(f, "# Chroma Pro 3D LUT\n");
    std::fprintf(f, "TITLE \"%s\"\n", title.c_str());
    std::fprintf(f, "LUT_3D_SIZE %d\n", m_size);
    std::fprintf(f, "DOMAIN_MIN 0.0 0.0 0.0\n");
    std::fprintf(f, "DOMAIN_MAX 1.0 1.0 1.0\n\n");
    for (const RGBColor& c : m_table) {
        std::fprintf(f, "%.6f %.6f %.6f\n", c.r, c.g, c.b);
    }
    std::fclose(f);
    return true;
}

void Lut3D::BuildProcedural(int size, const Generator& generator, const Parallel* parallel) {
    if (size < 2) size = 33;
    m_size = size;
    m_is3D = true;
    for (int i = 0; i < 3; ++i) { m_domainMin[i] = 0.0f; m_domainMax[i] = 1.0f; }
    m_table.assign((size_t)size * size * size, RGBColor());
    const float inv = 1.0f / static_cast<float>(size - 1);

    auto buildSlices = [&](int task, int taskCount) {
        int per = (size + taskCount - 1) / taskCount;
        int b0 = task * per;
        int b1 = std::min(size, b0 + per);
        for (int b = b0; b < b1; ++b) {
            float f_b = b * inv;
            for (int g = 0; g < size; ++g) {
                float f_g = g * inv;
                RGBColor* row = &m_table[Index(0, g, b)];
                for (int r = 0; r < size; ++r) {
                    row[r] = generator(r * inv, f_g, f_b);
                }
            }
        }
    };

    if (parallel && *parallel) {
        (*parallel)(buildSlices);
    } else {
        buildSlices(0, 1);
    }
    m_loaded = true;
}

void Lut3D::Adopt(int size, std::vector<RGBColor>&& table) {
    m_size = size;
    m_is3D = true;
    for (int i = 0; i < 3; ++i) { m_domainMin[i] = 0.0f; m_domainMax[i] = 1.0f; }
    m_table = std::move(table);
    m_loaded = m_size >= 2 && m_table.size() == (size_t)m_size * m_size * m_size;
}

RGBColor Lut3D::Sample1D(float r, float g, float b) const {
    Normalize(r, g, b);
    float maxIndex = static_cast<float>(m_size - 1);
    auto lookup = [&](float v, int ch) -> float {
        float x = v * maxIndex;
        int i0 = std::min(static_cast<int>(x), m_size - 2);
        float t = x - i0;
        const RGBColor& a = m_table[i0];
        const RGBColor& c = m_table[i0 + 1];
        float va = (ch == 0) ? a.r : (ch == 1) ? a.g : a.b;
        float vc = (ch == 0) ? c.r : (ch == 1) ? c.g : c.b;
        return va + t * (vc - va);
    };
    return RGBColor(lookup(r, 0), lookup(g, 1), lookup(b, 2));
}

RGBColor Lut3D::Sample(float r, float g, float b) const {
    if (!m_loaded || m_size < 2) return RGBColor(r, g, b);
    return m_is3D ? SampleTetrahedral(r, g, b) : Sample1D(r, g, b);
}

RGBColor Lut3D::SampleTetrahedral(float r, float g, float b) const {
    if (!m_loaded || m_size < 2) return RGBColor(r, g, b);
    if (!m_is3D) return Sample1D(r, g, b);
    Normalize(r, g, b);

    float maxIndex = static_cast<float>(m_size - 1);
    float rx = r * maxIndex, gx = g * maxIndex, bx = b * maxIndex;

    int r0 = std::min(static_cast<int>(rx), m_size - 2);
    int g0 = std::min(static_cast<int>(gx), m_size - 2);
    int b0 = std::min(static_cast<int>(bx), m_size - 2);
    int r1 = r0 + 1, g1 = g0 + 1, b1 = b0 + 1;

    float fx = rx - r0, fy = gx - g0, fz = bx - b0;

    const RGBColor& c000 = m_table[Index(r0, g0, b0)];
    const RGBColor& c111 = m_table[Index(r1, g1, b1)];
    float out_r, out_g, out_b;

    if (fx > fy) {
        if (fy > fz) {
            const RGBColor& c100 = m_table[Index(r1, g0, b0)];
            const RGBColor& c110 = m_table[Index(r1, g1, b0)];
            out_r = (1.0f - fx) * c000.r + (fx - fy) * c100.r + (fy - fz) * c110.r + fz * c111.r;
            out_g = (1.0f - fx) * c000.g + (fx - fy) * c100.g + (fy - fz) * c110.g + fz * c111.g;
            out_b = (1.0f - fx) * c000.b + (fx - fy) * c100.b + (fy - fz) * c110.b + fz * c111.b;
        } else if (fx > fz) {
            const RGBColor& c100 = m_table[Index(r1, g0, b0)];
            const RGBColor& c101 = m_table[Index(r1, g0, b1)];
            out_r = (1.0f - fx) * c000.r + (fx - fz) * c100.r + (fz - fy) * c101.r + fy * c111.r;
            out_g = (1.0f - fx) * c000.g + (fx - fz) * c100.g + (fz - fy) * c101.g + fy * c111.g;
            out_b = (1.0f - fx) * c000.b + (fx - fz) * c100.b + (fz - fy) * c101.b + fy * c111.b;
        } else {
            const RGBColor& c001 = m_table[Index(r0, g0, b1)];
            const RGBColor& c101 = m_table[Index(r1, g0, b1)];
            out_r = (1.0f - fz) * c000.r + (fz - fx) * c001.r + (fx - fy) * c101.r + fy * c111.r;
            out_g = (1.0f - fz) * c000.g + (fz - fx) * c001.g + (fx - fy) * c101.g + fy * c111.g;
            out_b = (1.0f - fz) * c000.b + (fz - fx) * c001.b + (fx - fy) * c101.b + fy * c111.b;
        }
    } else {
        if (fz > fy) {
            const RGBColor& c001 = m_table[Index(r0, g0, b1)];
            const RGBColor& c011 = m_table[Index(r0, g1, b1)];
            out_r = (1.0f - fz) * c000.r + (fz - fy) * c001.r + (fy - fx) * c011.r + fx * c111.r;
            out_g = (1.0f - fz) * c000.g + (fz - fy) * c001.g + (fy - fx) * c011.g + fx * c111.g;
            out_b = (1.0f - fz) * c000.b + (fz - fy) * c001.b + (fy - fx) * c011.b + fx * c111.b;
        } else if (fz > fx) {
            const RGBColor& c010 = m_table[Index(r0, g1, b0)];
            const RGBColor& c011 = m_table[Index(r0, g1, b1)];
            out_r = (1.0f - fy) * c000.r + (fy - fz) * c010.r + (fz - fx) * c011.r + fx * c111.r;
            out_g = (1.0f - fy) * c000.g + (fy - fz) * c010.g + (fz - fx) * c011.g + fx * c111.g;
            out_b = (1.0f - fy) * c000.b + (fy - fz) * c010.b + (fz - fx) * c011.b + fx * c111.b;
        } else {
            const RGBColor& c010 = m_table[Index(r0, g1, b0)];
            const RGBColor& c110 = m_table[Index(r1, g1, b0)];
            out_r = (1.0f - fy) * c000.r + (fy - fx) * c010.r + (fx - fz) * c110.r + fz * c111.r;
            out_g = (1.0f - fy) * c000.g + (fy - fx) * c010.g + (fx - fz) * c110.g + fz * c111.g;
            out_b = (1.0f - fy) * c000.b + (fy - fx) * c010.b + (fx - fz) * c110.b + fz * c111.b;
        }
    }
    return RGBColor(out_r, out_g, out_b);
}

RGBColor Lut3D::SampleTrilinear(float r, float g, float b) const {
    if (!m_loaded || m_size < 2) return RGBColor(r, g, b);
    if (!m_is3D) return Sample1D(r, g, b);
    Normalize(r, g, b);

    float maxIndex = static_cast<float>(m_size - 1);
    float rx = r * maxIndex, gx = g * maxIndex, bx = b * maxIndex;
    int r0 = std::min(static_cast<int>(rx), m_size - 2);
    int g0 = std::min(static_cast<int>(gx), m_size - 2);
    int b0 = std::min(static_cast<int>(bx), m_size - 2);
    int r1 = r0 + 1, g1 = g0 + 1, b1 = b0 + 1;
    float fx = rx - r0, fy = gx - g0, fz = bx - b0;

    auto lerp3 = [](const RGBColor& a, const RGBColor& b, float t) {
        return RGBColor(a.r + t * (b.r - a.r), a.g + t * (b.g - a.g), a.b + t * (b.b - a.b));
    };
    RGBColor c00 = lerp3(m_table[Index(r0, g0, b0)], m_table[Index(r1, g0, b0)], fx);
    RGBColor c10 = lerp3(m_table[Index(r0, g1, b0)], m_table[Index(r1, g1, b0)], fx);
    RGBColor c01 = lerp3(m_table[Index(r0, g0, b1)], m_table[Index(r1, g0, b1)], fx);
    RGBColor c11 = lerp3(m_table[Index(r0, g1, b1)], m_table[Index(r1, g1, b1)], fx);
    RGBColor c0 = lerp3(c00, c10, fy);
    RGBColor c1 = lerp3(c01, c11, fy);
    return lerp3(c0, c1, fz);
}

// ---------------------------------------------------------------------
// Bundle location
// ---------------------------------------------------------------------
std::string GetBundleResourcesPath() {
    std::string modulePath;
#if defined(_WIN32)
    char path[MAX_PATH] = {0};
    HMODULE hm = NULL;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCSTR)&GetBundleResourcesPath, &hm)) {
        GetModuleFileNameA(hm, path, sizeof(path));
        modulePath = path;
    }
#else
    Dl_info info;
    if (dladdr((const void*)&GetBundleResourcesPath, &info) && info.dli_fname) {
        modulePath = info.dli_fname;
    }
#endif
    if (modulePath.empty()) return "";
    // <bundle>/Contents/<Arch>/ChromaPro.ofx -> <bundle>/Contents/Resources/LUTs
    fs::path p(modulePath);
    fs::path contents = p.parent_path().parent_path();
    fs::path res = contents / "Resources" / "LUTs";
    std::error_code ec;
    if (fs::is_directory(res, ec)) return res.string();
    return "";
}

// ---------------------------------------------------------------------
// LutManager
// ---------------------------------------------------------------------
LutManager& LutManager::Instance() {
    static LutManager s_instance;
    return s_instance;
}

std::string LutManager::GetDefaultLutDirectory() const {
    std::error_code ec;
    std::vector<std::string> candidates;
    std::string bundle = GetBundleResourcesPath();
    if (!bundle.empty()) candidates.push_back(bundle + "/Creative/Signature");
    if (!bundle.empty()) candidates.push_back(bundle);
#if defined(__APPLE__)
    if (const char* home = std::getenv("HOME")) {
        candidates.push_back(std::string(home) + "/Library/Application Support/Blackmagic Design/DaVinci Resolve/LUT/ChromaPro/Creative/Signature");
        candidates.push_back(std::string(home) + "/Library/Application Support/Blackmagic Design/DaVinci Resolve/LUT");
    }
    candidates.push_back("/Library/Application Support/Blackmagic Design/DaVinci Resolve/LUT");
#elif defined(_WIN32)
    if (const char* appdata = std::getenv("APPDATA")) {
        candidates.push_back(std::string(appdata) + "/Blackmagic Design/DaVinci Resolve/Support/LUT/ChromaPro/Creative/Signature");
        candidates.push_back(std::string(appdata) + "/Blackmagic Design/DaVinci Resolve/Support/LUT");
    }
    candidates.push_back("C:/ProgramData/Blackmagic Design/DaVinci Resolve/Support/LUT");
#else
    if (const char* home = std::getenv("HOME")) {
        candidates.push_back(std::string(home) + "/.local/share/DaVinciResolve/LUT/ChromaPro/Creative/Signature");
        candidates.push_back(std::string(home) + "/.local/share/DaVinciResolve/LUT");
    }
#endif
    for (const auto& c : candidates) {
        if (fs::is_directory(c, ec)) return c;
    }
    return "";
}

std::shared_ptr<Lut3D> LutManager::LoadCustomLut(const std::string& rawFilepath) {
    std::string filepath = TrimQuotesAndSpaces(rawFilepath);
    if (filepath.empty()) return nullptr;

    std::error_code ec;
    fs::path p(filepath);
    if (!fs::exists(p, ec) || fs::is_directory(p, ec)) {
        // Allow bare file names relative to the default LUT folders
        std::string def = GetDefaultLutDirectory();
        bool found = false;
        if (!def.empty()) {
            fs::path alt = fs::path(def) / filepath;
            if (fs::exists(alt, ec) && !fs::is_directory(alt, ec)) { p = alt; found = true; }
        }
        if (!found) return nullptr;
    }

    std::int64_t mtime = 0;
    std::uintmax_t size = 0;
    auto ft = fs::last_write_time(p, ec);
    if (!ec) mtime = static_cast<std::int64_t>(ft.time_since_epoch().count());
    size = fs::file_size(p, ec);

    std::string key = p.string();
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_cache.find(key);
    if (it != m_cache.end() && it->second.mtime == mtime && it->second.size == size) {
        return it->second.lut;
    }
    auto lut = std::make_shared<Lut3D>();
    if (!lut->LoadFromCubeFile(key)) {
        return nullptr;
    }
    if (m_cache.size() >= 8) m_cache.erase(m_cache.begin());
    Entry e; e.lut = lut; e.mtime = mtime; e.size = size;
    m_cache[key] = e;
    return lut;
}

std::vector<std::string> LutManager::ListCubeFiles(const std::string& dirRaw) {
    std::vector<std::string> cubeFiles;
    std::string dirS = TrimQuotesAndSpaces(dirRaw);
    std::error_code ec;
    if (dirS.empty() || !fs::is_directory(dirS, ec)) return cubeFiles;
    for (const auto& entry : fs::directory_iterator(dirS, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        std::string ext = entry.path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) { return (char)std::tolower(ch); });
        if (ext == ".cube") cubeFiles.push_back(entry.path().string());
    }
    std::sort(cubeFiles.begin(), cubeFiles.end());
    return cubeFiles;
}

std::string LutManager::GetNextCustomLutPath(const std::string& rawCurrentPath, int direction) {
    std::string currentPath = TrimQuotesAndSpaces(rawCurrentPath);
    std::error_code ec;
    fs::path dir;

    if (!currentPath.empty() && fs::exists(currentPath, ec)) {
        fs::path p(currentPath);
        dir = fs::is_directory(p, ec) ? p : p.parent_path();
    }
    if (dir.empty()) {
        std::string def = GetDefaultLutDirectory();
        if (!def.empty()) dir = def;
    }
    if (dir.empty() || !fs::exists(dir, ec)) return currentPath;

    std::vector<std::string> cubeFiles = ListCubeFiles(dir.string());
    if (cubeFiles.empty()) return currentPath;

    int curIdx = -1;
    for (size_t i = 0; i < cubeFiles.size(); ++i) {
        if (cubeFiles[i] == currentPath) { curIdx = static_cast<int>(i); break; }
    }
    if (curIdx < 0) return (direction < 0) ? cubeFiles.back() : cubeFiles.front();
    int n = static_cast<int>(cubeFiles.size());
    return cubeFiles[(curIdx + direction + n) % n];
}

} // namespace Chroma
