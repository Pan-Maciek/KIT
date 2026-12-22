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

// The direct form of a native, which compiled code calls without boxing its arguments. It must not
// allocate, raise or enter Kit code. `args` are the raw argument slots. When `failed` is nonzero the
// call is repeated through `NativeEntry::fn`, which reports the error.
struct LeafResult {
  uint64_t value;
  uint64_t failed;
};
using LeafFn = LeafResult (*)(Vm& vm, const uint64_t* args);

struct NativeEntry {
  std::vector<Type> params;
  Type ret;
  NativeFn fn = nullptr;
  LeafFn leaf = nullptr;
};

// Registers all built-in `kit.rt.*` native functions into `out`.
void register_builtin_natives(std::unordered_map<std::string, NativeEntry>& out);

// The natives of the compiler daemon (vm/daemon_natives.cpp).
void register_daemon_natives(std::unordered_map<std::string, NativeEntry>& out);

}  // namespace kit
