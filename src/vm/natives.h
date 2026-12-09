#pragma once

// Runtime-implemented native functions (`extern fun` in IR).
//
// Built-in natives live under `kit.rt.*` and are registered statically in the
// runtime (no dlopen), backing SDK classes (Console, File, Process, Format,
// String) while keeping `kit build` executables self-contained.

#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "ir/type.h"
#include "vm/value.h"

namespace kit {

class Heap;
class Interpreter;
class TypeTable;

struct NativeContext {
  Interpreter& interp;
  Heap& heap;
  const TypeTable& types;
};

// A C++ handler for an `extern fun`. Must wrap any ref arguments held across
// a heap allocation in a Handle inside a HandleScope.
using NativeFn = std::expected<Value, std::string> (*)(NativeContext& ctx, std::span<const Value> args);

struct NativeEntry {
  std::vector<Type> params;
  Type ret;
  NativeFn fn = nullptr;
};

// Registers all built-in `kit.rt.*` native functions into `out`.
void register_builtin_natives(std::unordered_map<std::string, NativeEntry>& out);

}  // namespace kit
