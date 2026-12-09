#pragma once

#include <bit>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "ir/type.h"

namespace kit {

// A typed 64-bit value crossing the VM boundary (arguments / results).
// Inside the interpreter values are untyped 64-bit slots; the canonical
// slot encoding is:
//   i32  zero-extended low 32 bits      i64  as-is
//   f64  IEEE bits (std::bit_cast)      bool 0 or 1
//   ref  pointer bits (0 = null)
struct Value {
  Type type;
  uint64_t bits = 0;

  static Value of_i32(int32_t v) { return {Type::i32(), static_cast<uint32_t>(v)}; }
  static Value of_i64(int64_t v) { return {Type::i64(), static_cast<uint64_t>(v)}; }
  static Value of_f64(double v) { return {Type::f64(), std::bit_cast<uint64_t>(v)}; }
  static Value of_bool(bool v) { return {Type::bool_(), v ? 1u : 0u}; }
  static Value null() { return {Type::ref(), 0}; }

  int32_t as_i32() const { return static_cast<int32_t>(static_cast<uint32_t>(bits)); }
  int64_t as_i64() const { return static_cast<int64_t>(bits); }
  double as_f64() const { return std::bit_cast<double>(bits); }
  bool as_bool() const { return bits != 0; }

  std::string to_string() const;
  bool operator==(const Value&) const = default;
};

// Parses a command-line argument as a value of type `t`.
std::optional<Value> parse_value(Type t, std::string_view text);

}  // namespace kit
