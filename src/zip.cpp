#include "zip.h"

#include <array>
#include <format>
#include <set>

namespace kit::zip {

namespace {

constexpr uint32_t kLocalSig = 0x04034b50;
constexpr uint32_t kCentralSig = 0x02014b50;
constexpr uint32_t kEndSig = 0x06054b50;
constexpr std::size_t kLocalSize = 30;
constexpr std::size_t kCentralSize = 46;
constexpr std::size_t kEndSize = 22;
constexpr uint16_t kVersion = 20;     // 2.0: stored entries, directories
constexpr uint16_t kUtf8Flag = 0x0800;
constexpr uint16_t kDosDate = (0 << 9) | (1 << 5) | 1;  // 1980-01-01, the earliest DOS date

void put16(std::vector<uint8_t>& out, uint16_t v) {
  out.push_back(static_cast<uint8_t>(v));
  out.push_back(static_cast<uint8_t>(v >> 8));
}
void put32(std::vector<uint8_t>& out, uint32_t v) {
  put16(out, static_cast<uint16_t>(v));
  put16(out, static_cast<uint16_t>(v >> 16));
}

uint16_t get16(std::span<const uint8_t> b, std::size_t at) {
  return static_cast<uint16_t>(b[at] | (b[at + 1] << 8));
}
uint32_t get32(std::span<const uint8_t> b, std::size_t at) {
  return get16(b, at) | (static_cast<uint32_t>(get16(b, at + 2)) << 16);
}

const std::array<uint32_t, 256>& crc_table() {
  static const std::array<uint32_t, 256> table = [] {
    std::array<uint32_t, 256> t{};
    for (uint32_t i = 0; i < 256; ++i) {
      uint32_t c = i;
      for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
      t[i] = c;
    }
    return t;
  }();
  return table;
}

}  // namespace

uint32_t crc32(std::span<const uint8_t> bytes) {
  uint32_t c = 0xffffffffu;
  for (uint8_t b : bytes) c = crc_table()[(c ^ b) & 0xff] ^ (c >> 8);
  return c ^ 0xffffffffu;
}

bool valid_entry_name(std::string_view name) {
  if (name.empty() || name.size() > 0xffff || name.front() == '/' || name.back() == '/') return false;
  std::size_t start = 0;
  while (true) {
    std::size_t end = name.find('/', start);
    std::string_view part = name.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
    if (part.empty() || part == "." || part == "..") return false;
    if (end == std::string_view::npos) break;
    start = end + 1;
  }
  for (char c : name)
    if (c == '\\' || c == ':' || static_cast<unsigned char>(c) < 0x20) return false;
  return true;
}

std::vector<uint8_t> write(std::span<const Entry> entries) {
  std::vector<uint8_t> out;
  std::vector<uint8_t> central;
  for (const Entry& e : entries) {
    uint32_t offset = static_cast<uint32_t>(out.size());
    uint32_t crc = crc32(e.data);
    uint32_t size = static_cast<uint32_t>(e.data.size());
    uint16_t name_len = static_cast<uint16_t>(e.name.size());

    put32(out, kLocalSig);
    put16(out, kVersion);
    put16(out, kUtf8Flag);
    put16(out, 0);  // stored
    put16(out, 0);  // time
    put16(out, kDosDate);
    put32(out, crc);
    put32(out, size);
    put32(out, size);
    put16(out, name_len);
    put16(out, 0);  // extra
    out.insert(out.end(), e.name.begin(), e.name.end());
    out.insert(out.end(), e.data.begin(), e.data.end());

    put32(central, kCentralSig);
    put16(central, kVersion);  // made by: MS-DOS, 2.0
    put16(central, kVersion);
    put16(central, kUtf8Flag);
    put16(central, 0);
    put16(central, 0);
    put16(central, kDosDate);
    put32(central, crc);
    put32(central, size);
    put32(central, size);
    put16(central, name_len);
    put16(central, 0);  // extra
    put16(central, 0);  // comment
    put16(central, 0);  // disk
    put16(central, 0);  // internal attributes
    put32(central, 0);  // external attributes
    put32(central, offset);
    central.insert(central.end(), e.name.begin(), e.name.end());
  }
  uint32_t cd_offset = static_cast<uint32_t>(out.size());
  out.insert(out.end(), central.begin(), central.end());
  put32(out, kEndSig);
  put16(out, 0);
  put16(out, 0);
  put16(out, static_cast<uint16_t>(entries.size()));
  put16(out, static_cast<uint16_t>(entries.size()));
  put32(out, static_cast<uint32_t>(central.size()));
  put32(out, cd_offset);
  put16(out, 0);  // comment
  return out;
}

std::expected<std::vector<Entry>, std::string> read(std::span<const uint8_t> b) {
  auto fail = [](std::string msg) { return std::unexpected("not a valid zip archive: " + msg); };
  if (b.size() < kEndSize) return fail("too short");
  // The end record is the last thing in the file, followed by a comment of at most 64 KiB.
  std::size_t end = std::string::npos;
  std::size_t lowest = b.size() > kEndSize + 0xffff ? b.size() - kEndSize - 0xffff : 0;
  for (std::size_t at = b.size() - kEndSize + 1; at-- > lowest;) {
    if (get32(b, at) == kEndSig && at + kEndSize + get16(b, at + 20) == b.size()) {
      end = at;
      break;
    }
  }
  if (end == std::string::npos) return fail("no end of central directory record");
  if (get16(b, end + 4) != 0 || get16(b, end + 6) != 0) return fail("multi-disk archives are not supported");
  uint16_t count = get16(b, end + 10);
  if (get16(b, end + 8) != count) return fail("inconsistent entry counts");
  uint32_t cd_size = get32(b, end + 12);
  uint32_t cd_offset = get32(b, end + 16);
  if (cd_offset == 0xffffffffu || count == 0xffff) return fail("zip64 archives are not supported");
  if (static_cast<uint64_t>(cd_offset) + cd_size > end) return fail("central directory out of bounds");

  std::vector<Entry> entries;
  std::set<std::string> seen;
  std::size_t at = cd_offset;
  for (uint16_t i = 0; i < count; ++i) {
    if (at + kCentralSize > static_cast<std::size_t>(cd_offset) + cd_size || get32(b, at) != kCentralSig)
      return fail("bad central directory entry");
    uint16_t flags = get16(b, at + 8);
    uint16_t method = get16(b, at + 10);
    uint32_t crc = get32(b, at + 16);
    uint32_t csize = get32(b, at + 20);
    uint32_t usize = get32(b, at + 24);
    std::size_t name_len = get16(b, at + 28);
    std::size_t extra_len = get16(b, at + 30);
    std::size_t comment_len = get16(b, at + 32);
    uint32_t local = get32(b, at + 42);
    std::size_t next = at + kCentralSize + name_len + extra_len + comment_len;
    if (next > static_cast<std::size_t>(cd_offset) + cd_size) return fail("central directory entry out of bounds");
    std::string name(reinterpret_cast<const char*>(b.data() + at + kCentralSize), name_len);
    at = next;

    if (flags & 0x0001) return std::unexpected(std::format("'{}': encrypted entries are not supported", name));
    if (flags & 0x0008) return std::unexpected(std::format("'{}': data descriptors are not supported", name));
    if (name.ends_with('/')) {
      if (csize != 0 || usize != 0) return fail(std::format("directory entry '{}' has data", name));
      continue;  // directories are implied by file names
    }
    if (!valid_entry_name(name)) return fail(std::format("unsafe entry name '{}'", name));
    if (method != 0)
      return std::unexpected(std::format("'{}': compression method {} is not supported (only stored entries)", name, method));
    if (csize != usize) return fail(std::format("'{}': stored entry with different sizes", name));
    if (!seen.insert(name).second) return fail(std::format("duplicate entry '{}'", name));

    if (static_cast<uint64_t>(local) + kLocalSize > cd_offset || get32(b, local) != kLocalSig)
      return fail(std::format("'{}': bad local header", name));
    std::size_t data = local + kLocalSize + get16(b, local + 26) + get16(b, local + 28);
    if (get16(b, local + 8) != method || get16(b, local + 26) != name_len ||
        std::string_view(reinterpret_cast<const char*>(b.data() + local + kLocalSize), name_len) != name)
      return fail(std::format("'{}': local header does not match the central directory", name));
    if (static_cast<uint64_t>(data) + usize > cd_offset) return fail(std::format("'{}': data out of bounds", name));
    Entry e{std::move(name), std::vector<uint8_t>(b.begin() + data, b.begin() + data + usize)};
    if (crc32(e.data) != crc) return fail(std::format("'{}': checksum mismatch", e.name));
    entries.push_back(std::move(e));
  }
  return entries;
}

}  // namespace kit::zip
