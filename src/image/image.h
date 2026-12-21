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

// The version the compiler writes. Reserve version 1 for the stable format. Version 36 added a
// kind byte to every Structs record, the `HasRegions` function flag and the Regions section
// (kind 12, skipped here: only the Kit reader and verifier interpret it).
inline constexpr uint32_t kFormatVersion = 36;
inline constexpr uint32_t kFormatVersionRegions = 36;
// TODO: remove version 35 once the promoted bootstrap seed writes version 36.
inline constexpr uint32_t kFormatVersionLegacy = 35;
inline constexpr bool is_readable_version(uint32_t version) {
  return version == kFormatVersion || version == kFormatVersionLegacy;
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
  Regions = 12,   // version 36: scope maps and region summaries (skipped by image::load)
};
inline constexpr uint32_t kLastSection = static_cast<uint32_t>(SectionKind::Refs);

// Header flag: the image holds a module part (a separately compiled module
// such as a library), which refers to other parts' declarations by name and
// is linked and verified only together with them.
inline constexpr uint32_t kFlagPart = 1;

struct LoadOptions {
  // Compare the header checksum with the contents. Off in kitrt, whose footer
  // checksum covers the same bytes, and in tests that drive corrupt data into
  // the structural checks.
  bool verify_checksum = true;
  // true: the image must be a complete program, which is linked.
  // false: also accept a part; the module is returned unlinked (structural
  // checks only).
  bool link = true;
};

// Parses an image. With `link` (the default) the module is linked.
std::expected<Module, std::string> load(std::span<const uint8_t> bytes, LoadOptions options = {});

// The Code section of an image load() accepted; empty if it has none.
std::span<const uint8_t> code_section(std::span<const uint8_t> bytes);

// 64-bit FNV-1a. Detects every single-byte change.
uint64_t fnv1a64(std::span<const uint8_t> bytes, uint64_t seed = 0xcbf29ce484222325ull);

}  // namespace kit::image
