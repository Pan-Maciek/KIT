#include "runtime/saved.h"

#include <algorithm>

namespace kit {

namespace {

constexpr std::size_t kParts = static_cast<std::size_t>(SavedPart::kCount);

struct Header {
  uint32_t magic, version;
  uint64_t abi;
  struct {
    uint32_t offset, size;
  } parts[kParts];
};

std::size_t align_up(std::size_t n, std::size_t to) { return (n + to - 1) / to * to; }

// What `ref_type` of a type is, in the bits of its head from kRefShift on. 0: it has none.
constexpr unsigned kNullableBit = 1u << 8, kWidthShift = 9, kRefShift = 16, kArrayShift = 20, kFallibleBit = 1u << 22;

}  // namespace

std::vector<uint8_t> SavedWriter::finish() const {
  Header h{kCodeMagic, kCodeVersion, runtime_abi(), {}};
  std::vector<uint8_t> out(sizeof h);
  for (std::size_t i = 0; i < kParts; ++i) {
    // Written to where they are mapped, or executable: apart from the rest.
    const auto part = static_cast<SavedPart>(i);
    out.resize(align_up(out.size(), part == SavedPart::Literals || part == SavedPart::Table ? kSavedPage : 16));
    h.parts[i] = {static_cast<uint32_t>(out.size()), static_cast<uint32_t>(parts_[i].size())};
    out.insert(out.end(), parts_[i].begin(), parts_[i].end());
    if (part == SavedPart::Table) out.resize(align_up(out.size(), kSavedPage));
  }
  std::memcpy(out.data(), &h, sizeof h);
  return out;
}

std::expected<std::unique_ptr<Saved>, std::string> Saved::open(std::span<const uint8_t> bytes, bool in_place) {
  Header h{};
  const auto incompatible = std::unexpected(std::string("incompatible code section"));
  if (bytes.size() < 2 * sizeof(uint32_t)) return std::unexpected("corrupt code section");
  std::memcpy(&h, bytes.data(), std::min(sizeof h, bytes.size()));
  if (h.magic != kCodeMagic || h.version != kCodeVersion) return incompatible;
  if (bytes.size() < sizeof h) return std::unexpected("corrupt code section");
  if (h.abi != runtime_abi()) return std::unexpected("the code section was made by another build of the runtime");
  auto saved = std::make_unique<Saved>();
  auto* base = const_cast<uint8_t*>(bytes.data());
  if (!in_place || reinterpret_cast<uintptr_t>(base) % kSavedPage != 0) {
    saved->copy_ = Reservation(bytes.size());
    base = saved->copy_.as<uint8_t>();
    std::memcpy(base, bytes.data(), bytes.size());
  }
  for (std::size_t i = 0; i < kParts; ++i) {
    const auto [offset, size] = h.parts[i];
    if (offset % 16 != 0 || offset > bytes.size() || size > bytes.size() - offset)
      return std::unexpected("corrupt code section");
    saved->parts_[i] = {base + offset, size};
  }
  return saved;
}

void TypeWriter::put_name(const std::string& name) {
  const auto [it, added] = name_at_.try_emplace(name, static_cast<uint32_t>(names.size()));
  if (added) names.insert(names.end(), name.begin(), name.end());
  stream.push_back(it->second);
  stream.push_back(static_cast<uint32_t>(name.size()));
}

uint32_t TypeWriter::add(Type t) {
  if (auto it = index_.find(t); it != index_.end()) return it->second;
  uint32_t head = static_cast<uint32_t>(t.kind) | (t.nullable ? kNullableBit : 0) | uint32_t{t.width} << kWidthShift;
  std::vector<uint32_t> parts;
  if (const RefType* r = t.ref_type) {
    head |= (static_cast<uint32_t>(r->kind) + 1) << kRefShift | static_cast<uint32_t>(r->array_kind) << kArrayShift |
            (r->fallible ? kFallibleBit : 0);
    switch (r->kind) {
      case RefType::Kind::Class:
      case RefType::Kind::Struct:
        for (Type a : r->args) parts.push_back(add(a));
        break;
      case RefType::Kind::String: break;
      case RefType::Kind::Array:
      case RefType::Kind::Byref:
      case RefType::Kind::Ptr: parts.push_back(add(r->elem)); break;
      case RefType::Kind::Param: parts.push_back(r->index); break;
      case RefType::Kind::Func:
        parts.push_back(add(r->ret));
        for (Type p : r->params) parts.push_back(add(p));
        break;
    }
  }
  stream.push_back(head);
  if (t.ref_type) {
    if (t.ref_type->kind == RefType::Kind::Class || t.ref_type->kind == RefType::Kind::Struct) put_name(t.ref_type->cls);
    stream.push_back(static_cast<uint32_t>(parts.size()));
    stream.insert(stream.end(), parts.begin(), parts.end());
  }
  const auto index = static_cast<uint32_t>(index_.size());
  index_.emplace(t, index);
  return index;
}

uint32_t TypeWriter::add_list(std::span<const Type> ts) {
  std::vector<uint32_t> list;
  for (Type t : ts) list.push_back(add(t));
  const auto at = static_cast<uint32_t>(lists.size());
  lists.insert(lists.end(), list.begin(), list.end());
  return at;
}

std::vector<Type> read_types(std::span<const uint32_t> in, std::span<const char> names) {
  std::vector<Type> out;
  std::vector<Type> parts;
  for (std::size_t at = 0; at < in.size();) {
    const uint32_t head = in[at++];
    Type t(static_cast<TypeKind>(head & 0xFF));
    if (const uint32_t ref = head >> kRefShift & 0xF) {
      const auto kind = static_cast<RefType::Kind>(ref - 1);
      std::string_view name;
      if (kind == RefType::Kind::Class || kind == RefType::Kind::Struct) {
        name = {names.data() + in[at], in[at + 1]};
        at += 2;
      }
      const std::span<const uint32_t> of = in.subspan(at + 1, in[at]);
      at += 1 + of.size();
      parts.clear();
      if (kind != RefType::Kind::Param)
        for (uint32_t p : of) parts.push_back(out[p]);
      switch (kind) {
        case RefType::Kind::Class: t = Type::ref_class(name, parts); break;
        case RefType::Kind::Struct: t = Type::struct_(name, parts); break;
        case RefType::Kind::String: t = Type::ref_string(); break;
        case RefType::Kind::Array: t = Type::ref_array(parts[0], static_cast<ArrayKind>(head >> kArrayShift & 3)); break;
        case RefType::Kind::Byref: t = Type::byref(parts[0]); break;
        case RefType::Kind::Ptr: t = Type::ptr(parts[0]); break;
        case RefType::Kind::Param: t = Type::param(of[0]); break;
        case RefType::Kind::Func:
          t = Type::ref_func(std::span(parts).subspan(1), parts[0], (head & kFallibleBit) != 0);
          break;
      }
    }
    t.nullable = (head & kNullableBit) != 0;
    t.width = static_cast<uint8_t>(head >> kWidthShift & 0x7F);
    out.push_back(t);
  }
  return out;
}

}  // namespace kit
