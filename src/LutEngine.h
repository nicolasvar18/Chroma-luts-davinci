#ifndef _LUT_ENGINE_H_
#define _LUT_ENGINE_H_

#include "ColorScience.h"
#include <string>
#include <vector>
#include <memory>
#include <mutex>
#include <map>
#include <functional>
#include <cstdint>
#include <algorithm>

namespace Chroma {

// A 3D (or 1D) colour lookup table with tetrahedral interpolation.
class Lut3D {
public:
    Lut3D();

    bool LoadFromCubeFile(const std::string& filepath, std::string* error = nullptr);
    bool SaveToCubeFile(const std::string& filepath, const std::string& title) const;

    // Build a 3D table from a generator. If 'parallel' is given it is used to split the
    // work (called with (taskIndex, taskCount) -> builds the blue slices for that task).
    using Generator = std::function<RGBColor(float, float, float)>;
    using Parallel = std::function<void(const std::function<void(int, int)>&)>;
    void BuildProcedural(int size, const Generator& generator, const Parallel* parallel = nullptr);

    // Take ownership of a finished size^3 table (index = r + g*size + b*size*size).
    void Adopt(int size, std::vector<RGBColor>&& table);
    // Raw table: size^3 RGBA float quadruples (alpha is always 1), r fastest.
    const RGBColor* Data() const { return m_table.data(); }
    bool HasUnitDomain() const {
        return m_domainMin[0] == 0.0f && m_domainMin[1] == 0.0f && m_domainMin[2] == 0.0f &&
               m_domainMax[0] == 1.0f && m_domainMax[1] == 1.0f && m_domainMax[2] == 1.0f;
    }

    // Hot-path sampler for baked LUTs (3D, unit domain). Same arithmetic as SampleTetrahedral,
    // inlined and without the domain division so the CPU render loop stays tight.
    inline void SampleUnit(float r, float g, float b, float* out) const {
        const int n = m_size;
        const float maxIndex = static_cast<float>(n - 1);
        const float rx = clampf(r) * maxIndex, gx = clampf(g) * maxIndex, bx = clampf(b) * maxIndex;
        const int r0 = std::min(static_cast<int>(rx), n - 2);
        const int g0 = std::min(static_cast<int>(gx), n - 2);
        const int b0 = std::min(static_cast<int>(bx), n - 2);
        const float fx = rx - r0, fy = gx - g0, fz = bx - b0;
        const int dr = 1, dg = n, db = n * n;
        const RGBColor* c000 = &m_table[(size_t)r0 + (size_t)g0 * n + (size_t)b0 * n * n];
        const RGBColor* c111 = c000 + dr + dg + db;
        const RGBColor *ca, *cb;
        float f1, f2, f3; // sorted fractions, f1 >= f2 >= f3
        if (fx > fy) {
            if (fy > fz)      { ca = c000 + dr; cb = c000 + dr + dg; f1 = fx; f2 = fy; f3 = fz; }
            else if (fx > fz) { ca = c000 + dr; cb = c000 + dr + db; f1 = fx; f2 = fz; f3 = fy; }
            else              { ca = c000 + db; cb = c000 + dr + db; f1 = fz; f2 = fx; f3 = fy; }
        } else {
            if (fz > fy)      { ca = c000 + db; cb = c000 + dg + db; f1 = fz; f2 = fy; f3 = fx; }
            else if (fz > fx) { ca = c000 + dg; cb = c000 + dg + db; f1 = fy; f2 = fz; f3 = fx; }
            else              { ca = c000 + dg; cb = c000 + dr + dg; f1 = fy; f2 = fx; f3 = fz; }
        }
        const float w0 = 1.0f - f1, w1 = f1 - f2, w2 = f2 - f3;
        out[0] = w0 * c000->r + w1 * ca->r + w2 * cb->r + f3 * c111->r;
        out[1] = w0 * c000->g + w1 * ca->g + w2 * cb->g + f3 * c111->g;
        out[2] = w0 * c000->b + w1 * ca->b + w2 * cb->b + f3 * c111->b;
    }
    bool IsUnit3D() const { return m_loaded && m_is3D && m_size >= 2 && HasUnitDomain(); }

    bool IsLoaded() const { return m_loaded; }
    bool Is3D() const { return m_is3D; }
    int GetSize() const { return m_size; }
    const std::string& GetTitle() const { return m_title; }

    RGBColor Sample(float r, float g, float b) const;             // tetrahedral (3D) or linear (1D)
    RGBColor SampleTetrahedral(float r, float g, float b) const;
    RGBColor SampleTrilinear(float r, float g, float b) const;

private:
    int m_size;
    bool m_loaded;
    bool m_is3D;
    std::string m_title;
    float m_domainMin[3];
    float m_domainMax[3];
    std::vector<RGBColor> m_table; // size^3 (3D) or size (1D)

    inline int Index(int r, int g, int b) const { return r + g * m_size + b * m_size * m_size; }
    inline void Normalize(float& r, float& g, float& b) const {
        r = clampf((r - m_domainMin[0]) / (m_domainMax[0] - m_domainMin[0]));
        g = clampf((g - m_domainMin[1]) / (m_domainMax[1] - m_domainMin[1]));
        b = clampf((b - m_domainMin[2]) / (m_domainMax[2] - m_domainMin[2]));
    }
    RGBColor Sample1D(float r, float g, float b) const;
};

// Manages user supplied .cube files (the built-in looks are procedural, see Looks.h).
class LutManager {
public:
    static LutManager& Instance();

    // Load (and cache) a custom .cube file. Returns nullptr when the file is missing/invalid.
    std::shared_ptr<Lut3D> LoadCustomLut(const std::string& filepath);
    // Browse the folder of the current LUT (or the default LUT folder) in sorted order.
    std::string GetNextCustomLutPath(const std::string& currentPath, int direction);
    // Sorted list of .cube files directly inside 'dir' (empty when the folder does not exist).
    static std::vector<std::string> ListCubeFiles(const std::string& dir);
    // Folder used when no custom LUT is selected yet (bundle resources or Resolve LUT folder).
    std::string GetDefaultLutDirectory() const;

private:
    LutManager() = default;
    struct Entry {
        std::shared_ptr<Lut3D> lut;
        std::int64_t mtime = 0;
        std::uintmax_t size = 0;
    };
    std::map<std::string, Entry> m_cache;
    mutable std::mutex m_mutex;
};

std::string TrimQuotesAndSpaces(const std::string& s);
std::string GetBundleResourcesPath(); // ".../ChromaPro.ofx.bundle/Contents/Resources/LUTs" or ""

} // namespace Chroma

#endif
