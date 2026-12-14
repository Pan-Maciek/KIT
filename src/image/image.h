#pragma once

// Binary module image: a verified kit::Module serialized to bytes and loaded
// back. See docs/internals/image.md for the format.
//
//   load(save(m)) == m    for every verified module m
//
// load() bounds-checks every count, index and offset and links the result, so
// parsing a corrupt or truncated image yields an error, never a crash. It does
// not type-check the code, which running a module requires: use
// load_verified() unless this build of kit wrote and verified the image
// itself (an embedded one).

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

#include "ir/ir.h"

namespace kit::image {

// Bumped on every incompatible change of the format.
inline constexpr uint32_t kFormatVersion = 23;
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
  Structs = 7,    // StructInfo list
  Modules = 8,    // ModuleDef list
  Refs = 9,       // method references shared by call sites
  Resources = 10, // optional: sorted named binary blobs (skipped by image::load)
};
inline constexpr uint32_t kLastSection = static_cast<uint32_t>(SectionKind::Refs);

// Header flag: the image holds a module part (a separately compiled module
// such as a library), which refers to other parts' declarations by name and
// is linked and verified only together with them (link_modules()).
inline constexpr uint32_t kFlagPart = 1;

struct SaveOptions {
  bool part = false;  // set kFlagPart
  std::span<const uint8_t> code = {};  // the Code section, if not empty
};

// Serializes `m`, which must be verified, or, for a part, parsed (save() does not check).
std::vector<uint8_t> save(const Module& m, SaveOptions options = {});

struct LoadOptions {
  // Compare the header checksum with the contents. Off in kitrt, whose footer
  // checksum covers the same bytes, and in tests that drive corrupt data into
  // the structural checks.
  bool verify_checksum = true;
  // true: the image must be a complete program, which is linked.
  // false: also accept a part; the module is returned unlinked (structural
  // checks only), for link_modules() and verify().
  bool link = true;
};

// Parses an image. With `link` (the default) the module is linked.
std::expected<Module, std::string> load(std::span<const uint8_t> bytes, LoadOptions options = {});

// The Code section of an image load() accepted; empty if it has none.
std::span<const uint8_t> code_section(std::span<const uint8_t> bytes);

// load(), then, with `link`, the IR verifier.
std::expected<Module, std::string> load_verified(std::span<const uint8_t> bytes, LoadOptions options = {});

// 64-bit FNV-1a. Detects every single-byte change.
uint64_t fnv1a64(std::span<const uint8_t> bytes, uint64_t seed = 0xcbf29ce484222325ull);

}  // namespace kit::image
