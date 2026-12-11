#include "jit/precompiled.h"

#include <cstring>

namespace kit {

namespace {

// Native byte order: the reader is the same build as the writer.
void put(std::vector<uint8_t>& out, uint32_t v) {
  const auto* p = reinterpret_cast<const uint8_t*>(&v);
  out.insert(out.end(), p, p + sizeof v);
}

bool get(std::span<const uint8_t>& in, uint32_t& v) {
  if (in.size() < sizeof v) return false;
  std::memcpy(&v, in.data(), sizeof v);
  in = in.subspan(sizeof v);
  return true;
}

}  // namespace

std::vector<uint8_t> write_code(std::span<const CompiledBody> bodies) {
  std::vector<uint8_t> out;
  put(out, static_cast<uint32_t>(bodies.size()));
  for (const CompiledBody& b : bodies) {
    put(out, b.fn_index);
    put(out, static_cast<uint32_t>(b.code.size()));
    put(out, static_cast<uint32_t>(b.relocs.size()));
    for (const Reloc& r : b.relocs) {
      put(out, r.offset);
      put(out, static_cast<uint32_t>(r.kind));
      put(out, r.a);
      put(out, r.b);
    }
    out.insert(out.end(), b.code.begin(), b.code.end());
  }
  return out;
}

std::expected<std::vector<CompiledBody>, std::string> read_code(std::span<const uint8_t> bytes) {
  const auto corrupt = std::unexpected(std::string("corrupt code section"));
  uint32_t count = 0;
  if (!get(bytes, count) || count > bytes.size() / 12) return corrupt;
  std::vector<CompiledBody> bodies(count);
  for (CompiledBody& b : bodies) {
    uint32_t code_size = 0, nrelocs = 0;
    if (!get(bytes, b.fn_index) || !get(bytes, code_size) || !get(bytes, nrelocs)) return corrupt;
    if (nrelocs > bytes.size() / 16) return corrupt;
    b.relocs.resize(nrelocs);
    for (Reloc& r : b.relocs) {
      uint32_t kind = 0;
      if (!get(bytes, r.offset) || !get(bytes, kind) || !get(bytes, r.a) || !get(bytes, r.b)) return corrupt;
      if (kind > static_cast<uint32_t>(RelocKind::Helper) || code_size < 8 || r.offset > code_size - 8) return corrupt;
      r.kind = static_cast<RelocKind>(kind);
    }
    if (code_size > bytes.size()) return corrupt;
    b.code.assign(bytes.begin(), bytes.begin() + code_size);
    bytes = bytes.subspan(code_size);
  }
  return bodies;
}

}  // namespace kit
