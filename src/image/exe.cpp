#include "image/exe.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <format>

#include "image/image.h"

namespace kit::image {

namespace {

void put_le(std::vector<uint8_t>& out, uint64_t v, int n) {
  for (int i = 0; i < n; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
}

uint64_t get_le(const uint8_t* p, int n) {
  uint64_t v = 0;
  for (int i = 0; i < n; ++i) v |= uint64_t{p[i]} << (8 * i);
  return v;
}

// Closes the descriptor on scope exit.
struct Fd {
  int fd = -1;
  explicit Fd(int f) : fd(f) {}
  Fd(const Fd&) = delete;
  Fd& operator=(const Fd&) = delete;
  ~Fd() {
    if (fd >= 0) ::close(fd);
  }
};

bool pread_all(int fd, uint8_t* buf, std::size_t n, uint64_t offset) {
  while (n > 0) {
    ssize_t r = ::pread(fd, buf, n, static_cast<off_t>(offset));
    if (r < 0 && errno == EINTR) continue;
    if (r <= 0) return false;
    buf += r;
    n -= static_cast<std::size_t>(r);
    offset += static_cast<uint64_t>(r);
  }
  return true;
}

std::string errno_text() { return std::strerror(errno); }

}  // namespace

std::string self_exe_path() {
#if defined(__APPLE__)
  uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  std::string path(size, '\0');
  if (_NSGetExecutablePath(path.data(), &size) != 0) return {};
  path.resize(std::strlen(path.c_str()));
  return path;
#else
  return "/proc/self/exe";
#endif
}

std::vector<uint8_t> make_footer(uint64_t image_offset, std::span<const uint8_t> image) {
  std::vector<uint8_t> f(kExeMagic, kExeMagic + sizeof kExeMagic);
  put_le(f, image_offset, 8);
  put_le(f, image.size(), 8);
  put_le(f, kFormatVersion, 4);
  put_le(f, 0, 4);
  put_le(f, fnv1a64(image), 8);
  return f;
}

std::expected<std::optional<std::vector<uint8_t>>, std::string> read_embedded_image(const std::string& path) {
  Fd f(::open(path.c_str(), O_RDONLY | O_CLOEXEC));
  // No /proc (chroot, minimal container): behave as a plain binary.
  if (f.fd < 0 && errno == ENOENT) return std::nullopt;
  if (f.fd < 0) return std::unexpected(std::format("cannot open '{}': {}", path, errno_text()));
  struct stat st {};
  if (::fstat(f.fd, &st) != 0) return std::unexpected(std::format("cannot stat '{}': {}", path, errno_text()));
  auto size = static_cast<uint64_t>(st.st_size);
  if (size < kFooterSize) return std::nullopt;
  uint8_t footer[kFooterSize];
  if (!pread_all(f.fd, footer, kFooterSize, size - kFooterSize))
    return std::unexpected(std::format("cannot read '{}'", path));
  if (std::memcmp(footer, kExeMagic, sizeof kExeMagic) != 0) return std::nullopt;

  uint64_t offset = get_le(footer + 8, 8);
  uint64_t image_size = get_le(footer + 16, 8);
  auto version = static_cast<uint32_t>(get_le(footer + 24, 4));
  auto reserved = static_cast<uint32_t>(get_le(footer + 28, 4));
  uint64_t checksum = get_le(footer + 32, 8);
  if (version != kFormatVersion)
    return std::unexpected(std::format("'{}': embedded image has format version {} (this runtime reads version {})",
                                       path, version, kFormatVersion));
  uint64_t body = size - kFooterSize;
  if (reserved != 0 || offset > body || image_size != body - offset)
    return std::unexpected(std::format("'{}': corrupt executable footer", path));
  std::vector<uint8_t> image(image_size);
  if (!pread_all(f.fd, image.data(), image.size(), offset))
    return std::unexpected(std::format("cannot read the embedded image of '{}'", path));
  if (fnv1a64(image) != checksum) return std::unexpected(std::format("'{}': corrupt embedded image (checksum mismatch)", path));
  return image;
}

std::expected<std::vector<uint8_t>, std::string> read_file_bytes(const std::string& path) {
  Fd f(::open(path.c_str(), O_RDONLY | O_CLOEXEC));
  if (f.fd < 0) return std::unexpected(std::format("cannot open '{}': {}", path, errno_text()));
  struct stat st {};
  if (::fstat(f.fd, &st) != 0) return std::unexpected(std::format("cannot stat '{}': {}", path, errno_text()));
  std::vector<uint8_t> out(static_cast<std::size_t>(st.st_size));
  if (!pread_all(f.fd, out.data(), out.size(), 0)) return std::unexpected(std::format("cannot read '{}'", path));
  return out;
}

std::expected<void, std::string> write_file_atomic(const std::string& out, std::span<const uint8_t> bytes,
                                                   unsigned mode) {
  std::filesystem::path target(out);
  std::filesystem::path dir = target.parent_path();
  if (dir.empty()) dir = ".";
  std::string tmpl = (dir / ("." + target.filename().string() + ".tmp.XXXXXX")).string();
  Fd f(::mkstemp(tmpl.data()));
  if (f.fd < 0) return std::unexpected(std::format("cannot create a temporary file in '{}': {}", dir.string(), errno_text()));
  auto fail = [&](std::string msg) -> std::expected<void, std::string> {
    ::unlink(tmpl.c_str());
    return std::unexpected(std::move(msg));
  };
  const uint8_t* p = bytes.data();
  std::size_t n = bytes.size();
  while (n > 0) {
    ssize_t w = ::write(f.fd, p, n);
    if (w < 0 && errno == EINTR) continue;
    if (w <= 0) return fail(std::format("cannot write '{}': {}", tmpl, errno_text()));
    p += w;
    n -= static_cast<std::size_t>(w);
  }
  if (::fchmod(f.fd, static_cast<mode_t>(mode)) != 0)
    return fail(std::format("cannot chmod '{}': {}", tmpl, errno_text()));
  if (::fsync(f.fd) != 0) return fail(std::format("cannot sync '{}': {}", tmpl, errno_text()));
  if (::rename(tmpl.c_str(), out.c_str()) != 0)
    return fail(std::format("cannot rename '{}' to '{}': {}", tmpl, out, errno_text()));
  return {};
}

std::expected<void, std::string> write_executable(std::span<const uint8_t> runtime,
                                                  std::span<const uint8_t> image, const std::string& out) {
  std::vector<uint8_t> bytes(runtime.begin(), runtime.end());
  bytes.resize((bytes.size() + kImageAlign - 1) / kImageAlign * kImageAlign, 0);
  uint64_t offset = bytes.size();
  bytes.insert(bytes.end(), image.begin(), image.end());
  std::vector<uint8_t> footer = make_footer(offset, image);
  bytes.insert(bytes.end(), footer.begin(), footer.end());
  return write_file_atomic(out, bytes, 0755);
}

}  // namespace kit::image
