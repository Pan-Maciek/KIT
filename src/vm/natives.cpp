#include "runtime/rapidhash.h"
#include "vm/natives.h"

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <format>
#include <fstream>
#include <limits>
#include <spawn.h>
#include <string>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#include <vector>

#include "image/exe.h"
#include "image/image.h"
#include "ir/printer.h"
#include "ir/string_literal.h"
#include "runtime/heap.h"
#include "runtime/layout.h"
#include "runtime/object.h"
#include "vm/native_util.h"
#include "vm/run.h"
#include "vm/vm.h"

extern char** environ;

namespace kit {

std::expected<std::string_view, std::string> byte_slice(Value arr_val, Value len_val, std::string_view what) {
  auto* arr = static_cast<ArrayObject*>(reinterpret_cast<Object*>(arr_val.bits));
  if (!arr) return std::unexpected(std::format("null byte array in '{}'", what));
  int32_t len = len_val.as_i32();
  if (len < 0 || static_cast<uint32_t>(len) > arr->length)
    return std::unexpected(std::format("invalid length {} for array of length {} in '{}'", len, arr->length, what));
  return std::string_view(reinterpret_cast<const char*>(arr->data()), static_cast<std::size_t>(len));
}

// A fresh Array<u8>, or ImmutableArray<u8>, holding `bytes`, which must not point
// into the GC heap: they are read after the allocation.
std::expected<Value, std::string> alloc_u8_array(NativeContext& ctx, std::string_view bytes,
                                                 ArrayKind kind) {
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

namespace {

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
// Returns null if the file cannot be opened or read, with the errno in
// `Vm::last_io_errno` (EISDIR for a directory, EINVAL for another special file);
// 0 after a success.
std::expected<Value, std::string> rt_read_file(NativeContext& ctx, std::span<const Value> args) {
  auto path_sv = byte_slice(args[0], args[1], "kit.rt.readFile");
  if (!path_sv) return std::unexpected(path_sv.error());
  std::string path(*path_sv);  // copied before any heap allocation
  const Value fail{Type::ref_array(Type::u8()).or_null(), 0};
  int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) {
    ctx.vm.last_io_errno = errno;
    return fail;
  }
  struct stat st {};
  if (::fstat(fd, &st) != 0) {
    ctx.vm.last_io_errno = errno;
    ::close(fd);
    return fail;
  }
  if (!S_ISREG(st.st_mode)) {
    ctx.vm.last_io_errno = S_ISDIR(st.st_mode) ? EISDIR : EINVAL;
    ::close(fd);
    return fail;
  }
  auto size = static_cast<std::uint64_t>(st.st_size);
  if (size > static_cast<std::uint64_t>(std::numeric_limits<int32_t>::max())) {
    ::close(fd);
    return std::unexpected(std::format("file '{}' is too large to read into a Array<Byte>", path));
  }
  std::string buf(static_cast<std::size_t>(size), '\0');
  std::size_t total = 0;
  while (total < buf.size()) {
    ssize_t r = ::read(fd, buf.data() + total, buf.size() - total);
    if (r < 0 && errno == EINTR) continue;
    if (r < 0) {
      ctx.vm.last_io_errno = errno;
      ::close(fd);
      return fail;
    }
    if (r == 0) break;  // the file shrank while it was read
    total += static_cast<std::size_t>(r);
  }
  ::close(fd);
  buf.resize(total);
  ctx.vm.last_io_errno = 0;
  return alloc_u8_array(ctx, buf);
}

// kit.rt.writeFile(%path: ref<ReadOnlyArray<u8>>, %pathLen: i32, %data: ref<ReadOnlyArray<u8>>, %dataLen: i32): bool
// False on failure, with the errno in `Vm::last_io_errno`; 0 after a success.
std::expected<Value, std::string> rt_write_file(NativeContext& ctx, std::span<const Value> args) {
  auto path_sv = byte_slice(args[0], args[1], "kit.rt.writeFile");
  if (!path_sv) return std::unexpected(path_sv.error());
  auto data_sv = byte_slice(args[2], args[3], "kit.rt.writeFile");
  if (!data_sv) return std::unexpected(data_sv.error());
  std::string path(*path_sv);
  int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
  if (fd < 0) {
    ctx.vm.last_io_errno = errno;
    return Value::of_bool(false);
  }
  std::size_t total = 0;
  while (total < data_sv->size()) {
    ssize_t w = ::write(fd, data_sv->data() + total, data_sv->size() - total);
    if (w < 0 && errno == EINTR) continue;
    if (w <= 0) {
      ctx.vm.last_io_errno = w < 0 ? errno : EIO;
      ::close(fd);
      return Value::of_bool(false);
    }
    total += static_cast<std::size_t>(w);
  }
  if (::close(fd) != 0) {
    ctx.vm.last_io_errno = errno;
    return Value::of_bool(false);
  }
  ctx.vm.last_io_errno = 0;
  return Value::of_bool(true);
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
// a directory), the name, and a NUL byte. Null if `path` cannot be listed, with
// the errno in `Vm::last_io_errno` (ENOTDIR for a regular file); 0 after a success.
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
  if (ec) {
    ctx.vm.last_io_errno = ec.value();
    return Value{Type::ref_array(Type::u8()).or_null(), 0};
  }
  ctx.vm.last_io_errno = 0;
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
// (std::filesystem::weakly_canonical); null on error, with the errno in
// `Vm::last_io_errno`; 0 after a success.
std::expected<Value, std::string> rt_canonical_path(NativeContext& ctx, std::span<const Value> args) {
  auto path_sv = byte_slice(args[0], args[1], "kit.rt.canonicalPath");
  if (!path_sv) return std::unexpected(path_sv.error());
  std::error_code ec;
  std::string out = std::filesystem::weakly_canonical(std::string(*path_sv), ec).string();
  if (ec) {
    ctx.vm.last_io_errno = ec.value();
    return Value{Type::ref_array(Type::u8()).or_null(), 0};
  }
  ctx.vm.last_io_errno = 0;
  return alloc_u8_array(ctx, out);
}

// kit.rt.lastIoError(): i32
// The kind of the failure the last readFile / writeFile / listDir / canonicalPath
// of this Vm recorded: 0 none, 1 not found, 2 permission denied, 3 is a
// directory, 4 not a directory, 5 anything else.
std::expected<Value, std::string> rt_last_io_error(NativeContext& ctx, std::span<const Value>) {
  int32_t kind = 0;
  switch (ctx.vm.last_io_errno) {
    case 0: kind = 0; break;
    case ENOENT: kind = 1; break;
    case EACCES:
    case EPERM: kind = 2; break;
    case EISDIR: kind = 3; break;
    case ENOTDIR: kind = 4; break;
    default: kind = 5; break;
  }
  return Value{Type::i32(), static_cast<uint32_t>(kind)};
}

// kit.rt.lastIoErrorMessage(): ref<String>
// strerror of the same errno.
std::expected<Value, std::string> rt_last_io_error_message(NativeContext& ctx, std::span<const Value>) {
  std::string msg = ctx.vm.last_io_errno == 0 ? "no error" : std::strerror(ctx.vm.last_io_errno);
  StringObject* s = ctx.heap.alloc_string(ctx.types.string_mt(), msg);
  if (!s)
    return std::unexpected(
        std::format("out of memory (live data exceeds the heap limit of {} bytes)", ctx.heap.options().max_size));
  return Value{Type::ref_string(), reinterpret_cast<uint64_t>(s)};
}

// kit.rt.panic(%msg: ref<ReadOnlyArray<u8>>, %len: i32): fails with the message, as a PanicException
std::expected<Value, std::string> rt_panic(NativeContext& ctx, std::span<const Value> args) {
  auto sv = byte_slice(args[0], args[1], "kit.rt.panic");
  if (!sv) return std::unexpected(sv.error());
  ctx.fault = NativeFault::Panic;
  return std::unexpected(std::string(*sv));
}

// kit.rt.indexOutOfBounds(%msg: ref<ReadOnlyArray<u8>>, %len: i32): the same, as an IndexOutOfBoundsException
std::expected<Value, std::string> rt_out_of_bounds(NativeContext& ctx, std::span<const Value> args) {
  auto sv = byte_slice(args[0], args[1], "kit.rt.indexOutOfBounds");
  if (!sv) return std::unexpected(sv.error());
  ctx.fault = NativeFault::OutOfBounds;
  return std::unexpected(std::string(*sv));
}

// kit.rt.doubleToBytes(%d: f64): ref<Array<u8>>
std::expected<Value, std::string> rt_double_to_bytes(NativeContext& ctx, std::span<const Value> args) {
  std::string s = format_f64(args[0].as_f64());
  return alloc_u8_array(ctx, s);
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

// kit.rt.parseDoubleStrict(%bytes: ref<ReadOnlyArray<u8>>, %len: i32): f64
// The whole text must be a decimal double (an optional sign, digits with an
// optional fraction and exponent, or inf / nan). The outcome is left in
// `Vm::last_parse_status` for kit.rt.lastParseStatus: 0 ok, 1 not a number, 2 out
// of range (the value is then +-infinity). A value below the smallest double
// underflows to 0 (or a subnormal) without an error.
std::expected<Value, std::string> rt_parse_double_strict(NativeContext& ctx, std::span<const Value> args) {
  auto sv = byte_slice(args[0], args[1], "kit.rt.parseDoubleStrict");
  if (!sv) return std::unexpected(sv.error());
  const char* first = sv->data();
  const char* last = first + sv->size();
  bool negative = false;
  if (first != last && (*first == '+' || *first == '-')) {
    negative = *first == '-';
    ++first;
  }
  // from_chars takes a '-' of its own: a second sign ("+-1", "--1") is not valid.
  double d = 0.0;
  bool second_sign = first != last && *first == '-';
  auto [p, ec] = first == last || second_sign ? std::from_chars_result{first, std::errc::invalid_argument}
                                              : std::from_chars(first, last, d);
  ctx.vm.last_parse_status = 0;
  if (ec == std::errc::result_out_of_range && p == last) {
    // Overflow or underflow: strtod tells them apart (huge value or zero).
    std::string copy(first, last);
    d = std::strtod(copy.c_str(), nullptr);
    if (std::isinf(d)) ctx.vm.last_parse_status = 2;
  } else if (ec != std::errc() || p != last) {
    ctx.vm.last_parse_status = 1;
    d = 0.0;
  }
  return Value::of_f64(negative ? -d : d);
}

// kit.rt.lastParseStatus(): i32 — the outcome of the last kit.rt.parseDoubleStrict.
std::expected<Value, std::string> rt_last_parse_status(NativeContext& ctx, std::span<const Value>) {
  return Value{Type::i32(), static_cast<uint32_t>(ctx.vm.last_parse_status)};
}

// kit.rt.stringBytes(%s: ref<String>): ref<Array<u8>>
// Copies the UTF-8 bytes of `s` into a fresh Array<u8> of exactly the string's byte length (no terminator).
std::expected<Value, std::string> rt_string_bytes(NativeContext& ctx, std::span<const Value> args) {
  auto* raw = static_cast<StringObject*>(reinterpret_cast<Object*>(args[0].bits));
  if (!raw) return std::unexpected("null reference in 'kit.rt.stringBytes'");
  HandleScope scope(ctx.heap);
  Handle<StringObject> str(ctx.heap, raw);
  const uint32_t len = static_cast<uint32_t>(ctx.types.string_view(str.get()).size());
  ArrayObject* arr = ctx.heap.alloc_array(ctx.types.u8_array_mt(), len);  // the allocation may move the string
  if (!arr)
    return std::unexpected(
        std::format("out of memory (live data exceeds the heap limit of {} bytes)", ctx.heap.options().max_size));
  if (len > 0) std::memcpy(arr->data(), ctx.types.string_view(str.get()).data(), len);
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

// kit.rt.selfExePath(): ref<Array<u8>>
std::expected<Value, std::string> rt_self_exe_path(NativeContext& ctx, std::span<const Value>) {
  return alloc_u8_array(ctx, image::self_exe_path());
}

// kit.rt.fileSize(%path: ref<ReadOnlyArray<u8>>, %pathLen: i32): i64
std::expected<Value, std::string> rt_file_size(NativeContext&, std::span<const Value> args) {
  auto path_sv = byte_slice(args[0], args[1], "kit.rt.fileSize");
  if (!path_sv) return std::unexpected(path_sv.error());
  std::string path(*path_sv);
  struct stat st {};
  if (::stat(path.c_str(), &st) != 0) return Value::of_i64(-1);
  return Value::of_i64(static_cast<int64_t>(st.st_size));
}

// kit.rt.readFileRange(%path: ref<ReadOnlyArray<u8>>, %pathLen: i32, %offset: i64, %len: i32): ref<Array<u8>?>
std::expected<Value, std::string> rt_read_file_range(NativeContext& ctx, std::span<const Value> args) {
  auto path_sv = byte_slice(args[0], args[1], "kit.rt.readFileRange");
  if (!path_sv) return std::unexpected(path_sv.error());
  std::string path(*path_sv);
  int64_t offset = args[2].as_i64();
  int32_t len = args[3].as_i32();
  if (offset < 0 || len < 0) return Value{Type::ref_array(Type::u8()).or_null(), 0};
  int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) return Value{Type::ref_array(Type::u8()).or_null(), 0};
  std::string buf(static_cast<std::size_t>(len), '\0');
  std::size_t total = 0;
  bool ok = true;
  while (total < static_cast<std::size_t>(len)) {
    ssize_t r = ::pread(fd, buf.data() + total, static_cast<std::size_t>(len) - total,
                        static_cast<off_t>(offset) + static_cast<off_t>(total));
    if (r < 0 && errno == EINTR) continue;
    if (r <= 0) {
      ok = false;
      break;
    }
    total += static_cast<std::size_t>(r);
  }
  ::close(fd);
  if (!ok) return Value{Type::ref_array(Type::u8()).or_null(), 0};
  return alloc_u8_array(ctx, buf);
}

// kit.rt.writeFileAtomic(%path: ref<ReadOnlyArray<u8>>, %pathLen: i32, %data: ref<ReadOnlyArray<u8>>, %dataLen: i32, %mode: i32): ref<Array<u8>?>
std::expected<Value, std::string> rt_write_file_atomic(NativeContext& ctx, std::span<const Value> args) {
  auto path_sv = byte_slice(args[0], args[1], "kit.rt.writeFileAtomic");
  if (!path_sv) return std::unexpected(path_sv.error());
  auto data_sv = byte_slice(args[2], args[3], "kit.rt.writeFileAtomic");
  if (!data_sv) return std::unexpected(data_sv.error());
  std::string path(*path_sv);
  std::span<const uint8_t> data(reinterpret_cast<const uint8_t*>(data_sv->data()), data_sv->size());
  auto r = image::write_file_atomic(path, data, static_cast<unsigned>(args[4].as_i32()));
  if (r) return Value{Type::ref_array(Type::u8()).or_null(), 0};
  return alloc_u8_array(ctx, r.error());
}

// kit.rt.makeDirectories(%path: ref<ReadOnlyArray<u8>>, %pathLen: i32): bool
// Creates `path` and its missing parents; true if it is a directory afterwards.
std::expected<Value, std::string> rt_make_directories(NativeContext&, std::span<const Value> args) {
  auto path_sv = byte_slice(args[0], args[1], "kit.rt.makeDirectories");
  if (!path_sv) return std::unexpected(path_sv.error());
  std::filesystem::path path{std::string(*path_sv)};
  std::error_code ec;
  std::filesystem::create_directories(path, ec);
  return Value::of_bool(std::filesystem::is_directory(path, ec));
}

// kit.rt.getEnv(%name: ref<ReadOnlyArray<u8>>, %nameLen: i32): ref<Array<u8>?>
std::expected<Value, std::string> rt_get_env(NativeContext& ctx, std::span<const Value> args) {
  auto name_sv = byte_slice(args[0], args[1], "kit.rt.getEnv");
  if (!name_sv) return std::unexpected(name_sv.error());
  std::string name(*name_sv);
  const char* val = std::getenv(name.c_str());
  if (!val) return Value{Type::ref_array(Type::u8()).or_null(), 0};
  return alloc_u8_array(ctx, val);
}

std::expected<Value, std::string> rt_native_allocate(NativeContext& ctx, std::span<const Value> args) {
  const auto size = args[0].as_i64();
  if (size < 0) return std::unexpected("negative native buffer size");
  auto type = Type::ref_class(kNativeBufferName);
  auto* buffer = ctx.heap.alloc_native_buffer(ctx.types.mt_for(type), static_cast<std::size_t>(size));
  if (!buffer) return std::unexpected(std::format("out of memory allocating {} native bytes", size));
  return Value{type, reinterpret_cast<uint64_t>(buffer)};
}

// A buffer with a mapping of its own: page-aligned, zeroed, and committed as it is written.
std::expected<Value, std::string> rt_native_map(NativeContext& ctx, std::span<const Value> args) {
  const auto size = args[0].as_i64();
  if (size < 0) return std::unexpected("negative native buffer size");
  auto type = Type::ref_class(kNativeBufferName);
  auto* buffer = ctx.heap.alloc_native_buffer(ctx.types.mt_for(type), static_cast<std::size_t>(size), true);
  if (!buffer) return std::unexpected(std::format("out of memory mapping {} native bytes", size));
  return Value{type, reinterpret_cast<uint64_t>(buffer)};
}

std::expected<Value, std::string> rt_native_address(NativeContext& ctx, std::span<const Value> args) {
  auto bytes = ctx.heap.native_bytes(reinterpret_cast<NativeBufferObject*>(args[0].bits));
  return Value::of_i64(reinterpret_cast<int64_t>(bytes.data()));
}

// `Arena.reserveArray`: zeroes an array in an arena and stores its length, at the offsets of a heap array.
std::expected<Value, std::string> rt_native_init_array(NativeContext&, std::span<const Value> args) {
  auto* at = reinterpret_cast<std::byte*>(args[0].as_i64());
  std::memset(at, 0, static_cast<std::size_t>(args[2].as_i64()));
  const int32_t length = args[1].as_i32();
  std::memcpy(at + kObjectHeaderSize, &length, sizeof(length));
  return Value{Type::void_(), 0};
}

std::expected<Value, std::string> rt_native_size(NativeContext& ctx, std::span<const Value> args) {
  auto bytes = ctx.heap.native_bytes(reinterpret_cast<NativeBufferObject*>(args[0].bits));
  return Value::of_i64(bytes.data() ? static_cast<int64_t>(bytes.size()) : -1);
}

std::expected<Value, std::string> rt_native_close(NativeContext& ctx, std::span<const Value> args) {
  ctx.heap.close_native_buffer(reinterpret_cast<NativeBufferObject*>(args[0].bits));
  return Value{Type::void_(), 0};
}

std::expected<Value, std::string> rt_native_byte(NativeContext& ctx, std::span<const Value> args) {
  auto bytes = ctx.heap.native_bytes(reinterpret_cast<NativeBufferObject*>(args[0].bits));
  if (!bytes.data()) return std::unexpected("native buffer is closed");
  const int64_t index = args[1].as_i64();
  if (index < 0 || static_cast<std::size_t>(index) >= bytes.size()) {
    ctx.fault = NativeFault::OutOfBounds;
    return std::unexpected(std::format("index {} out of bounds for length {}", index, bytes.size()));
  }
  auto& byte = bytes[static_cast<std::size_t>(index)];
  if (args.size() == 2) return Value{Type::u8(), byte};
  byte = static_cast<uint8_t>(args[2].bits);
  return Value{Type::void_(), 0};
}

// kit.rt.makeTempDirectory(): ref<Array<u8>?>
// A fresh temporary directory under the system temp dir, or null with
// `Vm::last_io_errno` set.
std::expected<Value, std::string> rt_make_temp_directory(NativeContext& ctx, std::span<const Value>) {
  std::error_code ec;
  auto base = std::filesystem::temp_directory_path(ec);
  if (ec) {
    ctx.vm.last_io_errno = ec.value();
    return Value{Type::ref_array(Type::u8()).or_null(), 0};
  }
  std::string pattern = (base / "kit-link-XXXXXX").string();
  if (!::mkdtemp(pattern.data())) {
    ctx.vm.last_io_errno = errno;
    return Value{Type::ref_array(Type::u8()).or_null(), 0};
  }
  return alloc_u8_array(ctx, pattern);
}

// kit.rt.removeTree(%path: ref<ReadOnlyArray<u8>>, %pathLen: i32): bool
// Removes a file or directory tree; true if it is gone afterwards.
std::expected<Value, std::string> rt_remove_tree(NativeContext&, std::span<const Value> args) {
  auto path_sv = byte_slice(args[0], args[1], "kit.rt.removeTree");
  if (!path_sv) return std::unexpected(path_sv.error());
  std::error_code ec;
  std::filesystem::remove_all(std::string(*path_sv), ec);
  return Value::of_bool(!ec);
}

// Preserve empty arguments. A final NUL terminates the last argument.
std::vector<std::string> unpack_args(std::string_view bytes) {
  std::vector<std::string> pieces;
  while (!bytes.empty()) {
    auto end = bytes.find('\0');
    pieces.emplace_back(bytes.substr(0, end));
    if (end == std::string_view::npos) break;
    bytes.remove_prefix(end + 1);
  }
  return pieces;
}

// NUL-terminated arguments, no shell. Negative results set last_io_errno.
std::expected<Value, std::string> rt_spawn_process(NativeContext& ctx, std::span<const Value> args) {
  auto fail = [&](int error, int code) {
    ctx.vm.last_io_errno = error;
    return Value::of_i32(code);
  };
  auto argv_sv = byte_slice(args[0], args[1], "kit.rt.spawnProcess");
  if (!argv_sv) return std::unexpected(argv_sv.error());
  auto pieces = unpack_args(*argv_sv);
  if (pieces.empty()) return fail(EINVAL, -1);
  std::vector<char*> argv;
  for (auto& piece : pieces) argv.push_back(piece.data());
  argv.push_back(nullptr);
  pid_t pid;
  int err = ::posix_spawnp(&pid, argv.front(), nullptr, nullptr, argv.data(), environ);
  if (err) return fail(err, -1);
  int status;
  while (::waitpid(pid, &status, 0) < 0) {
    if (errno != EINTR)
      return fail(errno, -2);
  }
  int code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
  return Value::of_i32(code);
}

// kit.rt.hostIsApple(): bool
std::expected<Value, std::string> rt_host_is_apple(NativeContext&, std::span<const Value>) {
#ifdef __APPLE__
  return Value::of_bool(true);
#else
  return Value::of_bool(false);
#endif
}

// kit.rt.precompile(%kimg: ref<ReadOnlyArray<u8>>, %kimgLen: i32): ref<Array<u8>?>
std::expected<Value, std::string> rt_precompile(NativeContext& ctx, std::span<const Value> args) {
  auto kimg_sv = byte_slice(args[0], args[1], "kit.rt.precompile");
  if (!kimg_sv) return std::unexpected(kimg_sv.error());
  // Copy out of the outer GC heap before constructing the inner Vm.
  std::vector<uint8_t> kimg(reinterpret_cast<const uint8_t*>(kimg_sv->data()),
                            reinterpret_cast<const uint8_t*>(kimg_sv->data()) + kimg_sv->size());
  std::vector<uint32_t> offsets;
  auto m = image::load(kimg, {.function_offsets = &offsets});
  if (!m) return std::unexpected(m.error());
  std::vector<uint8_t> code;
  {
    Vm vm(*m);
    code = vm.jit().precompile(offsets);
  }
  return alloc_u8_array(ctx, std::string_view(reinterpret_cast<const char*>(code.data()), code.size()));
}

// kit.rt.jitBodies(%kimg: ref<ReadOnlyArray<u8>>, %kimgLen: i32): ref<Array<u8>?>
// The host side of the JIT written in Kit (jit/core, src/jit/share/host.cpp).
std::expected<Value, std::string> rt_jit_bodies(NativeContext& ctx, std::span<const Value> args) {
  auto kimg = byte_slice(args[0], args[1], "kit.rt.jitBodies");
  if (!kimg) return std::unexpected(kimg.error());
  const std::vector<uint8_t> image(kimg->begin(), kimg->end());
  auto m = image::load(image);
  if (!m) return std::unexpected(m.error());
  std::vector<uint8_t> bodies;
  {
    Vm vm(*m);
    bodies = vm.jit().describe_bodies();
  }
  return alloc_u8_array(ctx, std::string_view(reinterpret_cast<const char*>(bodies.data()), bodies.size()));
}

// kit.rt.jitPrecompile(%kimg, %kimgLen: i32, %replacements, %replacementsLen: i32): ref<Array<u8>?>
// kit.rt.precompile with the caller's code for some bodies.
std::expected<Value, std::string> rt_jit_precompile(NativeContext& ctx, std::span<const Value> args) {
  auto kimg = byte_slice(args[0], args[1], "kit.rt.jitPrecompile");
  if (!kimg) return std::unexpected(kimg.error());
  auto replacements = byte_slice(args[2], args[3], "kit.rt.jitPrecompile");
  if (!replacements) return std::unexpected(replacements.error());
  const std::vector<uint8_t> image(kimg->begin(), kimg->end());
  const std::vector<uint8_t> theirs(replacements->begin(), replacements->end());
  std::vector<uint32_t> offsets;
  auto m = image::load(image, {.function_offsets = &offsets});
  if (!m) return std::unexpected(m.error());
  std::vector<uint8_t> code;
  {
    Vm vm(*m);
    auto result = vm.jit().precompile_with(theirs, offsets);
    if (!result) return std::unexpected(result.error());
    code = std::move(*result);
  }
  return alloc_u8_array(ctx, std::string_view(reinterpret_cast<const char*>(code.data()), code.size()));
}

// kit.rt.jitRun(%kimg, %kimgLen: i32, %code, %codeLen: i32): i32
// Runs the image's entry with `code` as its precompiled section.
std::expected<Value, std::string> rt_jit_run(NativeContext&, std::span<const Value> args) {
  auto kimg = byte_slice(args[0], args[1], "kit.rt.jitRun");
  if (!kimg) return std::unexpected(kimg.error());
  auto code = byte_slice(args[2], args[3], "kit.rt.jitRun");
  if (!code) return std::unexpected(code.error());
  const std::vector<uint8_t> image(kimg->begin(), kimg->end());
  const std::vector<uint8_t> precompiled(code->begin(), code->end());
  auto m = image::load(image);
  if (!m) return std::unexpected(m.error());
  JitOptions options = JitOptions::from_env();
  options.precompiled = precompiled;
  return Value::of_i32(run_module(*m, m->resolve_entry(m->entry_name()), {}, HeapOptions{}, false, "kit", options));
}

// kit.rt.runImage(%kimg: ref<ReadOnlyArray<u8>>, %kimgLen: i32, %entry: ref<ReadOnlyArray<u8>>, %entryLen: i32,
//                 %argsBuf: ref<ReadOnlyArray<u8>>, %argsLen: i32, %heapInit: i64, %heapMax: i64,
//                 %flags: i32, %prog: ref<ReadOnlyArray<u8>>, %progLen: i32): i32
std::expected<Value, std::string> rt_run_image(NativeContext&, std::span<const Value> args) {
  auto kimg_sv = byte_slice(args[0], args[1], "kit.rt.runImage");
  if (!kimg_sv) return std::unexpected(kimg_sv.error());
  auto entry_sv = byte_slice(args[2], args[3], "kit.rt.runImage");
  if (!entry_sv) return std::unexpected(entry_sv.error());
  auto args_sv = byte_slice(args[4], args[5], "kit.rt.runImage");
  if (!args_sv) return std::unexpected(args_sv.error());
  auto prog_sv = byte_slice(args[9], args[10], "kit.rt.runImage");
  if (!prog_sv) return std::unexpected(prog_sv.error());

  // Copy all inputs out of the outer GC heap before constructing/running the inner Vm.
  std::vector<uint8_t> kimg(reinterpret_cast<const uint8_t*>(kimg_sv->data()),
                            reinterpret_cast<const uint8_t*>(kimg_sv->data()) + kimg_sv->size());
  std::string entry(*entry_sv);
  std::string prog(*prog_sv);
  auto fn_args = unpack_args(*args_sv);

  int64_t heap_init = args[6].as_i64();
  int64_t heap_max = args[7].as_i64();
  int32_t flags = args[8].as_i32();

  auto m = image::load(kimg);
  if (!m) {
    std::println(stderr, "{}: {}", prog, m.error());
    return Value::of_i32(1);
  }
  std::string resolved = m->resolve_entry(entry.empty() ? m->entry_name() : std::string_view(entry));
  if (!m->find(resolved)) {
    std::println(stderr, "{}: no function '{}'", prog, resolved);
    return Value::of_i32(1);
  }

  HeapOptions heap_options;
  if (heap_init > 0) heap_options.initial_size = static_cast<std::size_t>(heap_init);
  if (heap_max > 0) heap_options.max_size = static_cast<std::size_t>(heap_max);
  if ((flags & 1) != 0) heap_options.stress = true;
  if ((flags & 4) != 0) heap_options.log = true;
  bool gc_stats = (flags & 2) != 0;
  JitOptions jit_options = JitOptions::from_env();
  if ((flags & 8) != 0) jit_options.log = true;
  jit_options.precompiled = image::code_section(kimg);

  int rc = run_module(*m, resolved, fn_args, heap_options, gc_stats, prog, std::move(jit_options));
  return Value::of_i32(rc);
}

struct TestSession {
  std::vector<uint8_t> kimg;
  std::optional<Module> module;
  std::unique_ptr<Vm> vm;  // refers to `module`: destroyed first
};

// kit.rt.runTest(%kimg: ref<ReadOnlyArray<u8>>, %kimgLen: i32, %testName: ref<ReadOnlyArray<u8>>, %testNameLen: i32, %gcStress: bool): ref<Array<u8>?>
std::expected<Value, std::string> rt_run_test(NativeContext& ctx, std::span<const Value> args) {
  auto kimg_sv = byte_slice(args[0], args[1], "kit.rt.runTest");
  if (!kimg_sv) return std::unexpected(kimg_sv.error());
  auto test_sv = byte_slice(args[2], args[3], "kit.rt.runTest");
  if (!test_sv) return std::unexpected(test_sv.error());
  bool gc_stress = args[4].as_bool();

  // Consecutive tests of one image share a Vm, so its linked module and compiled code are reused. Each test
  // starts with fresh globals (Vm::restart). A test that fails or exits may leave the Vm mid-call: the next one gets
  // a new Vm. Collecting at every allocation gets slower with a bigger heap, so stress runs share nothing.
  static std::unique_ptr<TestSession> session;
  if (gc_stress || (session && !std::ranges::equal(session->kimg, *kimg_sv, {}, {}, [](char c) { return static_cast<uint8_t>(c); })))
    session.reset();
  if (!session) {
    // Copied out of the outer GC heap, which may move it.
    auto fresh = std::make_unique<TestSession>();
    fresh->kimg.assign(kimg_sv->begin(), kimg_sv->end());
    auto m = image::load(fresh->kimg);
    if (!m) return std::unexpected(m.error());
    fresh->module = std::move(*m);
    HeapOptions heap_options;
    heap_options.stress = gc_stress;
    JitOptions jit_options = JitOptions::from_env();
    jit_options.restartable = true;
    fresh->vm = std::make_unique<Vm>(*fresh->module, heap_options, std::move(jit_options));
    session = std::move(fresh);
  } else {
    session->vm->restart();
  }
  const std::string test_name(*test_sv);
  Vm& vm = *session->vm;
  std::string error;
  auto result = vm.call(test_name, {});
  if (!result) error = result.error();
  else if (vm.exit_code()) error = std::format("called exitProcess({})", *vm.exit_code());
  std::fflush(stdout);
  if (!error.empty() || gc_stress) session.reset();
  if (error.empty()) return Value{Type::ref_array(Type::u8()).or_null(), 0};
  return alloc_u8_array(ctx, error);
}

// Reflection, for `toString()` (std/kit/core/Any.kit).

// kit.rt.typeName(%o: ref<Any>): ref<ImmutableArray<u8>>
std::expected<Value, std::string> rt_type_name(NativeContext& ctx, std::span<const Value> args) {
  auto* o = reinterpret_cast<Object*>(args[0].bits);
  if (!o) return std::unexpected("null reference in 'kit.rt.typeName'");
  // (The name is not in the GC heap: allocating cannot move it.)
  return alloc_u8_array(ctx, o->mt(ctx.types.mt_base())->name_view(ctx.types.mt_base()), ArrayKind::Immutable);
}

// One of the object's class's own fields, with its type in this instantiation.
struct Field {
  const Object* object = nullptr;
  Type type;
  uint32_t offset = 0;
  bool absent = false;  // an optional without a value: reads as a null reference
};

// A Field of type void if the object has no field `index`.
std::expected<Field, std::string> field_of(NativeContext& ctx, std::span<const Value> args) {
  auto* o = reinterpret_cast<Object*>(args[0].bits);
  if (!o) return std::unexpected("null reference in field reflection");
  const MethodTable* mt = o->mt(ctx.types.mt_base());
  int32_t index = args[1].as_i32();
  if (mt->class_index == kNoClass || index < 0 || static_cast<std::size_t>(index) >= mt->field_offsets.size())
    return Field{};
  Type declared = ctx.vm.module().classes[mt->class_index].fields[index].type;
  std::optional<Type> type = declared.subst(mt->type_args.span(ctx.types.mt_base()));
  if (!type) return std::unexpected("cannot resolve a field type in field reflection");
  const uint32_t offset = mt->field_offsets.span(ctx.types.mt_base())[index];
  if (!type->is_opt_value()) return Field{o, *type, offset};
  if (o->load<uint8_t>(offset + ctx.vm.types().flag_offset(*type)) == 0) return Field{o, Type::ref(), offset, true};
  const Type payload = type->with_nullable(false);
  // A struct is at the start; a primitive follows the flag, at half the size.
  return Field{o, payload, offset + (payload.is_struct() ? 0u : static_cast<uint32_t>(storage_size(payload)))};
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
  return Value{Type::ref_class("Any").or_null(), f->absent ? 0 : f->object->load<uint64_t>(f->offset)};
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

// kit.rt.stdinRead(%buf: ref<Array<u8>>, %maxLen: i32): i32
// Reads up to `maxLen` bytes into `buf`: the count read (0 at end of input), or -1 with
// the errno in `Vm::last_io_errno`. `buf` is mutable and its data is written in place;
// read_stdin does not allocate, so the array does not move during the call.
std::expected<Value, std::string> rt_stdin_read(NativeContext& ctx, std::span<const Value> args) {
  auto* arr = static_cast<ArrayObject*>(reinterpret_cast<Object*>(args[0].bits));
  if (!arr) return std::unexpected("null byte array in 'kit.rt.stdinRead'");
  int32_t max_len = args[1].as_i32();
  if (max_len < 0 || static_cast<uint32_t>(max_len) > arr->length)
    return std::unexpected(
        std::format("invalid length {} for array of length {} in 'kit.rt.stdinRead'", max_len, arr->length));
  if (max_len == 0) {
    ctx.vm.last_io_errno = 0;
    return Value::of_i32(0);
  }
  int32_t n = ctx.vm.read_stdin(reinterpret_cast<uint8_t*>(arr->data()), static_cast<std::size_t>(max_len));
  return Value::of_i32(n);
}

// kit.rt.stdoutFlush()
std::expected<Value, std::string> rt_stdout_flush(NativeContext& ctx, std::span<const Value>) {
  ctx.vm.flush_stdout();
  return Value{Type::void_(), 0};
}

// kit.rt.captureStdoutStart(): begin capturing stdout writes into the test buffer.
std::expected<Value, std::string> rt_capture_stdout_start(NativeContext& ctx, std::span<const Value>) {
  if (ctx.vm.capture_stdout_enabled) return std::unexpected("stdout capture is already active");
  ctx.vm.captured_stdout.clear();
  ctx.vm.capture_stdout_enabled = true;
  return Value{Type::void_(), 0};
}

// kit.rt.captureStdoutTake(): stop capturing stdout and return what was written as a String.
std::expected<Value, std::string> rt_capture_stdout_take(NativeContext& ctx, std::span<const Value>) {
  if (!ctx.vm.capture_stdout_enabled) return std::unexpected("stdout capture is not active");
  ctx.vm.capture_stdout_enabled = false;
  std::string text = std::move(ctx.vm.captured_stdout);
  ctx.vm.captured_stdout.clear();
  StringObject* s = ctx.heap.alloc_string(ctx.types.string_mt(), text);
  if (!s) return std::unexpected("out of memory capturing stdout");
  return Value{Type::ref_string(), reinterpret_cast<uint64_t>(s)};
}

// kit.rt.currentDir(): ref<Array<u8>?>
// The absolute path of the working directory; null with the errno in
// `Vm::last_io_errno` if it cannot be read.
std::expected<Value, std::string> rt_current_dir(NativeContext& ctx, std::span<const Value>) {
  std::error_code ec;
  std::string out = std::filesystem::current_path(ec).string();
  if (ec) {
    ctx.vm.last_io_errno = ec.value();
    return Value{Type::ref_array(Type::u8()).or_null(), 0};
  }
  ctx.vm.last_io_errno = 0;
  return alloc_u8_array(ctx, out);
}

// kit.rt.isTty(%fd: i32): bool
// Whether descriptor `fd` is a terminal (never the injected test stdin).
std::expected<Value, std::string> rt_is_tty(NativeContext& ctx, std::span<const Value> args) {
  const int32_t fd = args[0].as_i32();
  if (fd == 0 && ctx.vm.inject_stdin) return Value::of_bool(false);
  return Value::of_bool(fd >= 0 && ::isatty(fd) == 1);
}

// kit.rt.terminalWidth(%fd: i32): i32
// The columns of the terminal on `fd`; -1 if `fd` is not a terminal or the width is unknown.
std::expected<Value, std::string> rt_terminal_width(NativeContext& ctx, std::span<const Value> args) {
  const int32_t fd = args[0].as_i32();
  if (fd < 0 || (fd == 0 && ctx.vm.inject_stdin) || ::isatty(fd) != 1) return Value::of_i32(-1);
  struct winsize ws {};
  if (::ioctl(fd, TIOCGWINSZ, &ws) != 0 || ws.ws_col == 0) return Value::of_i32(-1);
  return Value::of_i32(ws.ws_col);
}

// The stdin terminal state from before the first setEcho(false), restored by setEcho(true)
// and at normal process exit.
bool g_echo_saved = false;
struct termios g_echo_orig;

void restore_echo_at_exit() {
  if (g_echo_saved) ::tcsetattr(STDIN_FILENO, TCSANOW, &g_echo_orig);
}

// kit.rt.setEcho(%on: bool): bool
// Turns the echo of the stdin terminal on or off; true if the terminal state changed
// (false when stdin is not a terminal or already in that state).
std::expected<Value, std::string> rt_set_echo(NativeContext& ctx, std::span<const Value> args) {
  if (ctx.vm.inject_stdin || ::isatty(STDIN_FILENO) != 1) return Value::of_bool(false);
  const bool on = args[0].as_bool();
  struct termios t;
  if (::tcgetattr(STDIN_FILENO, &t) != 0) return Value::of_bool(false);
  if (on) {
    if (!g_echo_saved) {
      if (t.c_lflag & ECHO) return Value::of_bool(false);
      t.c_lflag |= ECHO;
      return Value::of_bool(::tcsetattr(STDIN_FILENO, TCSAFLUSH, &t) == 0);
    }
    const bool ok = ::tcsetattr(STDIN_FILENO, TCSAFLUSH, &g_echo_orig) == 0;
    if (ok) g_echo_saved = false;
    return Value::of_bool(ok);
  }
  if (!(t.c_lflag & ECHO)) return Value::of_bool(false);
  if (!g_echo_saved) {
    static const bool registered = (std::atexit(restore_echo_at_exit), true);
    (void)registered;
    g_echo_orig = t;
    g_echo_saved = true;
  }
  t.c_lflag &= ~static_cast<tcflag_t>(ECHO);
  const bool ok = ::tcsetattr(STDIN_FILENO, TCSAFLUSH, &t) == 0;
  if (!ok) g_echo_saved = false;
  return Value::of_bool(ok);
}

// kit.rt.arrayCopy(%src: ref<Any>, %srcStart: i32, %dst: ref<Any>, %dstStart: i32, %count: i32)
// Copies elements between two arrays of one element type, as memmove: the ranges may overlap.
// Returns what is wrong with the arguments, or null.
const char* array_copy(Vm& vm, const uint64_t* args) {
  const std::byte* base = vm.types().mt_base();
  auto* src_obj = reinterpret_cast<Object*>(args[0]);
  auto* dst_obj = reinterpret_cast<Object*>(args[2]);
  const MethodTable* src = src_obj->mt(base);
  const MethodTable* dst = dst_obj->mt(base);
  if (src->kind != ObjectKind::Array || dst->kind != ObjectKind::Array || src->element_kind != dst->element_kind ||
      src->component_size != dst->component_size || src->element_off != dst->element_off)
    return "'kit.rt.arrayCopy' needs two arrays of one element type";
  auto* from = static_cast<ArrayObject*>(src_obj);
  auto* to = static_cast<ArrayObject*>(dst_obj);
  const auto i32 = [&](int i) { return int64_t{static_cast<int32_t>(static_cast<uint32_t>(args[i]))}; };
  const int64_t src_start = i32(1), dst_start = i32(3), count = i32(4);
  if (count < 0 || src_start < 0 || dst_start < 0 || src_start + count > from->length || dst_start + count > to->length)
    return "range out of bounds in 'kit.rt.arrayCopy'";
  const std::size_t size = static_cast<std::size_t>(count) * dst->component_size;
  std::byte* out = to->data() + static_cast<std::size_t>(dst_start) * dst->component_size;
  std::memmove(out, from->data() + static_cast<std::size_t>(src_start) * src->component_size, size);
  if (dst->has_refs()) vm.heap().mark_cards(out, size);
  return nullptr;
}

std::expected<Value, std::string> rt_array_copy(NativeContext& ctx, std::span<const Value> args) {
  const uint64_t raw[] = {args[0].bits, args[1].bits, args[2].bits, args[3].bits, args[4].bits};
  if (const char* error = array_copy(ctx.vm, raw)) return std::unexpected(error);
  return Value{Type::void_(), 0};
}

LeafResult leaf_array_copy(Vm& vm, const uint64_t* args) { return {0, array_copy(vm, args) != nullptr}; }

// kit.rt.stringHash(%s: ref<String>): u64
LeafResult leaf_string_hash(Vm&, const uint64_t* args) {
  const auto* s = reinterpret_cast<const StringObject*>(args[0]);
  return {rapidhash(s->data(), s->byte_length), 0};
}

std::expected<Value, std::string> rt_string_hash(NativeContext& ctx, std::span<const Value> args) {
  const uint64_t raw[] = {args[0].bits};
  return Value{Type::u64(), leaf_string_hash(ctx.vm, raw).value};
}

// kit.rt.hashBytes(%bytes: ref<ReadOnlyArray<u8>>, %start: i32, %len: i32): u64
// The hash of a String with these bytes. Fails when the range is outside the array.
LeafResult leaf_hash_bytes(Vm&, const uint64_t* args) {
  const auto* bytes = reinterpret_cast<const ArrayObject*>(args[0]);
  const int64_t start = static_cast<int32_t>(static_cast<uint32_t>(args[1]));
  const int64_t len = static_cast<int32_t>(static_cast<uint32_t>(args[2]));
  if (start < 0 || len < 0 || start + len > bytes->length) return {0, 1};
  return {rapidhash(bytes->data() + start, static_cast<std::size_t>(len)), 0};
}

std::expected<Value, std::string> rt_hash_bytes(NativeContext& ctx, std::span<const Value> args) {
  const uint64_t raw[] = {args[0].bits, args[1].bits, args[2].bits};
  const LeafResult r = leaf_hash_bytes(ctx.vm, raw);
  if (r.failed) return std::unexpected("range out of bounds in 'kit.rt.hashBytes'");
  return Value{Type::u64(), r.value};
}

// kit.rt.stdinReadLine(): ref<Array<u8>?>
// The next line of stdin without its line terminator; null at end of input (or on failure).
std::expected<Value, std::string> rt_stdin_read_line(NativeContext& ctx, std::span<const Value>) {
  auto line = ctx.vm.read_stdin_line();
  if (!line) return Value{Type::ref_array(Type::u8()).or_null(), 0};
  return alloc_u8_array(ctx, *line);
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
  out.emplace("kit.rt.lastIoError", NativeEntry{{}, Type::i32(), rt_last_io_error});
  out.emplace("kit.rt.lastIoErrorMessage", NativeEntry{{}, str, rt_last_io_error_message});
  out.emplace("kit.rt.selfExePath", NativeEntry{{}, u8arr, rt_self_exe_path});
  out.emplace("kit.rt.fileSize", NativeEntry{{u8view, Type::i32()}, Type::i64(), rt_file_size});
  out.emplace("kit.rt.readFileRange",
              NativeEntry{{u8view, Type::i32(), Type::i64(), Type::i32()}, u8arr_null, rt_read_file_range});
  out.emplace("kit.rt.writeFileAtomic",
              NativeEntry{{u8view, Type::i32(), u8view, Type::i32(), Type::i32()}, u8arr_null, rt_write_file_atomic});
  out.emplace("kit.rt.makeDirectories", NativeEntry{{u8view, Type::i32()}, Type::bool_(), rt_make_directories});
  out.emplace("kit.rt.getEnv", NativeEntry{{u8view, Type::i32()}, u8arr_null, rt_get_env});
  out.emplace("kit.rt.makeTempDirectory", NativeEntry{{}, u8arr_null, rt_make_temp_directory});
  out.emplace("kit.rt.removeTree", NativeEntry{{u8view, Type::i32()}, Type::bool_(), rt_remove_tree});
  out.emplace("kit.rt.spawnProcess", NativeEntry{{u8view, Type::i32()}, Type::i32(), rt_spawn_process});
  out.emplace("kit.rt.hostIsApple", NativeEntry{{}, Type::bool_(), rt_host_is_apple});
  const Type buffer = Type::ref_class(kNativeBufferName);
  out.emplace("kit.rt.stringHash", NativeEntry{{str}, Type::u64(), rt_string_hash, leaf_string_hash});
  out.emplace("kit.rt.hashBytes",
              NativeEntry{{u8view, Type::i32(), Type::i32()}, Type::u64(), rt_hash_bytes, leaf_hash_bytes});
  out.emplace("kit.rt.arrayCopy", NativeEntry{{Type::ref_class("Any"), Type::i32(), Type::ref_class("Any"), Type::i32(),
                                              Type::i32()},
                                             Type::void_(), rt_array_copy, leaf_array_copy});
  out.emplace("kit.rt.nativeAllocate", NativeEntry{{Type::i64()}, buffer, rt_native_allocate});
  out.emplace("kit.rt.nativeMap", NativeEntry{{Type::i64()}, buffer, rt_native_map});
  out.emplace("kit.rt.nativeAddress", NativeEntry{{buffer}, Type::i64(), rt_native_address});
  out.emplace("kit.rt.nativeInitArray",
              NativeEntry{{Type::i64(), Type::i32(), Type::i64()}, Type::void_(), rt_native_init_array});
  out.emplace("kit.rt.nativeSize", NativeEntry{{buffer}, Type::i64(), rt_native_size});
  out.emplace("kit.rt.nativeClose", NativeEntry{{buffer}, Type::void_(), rt_native_close});
  out.emplace("kit.rt.nativeGet", NativeEntry{{buffer, Type::i64()}, Type::u8(), rt_native_byte});
  out.emplace("kit.rt.nativeSet", NativeEntry{{buffer, Type::i64(), Type::u8()}, Type::void_(), rt_native_byte});
  out.emplace("kit.rt.precompile", NativeEntry{{u8view, Type::i32()}, u8arr_null, rt_precompile});
  out.emplace("kit.rt.jitBodies", NativeEntry{{u8view, Type::i32()}, u8arr_null, rt_jit_bodies});
  out.emplace("kit.rt.jitPrecompile",
              NativeEntry{{u8view, Type::i32(), u8view, Type::i32()}, u8arr_null, rt_jit_precompile});
  out.emplace("kit.rt.jitRun", NativeEntry{{u8view, Type::i32(), u8view, Type::i32()}, Type::i32(), rt_jit_run});
  out.emplace("kit.rt.runImage",
              NativeEntry{{u8view, Type::i32(), u8view, Type::i32(), u8view, Type::i32(), Type::i64(), Type::i64(),
                           Type::i32(), u8view, Type::i32()},
                          Type::i32(),
                          rt_run_image});
  out.emplace("kit.rt.runTest",
              NativeEntry{{u8view, Type::i32(), u8view, Type::i32(), Type::bool_()}, u8arr_null, rt_run_test});
  out.emplace("kit.rt.panic", NativeEntry{{u8view, Type::i32()}, Type::void_(), rt_panic});
  out.emplace("kit.rt.indexOutOfBounds", NativeEntry{{u8view, Type::i32()}, Type::void_(), rt_out_of_bounds});
  out.emplace("kit.rt.doubleToBytes", NativeEntry{{Type::f64()}, u8arr, rt_double_to_bytes});
  out.emplace("kit.rt.parseDouble", NativeEntry{{u8view, Type::i32()}, Type::f64(), rt_parse_double});
  out.emplace("kit.rt.parseDoubleStrict", NativeEntry{{u8view, Type::i32()}, Type::f64(), rt_parse_double_strict});
  out.emplace("kit.rt.lastParseStatus", NativeEntry{{}, Type::i32(), rt_last_parse_status});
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
  out.emplace("kit.rt.stdinRead", NativeEntry{{u8arr, Type::i32()}, Type::i32(), rt_stdin_read});
  out.emplace("kit.rt.stdoutFlush", NativeEntry{{}, Type::void_(), rt_stdout_flush});
  out.emplace("kit.rt.captureStdoutStart", NativeEntry{{}, Type::void_(), rt_capture_stdout_start});
  out.emplace("kit.rt.captureStdoutTake", NativeEntry{{}, str, rt_capture_stdout_take});
  out.emplace("kit.rt.currentDir", NativeEntry{{}, u8arr_null, rt_current_dir});
  out.emplace("kit.rt.isTty", NativeEntry{{Type::i32()}, Type::bool_(), rt_is_tty});
  out.emplace("kit.rt.terminalWidth", NativeEntry{{Type::i32()}, Type::i32(), rt_terminal_width});
  out.emplace("kit.rt.setEcho", NativeEntry{{Type::bool_()}, Type::bool_(), rt_set_echo});
  out.emplace("kit.rt.stdinReadLine", NativeEntry{{}, u8arr_null, rt_stdin_read_line});
  register_daemon_natives(out);
}

}  // namespace kit
