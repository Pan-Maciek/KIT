#include "vm/value.h"

#include <charconv>
#include <format>

#include "ir/printer.h"

namespace kit {

std::string Value::to_string() const {
  switch (type.kind) {
    case TypeKind::Void: return "void";
    case TypeKind::I32: return std::to_string(as_i32());
    case TypeKind::I64: return std::to_string(as_i64());
    case TypeKind::F64: return format_f64(as_f64());
    case TypeKind::Bool: return as_bool() ? "true" : "false";
    case TypeKind::U8:
    case TypeKind::U16:
    case TypeKind::U32:
    case TypeKind::Char: return std::to_string(static_cast<uint32_t>(bits));
    case TypeKind::I8:
    case TypeKind::I16: return std::to_string(as_i32());
    case TypeKind::U64: return std::to_string(bits);
    case TypeKind::Ref: return bits == 0 ? "null" : std::format("ref@{:#x}", bits);
    case TypeKind::Param:
    case TypeKind::Struct:
    case TypeKind::Byref: break;
    case TypeKind::Ptr: break;
  }
  return "?";
}

namespace {

template <typename T>
std::optional<T> parse_num(std::string_view s) {
  T v{};
  auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
  if (ec != std::errc() || p != s.data() + s.size()) return std::nullopt;
  return v;
}

}  // namespace

std::optional<Value> parse_value(Type t, std::string_view text) {
  switch (t.kind) {
    case TypeKind::I32:
      if (auto v = parse_num<int32_t>(text)) return Value::of_i32(*v);
      break;
    case TypeKind::I64:
      if (auto v = parse_num<int64_t>(text)) return Value::of_i64(*v);
      break;
    case TypeKind::F64:
      if (auto v = parse_num<double>(text)) return Value::of_f64(*v);
      break;
    case TypeKind::Bool:
      if (text == "true") return Value::of_bool(true);
      if (text == "false") return Value::of_bool(false);
      break;
    case TypeKind::Ref:
      if (text == "null") return Value{t, 0};
      break;
    case TypeKind::I8:
      if (auto v = parse_num<int8_t>(text)) return Value{t, static_cast<uint32_t>(int32_t{*v})};
      break;
    case TypeKind::U8:
      if (auto v = parse_num<uint8_t>(text)) return Value{t, *v};
      break;
    case TypeKind::I16:
      if (auto v = parse_num<int16_t>(text)) return Value{t, static_cast<uint32_t>(int32_t{*v})};
      break;
    case TypeKind::U16:
      if (auto v = parse_num<uint16_t>(text)) return Value{t, *v};
      break;
    case TypeKind::U32:
    case TypeKind::Char:
      if (auto v = parse_num<uint32_t>(text)) return Value{t, *v};
      break;
    case TypeKind::U64:
      if (auto v = parse_num<uint64_t>(text)) return Value{t, *v};
      break;
    case TypeKind::Void:
    case TypeKind::Param:
    case TypeKind::Struct:
    case TypeKind::Byref: break;
    case TypeKind::Ptr: break;
  }
  return std::nullopt;
}

}  // namespace kit
