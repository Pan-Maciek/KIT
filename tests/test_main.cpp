#include <cstdio>
#include <exception>

#include "test.h"

namespace kit::test {

namespace {
int g_failures_in_test = 0;
}

std::vector<TestCase>& registry() {
  static std::vector<TestCase> tests;
  return tests;
}

void report_failure(const char* file, int line, const std::string& msg) {
  ++g_failures_in_test;
  std::println(stderr, "  {}:{}: {}", file, line, msg);
}

}  // namespace kit::test

int main(int argc, char** argv) {
  using namespace kit::test;
  std::string_view filter = argc > 1 ? argv[1] : "";
  int passed = 0, failed = 0;
  for (const TestCase& t : registry()) {
    if (!filter.empty() && t.name.find(filter) == std::string_view::npos) continue;
    g_failures_in_test = 0;
    try {
      t.fn();
    } catch (const RequireFailed&) {
    } catch (const std::exception& e) {
      report_failure("<exception>", 0, e.what());
    }
    if (g_failures_in_test == 0) {
      ++passed;
    } else {
      ++failed;
      std::println(stderr, "FAIL {}", t.name);
    }
  }
  std::println("{} passed, {} failed", passed, failed);
  return failed == 0 ? 0 : 1;
}
