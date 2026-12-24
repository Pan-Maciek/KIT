#include "jit/share/platform.h"
KIT_JIT_REQUIRE_OS_POSIX;

#include <sys/mman.h>
#include <unistd.h>

#include "jit/share/os.h"

namespace kit::jit_os {

void* reserve_table(std::size_t bytes) {
  void* table = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  return table == MAP_FAILED ? nullptr : table;
}

bool make_executable(void* ptr, std::size_t bytes) { return ::mprotect(ptr, bytes, PROT_READ | PROT_EXEC) == 0; }

bool make_writable(void* ptr, std::size_t bytes) { return ::mprotect(ptr, bytes, PROT_READ | PROT_WRITE) == 0; }

std::size_t page_size() {
  static const auto size = static_cast<std::size_t>(::sysconf(_SC_PAGESIZE));
  return size;
}

unsigned long process_id() { return static_cast<unsigned long>(::getpid()); }

void release_table(void* ptr, std::size_t bytes) { ::munmap(ptr, bytes); }

}  // namespace kit::jit_os
