#include <cstdio>
#include <exception>
#include <fstream>
#include <set>
#include <string>

#include "test.h"

namespace kit::test {

namespace {
int g_failures_in_test = 0;
std::string_view g_current_test;
}

std::string_view current_test() { return g_current_test; }

std::vector<TestCase>& registry() {
  static std::vector<TestCase> tests;
  return tests;
}

void report_failure(const char* file, int line, const std::string& msg) {
  ++g_failures_in_test;
  std::println(stderr, "  {}:{}: {}", file, line, msg);
}

}  // namespace kit::test

// Usage: kit_tests [--xfail FILE] [--shard I/N] [NAME-FILTER]
//
// --shard I/N runs only the tests whose registration index is I modulo N, so ctest can
// run the N shards in parallel.
//
// --xfail FILE lists tests (one name per line, '#' comments) that are known to
// fail; their failures are reported as "XFAIL" and do not fail the run, but a
// listed test that passes does ("XPASS": remove it from the list).
int main(int argc, char** argv) {
  using namespace kit::test;
  std::string_view filter;
  std::set<std::string, std::less<>> xfail;
  std::size_t shard = 0, shards = 1;
  for (int i = 1; i < argc; ++i) {
    std::string_view a = argv[i];
    if (a == "--xfail" && i + 1 < argc) {
      std::ifstream f(argv[++i]);
      if (!f) {
        std::println(stderr, "kit_tests: cannot read '{}'", argv[i]);
        return 2;
      }
      for (std::string line; std::getline(f, line);) {
        line = line.substr(0, line.find('#'));
        while (!line.empty() && (line.back() == ' ' || line.back() == '\t' || line.back() == '\r')) line.pop_back();
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.erase(0, 1);
        if (!line.empty()) xfail.insert(line);
      }
    } else if (a == "--shard" && i + 1 < argc) {
      if (std::sscanf(argv[++i], "%zu/%zu", &shard, &shards) != 2 || shards == 0 || shard >= shards) {
        std::println(stderr, "kit_tests: --shard wants I/N with I < N");
        return 2;
      }
    } else {
      filter = a;
    }
  }
  int passed = 0, failed = 0, xfailed = 0, xpassed = 0;
  std::size_t index = 0;
  for (const TestCase& t : registry()) {
    if (index++ % shards != shard) continue;
    if (!filter.empty() && t.name.find(filter) == std::string_view::npos) continue;
    bool expect_fail = xfail.contains(t.name);
    g_failures_in_test = 0;
    g_current_test = t.name;
    try {
      t.fn();
    } catch (const RequireFailed&) {
    } catch (const std::exception& e) {
      report_failure("<exception>", 0, e.what());
    }
    if (expect_fail) {
      if (g_failures_in_test == 0) {
        ++xpassed;
        std::println(stderr, "XPASS {} (listed with --xfail, but passed: remove it from the list)", t.name);
      } else {
        ++xfailed;
        std::println(stderr, "XFAIL {}", t.name);
      }
    } else if (g_failures_in_test == 0) {
      ++passed;
    } else {
      ++failed;
      std::println(stderr, "FAIL {}", t.name);
    }
  }
  if (xfail.empty()) {
    std::println("{} passed, {} failed", passed, failed);
  } else {
    std::println("{} passed, {} failed, {} expected failures, {} unexpected passes", passed, failed, xfailed, xpassed);
  }
  return failed == 0 && xpassed == 0 ? 0 : 1;
}
