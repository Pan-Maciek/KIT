#pragma once

// JIT internal types: enums, entry records, JitContext, JitImpl. This header is
// portable: the assembler and executable memory live behind jit/share/backend.h.

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "jit/jit.h"
#include "jit/precompiled.h"
#include "jit/share/platform.h"
#include "runtime/heap.h"
#include "runtime/object.h"
#include "vm/vm.h"

namespace kit::jit_backend {
class Backend;
}

namespace kit {

// Why jit_raise unwinds (see JitImpl::message for the texts).
enum RaiseKind : uint32_t {
  kRaiseNull,
  kRaiseDivZero,
  kRaiseBounds,
  kRaiseNegLen,
  kRaiseCast,
  kRaiseOom,
  kRaiseOverflow,
  kRaiseNotQuickened,
  kRaisePending,      // a message (or exit) left by C++ code in JitImpl::pending
  kRaiseResolveCall,     // a `call` whose target failed to resolve
  kRaiseResolveClosure,  // a `closure.new` whose target failed to resolve
  kRaiseTrap,            // explicit `trap "message"` terminator
  kRaiseViewBounds,      // a `ref.view` outside its byte array
  kRaiseUninitialized,   // a load found null where the destination is non-null
};

// C++ functions compiled code calls, by their index in JitContext::helpers
// (JitImpl::helper_address).
enum class Helper : uint32_t {
  Raise, New, NewArray, NewClosure, Dispatch, Print, Global,
  Fmod, F64ToI32, F64ToI64, F64ToU32, F64ToU64, EqF64Same, HashF64, Hot, Deopt, EqStruct, HashStruct, Throw,
  NewInline, ImmortalInit,
  kCount
};

inline constexpr uint32_t kNoBlock = 0xFFFFFFFF;

// Where an exception resumes (jit/share/exceptions.cpp).
struct Landing {
  Task::Frame* frame;  // the activation that catches, to be the top one
  uint64_t rsp;        // its native stack pointer
  void* target;        // its handler block, in the code it runs
  Reg ex_reg;          // the register that takes the object
};

// The handler blocks of one compilation of a function with exception handlers.
struct HandlerCode {
  uintptr_t end;                  // past the code
  std::vector<uint32_t> offsets;  // of each handler's block, per Function::handlers
};

// One active entry trampoline (an escape point). Lives on the C++ stack of
// JitImpl::enter.
struct EntryRecord {
  EntryRecord* prev;
  uint64_t saved_rsp;       // rsp inside the trampoline, restored by the unwind stub
  uint64_t status;          // set before unwinding: kStatusError / kStatusExit
  Task::Frame* frame_base;  // frames from here upward belong to this entry
};

inline constexpr uint64_t kStatusOk = 0;
inline constexpr uint64_t kStatusError = 1;
inline constexpr uint64_t kStatusExit = 2;

// Two-register results (rax:rdx in SysV).
struct EntryResult {
  uint64_t value;
  uint64_t status;
};
struct SlowResult {
  uint64_t value;
  uint64_t action;  // 0: return value; 1: raise JitImpl::pending; else: code address to tail-jump to
};

inline constexpr std::size_t kCodeTableCapacity = kMaxBodies;

inline int32_t as_i32(uint64_t s) { return static_cast<int32_t>(static_cast<uint32_t>(s)); }

template <typename F>
inline uint64_t fn_addr(F* f) {
  return reinterpret_cast<uint64_t>(f);
}

// What compiled code reaches through r12. Plain data: generated code uses
// offsetof on it (jit/share/layout_offsets.h).
struct JitContext {
  Task* task;
  void** code_table;
  const FnBody* const* bodies;  // by body id, parallel to code_table
  uint64_t* globals;
  uint64_t* slots_end;      // task->slots + task->slot_capacity
  JitImpl* impl;
  const std::byte* mt_base;  // TypeTable::mt_base(): object headers hold offsets from it
  const uint8_t* global_ready;  // per global: 0 until its initializer has set it
  EntryRecord* entry;       // the innermost active entry
  Heap::AllocState* alloc;  // inline bump-pointer state (&heap.alloc_)
  Heap::BarrierState barrier;  // for the inline store barrier
  uint32_t tier_calls;      // JitOptions::tier_calls ...
  uint32_t tier_loops;
  uint32_t t1_calls;
  uint32_t t1_loops;
  const uint8_t* immortal_ready;  // per class (Vm::immortal_ready_): 1 once an immortal class is initialized
  uint64_t helpers[static_cast<std::size_t>(Helper::kCount)];  // the address of each Helper
};

// The code a JIT written in Kit made: count, then per body its id, code and table references.
std::expected<std::unordered_map<uint32_t, Replacement>, std::string> read_replacements(std::span<const uint8_t> bytes);

struct JitImpl {
  JitImpl(Vm& in, JitOptions opts);
  ~JitImpl();

  // Compiles `b` as tier `tier` (0: counts; 1: counts and profiles; 2: neither)
  // and makes it the code of its id.
  void compile(const FnBody& b, int tier = 0);
  std::string body_name(const FnBody& b) const;
  // Records that `size` bytes at `code` are the code of `b` (JitOptions::perf_map).
  void note_code(const void* code, std::size_t size, const FnBody& b) const;
  // Compiles tier `tier` of `b` without installing it. For tier 2, `plan` makes
  // baseline entries for its deopt points (recorded in `b.deopt_entries`); for
  // tier 3 it is what the code bets on.
  // With a `view` (jit/inliner.h) the code is made from it instead of from `b`, and runs on its frames.
  void* build(const FnBody& b, int tier, const std::vector<DeoptPoint>* plan, const FnBody* view = nullptr);
  void install(const FnBody& b, int tier);
  // What the profile of `b` lets tier 3 bet on, avoiding failed bets.
  std::vector<DeoptPoint> plan_bets(const FnBody& b);
  // Builds the code for a body that is hot at tier 1 (tier 3, or plain tier 2).
  void promote(const FnBody& b);
  // Tier 3 code of `b` (or of a view of it) found deopt point `id` failing: returns where baseline code resumes.
  void* deopt(const FnBody& made_from, uint32_t id);
  // Called by counting code of tier `from` that reached a threshold: recompiles
  // `b` at the next tier unless that has happened, and returns the address to
  // continue at in the newest code, for a loop header `block` that is newer than
  // `from`; or null (block == kNoBlock, or nothing newer).
  void* hot(const FnBody& b, uint32_t block, uint32_t from);
  static constexpr uint32_t kNoOffset = 0xFFFFFFFF;
  // What makes two compilations the same code: the function, the tier, what the code reads
  // from the body's pool and the bytes themselves.
  static std::string shared_key(const FnBody& b, int tier, std::span<const PoolSlot> slots,
                                std::span<const uint8_t> code);
  bool shares(const FnBody& b) const { return options.sharing && !b.inst.empty(); }
  // Makes the pool of a compilation of `b` at `tier` whose activations run as `as` (b or a view).
  const uint64_t* fill_pool(const FnBody& b, const FnBody& as, int tier, std::span<const PoolSlot> slots);
  uint64_t helper_address(Helper h) const;
  uint64_t runtime_value(const FnBody& b, ValueKind kind, uint32_t a, uint32_t bb);
  // Code to use instead of this JIT's for some bodies, by body id (jit/share/host.cpp).
  std::vector<uint8_t> precompile(std::span<const uint32_t> function_offsets,
                                  std::unordered_map<uint32_t, Replacement> overrides = {});
  // The code and what it reads of each body, from precompile() to save().
  struct Program {
    struct Body {
      uint32_t block = kNoIndex;  // in `blocks`; instantiations may share one
      std::vector<PoolSlot> slots;
      uint32_t extra_slots = 0;  // Replacement::extra_slots
      std::vector<uint32_t> ref_slots;
    };
    struct Word {
      uint32_t body;
      ValueKind kind;
      uint32_t a, b;
    };
    std::vector<Body> bodies;       // by body id
    std::vector<CodeBlock> blocks;
    std::vector<uint32_t> owners;   // per block: the body it was compiled for
    std::vector<Word> table;        // each value the blocks load once
    std::vector<uint8_t> code;      // the blocks, linked to the table
    std::vector<uint32_t> starts;   // per block: where in `code`
  };
  void link(Program& p);
  std::vector<uint8_t> save(const Program& p, std::span<const uint32_t> function_offsets);
  std::vector<uint8_t> describe_bodies();
  bool describe_body(std::vector<uint8_t>& out, const FnBody& b);
  // The description of `b` alone, or nothing if the Kit JIT is not given such bodies.
  std::vector<uint8_t> describe_one(const FnBody& b);
  // Compiles `b` at tier 0 with the JIT written in Kit (jit/share/kit_jit.cpp). False if that one does
  // not compile it.
  bool compile_with_kit(const FnBody& b);
  // Whether tier 0 code is the Kit JIT's (JitOptions::kit_compiler).
  bool uses_kit() const;
  // The Kit JIT's code for a description of bodies (describe_bodies).
  std::unordered_map<uint32_t, Replacement> compile_all_with_kit(std::span<const uint8_t> description);
  // Starts with the code of the Vm's saved program: every body has its slot in the tables, and gets its code when it
  // is made (install_saved).
  void load_saved();
  void install_saved(const FnBody& b);
  uint64_t loaded(uint64_t word);  // a saved word as this process has it
  const uint8_t* saved_code = nullptr;
  std::vector<bool> saved_block_runs;  // per SavedBlock: some body has it
  // Whether code can rely on it being initialized from now on.
  bool global_ready(uint32_t gi) const {
    return vm.global_ready_[gi] != 0 && !(options.restartable && vm.global_init_fn_[gi] != kUnresolved);
  }
  bool immortal_ready(uint32_t class_index) const {
    return vm.immortal_ready_[class_index] == 1 &&
           !(options.restartable && !vm.module_.classes[class_index].immortal_init.empty());
  }
  // One non-generic concrete class across the entire module, or kUnresolved.
  std::vector<uint32_t> sole_implementor;
  // Exact from SSA, a final static type, or the interface's sole implementor.
  uint32_t exact_receiver_class(const FnBody& b, std::size_t call_index) const;

  // The immortal initializers that are running, innermost last, with the Task::Frame each one's activation takes.
  struct Initializing {
    uint32_t class_index;
    const Task::Frame* frame;
  };
  std::vector<Initializing> initializing;
  struct InitializingGlobal {
    uint32_t global;
    uint32_t init;
    const Task::Frame* frame;
  };
  std::vector<InitializingGlobal> initializing_globals;
  // Unwinding cut the frames from `top` on: the initializers among them did not finish, so their classes are not
  // initialized (docs/design/objects.md §2.3) and lazy globals try again on the next access.
  void abandon_inits(const Task::Frame* top) {
    while (!initializing.empty() && initializing.back().frame >= top) {
      vm.immortal_ready_[initializing.back().class_index] = 0;
      initializing.pop_back();
    }
    while (!initializing_globals.empty() && initializing_globals.back().frame >= top) {
      vm.init_started_[initializing_globals.back().init] = 0;
      initializing_globals.pop_back();
    }
  }
  std::expected<std::optional<uint64_t>, std::string> enter(const FnBody& b, uint64_t* regs);

  // Error path. A site (FnBody::site_of) is of the top frame's body; 0: the one the frame has recorded.
  void prepare_raise(uint32_t kind, uint32_t site);
  std::string message(uint32_t kind, uint32_t site);
  void append_trace(std::string& msg) const;  // a line per frame of the innermost entry
  [[noreturn]] void unwind();

  // Exceptions (jit/share/exceptions.cpp).
  // Code at `entry` with handler blocks at `offsets`, for the unwinder to find by return address.
  void add_handler_code(const void* entry, std::size_t size, std::vector<uint32_t> offsets);
  // Raises `ex` from the top frame: resumes in the innermost handler that takes it, or ends the
  // entry. `passed_on`: it left a nested entry, and `pending` is what the native made of the error.
  [[noreturn]] void raise_exception(Object* ex, bool passed_on);
  std::optional<Landing> prepare_throw(Object* ex, bool passed_on);
  // The innermost handler of this entry that takes objects of `mt`.
  std::optional<Landing> find_handler(const MethodTable* mt) const;
  [[noreturn]] void resume(const std::optional<Landing>& at);
  std::string describe_exception(const Object* ex) const;
  // Where `ex`, an object of `mt`, keeps the `String` field `name` of its class (0: it has none).
  uint32_t string_field(const MethodTable* mt, std::string_view name) const;
  // Gives `ex` the stack trace of the frames, unless it has one. May move it.
  Object* record_trace(Object* ex);
  // The standard exception class of a runtime fault, or null if the fault is not an exception or
  // the module has no such class.
  const MethodTable* fault_class(uint32_t kind, NativeFault fault) const;
  // Whether something would take a fault of class `mt`: a handler of this entry, or the entry
  // that made the native this one runs in.
  bool fault_caught(const MethodTable* mt) const;
  // Throws the exception of class `mt` for the fault `kind` at `site`.
  [[noreturn]] void raise_fault(uint32_t kind, uint32_t site, const MethodTable* mt);
  std::optional<Landing> prepare_fault(uint32_t kind, uint32_t site, const MethodTable* mt);
  void visit_roots(RootVisitor& roots) const;  // `thrown`

  SlowResult slow_call(uint32_t id, uint64_t* regs);

  // Runtime helpers called from compiled code (members: they reach the
  // Vm's internals).
  [[noreturn]] static void h_raise(JitContext* ctx, uint32_t kind, uint32_t site);
  [[noreturn]] static void h_throw(JitContext* ctx, Object* ex, uint32_t site);
  // What the stubs of C and intrinsic bindings call.
  [[noreturn]] static void h_exit(JitContext* ctx, int32_t status);
  static uint64_t h_native_payload(JitContext* ctx, uint64_t wrapper);
  static Object* h_wrap_pointer(JitContext* ctx, void* address, const Type* result);
  static SlowResult h_slow_call(JitContext* ctx, uint32_t id, uint64_t* regs);
  static void* h_hot(JitContext* ctx, const FnBody* b, uint32_t block, uint32_t from);
  static void* h_deopt(JitContext* ctx, const FnBody* b, uint32_t id);
  static int64_t h_global(JitContext* ctx, uint32_t gi, uint32_t load);
  static int64_t h_immortal_init(JitContext* ctx, uint32_t class_index, uint32_t done);
  static Object* h_new(JitContext* ctx, const MethodTable* mt);
  static ArrayObject* h_new_array(JitContext* ctx, const MethodTable* mt, uint32_t len);
  static Object* h_new_inline(JitContext* ctx, const MethodTable* mt, uint32_t len);
  static ClosureObject* h_new_closure(JitContext* ctx, const MethodTable* mt, uint32_t body_id, uint32_t num_caps);
  static int64_t h_dispatch(JitContext* ctx, Object* recv, const FnBody* caller, uint32_t call_index, uint32_t op);
  static void h_print(JitContext* ctx, uint32_t op, uint64_t bits);
  static uint64_t h_eq_struct(JitContext* ctx, const uint8_t* a, const uint8_t* b, uint32_t index);
  static uint64_t h_hash_struct(JitContext* ctx, const uint8_t* a, const uint8_t* unused, uint32_t index);

  std::expected<const FnBody*, std::string> resolve_call(const FnBody& b, std::size_t i) {
    return vm.resolve_call(b, i);
  }
  // Per interface slot (interface class index << 32 | slot) that one method answers, a class that has it: the
  // trait's only implementor, or one of several non-generic ones that share the method. Made on first use.
  std::optional<std::unordered_map<uint64_t, uint32_t>> exact_targets;
  void find_exact_targets();
  // The receiver's type, if call.iface `i` of `b` can only run one method: that class, with the trait's type
  // arguments at this site. nullptr also if no such type was made.
  const MethodTable* exact_target_mt(const FnBody& b, std::size_t i);
  void check_exact_targets();
  // That method's body, else nullptr.
  const FnBody* exact_target(const FnBody& b, std::size_t i) {
    const MethodTable* mt = exact_target_mt(b, i);
    if (!mt) return nullptr;
    auto r = vm.dispatch(b, i, Op::CallIface, mt);
    return r ? *r : nullptr;
  }
  // What call.iface `i` of `b` runs on an object of the exact class `class_index`.
  std::expected<const FnBody*, std::string> dispatch_exact(const FnBody& b, std::size_t i, uint32_t class_index) {
    return vm.dispatch(b, i, Op::CallIface, vm.types_.class_mt(class_index));
  }
  std::expected<const FnBody::ClosureSite*, std::string> resolve_closure(const FnBody& b, std::size_t i) {
    return vm.resolve_closure(b, i);
  }

  Vm& vm;
  Task& task;
  JitOptions options;
  JitStats stats;
  std::unique_ptr<jit_backend::Backend> backend;
  JitContext ctx{};
  void** code_table = nullptr;
  const FnBody** body_table = nullptr;
  std::unordered_map<std::string, void*> shared_code;  // shared_key -> entry
  struct TierOneTemplate {
    const FnBody* body;
    std::vector<PoolSlot> slots;
  };
  std::unordered_map<std::string, TierOneTemplate> tier_one;
  bool precompiling = false;

  // A trait accessor slot that every implementor backs with a stored field at one offset: the getter that loads it,
  // or the setter that stores it. The JIT compiles its call.iface as that load or store (analyze_interfaces).
  struct UniformAccessor {
    // What a getter of a reference checks of what it loaded: nothing (a nullable result), `Uninitialized` (a load
    // into a non-null register) or `Null` (`nonnull`, a lateinit property), and so what the inline load checks.
    enum class Trap : uint8_t { None, Uninitialized, Null };
    uint32_t offset = 0;
    TypeKind kind = TypeKind::Void;  // storage kind of the field
    Trap trap = Trap::None;
    bool setter = false;
    bool operator==(const UniformAccessor&) const = default;
  };
  std::unordered_map<uint64_t, UniformAccessor> uniform_accessors;  // by (interface class index << 32 | slot)
  const UniformAccessor* uniform_accessor(uint32_t iface, uint32_t slot) const {
    if (uniform_accessors.empty()) return nullptr;
    auto it = uniform_accessors.find(uint64_t{iface} << 32 | slot);
    return it == uniform_accessors.end() ? nullptr : &it->second;
  }
  void analyze_interfaces();
  void find_uniform_accessors();

  EntryResult (*entry_fn)(JitContext*, void* code, uint64_t* regs, EntryRecord* rec, uint32_t body_id) = nullptr;
  void (*unwind_fn)(EntryRecord* rec) = nullptr;
  void* slow_stub = nullptr;
  void (*resume_fn)(JitContext*, Task::Frame* frame, uint64_t rsp, void* target) = nullptr;

  std::map<uintptr_t, HandlerCode> handler_code;  // by the code's address
  // An exception that left an entry made by a native: the object, the entry it goes on in once
  // the native returns, and the error text the native got for it. (Another such exception
  // before then replaces it; the first is then an ordinary error to its entry.)
  mutable Object* thrown = nullptr;
  const EntryRecord* thrown_to = nullptr;
  std::string thrown_message;
  RootRegistration thrown_root;
  bool has_thrown() const { return thrown && thrown_to == ctx.entry; }

  std::string pending;        // kRaisePending: the message
  NativeFault pending_fault = NativeFault::None;  // kRaisePending: what a native said it is
  bool pending_exit = false;  // kRaisePending: Process.exit instead of an error
  std::string error;          // the error being returned through the innermost entry
};

}  // namespace kit
