// Unified logging of the runtime's internals, in the manner of the JVM's -Xlog:
// `KIT_LOG=gc,jit` (or `kit run --log gc,jit`) prints one line per event to
// stderr, tagged and stamped with the seconds since the process started:
//
//   [0.042s][gc] Pause Young: 4.0M->0.3M (heap 8.0M), promoted 120K, 0.412 ms
//   [0.044s][jit] compile fib tier 1 (312 bytes)
//
// Tags: gc, jit, startup (how long each step before the program runs took), all. Unknown tags are an error where the spec is parsed.
// The flags live in HeapOptions::log_gc and JitOptions::log_jit, so a heap or a
// VM that is an implementation detail (the one kitc runs in) is not affected.
#pragma once

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <string>
#include <string_view>

namespace kit::log {

struct Tags {
  bool gc = false;
  bool jit = false;
  bool startup = false;
};

// Parses "gc,jit" / "all" (empty: nothing). On an unknown tag returns false
// and puts it in `bad`.
inline bool parse(std::string_view spec, Tags& out, std::string& bad) {
  while (!spec.empty()) {
    const std::size_t comma = spec.find(',');
    std::string_view tag = spec.substr(0, comma);
    spec = comma == std::string_view::npos ? std::string_view{} : spec.substr(comma + 1);
    if (tag == "gc") out.gc = true;
    else if (tag == "jit") out.jit = true;
    else if (tag == "startup") out.startup = true;
    else if (tag == "all") out.gc = out.jit = out.startup = true;
    else if (!tag.empty()) {
      bad = std::string(tag);
      return false;
    }
  }
  return true;
}

// The tags of the environment variable KIT_LOG (unknown tags are ignored).
inline Tags from_env() {
  Tags t;
  std::string bad;
  if (const char* e = std::getenv("KIT_LOG"); e && *e) parse(e, t, bad);
  return t;
}

inline double uptime() {
  static const auto start = std::chrono::steady_clock::now();
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

// Starts the clock; called early so that the stamps count from startup.
inline void init() { (void)uptime(); }

// "4.0M", "120K", "17B"
inline std::string bytes(std::size_t n) {
  if (n >= (std::size_t{1} << 30)) return std::format("{:.1f}G", static_cast<double>(n) / (1 << 30));
  if (n >= (std::size_t{1} << 20)) return std::format("{:.1f}M", static_cast<double>(n) / (1 << 20));
  if (n >= (std::size_t{1} << 10)) return std::format("{}K", n >> 10);
  return std::format("{}B", n);
}

template <class... Args>
void write(std::string_view tag, std::format_string<Args...> fmt, Args&&... args) {
  std::string line = std::format("[{:.3f}s][{}] ", uptime(), tag) + std::format(fmt, std::forward<Args>(args)...);
  line += '\n';
  std::fwrite(line.data(), 1, line.size(), stderr);
}

// Startup is one sequence of steps on one thread, so this needs no options: logs that `step` ended, and the time since
// the last one did.
inline void startup(std::string_view step) {
  static const bool on = from_env().startup;
  if (!on) return;
  static double last = 0;
  const double now = uptime();
  write("startup", "{:7.2f} ms  {}", (now - last) * 1000, step);
  last = uptime();
}

}  // namespace kit::log
