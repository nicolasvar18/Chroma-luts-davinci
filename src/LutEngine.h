#ifndef _LUT_ENGINE_H_
#define _LUT_ENGINE_H_

#include "ColorScience.h"
#include <string>
#include <vector>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <functional>

namespace Chroma {

class Lut3D {
public:
    Lut3D();
    ~Lut3D();

    bool LoadFromCubeFile(const std::string& filepath);
    void BuildProcedural(int size, const std::function<RGBColor(float, float, float)>& generator);
    bool IsLoaded() const { return m_loaded; }
    int GetSize() const { return m_size; }
    const std::string& GetTitle() const { return m_title; }

    // Tetrahedral Interpolation
    RGBColor SampleTetrahedral(float r, float g, float b) const;

    // Trilinear Interpolation
    RGBColor SampleTrilinear(float r, float g, float b) const;

private:
    int m_size;
    std::string m_title;
    bool m_loaded;
    std::vector<RGBColor> m_table; // size * size * size

    inline int Index(int r, int g, int b) const {
        return r + g * m_size + b * m_size * m_size;
    }
};

class LutManager {
public:
    static LutManager& Instance();

    void Initialize(const std::string& resourcesDir);
    std::shared_ptr<Lut3D> GetConversionLut(int convIndex, int outGamma = 0);
    std::shared_ptr<Lut3D> GetCreativeLut(int lutIndex);
    std::shared_ptr<Lut3D> GetCreativeLut(int packIndex, int lutIndex);
    std::shared_ptr<Lut3D> GetFinishingLut(int profileIndex);
    std::shared_ptr<Lut3D> LoadCustomLut(const std::string& filepath);
    std::string GetNextCustomLutPath(const std::string& currentPath, int direction);

    // Procedural Fallback & Real-Time Look Emulation
    RGBColor ProceduralCreativeGrade(const RGBColor& in, int lutIndex) const;
    RGBColor ProceduralFinishingGrade(const RGBColor& in, int profileIndex) const;

    const std::vector<std::string>& GetCreativeLutNames() const { return m_creativeNames; }
    const std::vector<std::string>& GetFinishingNames() const { return m_finishingNames; }

private:
    LutManager();
    std::string FindLutPath(const std::string& relPath) const;

    std::string m_baseDir;
    std::vector<std::string> m_creativeNames;
    std::vector<std::string> m_finishingNames;
    std::unordered_map<int, std::shared_ptr<Lut3D>> m_conversionCache;
    std::unordered_map<int, std::shared_ptr<Lut3D>> m_creativeCache;
    std::unordered_map<int, std::shared_ptr<Lut3D>> m_finishingCache;
    std::shared_ptr<Lut3D> m_customLut;
    std::string m_customLutPath;
    mutable std::mutex m_lutMutex;
};

} // namespace Chroma

#endif
