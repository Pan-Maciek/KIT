#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "vm/interpreter.h"

namespace kit {

// Calls `entry`, which `m` must define, with the command-line arguments
// `fn_args` (converted to the parameter types), prints a non-void result and
// returns the exit code. Shared by `kit run` and executables built by
// `kit build`. `prog` prefixes error messages.
int run_module(const Module& m, const std::string& entry, const std::vector<std::string>& fn_args,
               HeapOptions heap_options, bool gc_stats, std::string_view prog,
               JitOptions jit_options = JitOptions::from_env());

}  // namespace kit
