#include "LutEngine.h"
#include <fstream>
#include <sstream>
#include <iostream>
#include <cmath>

namespace Chroma {

Lut3D::Lut3D() : m_size(0), m_loaded(false) {}

Lut3D::~Lut3D() {}

bool Lut3D::LoadFromCubeFile(const std::string& filepath) {
    std::ifstream file(filepath);
    if (!file.is_open()) {
        return false;
    }

    std::string line;
    int size = 0;
    std::vector<RGBColor> table;

    while (std::getline(file, line)) {
        // Strip carriage return and leading whitespace
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t first = line.find_first_not_of(" \t");
        if (first == std::string::npos) continue;
        if (line[first] == '#') continue; // comment

        std::string token = line.substr(first);
        if (token.rfind("TITLE", 0) == 0) {
            size_t q1 = token.find('\"');
            size_t q2 = token.rfind('\"');
            if (q1 != std::string::npos && q2 != std::string::npos && q2 > q1) {
                m_title = token.substr(q1 + 1, q2 - q1 - 1);
            }
        } else if (token.rfind("LUT_3D_SIZE", 0) == 0) {
            std::stringstream ss(token.substr(11));
            ss >> size;
        } else if (token.rfind("DOMAIN_MIN", 0) == 0 || token.rfind("DOMAIN_MAX", 0) == 0) {
            // Optional range declarations
            continue;
        } else {
            // Check if line contains floating point triplets
            float r, g, b;
            std::stringstream ss(token);
            if (ss >> r >> g >> b) {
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
    m_baseDir = resourcesDir;
}

std::shared_ptr<Lut3D> LutManager::GetCreativeLut(int packIndex, int lutIndex) {
    if (lutIndex <= 0) return nullptr;
    // Map index to pre-allocated or loaded LUT
    return nullptr;
}

std::shared_ptr<Lut3D> LutManager::GetFinishingLut(int profileIndex) {
    if (profileIndex <= 0) return nullptr;
    return nullptr;
}

std::shared_ptr<Lut3D> LutManager::LoadCustomLut(const std::string& filepath) {
    if (filepath == m_customLutPath && m_customLut != nullptr) {
        return m_customLut;
    }
    auto lut = std::make_shared<Lut3D>();
    if (lut->LoadFromCubeFile(filepath)) {
        m_customLut = lut;
        m_customLutPath = filepath;
        return m_customLut;
    }
    return nullptr;
}

} // namespace Chroma
