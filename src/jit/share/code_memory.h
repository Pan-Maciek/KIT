#pragma once

// Executable memory for one Vm's code. Pages are never writable and executable at once: a page is made writable
// while code is copied into it and executable afterwards. That is safe because one thread runs a Vm's code, and it
// is in here then. Code is freed only with all of it.

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace kit {

// Where every block of code starts: a multiple of this, as the Kit JIT keeps its jumps within such lines
// (`Assembler.padsJumps`).
inline constexpr std::size_t kCodeAlign = 32;

class CodeMemory {
 public:
  CodeMemory() = default;
  CodeMemory(const CodeMemory&) = delete;
  CodeMemory& operator=(const CodeMemory&) = delete;
  ~CodeMemory();

  // Copies `code` to an address that runs it, aligned to kCodeAlign. Null on failure.
  void* install(std::span<const uint8_t> code);

 private:
  std::vector<std::pair<void*, std::size_t>> chunks_;
  uint8_t* next_ = nullptr;
  uint8_t* end_ = nullptr;
};

}  // namespace kit
