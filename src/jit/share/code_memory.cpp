#include "jit/share/code_memory.h"

#include <algorithm>
#include <cstring>

#include "jit/share/os.h"

namespace kit {

namespace {
constexpr std::size_t kChunk = std::size_t{256} << 10;
constexpr std::size_t round_up(std::size_t n, std::size_t to) { return (n + to - 1) / to * to; }
}  // namespace

CodeMemory::~CodeMemory() {
  for (auto [base, size] : chunks_) jit_os::release_table(base, size);
}

void* CodeMemory::install(std::span<const uint8_t> code) {
  const std::size_t page = jit_os::page_size();
  const std::size_t room = round_up(std::max<std::size_t>(code.size(), 1), kCodeAlign);
  if (room > static_cast<std::size_t>(end_ - next_)) {
    const std::size_t size = std::max(kChunk, round_up(room, page));
    void* base = jit_os::reserve_table(size);
    if (!base) return nullptr;
    chunks_.emplace_back(base, size);
    next_ = static_cast<uint8_t*>(base);
    end_ = next_ + size;
  }
  uint8_t* at = next_;
  auto* first = reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(at) / page * page);
  const std::size_t bytes = round_up(static_cast<std::size_t>(at + room - first), page);
  if (!jit_os::make_writable(first, bytes)) return nullptr;
  std::memcpy(at, code.data(), code.size());
  if (!jit_os::make_executable(first, bytes)) return nullptr;
  jit_os::flush_icache(at, code.size());
  next_ += room;
  return at;
}

}  // namespace kit
