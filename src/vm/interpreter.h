#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "ir/ir.h"
#include "runtime/heap.h"
#include "runtime/layout.h"
#include "vm/natives.h"
#include "vm/task.h"
#include "vm/value.h"

namespace kit {

// A simple switch-based interpreter over kit IR.
//
// Execution state is explicit (no host recursion per kit call) and lives in a
// Task (see vm/task.h): a slot stack plus a frame stack per green thread.
// The GC walks it: for each frame of each Task, the function's RefMap (from
// its register types) tells which slots hold refs.
//
// Each Interpreter owns a GC heap and the MethodTables of its module; string
// literals are allocated in the heap's non-moving image area at construction.
//
// The module must have passed verify(); the interpreter does not re-check
// types. Registers start zeroed (0 / 0.0 / false / null).
class Interpreter {
 public:
  explicit Interpreter(const Module& m, HeapOptions heap_options = {});
  ~Interpreter();
  Interpreter(const Interpreter&) = delete;
  Interpreter& operator=(const Interpreter&) = delete;

  // Ref results are raw pointers: valid until the next allocation (keep them
  // in a Handle to hold them longer).
  std::expected<Value, std::string> call(std::string_view function, std::span<const Value> args);
  std::expected<Value, std::string> call(uint32_t function_index, std::span<const Value> args);

  // Runs `__kit_init` (if present in the module) once. Called automatically on
  // the first call(), or explicitly before allocating ref arguments.
  std::expected<void, std::string> init_globals();

  // Register or override a native handler for an `extern fun`.
  void register_native(std::string name, NativeEntry entry);

  Heap& heap() { return heap_; }
  const TypeTable& types() const { return types_; }

  // Low-level output and process exit hooks (used by built-in natives).
  void write_stdout(std::string_view text);
  void write_stderr(std::string_view text);
  void request_exit(int32_t code) { exit_code_ = code; }
  std::optional<int32_t> exit_code() const { return exit_code_; }

  // Maximum call depth before reporting a stack overflow.
  std::size_t max_frames = 100'000;
  // stdout / stderr capture: appended here if set, otherwise written to stdout / stderr.
  std::string* capture_output = nullptr;
  std::string* capture_stderr = nullptr;

 private:
  using Frame = Task::Frame;

  // Load-time data per function, indexed like Module::functions.
  struct FnInfo {
    RefMap ref_map;
    std::vector<uint32_t> member_offset;            // per Function::members: field byte offset
    std::vector<const MethodTable*> member_mt;      // per Function::members: class MethodTable
    std::vector<uint32_t> global_index;             // per Function::globals: index into globals_
    std::vector<const MethodTable*> call_iface_mt;  // per Function::calls: interface MethodTable for CallIface
    std::vector<const MethodTable*> type_op_mt;     // per Function::type_ops: target MethodTable
    std::vector<const MethodTable*> reg_mt;         // per register: MethodTable of its ref type
    std::vector<StringObject*> strings;             // per Function::strings: image string
  };

  std::expected<Value, std::string> execute();
  std::expected<Value, std::string> call_extern(const Function& fn, std::span<const Value> args);
  void print_line(std::string_view text);

  const Module& module_;
  TypeTable types_;
  Heap heap_;
  std::vector<uint64_t> globals_;
  RefMap globals_ref_map_;
  bool globals_initialized_ = false;
  std::optional<int32_t> exit_code_;
  std::unordered_map<std::string, NativeEntry> natives_;
  std::vector<FnInfo> fns_;
  Task main_task_;
  Task* task_ = &main_task_;  // the running Task (only one for now)
};

}  // namespace kit
