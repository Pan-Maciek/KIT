#pragma once

// Binary module image: a verified kit::Module loaded from bytes.
// See docs/internals/image.md for the format.
//
// load() bounds-checks every count, index and offset and links the result, so
// parsing a corrupt or truncated image yields an error, never a crash.

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

#include "ir/ir.h"

namespace kit::image {

// The version the compiler writes and the only one the runtime reads. Reserve version 1 for the stable format.
inline constexpr uint32_t kFormatVersion = 37;
inline constexpr bool is_readable_version(uint32_t version) {
  return version == kFormatVersion;
}
inline constexpr char kMagic[8] = {'K', 'I', 'T', 'I', 'M', 'G', '\0', '\0'};
inline constexpr std::size_t kHeaderSize = 32;
inline constexpr std::size_t kSectionEntrySize = 24;
inline constexpr std::size_t kChecksumOffset = 24;  // u64 in the header

// Section kinds (see docs/internals/image.md). Unknown kinds are skipped by load().
enum class SectionKind : uint32_t {
  Strings = 1,    // every name and string literal, referenced by index
  Types = 2,      // every Type used, referenced by index
  Classes = 3,    // ClassInfo list
  Functions = 4,  // Function list (registers, side tables, blocks, instructions)
  Globals = 5,    // GlobalInfo list (module statics)
  Code = 6,       // optional: precompiled code (jit/precompiled.h), not part of the Module
  Structs = 7,    // StructInfo list, including packed metadata
  Modules = 8,    // ModuleDef list
  Refs = 9,       // method references shared by call sites
  Resources = 10, // optional: sorted named binary blobs (skipped by image::load)
  Effects = 11,   // optional: per-function effect masks (skipped by image::load)
  Regions = 12,   // scope maps and region summaries (skipped by image::load)
};
inline constexpr uint32_t kLastSection = static_cast<uint32_t>(SectionKind::Refs);

// Header flag: the image holds a module part (a separately compiled module
// such as a library), which refers to other parts' declarations by name and
// is linked and verified only together with them.
inline constexpr uint32_t kFlagPart = 1;

// Finds functions in an image without reading the others. `kit build` keeps it with the precompiled code.
struct FunctionIndex {
  std::span<const uint32_t> offsets;  // of each function, in the Functions section
  std::span<const uint64_t> names;    // index_names()
};

struct LoadOptions {
  // Compare the header checksum with the contents. Off in kitrt, whose footer
  // checksum covers the same bytes, and in tests that drive corrupt data into
  // the structural checks.
  bool verify_checksum = true;
  // true: the image must be a complete program, which is linked.
  // false: also accept a part; the module is returned unlinked (structural
  // checks only).
  bool link = true;
  // If not empty, the module decodes each function on its first use (Module::source). The image's bytes and the index
  // must outlive it, and the index must be of this image.
  FunctionIndex functions = {};
  // Receives the offsets for a FunctionIndex.
  std::vector<uint32_t>* function_offsets = nullptr;
};

// Parses an image. With `link` (the default) the module is linked.
std::expected<Module, std::string> load(std::span<const uint8_t> bytes, LoadOptions options = {});

// The Code section of an image load() accepted; empty if it has none.
std::span<const uint8_t> code_section(std::span<const uint8_t> bytes);

// A hash table of what refers to each function of `m`: `name[sig]`, and `name` while it is the only one's. A seed,
// then a power of two of entries: 32 bits of the reference's hash (made odd), and the function's index.
std::vector<uint64_t> index_names(const Module& m);

// 64-bit FNV-1a. Detects every single-byte change.
uint64_t fnv1a64(std::span<const uint8_t> bytes, uint64_t seed = 0xcbf29ce484222325ull);

}  // namespace kit::image
