#pragma once

#include <cstddef>
#include <utility>

namespace kit {

// A zeroed anonymous mapping; pages are committed by the OS on first touch.
// (Implemented in heap.cpp.)
class Reservation {
 public:
  Reservation() = default;
  explicit Reservation(std::size_t size);
  ~Reservation();
  Reservation(const Reservation&) = delete;
  Reservation& operator=(const Reservation&) = delete;
  Reservation(Reservation&& o) noexcept { *this = std::move(o); }
  Reservation& operator=(Reservation&& o) noexcept;
  std::byte* begin() const { return mem_; }
  std::size_t size() const { return size_; }
  template <typename T>
  T* as() const {
    return reinterpret_cast<T*>(mem_);
  }

 private:
  std::byte* mem_ = nullptr;
  std::size_t size_ = 0;
};

}  // namespace kit
