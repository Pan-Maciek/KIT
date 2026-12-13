#pragma once

// Self-contained executables: the kit runtime binary with a module image
// appended, followed by a fixed-size footer (see docs/internals/image.md).
//
//   [ kit runtime (ELF) | pad to 4 KiB | module image | footer (40 bytes) ]

#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kit::image {

inline constexpr char kExeMagic[8] = {'K', 'I', 'T', 'E', 'X', 'E', '\0', '\0'};
inline constexpr std::size_t kFooterSize = 40;
inline constexpr std::size_t kImageAlign = 4096;

// Footer layout (little-endian):
//   0  magic[8]  "KITEXE\0\0"
//   8  u64       image offset (from the start of the file)
//  16  u64       image size
//  24  u32       image format version (kFormatVersion)
//  28  u32       reserved (0)
//  32  u64       FNV-1a 64 of the image bytes
std::vector<uint8_t> make_footer(uint64_t image_offset, std::span<const uint8_t> image);

// Reads the image embedded in the executable at `path`. Returns nullopt if
// the file has no footer (a plain kit binary) or does not exist, an error if
// it has one but the footer or image is damaged or from another format version.
std::expected<std::optional<std::vector<uint8_t>>, std::string> read_embedded_image(const std::string& path);

// The path of the running executable (/proc/self/exe on Linux, _NSGetExecutablePath on macOS).
std::string self_exe_path();

// Writes `runtime` (the bytes of a kit binary) + `image` + footer to `out`,
// atomically (temp file in the same directory, then rename) and executable.
std::expected<void, std::string> write_executable(std::span<const uint8_t> runtime,
                                                  std::span<const uint8_t> image, const std::string& out);

// Writes `bytes` to `out` atomically (temp file + rename) with `mode`.
std::expected<void, std::string> write_file_atomic(const std::string& out, std::span<const uint8_t> bytes,
                                                   unsigned mode);

// Reads a whole file.
std::expected<std::vector<uint8_t>, std::string> read_file_bytes(const std::string& path);

}  // namespace kit::image
