#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "ir/ir.h"
#include "jit/jit.h"
#include "runtime/heap.h"
#include "runtime/layout.h"
#include "vm/natives.h"
#include "vm/task.h"
#include "vm/value.h"

namespace kit {

// The interpreter's code for one (function, instantiation): ir-v2.md D1.
// Non-generic functions have exactly one (instantiation `{}`), which runs
// the Function's own instructions. A generic function gets one per distinct
// instantiation (closed, nullability-erased type arguments), built on its
// first call: a copy of the body with every `.t` op rewritten to its
// concrete width, plus side tables with the types resolved for that
// instantiation (MethodTables, field offsets, the RefMap). The copy keeps
// the block and instruction indices of the IR, so a pc maps back to the
// original instruction by (block, offset) (stack traces use this).
struct FnBody : FrameBody {
  uint32_t fn_index = 0;
  std::vector<Type> inst;                      // type arguments (closed, erased); the generic context
  std::vector<std::vector<Instr>> code;        // quickened blocks (generic functions only)
  std::vector<const Instr*> block_start;       // per block: first instruction (code or fn->blocks)
  std::vector<uint32_t> member_offset;         // per Function::members: field byte offset
  std::vector<const MethodTable*> member_mt;   // per Function::members: class MethodTable
  std::vector<uint32_t> global_index;          // per Function::globals: index into globals_
  std::vector<const MethodTable*> call_iface_mt;  // per Function::calls: interface MT for CallIface
  mutable std::vector<const FnBody*> call_target; // per Function::calls: resolved `call` target (lazy)
  std::vector<uint8_t> capture_is_ref;          // per fn->captures: 1 if closed capture type is Ref
  struct ClosureSite {
    const FnBody* body = nullptr;
    const MethodTable* mt = nullptr;
    ClosureObject* singleton = nullptr;  // non-null for 0-capture sites (image singleton)
  };
  mutable std::vector<ClosureSite> closure_sites;  // per Function::calls: resolved `closure.new` (lazy)
  mutable ClosureObject* singleton = nullptr;      // shared 0-capture singleton for this FnBody
  std::vector<const MethodTable*> type_op_mt;  // per Function::type_ops: target MethodTable
  std::vector<const MethodTable*> reg_mt;      // per register: MethodTable of its ref type (array.new)
  // Quickened `$eq.hook` / `$hash.hook` (imm indexes these): the hook function
  // of the class an eq.t / hash.t operand is instantiated with, and that
  // class's MethodTable (the hook's generic context); the body is resolved on
  // first use.
  struct Hook {
    uint32_t fn_index;
    const MethodTable* mt;
  };
  std::vector<Hook> hooks;
  mutable std::vector<const FnBody*> hook_body;
  const std::vector<StringObject*>* strings = nullptr;  // per Function::strings: image string
  // Execution tiers (docs/jit.md): a dense id (the body's code table index),
  // the call / back-edge counters that trigger compilation, and the compiled
  // code (null until compiled; jit_failed: stays interpreted).
  std::vector<uint8_t> is_loop_header;         // per block: 1 if target of a back-edge (target <= src)
  bool has_loops = false;
  uint32_t id = 0;
  mutable uint32_t calls = 0;
  mutable uint32_t back_edges = 0;
  mutable void* jit_code = nullptr;
  mutable std::vector<void*> osr_entries;      // per block: OSR entry address once compiled
  mutable bool jit_failed = false;

  // The IR block containing `pc` (an address in this body's code).
  std::string_view block_label(const Instr* pc) const;
};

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
  // `jit_options` default from the environment (KIT_JIT, KIT_JIT_THRESHOLD,
  // KIT_JIT_OSR_THRESHOLD, KIT_JIT_DUMP; docs/jit.md).
  explicit Interpreter(const Module& m, HeapOptions heap_options = {}, JitOptions jit_options = JitOptions::from_env());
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
  // The baseline JIT, or nullptr when it is disabled.
  Jit* jit() { return jit_.get(); }
  const TypeTable& types() const { return types_; }

  // Low-level output and process exit hooks (used by built-in natives).
  void write_stdout(std::string_view text);
  void write_stderr(std::string_view text);
  void request_exit(int32_t code) { exit_code_ = code; }
  std::optional<int32_t> exit_code() const { return exit_code_; }
  void clear_exit_code() { exit_code_.reset(); }

  // Maximum call depth before reporting a stack overflow.
  std::size_t max_frames = 100'000;
  // stdout / stderr capture: appended here if set, otherwise written to stdout / stderr.
  std::string* capture_output = nullptr;
  std::string* capture_stderr = nullptr;

 private:
  friend struct JitImpl;
  using Frame = Task::Frame;

  // The body of function `fn_index` for type arguments `inst` (one per
  // type parameter; closed), built on first use and cached.
  std::expected<const FnBody*, std::string> body_for(uint32_t fn_index, std::span<const Type> inst);
  // The body to run for implementation `fn_index` of a virtual / interface
  // slot on a receiver with MethodTable `recv`: a generic implementation takes
  // its instantiation from the receiver (its receiver class's ancestor MT).
  std::expected<const FnBody*, std::string> body_for_receiver(uint32_t fn_index, const MethodTable* recv);
  // Rewrites eq.t / hash.t `in` for an operand of closed type `t` (body `b`).
  void quicken_eq_hash(Instr& in, Type t, FnBody& b) const;
  static void quicken_call_t(Instr& in, const CallInfo& ci, std::span<const Type> reg_types);
  // Resolves call `call_index` of `caller` (an Op::Call).
  std::expected<const FnBody*, std::string> resolve_call(const FnBody& caller, std::size_t call_index);
  // Resolves closure allocation site `call_index` of `caller` (an Op::ClosureNew).
  std::expected<const FnBody::ClosureSite*, std::string> resolve_closure(const FnBody& caller,
                                                                           std::size_t call_index);
  // The body a call.virt / call.iface (`op`) of call `call_index` in `caller`
  // runs on a receiver with MethodTable `mt` (cached per MethodTable slot).
  std::expected<const FnBody*, std::string> dispatch(const FnBody& caller, std::size_t call_index, Op op,
                                                     const MethodTable* mt);
  // The body of hook `hook_index` (an $eq.hook / $hash.hook) of `b` (cached).
  std::expected<const FnBody*, std::string> hook_target(const FnBody& b, std::size_t hook_index);

  // Pushes a frame for `b` whose window starts at slot `base` (capacity
  // already checked; arguments already written) and zeroes its other registers.
  void push_frame(const FnBody* b, std::size_t base, Reg ret_dst);
  std::expected<Value, std::string> execute();
  std::expected<Value, std::string> call_extern(const Function& fn, std::span<const Value> args);
  void print_line(std::string_view text);

  const Module& module_;
  TypeTable types_;
  Heap heap_;
  std::vector<uint64_t> globals_;
  RefMap globals_ref_map_;
  bool globals_initialized_ = false;
  // Lazy global initialization (GlobalInfo::init): per global, whether it
  // holds its initial value (globals without an initializer start ready), its
  // initializer's function index, and per function whether it has started.
  std::vector<uint8_t> global_ready_;
  std::vector<uint32_t> global_init_fn_;
  std::vector<uint8_t> init_started_;
  // Whether every global `b` uses is ready (the JIT compiles only such bodies,
  // so compiled code never needs an initialization check).
  bool globals_ready(const FnBody& b) const;
  std::optional<int32_t> exit_code_;
  bool exiting_ = false;  // execute() returned because of Process.exit (see Jit slow calls)
  std::unordered_map<std::string, NativeEntry> natives_;
  std::vector<std::vector<StringObject*>> strings_;              // per function: its literals
  std::vector<std::unique_ptr<FnBody>> plain_;                    // per function: non-generic body (lazy)
  std::unordered_map<std::string, std::unique_ptr<FnBody>> instantiations_;  // generic bodies by key
  std::vector<uint32_t> receiver_class_;                          // per function: class of `this` params
  std::vector<const FnBody*> bodies_;                             // every body, by FnBody::id
  Task main_task_;
  Task* task_ = &main_task_;  // the running Task (only one for now)
  std::unique_ptr<Jit> jit_;  // after main_task_ and globals_: it points into both
};

}  // namespace kit
