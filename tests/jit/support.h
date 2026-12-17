// Baseline JIT tests (docs/internals/jit.md): shared helpers for tests/jit/*.cpp
#pragma once

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

#include "generic_modules.h"
#include "image/image.h"
#include "support/fixture.h"
#include "jit/precompiled.h"
#include "jit/ssa.h"
#include "outcome.h"
#include "test.h"
#include "vm/vm.h"

using namespace kit;
using namespace kit::test;

namespace jit_tests {

// Runs `fn` (`cfg.repeat` calls on one VM) and checks them against the record.
// Returns the first outcome.
inline Outcome same(const Module& m, std::string_view fn, std::vector<Value> args = {}, Cfg cfg = {}) {
  JitStats stats;
  std::vector<Outcome> all = run_all(m, fn, args, {}, cfg, &stats);
  check_record(record(fn, args, all));
  // (Unless the call failed before running anything, like an invalid instantiation of fn itself.)
  const bool ran = all[0].ok || all[0].error.find("\n  at ") != std::string::npos;
  if (ran && stats.compiled == 0) {
    std::println(stderr, "  {}: nothing was compiled", fn);
    CHECK(false);
  }
  return all[0];
}

}  // namespace jit_tests

using namespace jit_tests;
