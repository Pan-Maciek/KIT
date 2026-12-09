#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "ir/ir.h"
#include "vm/task.h"
#include "vm/value.h"

namespace kit {

// A simple switch-based interpreter over kit IR.
//
// Execution state is explicit (no host recursion per kit call) and lives in a
// Task (see vm/task.h): a slot stack plus a frame stack per green thread.
// This is the layout a precise GC will walk later: for each frame of each
// Task, the function's register types tell which slots hold refs.
//
// The module must have passed verify(); the interpreter does not re-check
// types. Registers start zeroed (0 / 0.0 / false / null).
class Interpreter {
 public:
  explicit Interpreter(const Module& m) : module_(m) {}

  std::expected<Value, std::string> call(std::string_view function, std::span<const Value> args);
  std::expected<Value, std::string> call(uint32_t function_index, std::span<const Value> args);

  // Maximum call depth before reporting a stack overflow.
  std::size_t max_frames = 100'000;

 private:
  using Frame = Task::Frame;

  std::expected<Value, std::string> execute();

  const Module& module_;
  Task main_task_;
  Task* task_ = &main_task_;  // the running Task (only one for now)
};

}  // namespace kit
