#pragma once

// Minimal zip archives (PKWARE APPNOTE): enough for `.klib` bundles
// (docs/modules.md §4). The writer stores entries uncompressed with a fixed
// timestamp, so the same inputs give the same bytes. The reader accepts
// stored entries only (no deflate, encryption, data descriptors or zip64) and
// bounds-checks everything, so a corrupt archive yields an error, never a crash.

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

namespace kit::zip {

struct Entry {
  std::string name;  // '/'-separated, relative, no "." or ".." parts
  std::vector<uint8_t> data;
};

std::vector<uint8_t> write(std::span<const Entry> entries);

// Entries in central-directory order. Rejects duplicate and unsafe names.
std::expected<std::vector<Entry>, std::string> read(std::span<const uint8_t> bytes);

uint32_t crc32(std::span<const uint8_t> bytes);

// Whether `name` is a safe relative entry name (see Entry::name).
bool valid_entry_name(std::string_view name);

}  // namespace kit::zip
