#pragma once

// Core in-memory data structures of kit IR: a register-based, non-SSA IR.
// See docs/ir.md for the full specification.

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "ir/op.h"
#include "ir/type.h"

namespace kit {

using Reg = uint16_t;        // index into Function::regs
using BlockId = uint16_t;    // index into Function::blocks

inline constexpr Reg kNoReg = 0xFFFF;
inline constexpr uint32_t kUnresolved = 0xFFFFFFFF;
inline constexpr std::size_t kMaxRegs = kNoReg;      // 0..65534
inline constexpr std::size_t kMaxBlocks = 0xFFFF;

enum InstrFlags : uint8_t {
  kImmB = 1 << 0,  // operand b is the immediate in `imm`, not a register
  // Set only by the JIT on the code of its views (jit/ssa.cpp elide_checks); never in IR text or images:
  kNonNull = 1 << 1,   // the reference in `a` is known not to be null: no null check
  kInBounds = 1 << 2,  // array.load / array.store: the index is known to be in range: no bounds check
};

// Fixed-size (16 byte) instruction. Field meaning depends on the opcode's
// Shape (see ops.def):
//
//   Const   dst; imm = value (i32 sign-extended, bool 0/1, null = 0) or
//           index into Function::consts (ConstI64, ConstF64)
//   Mov     dst, a
//   Unary   dst, a
//   Binary  dst, a, b   or   dst, a, imm (flags & kImmB; index into
//           Function::consts for i64/u64/f64, value otherwise)
//   Store   a, b|imm, c
//   Call    dst (kNoReg if result discarded/void); imm = index into
//           Function::calls (callee + argument registers)
//   Jmp     b = target block
//   Br      a = condition, b = then block, c = else block
//   Switch  a = scrutinee; imm = index into Function::switches
//   Ret     a = value register, or kNoReg for `ret` in a void function
//   Trap    imm = index into Function::strings
//   ConstStr   dst; imm = index into Function::strings
//   New        dst; imm = index into Function::members (field empty)
//   FieldLoad  dst, a = object; imm = index into Function::members
//   FieldStore a = object, c = value; imm = index into Function::members
//   GlobalLoad dst; imm = index into Function::globals
//   GlobalStore a = value; imm = index into Function::globals
//   TypeOp     dst, a = object; imm = index into Function::type_ops
//   Effect     a
struct Instr {
  Op op{};
  uint8_t mod = 0;  // parameterized opcodes: the TypeKind spelling (docs/ir.md, ir-v2.md D6)
  uint8_t flags = 0;
  Reg dst = kNoReg;
  uint16_t a = kNoReg;
  uint16_t b = kNoReg;
  uint16_t c = kNoReg;
  int32_t imm = 0;

  bool imm_b() const { return (flags & kImmB) != 0; }
  bool operator==(const Instr&) const = default;
};
static_assert(sizeof(Instr) == 16, "Instr is meant to stay compact");

// True when `in.imm` is an index into `Function::consts` rather than an inline 32-bit value.
inline bool uses_const_pool(const Instr& in) {
  if (static_cast<std::size_t>(in.op) >= kNumOps) return false;
  if (in.op == Op::ConstI64 || in.op == Op::ConstF64) return true;
  if (!in.imm_b()) return false;
  const OpInfo& info = op_info(in);
  return (info.shape == Shape::Binary || info.shape == Shape::Store) &&
         (info.b == TypeKind::I64 || info.b == TypeKind::U64 || info.b == TypeKind::F64);
}

struct RegInfo {
  std::string name;  // without the leading '%'
  Type type;
  bool operator==(const RegInfo&) const = default;
};

// Side table entry for a call instruction (variable-length data kept out of
// the fixed-size Instr).
//   Call:                 callee = function name, method = "", callee_index = Module::functions index
//   CallVirt / CallIface: callee = class/interface name, method = slot name,
//                         callee_index = Module::classes index, slot_index = ClassInfo::vtable index
//   type_args:            Call: one per callee type parameter (`call id<i32>(%x)`);
//                         CallVirt / CallIface: one per type parameter of the
//                         named class / interface (`call.iface List<T>.get(%l, %i)`).
//                         They may mention the caller's own type parameters.
struct CallInfo {
  std::string callee;
  uint32_t callee_index = kUnresolved;
  std::vector<Reg> args;
  std::string method = {};
  uint32_t slot_index = kUnresolved;
  std::vector<Type> type_args = {};
  // Open signature of the selected declaration (structured linking): "" when the text gave none, else
  // `[p0, p1]` (`[]` for no parameters) in canonical form (signature_suffix). Call: all declared
  // parameters; CallVirt / CallIface: those of the slot, without the receiver. With a signature the
  // declaration is identified by (name, signature); without, the name must be unique.
  std::string sig = {};
  bool operator==(const CallInfo&) const = default;
};

// Side table entry naming a class (`new Foo`) or a field (`Foo.x`) used by
// an instruction. Like CallInfo it keeps the names as written plus the
// resolved indices (filled by the parser or Module::link()).
struct MemberRef {
  std::string cls;                         // class name
  std::string field;                       // field name; empty for `new`
  uint32_t class_index = kUnresolved;      // index into Module::classes
  uint32_t field_index = kUnresolved;      // index into ClassInfo::fields or StructInfo::fields
  uint32_t struct_index = kUnresolved;     // index into Module::structs when `cls` names a struct
  std::vector<Type> type_args = {};        // generic class: its type arguments (`new Box<T>`, `Box<T>.v`)
  bool operator==(const MemberRef&) const = default;
};

// Side table entry naming a module global used by GlobalLoad / GlobalStore.
struct GlobalRef {
  std::string name;
  uint32_t global_index = kUnresolved;  // index into Module::globals
  bool operator==(const GlobalRef&) const = default;
};

// A type parameter of a generic class or function (`T`, `T: ref<Getter<i32>>`).
// Inside the declaration, `T` is Type::param(name, index).
struct TypeParam {
  std::string name;
  Type bound;  // void: unbounded (any register type); else a ref type the argument must be a subtype of
  bool operator==(const TypeParam&) const = default;
};

struct SwitchCase {
  int32_t value = 0;
  BlockId target = 0;
  bool operator==(const SwitchCase&) const = default;
};

struct SwitchInfo {
  BlockId default_block = 0;
  std::vector<SwitchCase> cases;
  bool operator==(const SwitchInfo&) const = default;
};

struct Block {
  std::string label;
  std::vector<Instr> instrs;  // last one must be the only terminator
  bool operator==(const Block&) const = default;
};

// Public: any module; Internal: its module; Private: its source file (top-level) or class (member).
enum class Visibility : uint8_t { Public, Internal, Private };

enum class GeneratedKind : uint8_t {
  Source,
  TupleShape,
  Cell,
  Lambda,
  StructBox,
  StructMethod,
  StructEquals,
  StructHash,
  EqualityDispatch,
  GlobalInit,
};
inline constexpr uint8_t kGeneratedKinds = static_cast<uint8_t>(GeneratedKind::GlobalInit) + 1;

// The spelling of a generated kind in the text format.
constexpr std::string_view generated_kind_name(GeneratedKind g) {
  constexpr std::string_view names[kGeneratedKinds] = {"source",       "tuple",        "cell",       "lambda",
                                                       "structBox",    "structMethod", "structEquals",
                                                       "structHash",   "equalityDispatch", "globalInit"};
  return names[static_cast<uint8_t>(g)];
}

// Declaration metadata (docs/modules.md "Structured linking"). The declaring module is the `[module]` prefix of
// the declaration's name (none: the implicit module); `owner` names the declaring type of a generated
// declaration and `provenance` the source file of a file-private one.
struct DeclMeta {
  Visibility visibility = Visibility::Public;
  GeneratedKind generated = GeneratedKind::Source;
  std::string owner = {};
  std::string provenance = {};
  bool operator==(const DeclMeta&) const = default;
};

// A module that contributed declarations (`module "name" "version" deps "a", "b" [implicit]`).
struct ModuleDef {
  std::string name;
  std::string version = {};
  std::vector<std::string> dependencies = {};
  bool implicit = false;  // the implicit `app`: unprefixed names are its, and it sees every module
  bool operator==(const ModuleDef&) const = default;
};

struct Function {
  std::string name;
  Type ret;                    // Void for no result
  uint16_t num_params = 0;     // params are regs[0 .. num_params)
  bool is_extern = false;      // runtime-implemented native function (no body)
  // Generics (docs/ir.md "Generics"): every type parameter visible in the
  // function. The first num_this_tparams are the type parameters of the
  // receiver's class (`fun Box.get<this T>(%this: ref<Box<T>>)`): their
  // instantiation comes from the receiver's MethodTable. The rest come from
  // the caller (the hidden instantiation descriptor).
  std::vector<TypeParam> type_params = {};
  uint16_t num_this_tparams = 0;
  std::vector<Type> captures = {};       // closure capture slot types (empty if non-capturing)
  std::vector<RegInfo> regs;
  std::vector<Block> blocks;   // blocks[0] is the entry block (empty if is_extern)
  std::vector<CallInfo> calls;
  std::vector<MemberRef> members;    // class / field operands (New, FieldLoad, FieldStore)
  std::vector<GlobalRef> globals;    // module global operands (GlobalLoad, GlobalStore)
  std::vector<Type> type_ops;        // target types for IsType / Cast
  std::vector<std::string> strings;  // const.str literals (raw bytes, valid UTF-8), deduplicated
  std::vector<int64_t> consts;       // 64-bit literals (i64, u64, f64 bits), deduplicated
  std::vector<SwitchInfo> switches;  // switch targets and case tables (Switch)
  std::string native_name = {};      // extern: the runtime's name for it; empty: `name`
  DeclMeta meta = {};

  const std::string& binding() const { return native_name.empty() ? name : native_name; }
  int32_t add_const(int64_t v);
  int64_t const_value(const Instr& in) const {
    if (uses_const_pool(in)) {
      if (in.imm >= 0 && static_cast<std::size_t>(in.imm) < consts.size())
        return consts[static_cast<std::size_t>(in.imm)];
      return 0;
    }
    return static_cast<int64_t>(in.imm);
  }

  bool has_wide_regs() const {
    for (const RegInfo& r : regs)
      if (r.type.is_wide()) return true;
    return false;
  }
  std::span<const RegInfo> params() const { return {regs.data(), num_params}; }
  // The open signature that identifies this function among same-named ones: `[p0, p1]` over all parameters.
  std::string sig() const;
  // True if the function reference `ref` (`name` or `name[sig]`, see Module::index_of) names this function.
  bool matches_ref(std::string_view ref) const;
  bool is_generic() const { return !type_params.empty(); }
  bool operator==(const Function&) const = default;
};

struct GlobalInfo {
  std::string name;
  Type type;  // any storage type: i32 i64 f64 bool u8 or a ref type
  // Lazy initialization (docs/modules.md): the function that initializes this
  // global (`global x: i32 init F`), run by the runtime on the first access;
  // "" if the global needs none (it starts as zero / null).
  std::string init = {};
  uint32_t init_index = kUnresolved;  // index into Module::functions
  DeclMeta meta = {};
  bool operator==(const GlobalInfo&) const = default;
};

// A struct's field: a primitive at a fixed byte offset (docs/ir.md "Structs").
struct StructField {
  std::string name;
  Type type;
  uint32_t offset = 0;
  DeclMeta meta = {};
  bool operator==(const StructField&) const = default;
};

// The largest struct the IR allows, in bytes.
inline constexpr uint32_t kMaxStructSize = 4096;

// A struct declaration: a value type with an explicit layout. Fields may
// overlap (C# explicit layout); `size` and `align` are in bytes, and `size` is
// a multiple of `align`.
struct StructInfo {
  std::string name;
  uint32_t size = 0;
  uint32_t align = 1;
  std::vector<StructField> fields;
  // Custom equality, empty for field by field: `equals_fn(a, b: struct<S>): bool`
  // and `hash_fn(a: struct<S>): u64` (docs/ir.md "Equality and hashing").
  std::string equals_fn, hash_fn;
  uint32_t equals_index = kUnresolved, hash_index = kUnresolved;  // into Module::functions
  DeclMeta meta = {};

  uint32_t field_index(std::string_view field) const;  // kUnresolved if missing
  bool operator==(const StructInfo&) const = default;
};

struct FieldInfo {
  std::string name;
  Type type;  // any storage type: i32 i64 f64 bool u8 or a ref type
  bool readonly = false;  // stored to only while its object is constructed (docs/ir.md "Readonly fields")
  DeclMeta meta = {};
  bool operator==(const FieldInfo&) const = default;
};

// A virtual or interface method slot in ClassInfo::vtable.
struct VMethodInfo {
  std::string name;
  std::vector<Type> params;            // parameter types excluding receiver `this`
  Type ret;                            // Void for void
  std::string impl;                    // implementing IR function name, or "" if abstract / interface
  uint32_t impl_index = kUnresolved;   // index into Module::functions (kUnresolved if impl is empty)
  DeclMeta meta = {};
  std::string sig() const;  // `[p0, p1]` over `params` (no receiver)
  bool operator==(const VMethodInfo&) const = default;
};

// Dispatch table mapping one implemented interface's vtable slots to a class's functions.
struct IfaceImplInfo {
  std::string iface;                   // interface name (in Module::classes)
  std::vector<Type> iface_args = {};   // its type arguments (in the class's type-parameter context)
  uint32_t iface_index = kUnresolved;  // index into Module::classes
  std::vector<std::string> impls;      // one IR function name (or "" on abstract class) per iface vtable slot
  std::vector<uint32_t> impl_indices;  // resolved indices into Module::functions
  bool operator==(const IfaceImplInfo&) const = default;
};

// A class or interface declaration. Field *layout* (offsets, padding) is not
// part of the IR; the runtime computes it (src/runtime/layout.h), placing the
// parent's fields first so subclasses share their parent's prefix.
//
// Generic classes (`class Box<T>`) list their type parameters; field, vtable
// and parent / interface types may mention them (Type::param, indices into
// type_params). The runtime creates one MethodTable and layout per
// instantiation.
struct ClassInfo {
  std::string name;
  std::vector<FieldInfo> fields;                 // own fields (parent fields are in parent)
  bool is_interface = false;
  bool is_abstract = false;
  std::string parent = {};                       // superclass name, or ""
  uint32_t parent_index = kUnresolved;           // index into Module::classes
  std::vector<Type> parent_args = {};            // parent's type arguments (`extends Base<T>`)
  std::vector<std::string> super_interfaces = {}; // interfaces extended by an interface
  std::vector<uint32_t> super_interface_indices = {};
  std::vector<std::vector<Type>> super_interface_args = {};  // per super-interface (empty or one per its params)
  std::vector<VMethodInfo> vtable = {};          // classes: full vtable (parent prefix + own); interfaces: own slots
  std::vector<IfaceImplInfo> iface_impls = {};   // classes: all implemented interfaces (transitively)
  std::vector<TypeParam> type_params = {};       // generic classes: `class Box<T>`
  DeclMeta meta = {};

  uint32_t field_index(std::string_view field) const;  // kUnresolved if missing
  bool is_generic() const { return !type_params.empty(); }
  // The class's type parameters as types (T#0, U#1, ...), and
  // ref<Name<T, U>> (non-null) in its own context.
  std::vector<Type> param_types() const;
  Type self_type() const;
  // The slot named `name`; `sig` ("" = any) is a signature_suffix of its parameters. kUnresolved if missing or,
  // without `sig`, if several slots share the name.
  uint32_t vmethod_index(std::string_view name, std::string_view sig = {}) const;
  bool operator==(const ClassInfo&) const = default;
};

struct Module {
  // The modules declared (empty in hand-written KIR, which link_modules() does not check).
  std::vector<ModuleDef> modules = {};
  // The program's entry function (`entry NAME` in the text format), e.g.
  // `[demo-app]main` for a kit.toml app; empty means `main`.
  std::string entry = {};
  std::vector<GlobalInfo> globals;
  std::vector<ClassInfo> classes;
  std::vector<StructInfo> structs;
  std::vector<Function> functions;

  // Linear lookup; fine for now. Returns nullptr / kUnresolved if missing.
  const Function* find(std::string_view name) const;
  // The entry function's name: `entry`, or "main".
  std::string_view entry_name() const { return entry.empty() ? std::string_view("main") : std::string_view(entry); }
  // A function to start: `name` exactly, else the only function whose name
  // is `name` after a `[module]` prefix (so `kit run --entry pkg.f` finds
  // `[mod]pkg.f`). Returns the full name, or "" if none or ambiguous.
  std::string resolve_entry(std::string_view name) const;
  // A function reference is `name` or `name[sig]` (the canonical signature_suffix). Without a signature the
  // name must identify one function; kUnresolved if missing or ambiguous.
  uint32_t index_of(std::string_view ref) const;
  bool has_function_named(std::string_view name) const;
  const ClassInfo* find_class(std::string_view name) const;
  uint32_t class_index(std::string_view name) const;
  const StructInfo* find_struct(std::string_view name) const;
  uint32_t struct_index(std::string_view name) const;
  const GlobalInfo* find_global(std::string_view name) const;
  uint32_t global_index(std::string_view name) const;

  // Resolves CallInfo::callee_index, MemberRef and GlobalRef indices by name.
  // Returns an error message for the first unknown callee / class / field / global.
  std::expected<void, std::string> link();

  bool operator==(const Module&) const = default;
};

// Splits a function reference `[mod]name[sig]` into the name and the signature suffix ("" if none).
std::pair<std::string_view, std::string_view> split_fn_ref(std::string_view ref);

// Merges separately compiled module parts into one module and links it. A
// part refers to other parts' functions, classes and globals by name only
// (it is not linked on its own). Rejects a name defined twice, two different
// entry functions, a module given twice or a missing dependency, and a
// reference to another module's declaration that is not public or whose module
// is not a (transitive) dependency. The result is linked but not verified:
// verify() checks the types the parts expect of each other.
std::expected<Module, std::string> link_modules(std::vector<Module> parts);

}  // namespace kit
