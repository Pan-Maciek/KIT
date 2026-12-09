#include "front/diag.h"

#include <format>

namespace kit::front {

void Diagnostics::error(SourceLoc loc, std::string message) {
  for (const auto& d : diags_)
    if (d.loc == loc && d.message == message) return;
  ++count_;
  if (diags_.size() < kMaxErrors) diags_.push_back({loc, std::move(message)});
}

std::string Diagnostics::format(const Diagnostic& d) const {
  return std::format("{}:{}:{}: error: {}", filename(d.loc.file), d.loc.line, d.loc.col, d.message);
}

std::string Diagnostics::format_all() const {
  std::string out;
  for (const auto& d : diags_) {
    if (!out.empty()) out += '\n';
    out += format(d);
  }
  if (count_ > diags_.size()) out += std::format("\n{}: too many errors, stopping", filename(0));
  return out;
}

}  // namespace kit::front
