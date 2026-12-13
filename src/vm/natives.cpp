#include "vm/natives.h"

#include <algorithm>
#include <bit>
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
#include "vm/vm.h"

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

// A fresh Array<u8>, or ImmutableArray<u8>, holding `bytes`.
std::expected<Value, std::string> alloc_u8_array(NativeContext& ctx, std::string_view bytes,
                                                 ArrayKind kind = ArrayKind::Mutable) {
  if (bytes.size() > static_cast<std::size_t>(std::numeric_limits<int32_t>::max()))
    return std::unexpected("byte array exceeds maximum length");
  const MethodTable* mt = kind == ArrayKind::Immutable ? ctx.types.u8_immutable_array_mt() : ctx.types.u8_array_mt();
  ArrayObject* arr = ctx.heap.alloc_array(mt, static_cast<uint32_t>(bytes.size()));
  if (!arr)
    return std::unexpected(
        std::format("out of memory (live data exceeds the heap limit of {} bytes)", ctx.heap.options().max_size));
  if (!bytes.empty()) std::memcpy(arr->data(), bytes.data(), bytes.size());
  return Value{Type::ref_array(Type::u8(), kind), reinterpret_cast<uint64_t>(arr)};
}

// kit.rt.stdoutWrite(%bytes: ref<ReadOnlyArray<u8>>, %len: i32)
std::expected<Value, std::string> rt_stdout_write(NativeContext& ctx, std::span<const Value> args) {
  auto sv = byte_slice(args[0], args[1], "kit.rt.stdoutWrite");
  if (!sv) return std::unexpected(sv.error());
  ctx.vm.write_stdout(*sv);
  return Value{Type::void_(), 0};
}

// kit.rt.stderrWrite(%bytes: ref<ReadOnlyArray<u8>>, %len: i32)
std::expected<Value, std::string> rt_stderr_write(NativeContext& ctx, std::span<const Value> args) {
  auto sv = byte_slice(args[0], args[1], "kit.rt.stderrWrite");
  if (!sv) return std::unexpected(sv.error());
  ctx.vm.write_stderr(*sv);
  return Value{Type::void_(), 0};
}

// kit.rt.readFile(%path: ref<ReadOnlyArray<u8>>, %pathLen: i32): ref<Array<u8>?>
// Returns null if the file cannot be opened or read.
std::expected<Value, std::string> rt_read_file(NativeContext& ctx, std::span<const Value> args) {
  auto path_sv = byte_slice(args[0], args[1], "kit.rt.readFile");
  if (!path_sv) return std::unexpected(path_sv.error());
  std::string path(*path_sv);  // copied before any heap allocation
  // ifstream opens a directory on Linux, and tellg() then reports a huge size
  // (PTRDIFF_MAX), so guard for regular files before trusting the size.
  std::error_code ec;
  if (!std::filesystem::is_regular_file(path, ec)) return Value{Type::ref_array(Type::u8()).or_null(), 0};
  std::ifstream f(path, std::ios::binary | std::ios::ate);
  if (!f) return Value{Type::ref_array(Type::u8()).or_null(), 0};
  auto end = f.tellg();
  if (end < 0) return Value{Type::ref_array(Type::u8()).or_null(), 0};
  std::size_t size = static_cast<std::size_t>(end);
  if (size > static_cast<std::size_t>(std::numeric_limits<int32_t>::max()))
    return std::unexpected(std::format("file '{}' is too large to read into a Array<Byte>", path));
  std::string buf(size, '\0');
  f.seekg(0, std::ios::beg);
  if (size > 0 && !f.read(buf.data(), static_cast<std::streamsize>(size)))
    return Value{Type::ref_array(Type::u8()).or_null(), 0};
  return alloc_u8_array(ctx, buf);
}

// kit.rt.writeFile(%path: ref<ReadOnlyArray<u8>>, %pathLen: i32, %data: ref<ReadOnlyArray<u8>>, %dataLen: i32): bool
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

// kit.rt.fileKind(%path: ref<ReadOnlyArray<u8>>, %pathLen: i32): i32
// 1: a regular file, 2: a directory, 3: something else, 0: nothing there (or
// it cannot be examined). Follows symlinks.
std::expected<Value, std::string> rt_file_kind(NativeContext&, std::span<const Value> args) {
  auto path_sv = byte_slice(args[0], args[1], "kit.rt.fileKind");
  if (!path_sv) return std::unexpected(path_sv.error());
  std::error_code ec;
  auto status = std::filesystem::status(std::string(*path_sv), ec);
  int32_t kind = 0;
  if (!ec && std::filesystem::exists(status))
    kind = std::filesystem::is_regular_file(status) ? 1 : std::filesystem::is_directory(status) ? 2 : 3;
  return Value{Type::i32(), static_cast<uint32_t>(kind)};
}

// kit.rt.listDir(%path: ref<ReadOnlyArray<u8>>, %pathLen: i32): ref<Array<u8>?>
// One record per entry, sorted by name: a kind byte ('d' a directory, 'f' a
// regular file or a symlink to one, 'o' anything else, including a symlink to
// a directory), the name, and a NUL byte. Null if `path` cannot be listed.
std::expected<Value, std::string> rt_list_dir(NativeContext& ctx, std::span<const Value> args) {
  namespace fs = std::filesystem;
  auto path_sv = byte_slice(args[0], args[1], "kit.rt.listDir");
  if (!path_sv) return std::unexpected(path_sv.error());
  std::vector<std::pair<std::string, char>> entries;
  std::error_code ec;
  for (fs::directory_iterator it(std::string(*path_sv), ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code type_ec;
    char kind = it->is_regular_file(type_ec) ? 'f' : it->is_directory(type_ec) && !it->is_symlink(type_ec) ? 'd' : 'o';
    entries.emplace_back(it->path().filename().string(), kind);
  }
  if (ec) return Value{Type::ref_array(Type::u8()).or_null(), 0};
  std::ranges::sort(entries);
  std::string out;
  for (const auto& [name, kind] : entries) {
    out += kind;
    out += name;
    out += '\0';
  }
  return alloc_u8_array(ctx, out);
}

// kit.rt.canonicalPath(%path: ref<ReadOnlyArray<u8>>, %pathLen: i32): ref<Array<u8>?>
// The absolute path with symlinks, "." and ".." resolved, as far as it exists
// (std::filesystem::weakly_canonical); null on error.
std::expected<Value, std::string> rt_canonical_path(NativeContext& ctx, std::span<const Value> args) {
  auto path_sv = byte_slice(args[0], args[1], "kit.rt.canonicalPath");
  if (!path_sv) return std::unexpected(path_sv.error());
  std::error_code ec;
  std::string out = std::filesystem::weakly_canonical(std::string(*path_sv), ec).string();
  if (ec) return Value{Type::ref_array(Type::u8()).or_null(), 0};
  return alloc_u8_array(ctx, out);
}

// kit.rt.exit(%code: i32)
std::expected<Value, std::string> rt_exit(NativeContext& ctx, std::span<const Value> args) {
  ctx.vm.request_exit(args[0].as_i32());
  return Value{Type::void_(), 0};
}

// kit.rt.panic(%msg: ref<ReadOnlyArray<u8>>, %len: i32): fails with the message (until exceptions exist)
std::expected<Value, std::string> rt_panic(NativeContext&, std::span<const Value> args) {
  auto sv = byte_slice(args[0], args[1], "kit.rt.panic");
  if (!sv) return std::unexpected(sv.error());
  return std::unexpected(std::string(*sv));
}

// kit.rt.doubleToBytes(%d: f64): ref<Array<u8>>
std::expected<Value, std::string> rt_double_to_bytes(NativeContext& ctx, std::span<const Value> args) {
  std::string s = format_f64(args[0].as_f64());
  return alloc_u8_array(ctx, s);
}

// kit.rt.doubleToBits(%d: f64): i64 — the 64-bit pattern of a double (the IR's
// i64 encoding of f64 constants).
std::expected<Value, std::string> rt_double_to_bits(NativeContext&, std::span<const Value> args) {
  return Value::of_i64(std::bit_cast<int64_t>(args[0].as_f64()));
}

// kit.rt.bitsToDouble(%bits: i64): f64 — inverse of doubleToBits.
std::expected<Value, std::string> rt_bits_to_double(NativeContext&, std::span<const Value> args) {
  return Value::of_f64(std::bit_cast<double>(args[0].as_i64()));
}

// kit.rt.parseDouble(%bytes: ref<ReadOnlyArray<u8>>, %len: i32): f64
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

// kit.rt.stringBytes(%s: ref<String>): ref<Array<u8>>
// Copies the UTF-8 bytes of `s` into a fresh Array<u8> (with a trailing NUL byte at [len]).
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

// kit.rt.stringFromBytes(%bytes: ref<ReadOnlyArray<u8>>, %len: i32): ref<String?>
// Validates UTF-8; returns null if invalid.
std::expected<Value, std::string> rt_string_from_bytes(NativeContext& ctx, std::span<const Value> args) {
  auto* raw = static_cast<ArrayObject*>(reinterpret_cast<Object*>(args[0].bits));
  if (!raw) return std::unexpected("null byte array in 'kit.rt.stringFromBytes'");
  int32_t len = args[1].as_i32();
  if (len < 0 || static_cast<uint32_t>(len) > raw->length)
    return std::unexpected(std::format("invalid length {} for array of length {} in 'kit.rt.stringFromBytes'", len,
                                       raw->length));
  std::string_view sv(reinterpret_cast<const char*>(raw->data()), static_cast<std::size_t>(len));
  if (!is_valid_utf8(sv)) return Value{Type::ref_string().or_null(), 0};
  // Copy into a stack/heap string before allocating on the GC heap (since
  // alloc_string may collect and move `raw`).
  std::string copy(sv);
  StringObject* s = ctx.heap.alloc_string(ctx.types.string_mt(), copy);
  if (!s)
    return std::unexpected(
        std::format("out of memory (live data exceeds the heap limit of {} bytes)", ctx.heap.options().max_size));
  return Value{Type::ref_string(), reinterpret_cast<uint64_t>(s)};
}

// Reflection, for `toString()` (std/Any.k).

// kit.rt.typeName(%o: ref<Any>): ref<ImmutableArray<u8>>
std::expected<Value, std::string> rt_type_name(NativeContext& ctx, std::span<const Value> args) {
  auto* o = reinterpret_cast<Object*>(args[0].bits);
  if (!o) return std::unexpected("null reference in 'kit.rt.typeName'");
  // (The name is not in the GC heap: allocating cannot move it.)
  return alloc_u8_array(ctx, o->mt()->name, ArrayKind::Immutable);
}

// One of the object's class's own fields, with its type in this instantiation.
struct Field {
  const Object* object = nullptr;
  Type type;
  uint32_t offset = 0;
};

// A Field of type void if the object has no field `index`.
std::expected<Field, std::string> field_of(NativeContext& ctx, std::span<const Value> args) {
  auto* o = reinterpret_cast<Object*>(args[0].bits);
  if (!o) return std::unexpected("null reference in field reflection");
  const MethodTable* mt = o->mt();
  int32_t index = args[1].as_i32();
  if (mt->class_index == kNoClass || index < 0 || static_cast<std::size_t>(index) >= mt->field_offsets.size())
    return Field{};
  Type declared = ctx.vm.module().classes[mt->class_index].fields[index].type;
  std::optional<Type> type = declared.subst(mt->type_args);
  if (!type) return std::unexpected("cannot resolve a field type in field reflection");
  return Field{o, *type, mt->field_offsets[index]};
}

// kit.rt.fieldKind(%o: ref<Any>, %index: i32): i32
std::expected<Value, std::string> rt_field_kind(NativeContext& ctx, std::span<const Value> args) {
  auto f = field_of(ctx, args);
  if (!f) return std::unexpected(f.error());
  switch (f->type.kind) {
    case TypeKind::Ref: return Value::of_i32(0);
    case TypeKind::I8:
    case TypeKind::U8:
    case TypeKind::I16:
    case TypeKind::U16:
    case TypeKind::I32:
    case TypeKind::U32:
    case TypeKind::I64:
    case TypeKind::U64:
    case TypeKind::Char: return Value::of_i32(1);
    case TypeKind::F64: return Value::of_i32(2);
    case TypeKind::Bool: return Value::of_i32(3);
    case TypeKind::Struct: return Value::of_i32(4);
    default: return Value::of_i32(-1);
  }
}

// kit.rt.fieldStructName(%o: ref<Any>, %index: i32): ref<ImmutableArray<u8>>
std::expected<Value, std::string> rt_field_struct_name(NativeContext& ctx, std::span<const Value> args) {
  auto f = field_of(ctx, args);
  if (!f) return std::unexpected(f.error());
  if (!f->type.is_struct()) return std::unexpected("not a struct field in 'kit.rt.fieldStructName'");
  return alloc_u8_array(ctx, f->type.struct_name(), ArrayKind::Immutable);
}

// kit.rt.fieldRef(%o: ref<Any>, %index: i32): ref<Any?>
std::expected<Value, std::string> rt_field_ref(NativeContext& ctx, std::span<const Value> args) {
  auto f = field_of(ctx, args);
  if (!f) return std::unexpected(f.error());
  if (f->type.kind != TypeKind::Ref) return std::unexpected("not a reference field in 'kit.rt.fieldRef'");
  return Value{Type::ref_class("Any").or_null(), f->object->load<uint64_t>(f->offset)};
}

// kit.rt.fieldLong(%o: ref<Any>, %index: i32): i64
// An integer, char or bool field (a u64 above the i64 range wraps).
std::expected<Value, std::string> rt_field_long(NativeContext& ctx, std::span<const Value> args) {
  auto f = field_of(ctx, args);
  if (!f) return std::unexpected(f.error());
  switch (f->type.kind) {
    case TypeKind::I32: return Value::of_i64(f->object->load<int32_t>(f->offset));
    case TypeKind::U64:
    case TypeKind::I64: return Value::of_i64(f->object->load<int64_t>(f->offset));
    case TypeKind::Char:
    case TypeKind::U32: return Value::of_i64(f->object->load<uint32_t>(f->offset));
    case TypeKind::I8: return Value::of_i64(f->object->load<int8_t>(f->offset));
    case TypeKind::I16: return Value::of_i64(f->object->load<int16_t>(f->offset));
    case TypeKind::U16: return Value::of_i64(f->object->load<uint16_t>(f->offset));
    case TypeKind::U8:
    case TypeKind::Bool: return Value::of_i64(f->object->load<uint8_t>(f->offset));
    default: return std::unexpected("not an integer field in 'kit.rt.fieldLong'");
  }
}

// kit.rt.fieldDouble(%o: ref<Any>, %index: i32): f64
std::expected<Value, std::string> rt_field_double(NativeContext& ctx, std::span<const Value> args) {
  auto f = field_of(ctx, args);
  if (!f) return std::unexpected(f.error());
  if (f->type.kind != TypeKind::F64) return std::unexpected("not a Double field in 'kit.rt.fieldDouble'");
  return Value::of_f64(f->object->load<double>(f->offset));
}

}  // namespace

void register_builtin_natives(std::unordered_map<std::string, NativeEntry>& out) {
  Type u8arr = Type::ref_array(Type::u8());
  Type u8arr_null = u8arr.or_null();
  Type u8view = Type::ref_array(Type::u8(), ArrayKind::ReadOnly);  // parameters that are only read
  Type str = Type::ref_string();
  out.emplace("kit.rt.stdoutWrite", NativeEntry{{u8view, Type::i32()}, Type::void_(), rt_stdout_write});
  out.emplace("kit.rt.stderrWrite", NativeEntry{{u8view, Type::i32()}, Type::void_(), rt_stderr_write});
  out.emplace("kit.rt.readFile", NativeEntry{{u8view, Type::i32()}, u8arr_null, rt_read_file});
  out.emplace("kit.rt.writeFile", NativeEntry{{u8view, Type::i32(), u8view, Type::i32()}, Type::bool_(), rt_write_file});
  out.emplace("kit.rt.fileKind", NativeEntry{{u8view, Type::i32()}, Type::i32(), rt_file_kind});
  out.emplace("kit.rt.listDir", NativeEntry{{u8view, Type::i32()}, u8arr_null, rt_list_dir});
  out.emplace("kit.rt.canonicalPath", NativeEntry{{u8view, Type::i32()}, u8arr_null, rt_canonical_path});
  out.emplace("kit.rt.exit", NativeEntry{{Type::i32()}, Type::void_(), rt_exit});
  out.emplace("kit.rt.panic", NativeEntry{{u8view, Type::i32()}, Type::void_(), rt_panic});
  out.emplace("kit.rt.doubleToBytes", NativeEntry{{Type::f64()}, u8arr, rt_double_to_bytes});
  out.emplace("kit.rt.doubleToBits", NativeEntry{{Type::f64()}, Type::i64(), rt_double_to_bits});
  out.emplace("kit.rt.bitsToDouble", NativeEntry{{Type::i64()}, Type::f64(), rt_bits_to_double});
  out.emplace("kit.rt.parseDouble", NativeEntry{{u8view, Type::i32()}, Type::f64(), rt_parse_double});
  out.emplace("kit.rt.stringBytes", NativeEntry{{str}, u8arr, rt_string_bytes});
  out.emplace("kit.rt.stringFromBytes", NativeEntry{{u8view, Type::i32()}, str.or_null(), rt_string_from_bytes});
  Type any = Type::ref_class("Any");
  out.emplace("kit.rt.typeName", NativeEntry{{any}, Type::ref_array(Type::u8(), ArrayKind::Immutable), rt_type_name});
  out.emplace("kit.rt.fieldKind", NativeEntry{{any, Type::i32()}, Type::i32(), rt_field_kind});
  out.emplace("kit.rt.fieldStructName",
              NativeEntry{{any, Type::i32()}, Type::ref_array(Type::u8(), ArrayKind::Immutable), rt_field_struct_name});
  out.emplace("kit.rt.fieldRef", NativeEntry{{any, Type::i32()}, any.or_null(), rt_field_ref});
  out.emplace("kit.rt.fieldLong", NativeEntry{{any, Type::i32()}, Type::i64(), rt_field_long});
  out.emplace("kit.rt.fieldDouble", NativeEntry{{any, Type::i32()}, Type::f64(), rt_field_double});
}

}  // namespace kit
