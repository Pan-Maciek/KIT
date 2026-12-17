#pragma once

#include "ir/link.h"
#include "test.h"

namespace kit::test {

// Build exact instruction sequences for tests of VM and JIT internals.
template<class Build>
Module fixture(Build build) {
  Module m;
  build(m);
  auto linked = link_module(m);
  if (!linked) std::println(stderr, "{}", linked.error());
  REQUIRE(linked.has_value());
  return m;
}

constexpr uint8_t mod(TypeKind kind) { return static_cast<uint8_t>(kind); }

}  // namespace kit::test
