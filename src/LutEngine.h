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
