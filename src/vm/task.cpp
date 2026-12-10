#include "vm/task.h"

#include <sys/mman.h>

#include <cstdio>
#include <cstdlib>
#include <new>

namespace kit {

namespace {

// Reserves `bytes` of zeroed address space, committed lazily by the OS.
void* reserve(std::size_t bytes) {
  void* p = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  if (p == MAP_FAILED) {
    std::fprintf(stderr, "kit: cannot reserve %zu bytes for a task stack\n", bytes);
    std::abort();
  }
  return p;
}

}  // namespace

Task::Task(std::size_t slot_bytes, std::size_t frame_capacity_in)
    : slot_capacity(slot_bytes / sizeof(uint64_t)), frame_capacity(frame_capacity_in) {
  slots = static_cast<uint64_t*>(reserve((slot_capacity + kSlotSlack) * sizeof(uint64_t)));
  frames = static_cast<Frame*>(reserve(frame_capacity * sizeof(Frame)));
  frame_top = frames;
  frame_end = frames + frame_capacity;
}

Task::~Task() {
  ::munmap(slots, (slot_capacity + kSlotSlack) * sizeof(uint64_t));
  ::munmap(frames, frame_capacity * sizeof(Frame));
}

}  // namespace kit
