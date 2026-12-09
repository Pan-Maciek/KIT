#pragma once

// Source locations and error reporting for the .k front end.

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kit::front {

// 1-based line and column (columns count bytes), plus 0-based file index.
struct SourceLoc {
  uint32_t line = 0;
  uint32_t col = 0;
  uint32_t file = 0;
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
  explicit Diagnostics(std::string filename) : filenames_{std::move(filename)} {}
  Diagnostics() = default;

  uint32_t add_file(std::string filename) {
    uint32_t id = static_cast<uint32_t>(filenames_.size());
    filenames_.push_back(std::move(filename));
    return id;
  }

  // Records an error. Exact duplicates (same position and text) are dropped,
  // and nothing beyond kMaxErrors is kept.
  void error(SourceLoc loc, std::string message);

  bool has_errors() const { return count_ > 0; }
  std::size_t count() const { return count_; }
  const std::vector<Diagnostic>& all() const { return diags_; }
  const std::string& filename(uint32_t file = 0) const {
    static const std::string kEmpty = "<input>";
    return file < filenames_.size() ? filenames_[file] : kEmpty;
  }

  std::string format(const Diagnostic& d) const;
  // All diagnostics, one per line (no trailing newline).
  std::string format_all() const;

  static constexpr std::size_t kMaxErrors = 100;

 private:
  std::vector<std::string> filenames_;
  std::vector<Diagnostic> diags_;
  std::size_t count_ = 0;
};

}  // namespace kit::front
