// OS support for the compiler daemon (compiler/daemon/): local sockets with length-prefixed frames,
// locks, detached start, and fork with captured output. Only the compiler declares these.

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <format>
#include <fstream>
#include <iterator>
#include <poll.h>
#include <signal.h>
#include <string>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>
#ifdef __linux__
#include <sys/syscall.h>
#endif

#include "image/exe.h"
#include "runtime/heap.h"
#include "runtime/rapidhash.h"
#include "vm/native_util.h"
#include "vm/vm.h"

namespace kit {

namespace {

constexpr std::size_t kMaxFrame = std::size_t{64} << 20;
// The descriptor on which a started daemon reports that it listens.
constexpr int kReadyFd = 3;

using Result = std::expected<Value, std::string>;

Result i32(int v) { return Value::of_i32(v); }
Result boolean(bool v) { return Value::of_bool(v); }
Result nothing() { return Value{Type::void_(), 0}; }
Result no_bytes() { return Value{Type::ref_array(Type::u8()).or_null(), 0}; }

int64_t now_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

std::expected<std::string, std::string> arg_string(std::span<const Value> args, std::size_t at) {
  auto sv = byte_slice(args[at], args[at + 1], "kit.rt.daemon");
  if (!sv) return std::unexpected(sv.error());
  return std::string(*sv);
}

void close_on_exec(int fd) {
  if (fd >= 0) ::fcntl(fd, F_SETFD, FD_CLOEXEC);
}

// Closes every descriptor from `first` up.
void close_from(int first) {
#if defined(__linux__) && defined(SYS_close_range)
  if (::syscall(SYS_close_range, static_cast<unsigned>(first), ~0U, 0U) == 0) return;
#endif
  const long max = ::sysconf(_SC_OPEN_MAX);
  for (int fd = first; fd < (max < 0 || max > 65536 ? 65536 : max); ++fd) ::close(fd);
}

bool unix_address(const std::string& path, sockaddr_un& out) {
  out = {};
  out.sun_family = AF_UNIX;
  if (path.size() >= sizeof(out.sun_path)) return false;
  std::memcpy(out.sun_path, path.data(), path.size());
  return true;
}

int unix_socket() {
  int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
  close_on_exec(fd);
#ifdef SO_NOSIGPIPE
  int on = 1;
  if (fd >= 0) ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
#endif
  return fd;
}

// Waits until `fd` allows `events`; false at the deadline.
bool wait_for(int fd, short events, int64_t deadline) {
  for (;;) {
    const int64_t left = std::max<int64_t>(0, deadline - now_ms());
    pollfd p{fd, events, 0};
    const int n = ::poll(&p, 1, static_cast<int>(std::min<int64_t>(left, 1 << 30)));
    if (n > 0) return true;
    if (n == 0 && left == 0) return false;
    if (n < 0 && errno != EINTR) return false;
  }
}

bool transfer(int fd, char* data, std::size_t size, bool sending, int64_t deadline) {
  std::size_t done = 0;
  while (done < size) {
    if (!wait_for(fd, sending ? POLLOUT : POLLIN, deadline)) return false;
#ifdef MSG_NOSIGNAL
    const int flags = MSG_NOSIGNAL | MSG_DONTWAIT;
#else
    const int flags = MSG_DONTWAIT;
#endif
    const ssize_t n = sending ? ::send(fd, data + done, size - done, flags)
                              : ::recv(fd, data + done, size - done, MSG_DONTWAIT);
    if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) continue;
    if (n <= 0) return false;
    done += static_cast<std::size_t>(n);
  }
  return true;
}

// kit.rt.daemonRuntimeDir(): the private directory of this user's daemons, or null.
Result rt_runtime_dir(NativeContext& ctx, std::span<const Value>) {
  // A socket path is at most 107 bytes; the name in the directory takes 22.
  constexpr std::size_t kMaxDir = 107 - 22;
  std::string dir;
  if (const char* xdg = std::getenv("XDG_RUNTIME_DIR"); xdg && xdg[0] == '/') dir = std::string(xdg) + "/kit-daemon";
  if (dir.empty() || dir.size() > kMaxDir) dir = std::format("/tmp/kit-daemon-{}", ::geteuid());
  if (::mkdir(dir.c_str(), 0700) != 0 && errno != EEXIST) return no_bytes();
  struct stat st {};
  if (::lstat(dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != ::geteuid() || (st.st_mode & 077) != 0)
    return no_bytes();
  return alloc_u8_array(ctx, dir);
}

// kit.rt.daemonSelfId(): a hash of this executable's content, or null when it does not carry its
// own image (kitrt --image), so that the executable alone does not identify the program.
Result rt_self_id(NativeContext& ctx, std::span<const Value>) {
  if (std::getenv("KIT_IMAGE")) return no_bytes();
#ifdef __linux__
  const int fd = ::open("/proc/self/exe", O_RDONLY | O_CLOEXEC);  // the running content, even if replaced
#else
  const int fd = ::open(image::self_exe_path().c_str(), O_RDONLY | O_CLOEXEC);
#endif
  if (fd < 0) return no_bytes();
  struct stat st {};
  if (::fstat(fd, &st) != 0 || st.st_size <= 0) {
    ::close(fd);
    return no_bytes();
  }
  const auto size = static_cast<std::size_t>(st.st_size);
  void* map = ::mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
  ::close(fd);
  if (map == MAP_FAILED) return no_bytes();
  // The footer of an embedded image (image/exe.h).
  const bool embedded = size >= image::kFooterSize &&
                        std::memcmp(static_cast<const char*>(map) + size - image::kFooterSize, image::kExeMagic,
                                    sizeof(image::kExeMagic)) == 0;
  const uint64_t hash = embedded ? rapidhash(map, size) : 0;
  ::munmap(map, size);
  if (!embedded) return no_bytes();
  return alloc_u8_array(ctx, std::format("{:016x}-{}", hash, size));
}

// kit.rt.daemonFileStamp(path): what changes when a file is replaced or rewritten; "" without one.
Result rt_file_stamp(NativeContext& ctx, std::span<const Value> args) {
  auto path = arg_string(args, 0);
  if (!path) return std::unexpected(path.error());
  struct stat st {};
  if (::stat(path->c_str(), &st) != 0) return alloc_u8_array(ctx, "");
#ifdef __APPLE__
  const auto mtime = st.st_mtimespec;
#else
  const auto mtime = st.st_mtim;
#endif
  return alloc_u8_array(ctx, std::format("{}:{}:{}:{}.{}", st.st_dev, st.st_ino, st.st_size, mtime.tv_sec,
                                         mtime.tv_nsec));
}

// kit.rt.daemonListen(path): a listening socket that replaces whatever is at `path`, or -1.
Result rt_listen(NativeContext&, std::span<const Value> args) {
  auto path = arg_string(args, 0);
  if (!path) return std::unexpected(path.error());
  sockaddr_un address;
  if (!unix_address(*path, address)) return i32(-1);
  const int fd = unix_socket();
  if (fd < 0) return i32(-1);
  ::unlink(path->c_str());
  if (::bind(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 || ::listen(fd, 64) != 0) {
    ::close(fd);
    return i32(-1);
  }
  return i32(fd);
}

// kit.rt.daemonConnect(path): a connected socket, or -1.
Result rt_connect(NativeContext&, std::span<const Value> args) {
  auto path = arg_string(args, 0);
  if (!path) return std::unexpected(path.error());
  sockaddr_un address;
  if (!unix_address(*path, address)) return i32(-1);
  const int fd = unix_socket();
  if (fd < 0) return i32(-1);
  // Non-blocking: a full backlog (a hung daemon) fails instead of waiting for it.
  ::fcntl(fd, F_SETFL, O_NONBLOCK);
  if (::connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
    ::close(fd);
    return i32(-1);
  }
  return i32(fd);
}

// kit.rt.daemonAccept(listener): the next connection of this user, or -1.
Result rt_accept(NativeContext&, std::span<const Value> args) {
  const int fd = ::accept(args[0].as_i32(), nullptr, nullptr);
  if (fd < 0) return i32(-1);
  close_on_exec(fd);
  uid_t uid = static_cast<uid_t>(-1);
#ifdef __linux__
  ucred peer{};
  socklen_t len = sizeof(peer);
  if (::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &len) == 0) uid = peer.uid;
#else
  gid_t gid;
  if (::getpeereid(fd, &uid, &gid) != 0) uid = static_cast<uid_t>(-1);
#endif
  if (uid != ::geteuid()) {
    ::close(fd);
    return i32(-1);
  }
  return i32(fd);
}

// kit.rt.daemonPoll(fd, timeoutMs): whether `fd` has something to read (or to accept).
Result rt_poll(NativeContext&, std::span<const Value> args) {
  return boolean(wait_for(args[0].as_i32(), POLLIN, now_ms() + args[1].as_i32()));
}

// kit.rt.daemonSend(fd, bytes, len, timeoutMs): one frame, a 32-bit length and the bytes.
Result rt_send(NativeContext&, std::span<const Value> args) {
  auto sv = byte_slice(args[1], args[2], "kit.rt.daemonSend");
  if (!sv) return std::unexpected(sv.error());
  if (sv->size() > kMaxFrame) return boolean(false);
  const auto len = static_cast<uint32_t>(sv->size());
  std::string frame(reinterpret_cast<const char*>(&len), sizeof(len));
  frame += *sv;
  return boolean(transfer(args[0].as_i32(), frame.data(), frame.size(), true, now_ms() + args[3].as_i32()));
}

// kit.rt.daemonReceive(fd, timeoutMs): the next frame; null on timeout, end or an oversized length.
Result rt_receive(NativeContext& ctx, std::span<const Value> args) {
  const int fd = args[0].as_i32();
  const int64_t deadline = now_ms() + args[1].as_i32();
  uint32_t len = 0;
  if (!transfer(fd, reinterpret_cast<char*>(&len), sizeof(len), false, deadline) || len > kMaxFrame) return no_bytes();
  std::string body(len, '\0');
  if (!transfer(fd, body.data(), body.size(), false, deadline)) return no_bytes();
  return alloc_u8_array(ctx, body);
}

Result rt_close(NativeContext&, std::span<const Value> args) {
  ::close(args[0].as_i32());
  return nothing();
}

// kit.rt.daemonLock(path, wait): an exclusively locked file, or -1 (held elsewhere, without `wait`).
// The lock lasts until the descriptor is closed, which the end of the process does.
Result rt_lock(NativeContext&, std::span<const Value> args) {
  auto path = arg_string(args, 0);
  if (!path) return std::unexpected(path.error());
  const int fd = ::open(path->c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
  if (fd < 0) return i32(-1);
  const int op = LOCK_EX | (args[2].as_bool() ? 0 : LOCK_NB);
  while (::flock(fd, op) != 0) {
    if (errno == EINTR) continue;
    ::close(fd);
    return i32(-1);
  }
  return i32(fd);
}

// kit.rt.daemonSpawn(argv, len, timeoutMs): starts NUL-terminated `argv` as a daemon: its own session,
// no descriptor of the caller. True once it calls kit.rt.daemonReady.
Result rt_spawn(NativeContext&, std::span<const Value> args) {
  auto packed = arg_string(args, 0);
  if (!packed) return std::unexpected(packed.error());
  std::vector<char*> argv;
  for (std::size_t at = 0; at < packed->size(); at = packed->find('\0', at) + 1) {
    argv.push_back(packed->data() + at);
    if (packed->find('\0', at) == std::string::npos) return boolean(false);
  }
  if (argv.empty()) return boolean(false);
  argv.push_back(nullptr);
  const char* log = std::getenv("KIT_DAEMON_LOG");
  int ready[2];
  if (::pipe(ready) != 0) return boolean(false);
  close_on_exec(ready[0]);
  const pid_t child = ::fork();
  if (child < 0) {
    ::close(ready[0]);
    ::close(ready[1]);
    return boolean(false);
  }
  if (child == 0) {
    // Only async-signal-safe calls until exec: the GC workers are not here.
    ::setsid();
    if (::fork() != 0) ::_exit(0);
    ::close(ready[0]);
    if (ready[1] != kReadyFd) ::dup2(ready[1], kReadyFd);
    const int null = ::open("/dev/null", O_RDWR);
    const int out = log ? ::open(log, O_WRONLY | O_CREAT | O_APPEND, 0600) : -1;
    ::dup2(null, 0);
    ::dup2(out < 0 ? null : out, 1);
    ::dup2(out < 0 ? null : out, 2);
    ::fcntl(kReadyFd, F_SETFD, 0);
    close_from(kReadyFd + 1);
    ::execv(argv[0], argv.data());
    ::_exit(127);
  }
  ::close(ready[1]);
  while (::waitpid(child, nullptr, 0) < 0 && errno == EINTR) {}
  char byte = 0;
  const bool ok = wait_for(ready[0], POLLIN, now_ms() + args[2].as_i32()) && ::read(ready[0], &byte, 1) == 1;
  ::close(ready[0]);
  return boolean(ok);
}

Result rt_ready(NativeContext&, std::span<const Value>) {
  ::signal(SIGPIPE, SIG_IGN);
  const char byte = 'R';
  [[maybe_unused]] const ssize_t n = ::write(kReadyFd, &byte, 1);
  ::close(kReadyFd);
  return nothing();
}

// kit.rt.daemonCapture(): an anonymous file for a forked command's output, or -1.
Result rt_capture(NativeContext&, std::span<const Value>) {
  char path[] = "/tmp/kit-capture-XXXXXX";
  const int fd = ::mkstemp(path);
  if (fd < 0) return i32(-1);
  ::unlink(path);
  close_on_exec(fd);
  return i32(fd);
}

// kit.rt.daemonCaptured(fd): what was written into a capture file, or null if it is too large.
Result rt_captured(NativeContext& ctx, std::span<const Value> args) {
  const int fd = args[0].as_i32();
  struct stat st {};
  if (::fstat(fd, &st) != 0 || static_cast<std::size_t>(st.st_size) > kMaxFrame / 2) return no_bytes();
  std::string out(static_cast<std::size_t>(st.st_size), '\0');
  std::size_t done = 0;
  while (done < out.size()) {
    const ssize_t n = ::pread(fd, out.data() + done, out.size() - done, static_cast<off_t>(done));
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) return no_bytes();
    done += static_cast<std::size_t>(n);
  }
  return alloc_u8_array(ctx, out);
}

// kit.rt.daemonFork(out, err): forks this program. The child gets 0; its stdout and stderr are the
// given files and it has no other descriptor above them. The parent gets the child's pid.
Result rt_fork(NativeContext& ctx, std::span<const Value> args) {
  const int out = args[0].as_i32(), err = args[1].as_i32();
  ctx.vm.flush_stdout();
  std::fflush(nullptr);
  ctx.heap.stop_workers();  // fork keeps only this thread
  const pid_t pid = ::fork();
  if (pid != 0) return i32(pid);
  const int null = ::open("/dev/null", O_RDONLY);
  ::dup2(null, 0);
  ::dup2(out, 1);
  ::dup2(err, 2);
  close_from(3);
  return i32(0);
}

// kit.rt.daemonWait(pid): -1 while the child runs, else its exit status (256 and up: a signal).
Result rt_wait(NativeContext&, std::span<const Value> args) {
  int status = 0;
  const pid_t n = ::waitpid(args[0].as_i32(), &status, WNOHANG);
  if (n == 0 || (n < 0 && errno == EINTR)) return i32(-1);
  if (n < 0) return i32(256);
  return i32(WIFEXITED(status) ? WEXITSTATUS(status) : 256 + WTERMSIG(status));
}

Result rt_kill(NativeContext&, std::span<const Value> args) {
  const int pid = args[0].as_i32();
  if (pid > 1) ::kill(pid, SIGKILL);
  return nothing();
}

Result rt_pid(NativeContext&, std::span<const Value>) { return i32(static_cast<int>(::getpid())); }

// kit.rt.daemonCommandLine(pid): the NUL-terminated arguments of a process; null if unknown.
Result rt_command_line(NativeContext& ctx, std::span<const Value> args) {
  std::ifstream in(std::format("/proc/{}/cmdline", args[0].as_i32()), std::ios::binary);
  if (!in) return no_bytes();
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  return alloc_u8_array(ctx, text);
}

Result rt_now(NativeContext&, std::span<const Value>) { return Value::of_i64(now_ms()); }

Result rt_chdir(NativeContext&, std::span<const Value> args) {
  auto path = arg_string(args, 0);
  if (!path) return std::unexpected(path.error());
  return boolean(::chdir(path->c_str()) == 0);
}

}  // namespace

void register_daemon_natives(std::unordered_map<std::string, NativeEntry>& out) {
  const Type u8arr_null = Type::ref_array(Type::u8()).or_null();
  const Type view = Type::ref_array(Type::u8(), ArrayKind::ReadOnly);
  const Type n = Type::i32(), b = Type::bool_(), v = Type::void_();
  out.emplace("kit.rt.daemonRuntimeDir", NativeEntry{{}, u8arr_null, rt_runtime_dir});
  out.emplace("kit.rt.daemonSelfId", NativeEntry{{}, u8arr_null, rt_self_id});
  out.emplace("kit.rt.daemonFileStamp", NativeEntry{{view, n}, Type::ref_array(Type::u8()), rt_file_stamp});
  out.emplace("kit.rt.daemonListen", NativeEntry{{view, n}, n, rt_listen});
  out.emplace("kit.rt.daemonConnect", NativeEntry{{view, n}, n, rt_connect});
  out.emplace("kit.rt.daemonAccept", NativeEntry{{n}, n, rt_accept});
  out.emplace("kit.rt.daemonPoll", NativeEntry{{n, n}, b, rt_poll});
  out.emplace("kit.rt.daemonSend", NativeEntry{{n, view, n, n}, b, rt_send});
  out.emplace("kit.rt.daemonReceive", NativeEntry{{n, n}, u8arr_null, rt_receive});
  out.emplace("kit.rt.daemonClose", NativeEntry{{n}, v, rt_close});
  out.emplace("kit.rt.daemonLock", NativeEntry{{view, n, b}, n, rt_lock});
  out.emplace("kit.rt.daemonSpawn", NativeEntry{{view, n, n}, b, rt_spawn});
  out.emplace("kit.rt.daemonReady", NativeEntry{{}, v, rt_ready});
  out.emplace("kit.rt.daemonCapture", NativeEntry{{}, n, rt_capture});
  out.emplace("kit.rt.daemonCaptured", NativeEntry{{n}, u8arr_null, rt_captured});
  out.emplace("kit.rt.daemonFork", NativeEntry{{n, n}, n, rt_fork});
  out.emplace("kit.rt.daemonWait", NativeEntry{{n}, n, rt_wait});
  out.emplace("kit.rt.daemonKill", NativeEntry{{n}, v, rt_kill});
  out.emplace("kit.rt.daemonPid", NativeEntry{{}, n, rt_pid});
  out.emplace("kit.rt.daemonCommandLine", NativeEntry{{n}, u8arr_null, rt_command_line});
  out.emplace("kit.rt.daemonNow", NativeEntry{{}, Type::i64(), rt_now});
  out.emplace("kit.rt.daemonChdir", NativeEntry{{view, n}, b, rt_chdir});
}

}  // namespace kit
