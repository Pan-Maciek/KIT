#pragma once

#include <unordered_map>
#include "ir/ir.h"
#include "native/bundled.h"
#include "runtime/object.h"

namespace kit {

inline const KitNativeSymbol* c_symbol(const std::string& name) {
  static const auto symbols = [] {
    std::unordered_map<std::string, const KitNativeSymbol*> result;
    for (auto s = kit_native_symbols; s->name; ++s) result.emplace(s->name, s);
    // Bundled signatures remain authoritative when a project also references them.
    for (auto s = kit_project_symbols; s->name; ++s) result.emplace(s->name, s);
    return result;
  }();
  auto it = symbols.find(name);
  return it == symbols.end() ? nullptr : it->second;
}

// Only exact scalar types and borrowed NativeBuffers match. In particular a nullable scalar is a different ABI.
inline char abi_code(const Type& t) {
  // A non-null NativeBuffer is passed as its payload pointer; only parameters may use it.
  if (t.is_class() && !t.is_nullable() && t.class_name() == kNativeBufferName) return 'b';
  if (t == Type::i32()) return 'i';
  if (t == Type::u32()) return 'I';
  if (t == Type::i64()) return 'l';
  if (t == Type::u64()) return 'L';
  if (t == Type::f64()) return 'd';
  if (t == Type::void_()) return 'v';
  return '?';
}

inline std::string binding_error(const Function& fn) {
  if (fn.binding_kind == BindingKind::Intrinsic) {
    if (fn.binding_name != "exit") return "unknown intrinsic '" + fn.binding_name + "'";
    if (fn.num_params != 1 || fn.regs[0].type != Type::i32() || !fn.ret.is_void())
      return "intrinsic 'exit' requires (i32): void";
  } else if (fn.binding_kind == BindingKind::C) {
    auto symbol = c_symbol(fn.binding_name);
    if (!symbol) return "unresolved C symbol '" + fn.binding_name + "'";
    std::string sig(1, abi_code(fn.ret));
    for (const auto& reg : fn.params()) sig += abi_code(reg.type);
    if (sig != symbol->signature) return "signature mismatch for C symbol '" + fn.binding_name + "'";
  }
  return {};
}

}  // namespace kit
