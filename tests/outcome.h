#pragma once

// Running a function of a module and checking everything it did (result,
// output, errors with their stack traces, exit code) against the record in
// tests/expected/vm/<test>.txt. Run kit_tests with KIT_UPDATE_OUTCOMES=1 to
// rewrite the records, and review the diff.

#include <cstdlib>
#include <format>
#include <fstream>
#include <map>
#include <optional>
#include <print>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "test.h"
#include "vm/vm.h"

namespace kit::test {

struct Outcome {
  bool ok = false;
  Value value;
  std::string error, out, err;
  std::optional<int32_t> exit;

  // Refs differ between heaps: only their null-ness shows.
  std::string show() const {
    std::string s;
    if (ok) {
      s += std::format("ok {}\n", value.type.is_ref() ? (value.bits ? "ref" : "null") : value.to_string());
    } else {
      s += "error\n" + block("  ! ", error);
    }
    if (exit) s += std::format("exit {}\n", *exit);
    return s + block("  > ", out) + block("  2> ", err);
  }
  int32_t as_i32() const {
    if (!ok) std::println(stderr, "  unexpected error: {}", error);
    REQUIRE(ok);
    return value.as_i32();
  }

 private:
  // `text` line by line behind `prefix`; runs of one line are counted.
  static std::string block(std::string_view prefix, std::string_view text) {
    std::string s;
    std::size_t at = 0;
    while (at < text.size()) {
      std::size_t end = text.find('\n', at);
      const bool newline = end != std::string_view::npos;
      if (!newline) end = text.size();
      const std::string_view line = text.substr(at, end - at);
      std::size_t next = end + newline, count = 1;
      while (newline && text.substr(next).starts_with(text.substr(at, end + 1 - at))) {
        next += end + 1 - at;
        ++count;
      }
      s += std::format("{}{}", prefix, line);
      if (count > 1) s += std::format("  [x{}]", count);
      if (!newline) s += "  [no newline]";
      s += '\n';
      at = next;
    }
    return s;
  }
};

struct Cfg {
  HeapOptions heap{};
  std::size_t max_frames = 100'000;
  int repeat = 4;  // calls on one VM
};

inline std::vector<Outcome> run_all(const Module& m, std::string_view fn, const std::vector<Value>& args, JitOptions o,
                                    const Cfg& cfg, JitStats* stats = nullptr) {
  Vm vm(m, cfg.heap, std::move(o));
  vm.max_frames = cfg.max_frames;
  std::vector<Outcome> all;
  for (int i = 0; i < cfg.repeat; ++i) {
    Outcome oc;
    vm.capture_output = &oc.out;
    vm.capture_stderr = &oc.err;
    auto r = vm.call(fn, args);
    oc.ok = r.has_value();
    if (r) oc.value = *r;
    else oc.error = r.error();
    oc.exit = vm.exit_code();
    all.push_back(std::move(oc));
  }
  if (stats) *stats = vm.jit().stats();
  return all;
}

// The text of a record: one entry for the calls `all` of `fn(args)`.
inline std::string record(std::string_view fn, const std::vector<Value>& args, const std::vector<Outcome>& all) {
  std::string s = std::format("== {}(", fn);
  for (std::size_t i = 0; i < args.size(); ++i)
    s += std::format("{}{}", i ? ", " : "", args[i].type.is_ref() ? (args[i].bits ? "ref" : "null") : args[i].to_string());
  s += ")\n";
  for (std::size_t i = 0; i < all.size();) {
    const std::string shown = all[i].show();
    std::size_t n = 1;
    while (i + n < all.size() && all[i + n].show() == shown) ++n;
    s += std::format("-- {} call{}: {}", n, n == 1 ? "" : "s", shown);
    i += n;
  }
  return s;
}

// The text compared. The records come from x86 hardware, where an invalid float operation gives
// the NaN with the sign bit set ("-nan"). On macOS the x86-64 JIT runs under Rosetta 2, which
// gives the positive one, so there "-nan" counts as "nan" (and `[xN]` runs are expanded first,
// since the sign decides how lines group). Elsewhere the text is compared exactly.
inline std::string canonical(const std::string& text) {
#if defined(__APPLE__)
  std::string out;
  std::size_t at = 0;
  while (at < text.size()) {
    std::size_t end = text.find('\n', at);
    std::string line = text.substr(at, end == std::string::npos ? end : end - at);
    at = end == std::string::npos ? text.size() : end + 1;
    int count = 1;
    if (auto x = line.rfind("  [x"); x != std::string::npos && line.ends_with(']')) {
      count = std::atoi(line.c_str() + x + 4);
      line.resize(x);
    }
    for (std::size_t p = line.find("-nan"); p != std::string::npos; p = line.find("-nan", p)) line.erase(p, 1);
    for (int i = 0; i < count; ++i) out += line + '\n';
  }
  return out;
#else
  return text;
#endif
}

// Checks `got` against the next entry of the running test's record.
inline void check_record(const std::string& got) {
  static std::map<std::string, std::size_t, std::less<>> next;
  const std::string test(current_test());
  const std::size_t index = next[test]++;
  const std::string path = std::format("{}/{}.txt", KIT_OUTCOMES_DIR, test);
  if (std::getenv("KIT_UPDATE_OUTCOMES")) {
    std::ofstream(path, index == 0 ? std::ios::trunc : std::ios::app) << got;
    return;
  }
  std::ifstream f(path);
  std::stringstream text;
  text << f.rdbuf();
  const std::string all = text.str();
  std::size_t at = 0;
  for (std::size_t i = 0; i < index && at != std::string::npos; ++i) {
    at = all.find("\n== ", at);
    if (at != std::string::npos) ++at;
  }
  std::string expected;
  if (at != std::string::npos && at < all.size()) {
    const std::size_t end = all.find("\n== ", at);
    expected = all.substr(at, end == std::string::npos ? end : end + 1 - at);
  }
  if (canonical(expected) != canonical(got)) {
    std::println(stderr, "  {} entry {}: expected\n{}  got\n{}", path, index, expected, got);
    CHECK(false);
  }
}

}  // namespace kit::test
