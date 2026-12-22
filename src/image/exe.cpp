#include "image/exe.h"

#include <fcntl.h>
#include <sys/mman.h>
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

namespace {

struct Footer {
  uint64_t offset, size;  // of the image in the file
  uint32_t version;
  uint64_t checksum;
};

// The footer of the open file `path`; nullopt if it has none.
std::expected<std::optional<Footer>, std::string> read_footer(int fd, const std::string& path) {
  struct stat st {};
  if (::fstat(fd, &st) != 0) return std::unexpected(std::format("cannot stat '{}': {}", path, errno_text()));
  auto size = static_cast<uint64_t>(st.st_size);
  if (size < kFooterSize) return std::nullopt;
  uint8_t footer[kFooterSize];
  if (!pread_all(fd, footer, kFooterSize, size - kFooterSize))
    return std::unexpected(std::format("cannot read '{}'", path));
  if (std::memcmp(footer, kExeMagic, sizeof kExeMagic) != 0) return std::nullopt;

  const Footer f{get_le(footer + 8, 8), get_le(footer + 16, 8), static_cast<uint32_t>(get_le(footer + 24, 4)),
                 get_le(footer + 32, 8)};
  auto reserved = static_cast<uint32_t>(get_le(footer + 28, 4));
  if (!is_readable_version(f.version))
    return std::unexpected(std::format("'{}': embedded image has format version {} (this runtime reads version {})",
                                       path, f.version, kFormatVersion));
  uint64_t body = size - kFooterSize;
  if (reserved != 0 || f.offset > body || f.size != body - f.offset)
    return std::unexpected(std::format("'{}': corrupt executable footer", path));
  return f;
}

// The footer and the payload header must name the same version.
std::expected<void, std::string> check_version(std::span<const uint8_t> image, const Footer& f, const std::string& path) {
  if (image.size() < 12 || get_le(image.data() + 8, 4) != f.version)
    return std::unexpected(std::format("'{}': embedded image version does not match its footer", path));
  return {};
}

}  // namespace

std::expected<std::optional<std::vector<uint8_t>>, std::string> read_embedded_image(const std::string& path) {
  Fd f(::open(path.c_str(), O_RDONLY | O_CLOEXEC));
  // No /proc (chroot, minimal container): behave as a plain binary.
  if (f.fd < 0 && errno == ENOENT) return std::nullopt;
  if (f.fd < 0) return std::unexpected(std::format("cannot open '{}': {}", path, errno_text()));
  auto footer = read_footer(f.fd, path);
  if (!footer) return std::unexpected(footer.error());
  if (!*footer) return std::nullopt;
  std::vector<uint8_t> image((*footer)->size);
  if (!pread_all(f.fd, image.data(), image.size(), (*footer)->offset))
    return std::unexpected(std::format("cannot read the embedded image of '{}'", path));
  if (fnv1a64(image) != (*footer)->checksum)
    return std::unexpected(std::format("'{}': corrupt embedded image (checksum mismatch)", path));
  if (auto ok = check_version(image, **footer, path); !ok) return std::unexpected(ok.error());
  return image;
}

namespace {

// Maps `size` bytes of `fd` from `offset`, private and writable, for the life of the process.
std::expected<std::span<uint8_t>, std::string> map_range(int fd, const std::string& path, uint64_t offset,
                                                         uint64_t size) {
  // From the start of the page the range starts in (its own, as it is written).
  const auto page = static_cast<uint64_t>(::sysconf(_SC_PAGESIZE));
  const uint64_t skipped = offset % page;
  void* p = ::mmap(nullptr, skipped + size, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd,
                   static_cast<off_t>(offset - skipped));
  if (p == MAP_FAILED) return std::unexpected(std::format("cannot map '{}': {}", path, errno_text()));
  return std::span<uint8_t>(static_cast<uint8_t*>(p) + skipped, size);
}

}  // namespace

std::expected<std::span<uint8_t>, std::string> map_jit_segment(const std::string& path) {
  Fd f(::open(path.c_str(), O_RDONLY | O_CLOEXEC));
  if (f.fd < 0 && errno == ENOENT) return std::span<uint8_t>();
  if (f.fd < 0) return std::unexpected(std::format("cannot open '{}': {}", path, errno_text()));
  auto program = read_footer(f.fd, path);
  if (!program) return std::unexpected(program.error());
  struct stat st {};
  if (::fstat(f.fd, &st) != 0) return std::unexpected(std::format("cannot stat '{}': {}", path, errno_text()));
  const uint64_t end = *program ? (*program)->offset : static_cast<uint64_t>(st.st_size);
  if (end < kFooterSize) return std::span<uint8_t>();
  uint8_t footer[kFooterSize];
  if (!pread_all(f.fd, footer, kFooterSize, end - kFooterSize))
    return std::unexpected(std::format("cannot read '{}'", path));
  if (std::memcmp(footer, kJitMagic, sizeof kJitMagic) != 0) return std::span<uint8_t>();
  const Footer segment{get_le(footer + 8, 8), get_le(footer + 16, 8), static_cast<uint32_t>(get_le(footer + 24, 4)),
                       get_le(footer + 32, 8)};
  if (!is_readable_version(segment.version) || segment.offset > end || segment.size > segment.offset - kFooterSize)
    return std::unexpected(std::format("'{}': corrupt JIT segment", path));
  return map_range(f.fd, path, end - segment.offset, segment.size);
}

std::expected<std::span<uint8_t>, std::string> map_embedded_image(const std::string& path) {
  Fd f(::open(path.c_str(), O_RDONLY | O_CLOEXEC));
  if (f.fd < 0 && errno == ENOENT) return std::span<uint8_t>();
  if (f.fd < 0) return std::unexpected(std::format("cannot open '{}': {}", path, errno_text()));
  auto footer = read_footer(f.fd, path);
  if (!footer) return std::unexpected(footer.error());
  if (!*footer || (*footer)->size == 0) return std::span<uint8_t>();
  auto image = map_range(f.fd, path, (*footer)->offset, (*footer)->size);
  if (!image) return image;
  if (auto ok = check_version(*image, **footer, path); !ok) return std::unexpected(ok.error());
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

}  // namespace kit::image
