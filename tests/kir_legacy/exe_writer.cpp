#include "image/exe.h"
#include "image/image.h"

namespace kit::image {

namespace {

void put_le(std::vector<uint8_t>& out, uint64_t v, int n) {
  for (int i = 0; i < n; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
}

}  // namespace

std::vector<uint8_t> make_footer(uint64_t image_offset, std::span<const uint8_t> image) {
  std::vector<uint8_t> f(kExeMagic, kExeMagic + sizeof kExeMagic);
  put_le(f, image_offset, 8);
  put_le(f, image.size(), 8);
  put_le(f, kFormatVersion, 4);
  put_le(f, 0, 4);
  put_le(f, fnv1a64(image), 8);
  return f;
}

std::expected<void, std::string> write_executable(std::span<const uint8_t> runtime,
                                                  std::span<const uint8_t> image, const std::string& out) {
  std::vector<uint8_t> bytes(runtime.begin(), runtime.end());
  bytes.resize((bytes.size() + kImageAlign - 1) / kImageAlign * kImageAlign, 0);
  uint64_t offset = bytes.size();
  bytes.insert(bytes.end(), image.begin(), image.end());
  std::vector<uint8_t> footer = make_footer(offset, image);
  bytes.insert(bytes.end(), footer.begin(), footer.end());
  return write_file_atomic(out, bytes, 0755);
}

}  // namespace kit::image
