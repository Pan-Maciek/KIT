#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "ir/ir.h"
#include "jit/jit.h"
#include "runtime/heap.h"
#include "runtime/layout.h"
#include "vm/natives.h"
#include "vm/profile.h"
#include "vm/task.h"
#include "vm/value.h"

namespace kit {

// What runs for one (function, instantiation), and what the JIT compiles:
// docs/internals/ir.md, Generics.
// Non-generic functions have exactly one (instantiation `{}`), which runs
// the Function's own instructions. A generic function gets one per distinct
// instantiation (closed type arguments, nullability included), built on its
// first call: a copy of the body with every `.t` op rewritten to its
// concrete width, plus side tables with the types resolved for that
// instantiation (MethodTables, field offsets, the RefMap). The copy keeps
// the block and instruction indices of the IR, so a pc maps back to the
// original instruction by (block, offset) (stack traces use this).
struct FnBody;

// A place where tier 3 code (T2) bets on something and checks it (docs/internals/jit.md,
// "Deoptimization"). When the check fails, the code jumps to the same place in
// the baseline code compiled beside it, which carries on: `resume_block` and
// `resume_index` name the instruction, and every IR value is then in its slot.
struct DeoptPoint {
  enum class Kind : uint8_t {
    Receiver,  // call.iface (call index `key`) on receivers of class `mt`, calling `target`
    Branch,    // the `br` ending block `key` never goes to its `cold_then` (then / else) edge
  };
  Kind kind = Kind::Receiver;
  bool cold_then = false;
  uint32_t id = 0;           // index in FnBody::deopts, which is also in the generated code
  uint32_t version = 0;      // of the tier 3 code it belongs to
  uint32_t block = 0;        // the instruction (a Receiver) or the branch ending the block
  uint32_t index = 0;
  uint32_t key = 0;
  uint32_t resume_block = 0;
  uint32_t resume_index = 0;
  const MethodTable* mt = nullptr;
  const FnBody* target = nullptr;

  // What no later compilation may bet on again.
  uint64_t assumption() const { return (static_cast<uint64_t>(kind) << 32) | key; }
};

inline constexpr std::size_t kMaxBodies = std::size_t{1} << 20;
inline constexpr uint32_t kNoGvm = 0xFFFFFFFF;

struct FnBody : FrameBody {
  uint32_t fn_index = 0;
  std::vector<Type> inst;                      // type arguments (closed, exact); the generic context
  std::vector<std::vector<Instr>> code;        // quickened blocks (generic functions only)
  std::vector<const Instr*> block_start;       // per block: first instruction (code or fn->blocks)
  std::vector<uint32_t> member_offset;         // per Function::members: field byte offset
  std::vector<const MethodTable*> member_mt;   // per Function::members: class MethodTable
  std::vector<uint32_t> global_index;          // per Function::globals: index into globals_
  std::vector<const MethodTable*> call_iface_mt;  // per Function::calls: interface MT for CallIface
  std::vector<uint32_t> call_gvm;                 // per Function::calls: generic method id, or kNoGvm
  mutable std::vector<const FnBody*> call_target; // per Function::calls: resolved `call` target (lazy)
  std::vector<uint8_t> capture_is_ref;          // per fn->captures: 1 if closed capture type is Ref
  std::vector<uint32_t> capture_slot;           // per fn->captures: its first 8-byte slot in the closure
  uint32_t capture_slots = 0;                   // and the slots of all (a struct capture takes several)
  std::vector<Type> reg_types;                  // per register: its closed type
  bool copies_structs = false;                  // has `.t` ops or captures on whole structs
  struct ClosureSite {
    const FnBody* body = nullptr;
    const MethodTable* mt = nullptr;
    ClosureObject* singleton = nullptr;  // non-null for 0-capture sites (image singleton)
  };
  mutable std::vector<ClosureSite> closure_sites;  // per Function::calls: resolved `closure.new` (lazy)
  mutable ClosureObject* singleton = nullptr;      // shared 0-capture singleton for this FnBody
  std::vector<const MethodTable*> type_op_mt;  // per Function::type_ops: target MethodTable
  std::vector<const MethodTable*> handler_mt;  // per Function::handlers: the class it catches
  std::vector<const MethodTable*> reg_mt;      // per register: MethodTable of its array type (array.new) or inline-array class (new.inline, field.array.*)
  const std::vector<StringObject*>* strings = nullptr;  // per Function::strings: image string
  // A dense id (the body's code table index) and the compiled code (null until
  // the first call).
  bool has_loops = false;
  uint32_t id = 0;
  mutable void* jit_code = nullptr;
  // Tiers (docs/internals/jit.md): tier 0 code counts calls and loop-header entries in
  // `counters[0]`; at a threshold the body is recompiled as tier 1, which also
  // profiles into `profile` and counts in `counters[1]`; at its own thresholds
  // follows tier 3 (T2: it bets on what the profile says, and checks) or, when
  // there is nothing to bet on, tier 2 (plain: no counters, no profile, no bets).
  // `tier` is that of the installed code, `tier_code` has the code of each tier
  // compiled so far. Running activations move to newer code at their next loop
  // header through `osr_entries[tier]` (per block: the address, or null if not a
  // loop header).
  mutable uint8_t tier = 0;
  mutable void* tier_code[4] = {};
  mutable std::vector<void*> osr_entries[4];
  // Deoptimization: every bet tier 3 code ever made (appended, so ids stay valid
  // for activations in old code), where its baseline resumes, how many times a
  // bet failed, and which bets must not be made again.
  mutable std::vector<DeoptPoint> deopts;
  mutable std::vector<void*> deopt_entries;
  mutable uint32_t deopt_count = 0;
  mutable uint32_t t2_version = 0;
  mutable std::unordered_set<uint64_t> no_bets;
  mutable std::unique_ptr<Profile> profile;  // from tier 1 on
  // Shared code: every pool a compilation of this body made (kept while activations may run
  // the code), and per deopt point the pool of the code it resumes in.
  mutable std::vector<std::unique_ptr<uint64_t[]>> pools;
  mutable std::vector<const uint64_t*> deopt_pools;

  // An instruction of this body as a number, which compiled code records in its frame: 1 + its index among all
  // the instructions, in block order. 0 names none.
  uint32_t site_of(const Instr* in) const;
  // Where a site is; for 0, `block` is the number of blocks.
  struct SitePosition {
    std::size_t block, index;
  };
  SitePosition locate(uint32_t site) const;
  const Instr* instr_at(uint32_t site) const;  // null for 0

  // Inlining (jit/inliner.h). A *view* is a body made from `origin` at tier 3: its own
  // Function holds the origin's code with calls merged in. Tier 3 code of the origin
  // runs on the view's frames, so stack traces, the GC and deopt see the merged code.
  // A view is never in the code table. `block_scope[i] >= 0` says block i belongs to an
  // inlined callee: traces list it as a frame of its own, called from `caller_position` (or `caller_label`).
  struct InlineScope {
    const Function* callee = nullptr;
    std::string caller_label;
    SourceMark caller_position = {};  // of the call, in the view's Function::sources
    int32_t parent = -1;              // the scope the call was in, if that was inlined code too (a later round)
  };
  const FnBody* origin = nullptr;
  // OSR skips the preheader. Recompute its hoisted values from the origin's
  // slots, appending one temporary per instruction before applying osr_map.
  std::unordered_map<uint32_t, std::vector<Instr>> osr_invariants;
  uint32_t hoisted = 0;
  uint32_t reused_exprs = 0;
  uint32_t reused_loads = 0;
  uint32_t elided_checks = 0;  // views: null and bounds checks proven redundant (jit/ssa.h)
  bool renumbered = false;  // its registers are not the origin's: OSR enters through `osr_map`
  // Renumbered views: per loop header, the (register of the view, register of the origin) pairs to copy
  // when an activation of the origin enters the header (the other registers start out zero).
  std::unordered_map<uint32_t, std::vector<std::pair<uint16_t, uint16_t>>> osr_map;
  std::unique_ptr<Function> owned_fn;
  std::vector<StringObject*> owned_strings;
  std::vector<InlineScope> scopes;
  std::vector<int32_t> block_scope;
  // SSA views: per Function::calls index of a `call.iface` whose receiver is a `const.obj`, the class (Module::classes
  // index) of it, whatever the register's static type says.
  std::unordered_map<uint32_t, uint32_t> exact_receiver;
  // The views made for this body, kept while activations may run in them, and the
  // view whose code is `tier_code[tier]` (null: the body itself).
  mutable std::vector<std::unique_ptr<FnBody>> views;
  mutable const FnBody* tier_view[4] = {};
};

// The VM for one module: bodies, dispatch, globals, natives and the heap. All
// code runs compiled (jit/jit.h).
//
// Execution state is explicit (no host recursion per kit call) and lives in a
// Task (see vm/task.h): a slot stack plus a frame stack per green thread.
// The GC walks it: for each frame of each Task, the function's RefMap (from
// its register types) tells which slots hold refs.
//
// Each Vm owns a GC heap and the MethodTables of its module; string
// literals are allocated in the heap's non-moving image area at construction.
// The Vm owns the root storage (its Task and globals) and the registrations of
// it with the heap; the heap (runtime/) owns the objects and knows nothing of
// the Vm. Two Vms share no objects.
//
// The module must have passed verify(); the VM does not re-check
// types. Registers start zeroed (0 / 0.0 / false / null).
class Vm {
 public:
  // `jit_options` default from the environment (KIT_JIT_DUMP; docs/internals/jit.md).
  explicit Vm(const Module& m, HeapOptions heap_options = {}, JitOptions jit_options = JitOptions::from_env());
  ~Vm();
  Vm(const Vm&) = delete;
  Vm& operator=(const Vm&) = delete;

  // Ref results are raw pointers: valid until the next allocation (keep them
  // in a Handle to hold them longer).
  std::expected<Value, std::string> call(std::string_view function, std::span<const Value> args);
  std::expected<Value, std::string> call(uint32_t function_index, std::span<const Value> args);

  // Runs `__kit_init` (if present in the module) once. Called automatically on
  // the first call(), or explicitly before allocating ref arguments.
  std::expected<void, std::string> init_globals();

  // Puts globals and immortal instances back to their state before the first call(), so that they are initialized
  // again; compiled code stays. Only between calls that succeeded, in a Vm made with JitOptions::restartable.
  void restart();

  // Register or override a native handler for an `extern fun`.
  void register_native(std::string name, NativeEntry entry);
  // The direct form of the native `fn` binds, or null if it has none or the signatures differ.
  LeafFn leaf_native(const Function& fn) const;
  const Module& module() const { return module_; }

  Heap& heap() { return heap_; }
  Jit& jit() { return *jit_; }
  // What tier 1 code recorded for the non-generic function `function` (null: none yet).
  const Profile* profile_of(std::string_view function) const;
  const TypeTable& types() const { return types_; }

  // Low-level output and process exit hooks (used by built-in natives).
  void write_stdout(std::string_view text);
  void write_stderr(std::string_view text);
  // Flushes the process stdout (not when stdout is captured).
  void flush_stdout();
  // Reads up to `max_len` bytes of stdin into `dst` (one read(2), retried on EINTR; 0 at
  // end of input). -1 on failure, with the errno in `last_io_errno`.
  // Bytes that readLine read ahead are served first.
  int32_t read_stdin(uint8_t* dst, std::size_t max_len);
  // The next line of stdin without its "\n" (and a preceding "\r"); nullopt at end of input
  // with nothing read, or on failure (errno in `last_io_errno`, 0 at end). Reads ahead
  // into `stdin_pending`, which read_stdin drains first.
  std::optional<std::string> read_stdin_line();
  std::string stdin_pending;
  std::size_t stdin_pending_pos = 0;
  // One read(2) of the process stdin (or the injected bytes), bypassing `stdin_pending`.
  int32_t read_stdin_raw(uint8_t* dst, std::size_t max_len);
  // Test hook: when set, read_stdin serves these bytes from `inject_stdin_pos` instead of
  // the process stdin.
  const std::string* inject_stdin = nullptr;
  std::size_t inject_stdin_pos = 0;
  void request_exit(int32_t code) { exit_code_ = code; }
  std::optional<int32_t> exit_code() const { return exit_code_; }
  void clear_exit_code() { exit_code_.reset(); }

  // The errno of the last failed (0: succeeded) file system native, and the
  // outcome of the last strict double parse; read by kit.rt.lastIoError /
  // kit.rt.lastIoErrorMessage and kit.rt.lastParseStatus.
  int last_io_errno = 0;
  int last_parse_status = 0;

  // Maximum call depth before reporting a stack overflow.
  std::size_t max_frames = 100'000;
  // stdout / stderr capture: appended here if set, otherwise written to stdout / stderr.
  std::string* capture_output = nullptr;
  std::string* capture_stderr = nullptr;
  // Test-only stdout capture toggled by the `kit.rt.captureStdout*` natives (std-test)
  // so `@Test` code can assert printed output without spawning a process.
  bool capture_stdout_enabled = false;
  std::string captured_stdout;

 private:
  friend struct JitImpl;
  using Frame = Task::Frame;

  // Makes the bodies the program can reach from its entry, in an order that
  // depends only on the module, so that body ids agree between `kit build` and
  // the executable. Per body id: whether its code was walked (not walked:
  // externs and very deep instantiations, which polymorphic recursion would
  // otherwise make without end).
  std::vector<uint8_t> load_reachable();

  // The body of function `fn_index` for type arguments `inst` (one per
  // type parameter; closed), built on first use and cached.
  std::expected<const FnBody*, std::string> body_for(uint32_t fn_index, std::span<const Type> inst);
  // The body to run for implementation `fn_index` of a virtual / interface
  // slot on a receiver with MethodTable `recv`: a generic implementation takes
  // its instantiation from the receiver (its receiver class's ancestor MT).
  // `matched_iface` is the interface entry the call selected. A default method
  // uses that instantiation; a class index alone cannot tell two entries of
  // one interface apart.
  std::expected<const FnBody*, std::string> body_for_receiver(uint32_t fn_index, const MethodTable* recv,
                                                             const MethodTable* matched_iface = nullptr,
                                                             std::span<const Type> method_args = {});
  void quicken_call_t(Instr& in, const CallInfo& ci, std::span<const Type> reg_types);
  // Resolves call `call_index` of `caller` (an Op::Call).
  std::expected<const FnBody*, std::string> resolve_call(const FnBody& caller, std::size_t call_index);
  // Resolves closure allocation site `call_index` of `caller` (an Op::ClosureNew).
  std::expected<const FnBody::ClosureSite*, std::string> resolve_closure(const FnBody& caller,
                                                                           std::size_t call_index);
  // The body a call.iface (`op`) of call `call_index` in `caller`
  // runs on a receiver with MethodTable `mt` (cached per MethodTable slot).
  std::expected<const FnBody*, std::string> dispatch(const FnBody& caller, std::size_t call_index, Op op,
                                                     const MethodTable* mt);

  std::expected<Value, std::string> call_extern(const Function& fn, std::span<const Value> args);
  void print_line(std::string_view text);

  // A generic trait method with its type arguments, as call sites name it. The receiver's entry for `iface` picks the
  // implementation.
  struct GvmKey {
    const MethodTable* iface;  // the interface instantiation called
    uint32_t decl_class;       // the interface that declares the method
    uint32_t slot;             // its slot there
    std::vector<Type> args;    // the method's type arguments, closed
    bool operator==(const GvmKey&) const = default;
  };
  std::vector<GvmKey> gvm_keys_;  // index: generic method id
  uint32_t gvm_id(GvmKey key);
  // The implementation `gvm_keys_[id]` has on `mt`, or kUnresolved.
  uint32_t gvm_impl(uint32_t id, const MethodTable* mt, const MethodTable** matched) const;
  std::expected<const FnBody*, std::string> dispatch_generic(uint32_t id, const MethodTable* mt);

  const Module& module_;
  // Whether this Vm started from the precompiled code it was given.
 public:
  bool starts_precompiled() const { return saved_ != nullptr; }

 private:
  // What a precompiled program starts from (runtime/saved.h), or null. Its bodies are made when they are first asked
  // for (body), with the ids and at the addresses compiled code knows them by.
  std::unique_ptr<Saved> saved_;
  std::vector<Type> saved_types_;
  std::vector<Type> saved_list(uint32_t first, uint32_t count) const;  // of SavedPart::InstTypes
  uint32_t saved_body(uint32_t fn_index, std::span<const Type> inst) const;  // its id, or kNoBodyId
  void save(SavedWriter& out, TypeWriter& types) const;
  TypeTable types_;  // before heap_: objects name their MethodTables by offset into it
  Heap heap_;
  std::vector<uint64_t> globals_;  // never resized: registered as roots, and compiled code holds its address
  RefMap globals_ref_map_;
  bool globals_initialized_ = false;
  bool restartable_ = false;  // JitOptions::restartable
  // Lazy global initialization (GlobalInfo::init): per global, whether it
  // holds its initial value (globals without an initializer start ready), its
  // initializer's function index, and per function whether it has started.
  std::vector<uint8_t> global_ready_;
  std::vector<uint32_t> global_init_fn_;
  std::vector<uint8_t> init_started_;
  // What an access (`load` or store) to the not yet ready global `gi` does
  // first, in every tier. A body: its initializer, which the caller runs
  // before asking again. nullptr: nothing, the access goes ahead. An error: a
  // cyclic initialization.
  std::expected<const FnBody*, std::string> prepare_global(uint32_t gi, bool load);
  // Immortal classes (docs/internals/ir.md, Immortal classes), all per class (null / 0 for a normal one): instance 0, the
  // distance to the next, the `ImmutableArray<C>` of all of them (made on first request), and the state of their
  // initializer: 0 not run, 1 ready (also without one), 2 running. Compiled code holds these addresses.
  std::vector<std::byte*> immortal_base_;
  std::vector<uint32_t> immortal_stride_;
  std::vector<ArrayObject*> immortal_entries_;
  std::vector<uint8_t> immortal_ready_;  // never resized: compiled code holds its address
  std::deque<RefMap> immortal_ref_maps_;
  std::vector<RootRegistration> immortal_roots_;  // the ref slots of ref-bearing instances
  void load_immortals();
  void mark_uninitialized();
  ArrayObject* immortal_entries(uint32_t class_index);
  // What `const.obj` / `const.entries` of class `class_index` does first while it is not ready. A body: its
  // initializer, which the caller runs before JitImpl marks the class ready. nullptr: ready. An error: a cyclic
  // initialization.
  std::expected<const FnBody*, std::string> prepare_immortal(uint32_t class_index);
  std::optional<int32_t> exit_code_;
  NativeFault native_fault_ = NativeFault::None;  // of the last native call
  std::unordered_map<std::string, NativeEntry> natives_;
  // Per function with a body: its literals (image, not roots).
  std::unordered_map<uint32_t, std::vector<StringObject*>> strings_;
  const std::vector<StringObject*>& literals(uint32_t fn_index);
  std::vector<const FnBody*> plain_;                              // per function: non-generic body (lazy)
  std::unordered_map<std::string, const FnBody*> instantiations_;  // generic bodies by key
  std::unordered_map<uint32_t, uint32_t> receiver_class_;          // class of `this` params, where asked for
  // Every body, by FnBody::id, which also says where it is. A body of `saved_` that is not made yet is null in
  // `bodies_`, but its address is known.
  Reservation body_room_{kMaxBodies * sizeof(FnBody)};
  std::vector<const FnBody*> bodies_;
  const FnBody* body_address(uint32_t id) const { return body_room_.as<const FnBody>() + id; }
  const FnBody& body(uint32_t id);
  Task main_task_;
  Task* task_ = &main_task_;  // the running Task (only one for now)
  // Declared after heap_ and after what they register, so that they unregister first.
  RootRegistration main_task_roots_;
  RootRegistration global_roots_;
  std::unique_ptr<Jit> jit_;  // after main_task_ and globals_: it points into both
};

}  // namespace kit
