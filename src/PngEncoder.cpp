#include "PngEncoder.h"
#include <cstring>

namespace Chroma {

namespace {

std::uint32_t Crc32(const std::uint8_t* data, size_t len, std::uint32_t crc = 0) {
    static std::uint32_t table[256];
    static bool init = false;
    if (!init) {
        for (std::uint32_t n = 0; n < 256; ++n) {
            std::uint32_t c = n;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? (0xEDB88320U ^ (c >> 1)) : (c >> 1);
            table[n] = c;
        }
        init = true;
    }
    crc = crc ^ 0xFFFFFFFFU;
    for (size_t i = 0; i < len; ++i) crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFU;
}

void Put32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back((std::uint8_t)(v >> 24)); out.push_back((std::uint8_t)(v >> 16));
    out.push_back((std::uint8_t)(v >> 8)); out.push_back((std::uint8_t)v);
}

void Chunk(std::vector<std::uint8_t>& out, const char* type, const std::vector<std::uint8_t>& data) {
    Put32(out, (std::uint32_t)data.size());
    size_t start = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    Put32(out, Crc32(&out[start], out.size() - start));
}

} // namespace

std::vector<std::uint8_t> EncodePngRgb8(const std::uint8_t* rgb, int width, int height) {
    std::vector<std::uint8_t> png;
    static const std::uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    png.insert(png.end(), sig, sig + 8);

    std::vector<std::uint8_t> ihdr;
    Put32(ihdr, (std::uint32_t)width); Put32(ihdr, (std::uint32_t)height);
    ihdr.push_back(8); ihdr.push_back(2); ihdr.push_back(0); ihdr.push_back(0); ihdr.push_back(0);
    Chunk(png, "IHDR", ihdr);

    // Raw scanlines with filter byte 0
    std::vector<std::uint8_t> raw;
    raw.reserve((size_t)height * (width * 3 + 1));
    for (int y = 0; y < height; ++y) {
        raw.push_back(0);
        raw.insert(raw.end(), rgb + (size_t)y * width * 3, rgb + (size_t)(y + 1) * width * 3);
    }

    // zlib stream with stored (uncompressed) deflate blocks
    std::vector<std::uint8_t> z;
    z.push_back(0x78); z.push_back(0x01);
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t n = std::min<size_t>(65535, raw.size() - pos);
        bool last = (pos + n == raw.size());
        z.push_back(last ? 1 : 0);
        z.push_back((std::uint8_t)(n & 0xFF)); z.push_back((std::uint8_t)(n >> 8));
        z.push_back((std::uint8_t)(~n & 0xFF)); z.push_back((std::uint8_t)((~n >> 8) & 0xFF));
        z.insert(z.end(), raw.begin() + pos, raw.begin() + pos + n);
        pos += n;
    }
    std::uint32_t a = 1, b = 0;
    for (std::uint8_t c : raw) { a = (a + c) % 65521; b = (b + a) % 65521; }
    Put32(z, (b << 16) | a);
    Chunk(png, "IDAT", z);
    Chunk(png, "IEND", {});
    return png;
}

std::string Base64Encode(const std::uint8_t* data, size_t size) {
    static const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((size + 2) / 3 * 4);
    for (size_t i = 0; i < size; i += 3) {
        std::uint32_t v = (std::uint32_t)data[i] << 16;
        if (i + 1 < size) v |= (std::uint32_t)data[i + 1] << 8;
        if (i + 2 < size) v |= data[i + 2];
        out += tbl[(v >> 18) & 63];
        out += tbl[(v >> 12) & 63];
        out += (i + 1 < size) ? tbl[(v >> 6) & 63] : '=';
        out += (i + 2 < size) ? tbl[v & 63] : '=';
    }
    return out;
}

} // namespace Chroma
