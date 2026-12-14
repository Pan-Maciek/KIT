#pragma once

// The GC-root contract between the heap and whoever runs code. The runtime only
// knows slots that hold refs; how they are laid out (tasks, frames, globals) is
// the owner's business (src/vm/), so nothing here depends on the VM.

#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "ir/ir.h"

namespace kit {

// Which slots of a window of 8-byte slots hold refs: a frame's registers, or
// the module's globals. Derived from the declared types (every register has one
// type for the whole function, so this is exact at every instruction).
struct RefMap {
  std::vector<uint64_t> words;

  static RefMap for_function(const Function& fn) {
    RefMap m;
    m.words.assign((fn.regs.size() + 63) / 64, 0);
    for (std::size_t i = 0; i < fn.regs.size(); ++i)
      if (fn.regs[i].type.is_ref()) m.words[i / 64] |= uint64_t{1} << (i % 64);
    return m;
  }

  static RefMap for_globals(const std::vector<GlobalInfo>& globals) {
    RefMap m;
    m.words.assign((globals.size() + 63) / 64, 0);
    for (std::size_t i = 0; i < globals.size(); ++i)
      if (globals[i].type.is_ref()) m.words[i / 64] |= uint64_t{1} << (i % 64);
    return m;
  }

  bool empty() const {
    for (uint64_t w : words)
      if (w) return false;
    return true;
  }

  // Calls f(slot index) for every ref slot.
  template <typename F>
  void for_each(F&& f) const {
    for (std::size_t w = 0; w < words.size(); ++w)
      for (uint64_t bits = words[w]; bits; bits &= bits - 1)
        f(w * 64 + static_cast<std::size_t>(std::countr_zero(bits)));
  }
};

// Collects the root slots of one collection. The collector reads and rewrites
// the slots it is given (objects move), so each must be the live storage of the
// ref, never a copy of it.
class RootVisitor {
 public:
  explicit RootVisitor(std::vector<uintptr_t*>& out) : out_(out) {}

  // One slot holding a ref (or null).
  void slot(void* p) { out_.push_back(static_cast<uintptr_t*>(p)); }
  // The ref slots that `map` names in the window starting at `slots`.
  void window(uint64_t* slots, const RefMap& map) {
    map.for_each([&](std::size_t i) { slot(slots + i); });
  }

 private:
  std::vector<uintptr_t*>& out_;
};

class RootRegistry;

// Ownership of one registration: the roots stay registered exactly as long as
// this object lives (or until reset()). Destroy it before the heap, and before
// the storage it registered: declare it after both.
class [[nodiscard]] RootRegistration {
 public:
  RootRegistration() = default;
  RootRegistration(RootRegistration&& o) noexcept : registry_(std::exchange(o.registry_, nullptr)), id_(o.id_) {}
  RootRegistration& operator=(RootRegistration&& o) noexcept {
    if (this != &o) {
      reset();
      registry_ = std::exchange(o.registry_, nullptr);
      id_ = o.id_;
    }
    return *this;
  }
  ~RootRegistration() { reset(); }

  inline void reset();

 private:
  friend class RootRegistry;
  RootRegistration(RootRegistry* registry, uint64_t id) : registry_(registry), id_(id) {}

  RootRegistry* registry_ = nullptr;
  uint64_t id_ = 0;
};

// The roots a heap scans besides its Handles. Owned by the Heap; used from the
// mutator thread only.
class RootRegistry {
 public:
  RootRegistry() = default;
  ~RootRegistry() { assert(sources_.empty() && blocks_.empty() && "a root registration outlived its heap"); }
  RootRegistry(const RootRegistry&) = delete;  // registrations point at it
  RootRegistry& operator=(const RootRegistry&) = delete;

  // An object that enumerates its own roots at each collection, through
  // `void visit_roots(RootVisitor&) const` (a Task). It must stay where it is.
  template <typename Source>
  RootRegistration add_source(const Source& source) {
    sources_.push_back({++last_id_, &source, [](const void* s, RootVisitor& v) {
                          static_cast<const Source*>(s)->visit_roots(v);
                        }});
    return {this, last_id_};
  }
  template <typename Source>
  RootRegistration add_source(const Source&&) = delete;

  // A fixed block of slots, such as the module's globals. `slots` and `map` are
  // not copied: both must stay valid, and `map` unchanged in size, while
  // registered. A block without ref slots needs no registration and gets none.
  RootRegistration add_block(uint64_t* slots, const RefMap& map) {
    if (!slots || map.empty()) return {};
    blocks_.push_back({++last_id_, slots, &map});
    return {this, last_id_};
  }
  RootRegistration add_block(uint64_t* slots, const RefMap&& map) = delete;

  void visit(RootVisitor& visitor) const {
    for (const Source& s : sources_) s.visit(s.object, visitor);
    for (const Block& b : blocks_) visitor.window(b.slots, *b.map);
  }

 private:
  friend class RootRegistration;
  void remove(uint64_t id) {
    std::erase_if(sources_, [&](const Source& s) { return s.id == id; });
    std::erase_if(blocks_, [&](const Block& b) { return b.id == id; });
  }

  struct Source {
    uint64_t id;
    const void* object;
    void (*visit)(const void*, RootVisitor&);
  };
  struct Block {
    uint64_t id;
    uint64_t* slots;
    const RefMap* map;
  };
  std::vector<Source> sources_;
  std::vector<Block> blocks_;
  uint64_t last_id_ = 0;
};

inline void RootRegistration::reset() {
  if (registry_) registry_->remove(id_);
  registry_ = nullptr;
}

}  // namespace kit
