#pragma once

// Helpers shared by the files that implement natives.

#include <expected>
#include <span>
#include <string>
#include <string_view>

#include "runtime/layout.h"
#include "vm/natives.h"

namespace kit {

// The first `len_val` bytes of a byte array argument. They are in the GC heap.
std::expected<std::string_view, std::string> byte_slice(Value arr_val, Value len_val, std::string_view what);

// A fresh Array<u8>, or ImmutableArray<u8>, holding `bytes`, which must not point
// into the GC heap: they are read after the allocation.
std::expected<Value, std::string> alloc_u8_array(NativeContext& ctx, std::string_view bytes,
                                                 ArrayKind kind = ArrayKind::Mutable);

}  // namespace kit
