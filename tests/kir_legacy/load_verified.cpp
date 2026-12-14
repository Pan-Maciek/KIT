// Apart from image.cpp so that a binary which only calls load() (kitrt) does
// not link the verifier.

#include "image/image.h"
#include "ir/verifier.h"

namespace kit::image {

std::expected<Module, std::string> load_verified(std::span<const uint8_t> bytes, LoadOptions options) {
  auto m = load(bytes, options);
  if (!m || !options.link) return m;
  if (auto errors = verify(*m); !errors.empty())
    return std::unexpected("corrupt image: verifier: " + errors.front());
  return m;
}

}  // namespace kit::image
