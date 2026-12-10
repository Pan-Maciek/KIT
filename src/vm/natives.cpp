#include "vm/natives.h"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <limits>
#include <string>

#include "ir/printer.h"
#include "ir/string_literal.h"
#include "runtime/heap.h"
#include "runtime/layout.h"
#include "runtime/object.h"
#include "vm/interpreter.h"

namespace kit {

namespace {

std::expected<std::string_view, std::string> byte_slice(Value arr_val, Value len_val, std::string_view what) {
  auto* arr = static_cast<ArrayObject*>(reinterpret_cast<Object*>(arr_val.bits));
  if (!arr) return std::unexpected(std::format("null byte array in '{}'", what));
  int32_t len = len_val.as_i32();
  if (len < 0 || static_cast<uint32_t>(len) > arr->length)
    return std::unexpected(std::format("invalid length {} for array of length {} in '{}'", len, arr->length, what));
  return std::string_view(reinterpret_cast<const char*>(arr->data()), static_cast<std::size_t>(len));
}

std::expected<Value, std::string> alloc_u8_array(NativeContext& ctx, std::string_view bytes) {
  if (bytes.size() > static_cast<std::size_t>(std::numeric_limits<int32_t>::max()))
    return std::unexpected("byte array exceeds maximum length");
  ArrayObject* arr = ctx.heap.alloc_array(ctx.types.u8_array_mt(), static_cast<uint32_t>(bytes.size()));
  if (!arr)
    return std::unexpected(
        std::format("out of memory (live data exceeds the heap limit of {} bytes)", ctx.heap.options().max_size));
  if (!bytes.empty()) std::memcpy(arr->data(), bytes.data(), bytes.size());
  return Value{Type::ref_array(Type::u8()), reinterpret_cast<uint64_t>(arr)};
}

// kit.rt.stdoutWrite(%bytes: ref<u8[]>, %len: i32)
std::expected<Value, std::string> rt_stdout_write(NativeContext& ctx, std::span<const Value> args) {
  auto sv = byte_slice(args[0], args[1], "kit.rt.stdoutWrite");
  if (!sv) return std::unexpected(sv.error());
  ctx.interp.write_stdout(*sv);
  return Value{Type::void_(), 0};
}

// kit.rt.stderrWrite(%bytes: ref<u8[]>, %len: i32)
std::expected<Value, std::string> rt_stderr_write(NativeContext& ctx, std::span<const Value> args) {
  auto sv = byte_slice(args[0], args[1], "kit.rt.stderrWrite");
  if (!sv) return std::unexpected(sv.error());
  ctx.interp.write_stderr(*sv);
  return Value{Type::void_(), 0};
}

// kit.rt.readFile(%path: ref<u8[]>, %pathLen: i32): ref<u8[]>
// Returns null if the file cannot be opened or read.
std::expected<Value, std::string> rt_read_file(NativeContext& ctx, std::span<const Value> args) {
  auto path_sv = byte_slice(args[0], args[1], "kit.rt.readFile");
  if (!path_sv) return std::unexpected(path_sv.error());
  std::string path(*path_sv);  // copied before any heap allocation
  // ifstream opens a directory on Linux, and tellg() then reports a huge size
  // (PTRDIFF_MAX), so guard for regular files before trusting the size.
  std::error_code ec;
  if (!std::filesystem::is_regular_file(path, ec)) return Value{Type::ref_array(Type::u8()), 0};
  std::ifstream f(path, std::ios::binary | std::ios::ate);
  if (!f) return Value{Type::ref_array(Type::u8()), 0};
  auto end = f.tellg();
  if (end < 0) return Value{Type::ref_array(Type::u8()), 0};
  std::size_t size = static_cast<std::size_t>(end);
  if (size > static_cast<std::size_t>(std::numeric_limits<int32_t>::max()))
    return std::unexpected(std::format("file '{}' is too large to read into a ByteArray", path));
  std::string buf(size, '\0');
  f.seekg(0, std::ios::beg);
  if (size > 0 && !f.read(buf.data(), static_cast<std::streamsize>(size)))
    return Value{Type::ref_array(Type::u8()), 0};
  return alloc_u8_array(ctx, buf);
}

// kit.rt.writeFile(%path: ref<u8[]>, %pathLen: i32, %data: ref<u8[]>, %dataLen: i32): bool
std::expected<Value, std::string> rt_write_file(NativeContext&, std::span<const Value> args) {
  auto path_sv = byte_slice(args[0], args[1], "kit.rt.writeFile");
  if (!path_sv) return std::unexpected(path_sv.error());
  auto data_sv = byte_slice(args[2], args[3], "kit.rt.writeFile");
  if (!data_sv) return std::unexpected(data_sv.error());
  std::string path(*path_sv);
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  if (!f) return Value::of_bool(false);
  if (!data_sv->empty()) f.write(data_sv->data(), static_cast<std::streamsize>(data_sv->size()));
  return Value::of_bool(static_cast<bool>(f));
}

// kit.rt.exit(%code: i32)
std::expected<Value, std::string> rt_exit(NativeContext& ctx, std::span<const Value> args) {
  ctx.interp.request_exit(args[0].as_i32());
  return Value{Type::void_(), 0};
}

// kit.rt.panic(%msg: ref<u8[]>, %len: i32): fails with the message (until exceptions exist)
std::expected<Value, std::string> rt_panic(NativeContext&, std::span<const Value> args) {
  auto sv = byte_slice(args[0], args[1], "kit.rt.panic");
  if (!sv) return std::unexpected(sv.error());
  return std::unexpected(std::string(*sv));
}

// kit.rt.doubleToBytes(%d: f64): ref<u8[]>
std::expected<Value, std::string> rt_double_to_bytes(NativeContext& ctx, std::span<const Value> args) {
  std::string s = format_f64(args[0].as_f64());
  return alloc_u8_array(ctx, s);
}

// kit.rt.parseDouble(%bytes: ref<u8[]>, %len: i32): f64
// Returns NaN if the bytes are not a valid finite/inf/nan decimal double.
std::expected<Value, std::string> rt_parse_double(NativeContext&, std::span<const Value> args) {
  auto sv = byte_slice(args[0], args[1], "kit.rt.parseDouble");
  if (!sv) return std::unexpected(sv.error());
  double d = std::numeric_limits<double>::quiet_NaN();
  auto [p, ec] = std::from_chars(sv->data(), sv->data() + sv->size(), d);
  if (ec != std::errc() || p != sv->data() + sv->size())
    return Value::of_f64(std::numeric_limits<double>::quiet_NaN());
  return Value::of_f64(d);
}

// kit.rt.stringBytes(%s: ref<String>): ref<u8[]>
// Copies the UTF-8 bytes of `s` into a fresh u8[] (with a trailing NUL byte at [len]).
std::expected<Value, std::string> rt_string_bytes(NativeContext& ctx, std::span<const Value> args) {
  auto* raw = static_cast<StringObject*>(reinterpret_cast<Object*>(args[0].bits));
  if (!raw) return std::unexpected("null reference in 'kit.rt.stringBytes'");
  HandleScope scope(ctx.heap);
  Handle<StringObject> str(ctx.heap, raw);
  uint32_t len = str->byte_length;
  ArrayObject* arr = ctx.heap.alloc_array(ctx.types.u8_array_mt(), len + 1);
  if (!arr)
    return std::unexpected(
        std::format("out of memory (live data exceeds the heap limit of {} bytes)", ctx.heap.options().max_size));
  if (len > 0) std::memcpy(arr->data(), str->view().data(), len);
  // trailing byte at arr->data()[len] is already 0 (zeroed by alloc_array)
  return Value{Type::ref_array(Type::u8()), reinterpret_cast<uint64_t>(arr)};
}

// kit.rt.stringFromBytes(%bytes: ref<u8[]>, %len: i32): ref<String>
// Validates UTF-8; returns null if invalid.
std::expected<Value, std::string> rt_string_from_bytes(NativeContext& ctx, std::span<const Value> args) {
  auto* raw = static_cast<ArrayObject*>(reinterpret_cast<Object*>(args[0].bits));
  if (!raw) return std::unexpected("null byte array in 'kit.rt.stringFromBytes'");
  int32_t len = args[1].as_i32();
  if (len < 0 || static_cast<uint32_t>(len) > raw->length)
    return std::unexpected(std::format("invalid length {} for array of length {} in 'kit.rt.stringFromBytes'", len,
                                       raw->length));
  std::string_view sv(reinterpret_cast<const char*>(raw->data()), static_cast<std::size_t>(len));
  if (!is_valid_utf8(sv)) return Value{Type::ref_string(), 0};
  // Copy into a stack/heap string before allocating on the GC heap (since
  // alloc_string may collect and move `raw`).
  std::string copy(sv);
  StringObject* s = ctx.heap.alloc_string(ctx.types.string_mt(), copy);
  if (!s)
    return std::unexpected(
        std::format("out of memory (live data exceeds the heap limit of {} bytes)", ctx.heap.options().max_size));
  return Value{Type::ref_string(), reinterpret_cast<uint64_t>(s)};
}

}  // namespace

void register_builtin_natives(std::unordered_map<std::string, NativeEntry>& out) {
  Type u8arr = Type::ref_array(Type::u8());
  Type str = Type::ref_string();
  out.emplace("kit.rt.stdoutWrite", NativeEntry{{u8arr, Type::i32()}, Type::void_(), rt_stdout_write});
  out.emplace("kit.rt.stderrWrite", NativeEntry{{u8arr, Type::i32()}, Type::void_(), rt_stderr_write});
  out.emplace("kit.rt.readFile", NativeEntry{{u8arr, Type::i32()}, u8arr, rt_read_file});
  out.emplace("kit.rt.writeFile", NativeEntry{{u8arr, Type::i32(), u8arr, Type::i32()}, Type::bool_(), rt_write_file});
  out.emplace("kit.rt.exit", NativeEntry{{Type::i32()}, Type::void_(), rt_exit});
  out.emplace("kit.rt.panic", NativeEntry{{u8arr, Type::i32()}, Type::void_(), rt_panic});
  out.emplace("kit.rt.doubleToBytes", NativeEntry{{Type::f64()}, u8arr, rt_double_to_bytes});
  out.emplace("kit.rt.parseDouble", NativeEntry{{u8arr, Type::i32()}, Type::f64(), rt_parse_double});
  out.emplace("kit.rt.stringBytes", NativeEntry{{str}, u8arr, rt_string_bytes});
  out.emplace("kit.rt.stringFromBytes", NativeEntry{{u8arr, Type::i32()}, str, rt_string_from_bytes});
}

}  // namespace kit
