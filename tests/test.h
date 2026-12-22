#pragma once

// A tiny self-contained test framework.
//
//   TEST(name) { CHECK(x == 1); CHECK_EQ(a, b); }
//
// CHECK failures are recorded and the test continues; REQUIRE aborts the
// current test.

#include <format>
#include <functional>
#include <print>
#include <string>
#include <string_view>
#include <vector>

// Absolute directories of this checkout (support/paths.cpp).
extern const char* const KIT_SOURCE_DIR;
extern const char* const KIT_BINARY_DIR;
extern const char* const KIT_EXAMPLES_DIR;
extern const char* const KIT_OUTCOMES_DIR;

namespace kit::test {

struct TestCase {
  std::string_view name;
  std::string_view file;  // __FILE__ of the TEST
  std::function<void()> fn;
};

std::vector<TestCase>& registry();
std::string_view current_test();  // the name of the running TEST
void report_failure(const char* file, int line, const std::string& msg);

struct Registrar {
  Registrar(std::string_view name, std::string_view file, std::function<void()> fn) {
    registry().push_back({name, file, std::move(fn)});
  }
};

struct RequireFailed {};

template <typename T>
std::string show(const T& v) {
  if constexpr (std::formattable<T, char>) return std::format("{}", v);
  else return "<?>";
}

}  // namespace kit::test

#define KIT_CONCAT2(a, b) a##b
#define KIT_CONCAT(a, b) KIT_CONCAT2(a, b)

#define TEST(name)                                                                  \
  static void KIT_CONCAT(test_fn_, name)();                                         \
  static ::kit::test::Registrar KIT_CONCAT(test_reg_, name)(#name, __FILE__, KIT_CONCAT(test_fn_, name)); \
  static void KIT_CONCAT(test_fn_, name)()

#define CHECK(cond)                                                              \
  do {                                                                           \
    if (!(cond)) ::kit::test::report_failure(__FILE__, __LINE__, "CHECK(" #cond ")"); \
  } while (0)

#define REQUIRE(cond)                                                              \
  do {                                                                             \
    if (!(cond)) {                                                                 \
      ::kit::test::report_failure(__FILE__, __LINE__, "REQUIRE(" #cond ")");       \
      throw ::kit::test::RequireFailed{};                                          \
    }                                                                              \
  } while (0)

#define CHECK_EQ(a, b)                                                                     \
  do {                                                                                     \
    const auto& kit_a_ = (a);                                                              \
    const auto& kit_b_ = (b);                                                              \
    if (!(kit_a_ == kit_b_))                                                               \
      ::kit::test::report_failure(__FILE__, __LINE__,                                      \
                                  std::format("CHECK_EQ({}, {}): {} != {}", #a, #b,        \
                                              ::kit::test::show(kit_a_), ::kit::test::show(kit_b_))); \
  } while (0)
