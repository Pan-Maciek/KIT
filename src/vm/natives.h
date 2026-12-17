#pragma once

// Runtime-implemented native functions (`extern fun` in IR).
//
// Built-in natives live under `kit.rt.*` and are registered statically in the
// runtime (no dlopen), backing SDK classes (Console, File, Process, Format,
// String) while keeping `kit build` executables self-contained.

#include <cstdint>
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
class Vm;
class TypeTable;

// What a native's failure is beyond its message: compiled code raises the
// standard exception of that kind where one would be caught.
enum class NativeFault : uint8_t { None, Panic, OutOfBounds, Closed };

struct NativeContext {
  Vm& vm;
  Heap& heap;
  const TypeTable& types;
  NativeFault fault = NativeFault::None;  // set by a handler along with its error
};

// A C++ handler for an `extern fun`. `args` are copies, not roots: a collection
// does not update them. So a handler must not use a ref argument, or a pointer
// into the object it names, after an allocation: copy the bytes out first, or
// put the ref in a Handle inside a HandleScope and reread it from there.
using NativeFn = std::expected<Value, std::string> (*)(NativeContext& ctx, std::span<const Value> args);

struct NativeEntry {
  std::vector<Type> params;
  Type ret;
  NativeFn fn = nullptr;
};

// Registers all built-in `kit.rt.*` native functions into `out`.
void register_builtin_natives(std::unordered_map<std::string, NativeEntry>& out);

}  // namespace kit
