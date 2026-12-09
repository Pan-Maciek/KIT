#pragma once

// Source locations and error reporting for the .k front end.

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kit::front {

// 1-based line and column (columns count bytes).
struct SourceLoc {
  uint32_t line = 0;
  uint32_t col = 0;
  bool operator==(const SourceLoc&) const = default;
};

struct Diagnostic {
  SourceLoc loc;
  std::string message;
};

// Collects errors from every phase. Formats them as
// "<file>:<line>:<col>: error: <message>".
class Diagnostics {
 public:
  explicit Diagnostics(std::string filename) : filename_(std::move(filename)) {}

  // Records an error. Exact duplicates (same position and text) are dropped,
  // and nothing beyond kMaxErrors is kept.
  void error(SourceLoc loc, std::string message);

  bool has_errors() const { return count_ > 0; }
  std::size_t count() const { return count_; }
  const std::vector<Diagnostic>& all() const { return diags_; }
  const std::string& filename() const { return filename_; }

  std::string format(const Diagnostic& d) const;
  // All diagnostics, one per line (no trailing newline).
  std::string format_all() const;

  static constexpr std::size_t kMaxErrors = 100;

 private:
  std::string filename_;
  std::vector<Diagnostic> diags_;
  std::size_t count_ = 0;
};

}  // namespace kit::front
