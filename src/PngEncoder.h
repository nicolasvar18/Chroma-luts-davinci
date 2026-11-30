#ifndef _CHROMA_PNG_ENCODER_H_
#define _CHROMA_PNG_ENCODER_H_

#include <string>
#include <vector>
#include <cstdint>

namespace Chroma {

// Encodes 8-bit RGB pixels as an (uncompressed deflate) PNG. Small and dependency free.
std::vector<std::uint8_t> EncodePngRgb8(const std::uint8_t* rgb, int width, int height);
std::string Base64Encode(const std::uint8_t* data, size_t size);

} // namespace Chroma

#endif
