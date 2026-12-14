#pragma once

#include "../../src/image/exe.h"

namespace kit::image {

// Footer layout (little-endian):
//   0  magic[8]  "KITEXE\0\0"
//   8  u64       image offset (from the start of the file)
//  16  u64       image size
//  24  u32       image format version (kFormatVersion)
//  28  u32       reserved (0)
//  32  u64       FNV-1a 64 of the image bytes
std::vector<uint8_t> make_footer(uint64_t image_offset, std::span<const uint8_t> image);

// Writes `runtime` (the bytes of a kit binary) + `image` + footer to `out`,
// atomically (temp file in the same directory, then rename) and executable.
std::expected<void, std::string> write_executable(std::span<const uint8_t> runtime,
                                                  std::span<const uint8_t> image, const std::string& out);

}  // namespace kit::image
