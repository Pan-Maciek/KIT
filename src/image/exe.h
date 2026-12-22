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

// Reads the image embedded in the executable at `path`. Returns nullopt if
// the file has no footer (a plain kit binary) or does not exist, an error if
// it has one but the footer or image is damaged or from another format version.
std::expected<std::optional<std::vector<uint8_t>>, std::string> read_embedded_image(const std::string& path);

// Maps that image instead, for the life of the process: private to it and writable, and read from the file as it is
// touched, so its checksum is not compared. Empty if there is none.
std::expected<std::span<uint8_t>, std::string> map_embedded_image(const std::string& path);

// A JIT segment is a prelinked image of the Kit JIT that a runtime carries in front of its program image, so that
// every built executable has it. It takes whole pages and ends in its own footer, so it can be appended to any
// page-aligned runtime:
//
//   [ module image | zeros | footer (40 bytes) ]
//
// Footer (little-endian): magic "KITJIT\0\0", u64 bytes from the segment's start to its end, u64 image size,
// u32 image format version, u32 reserved (0), u64 FNV-1a 64 of the image bytes.
// compiler/image/Exe.kit writes it.
inline constexpr char kJitMagic[8] = {'K', 'I', 'T', 'J', 'I', 'T', '\0', '\0'};

// Maps the image of the JIT segment of `path` as map_embedded_image does: of the file's end, or of what precedes
// its program image. Empty if there is none.
std::expected<std::span<uint8_t>, std::string> map_jit_segment(const std::string& path);

// The path of the running executable (/proc/self/exe on Linux, _NSGetExecutablePath on macOS).
std::string self_exe_path();

// Writes `bytes` to `out` atomically (temp file + rename) with `mode`.
std::expected<void, std::string> write_file_atomic(const std::string& out, std::span<const uint8_t> bytes,
                                                   unsigned mode);

// Reads a whole file.
std::expected<std::vector<uint8_t>, std::string> read_file_bytes(const std::string& path);

}  // namespace kit::image
