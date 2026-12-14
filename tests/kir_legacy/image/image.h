#pragma once

#include "../../src/image/image.h"

namespace kit::image {

struct SaveOptions {
  bool part = false;  // set kFlagPart
  std::span<const uint8_t> code = {};  // the Code section, if not empty
};

// Serializes `m`, which must be verified, or, for a part, parsed (save() does not check).
std::vector<uint8_t> save(const Module& m, SaveOptions options = {});

// load(), then, with `link`, the IR verifier.
std::expected<Module, std::string> load_verified(std::span<const uint8_t> bytes, LoadOptions options = {});

}  // namespace kit::image
