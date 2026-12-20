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

void put_str(std::vector<uint8_t>& out, std::string_view s) {
  put(out, static_cast<uint32_t>(s.size()));
  out.insert(out.end(), s.begin(), s.end());
}

bool get_str(std::span<const uint8_t>& in, std::string& s) {
  uint32_t n = 0;
  if (!get(in, n) || n > in.size()) return false;
  s.assign(reinterpret_cast<const char*>(in.data()), n);
  in = in.subspan(n);
  return true;
}

}  // namespace

std::vector<uint8_t> write_code(const CodeSection& section) {
  std::vector<uint8_t> out;
  put(out, kCodeMagic);
  put(out, kCodeVersion);
  put(out, static_cast<uint32_t>(section.blocks.size()));
  for (const CodeBlock& b : section.blocks) {
    put(out, static_cast<uint32_t>(b.code.size()));
    put(out, static_cast<uint32_t>(b.relocs.size()));
    for (const Reloc& r : b.relocs) {
      put(out, r.offset);
      put(out, static_cast<uint32_t>(r.kind));
      put(out, r.a);
      put(out, r.b);
    }
    out.insert(out.end(), b.code.begin(), b.code.end());
    put(out, static_cast<uint32_t>(b.handlers.size()));
    for (uint32_t offset : b.handlers) put(out, offset);
  }
  put(out, static_cast<uint32_t>(section.bodies.size()));
  for (const CompiledBody& b : section.bodies) {
    put(out, b.fn_index);
    put(out, static_cast<uint32_t>(b.args.size()));
    for (const std::string& arg : b.args) put_str(out, arg);
    put(out, b.block);
    put(out, static_cast<uint32_t>(b.slots.size()));
    for (const PoolSlot& s : b.slots) {
      put(out, static_cast<uint32_t>(s.kind));
      put(out, s.a);
      put(out, s.b);
    }
  }
  return out;
}

std::expected<CodeSection, std::string> read_code(std::span<const uint8_t> bytes) {
  const auto corrupt = std::unexpected(std::string("corrupt code section"));
  const auto incompatible = std::unexpected(std::string("incompatible code section"));
  uint32_t magic = 0, version = 0, count = 0;
  if (!get(bytes, magic)) return corrupt;
  if (magic != kCodeMagic) return incompatible;
  if (!get(bytes, version)) return corrupt;
  if (version != kCodeVersion) return incompatible;
  constexpr auto kLastKind = static_cast<uint32_t>(RelocKind::Helper);
  CodeSection section;
  if (!get(bytes, count) || count > bytes.size() / 8) return corrupt;
  section.blocks.resize(count);
  for (CodeBlock& b : section.blocks) {
    uint32_t code_size = 0, nrelocs = 0;
    if (!get(bytes, code_size) || !get(bytes, nrelocs)) return corrupt;
    if (nrelocs > bytes.size() / 16) return corrupt;
    if (code_size < 8) return corrupt;  // every relocation slot is 8 bytes; code is never shorter
    b.relocs.resize(nrelocs);
    for (Reloc& r : b.relocs) {
      uint32_t kind = 0;
      if (!get(bytes, r.offset) || !get(bytes, kind) || !get(bytes, r.a) || !get(bytes, r.b)) return corrupt;
      if (kind > kLastKind) return corrupt;
      if (r.offset > code_size - 8) return corrupt;
      r.kind = static_cast<RelocKind>(kind);
    }
    if (code_size == 0 || code_size > bytes.size()) return corrupt;
    b.code.assign(bytes.begin(), bytes.begin() + code_size);
    bytes = bytes.subspan(code_size);
    uint32_t nhandlers = 0;
    if (!get(bytes, nhandlers) || nhandlers > bytes.size() / 4) return corrupt;
    b.handlers.resize(nhandlers);
    for (uint32_t& offset : b.handlers)
      if (!get(bytes, offset) || offset >= code_size) return corrupt;
  }
  if (!get(bytes, count) || count > bytes.size() / 16) return corrupt;
  section.bodies.resize(count);
  std::vector<uint32_t> users(section.blocks.size(), 0);
  std::vector<uint8_t> pooled(section.blocks.size(), 0);
  for (CompiledBody& b : section.bodies) {
    uint32_t nargs = 0, nslots = 0;
    if (!get(bytes, b.fn_index) || !get(bytes, nargs) || nargs > bytes.size() / 4) return corrupt;
    b.args.resize(nargs);
    for (std::string& arg : b.args)
      if (!get_str(bytes, arg)) return corrupt;
    if (!get(bytes, b.block) || !get(bytes, nslots) || nslots > bytes.size() / 12) return corrupt;
    b.slots.resize(nslots);
    for (PoolSlot& s : b.slots) {
      uint32_t kind = 0;
      if (!get(bytes, kind) || !get(bytes, s.a) || !get(bytes, s.b) || kind >= kLastKind) return corrupt;
      s.kind = static_cast<RelocKind>(kind);
    }
    if (b.block == kNoCode) {
      if (nslots != 0) return corrupt;
      continue;
    }
    if (b.block >= section.blocks.size()) return corrupt;
    ++users[b.block];
    if (nslots != 0) pooled[b.block] = 1;
  }
  if (!bytes.empty()) return corrupt;
  // A block that several bodies run must not be patched for one of them, and
  // they must agree on the pool slots it reads.
  std::vector<int64_t> first_user(section.blocks.size(), -1);
  for (std::size_t bi = 0; bi < section.bodies.size(); ++bi) {
    const CompiledBody& b = section.bodies[bi];
    if (b.block == kNoCode) continue;
    if (first_user[b.block] < 0) first_user[b.block] = static_cast<int64_t>(bi);
    else {
      const auto& first = section.bodies[static_cast<std::size_t>(first_user[b.block])].slots;
      if (first.size() != b.slots.size()) return corrupt;
      for (std::size_t k = 0; k < first.size(); ++k)
        if (first[k].kind != b.slots[k].kind || first[k].a != b.slots[k].a || first[k].b != b.slots[k].b) return corrupt;
    }
  }
  for (std::size_t i = 0; i < section.blocks.size(); ++i) {
    if (users[i] == 0) return corrupt;
    if (users[i] == 1 && !pooled[i]) continue;
    for (const Reloc& r : section.blocks[i].relocs)
      if (r.kind != RelocKind::Helper) return corrupt;
  }
  return section;
}

}  // namespace kit
