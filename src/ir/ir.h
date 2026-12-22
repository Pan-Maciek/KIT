#pragma once

// Core in-memory data structures of kit IR: a register-based, non-SSA IR.
// See docs/internals/ir.md for the full specification.
//
// This header is the representation and its by-name lookups. Resolving the
// names to indices and deriving dispatch tables is linking (ir/link.h), which
// depends on this header and not the other way round; the fields documented as
// set "by the linker" below are its output.

#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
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
// A selector (interface, slot) with no dispatch color: its calls search the receiver's interface table instead.
inline constexpr uint32_t kNoColor = 0xFFFFFFFF;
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
//   New        dst; imm = index into Function::members; const.obj also a = the instance index (not a register)
struct Instr {
  Op op{};
  uint8_t mod = 0;  // parameterized opcodes: the TypeKind spelling (docs/internals/ir.md, In-memory encoding)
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
//   CallIface:            callee = interface name, method = slot name,
//                         callee_index = Module::classes index, slot_index = ClassInfo::vtable index
//   type_args:            Call: one per callee type parameter (`call id<i32>(%x)`);
//                         CallIface: one per type parameter of the
//                         named interface (`call.iface List<T>.get(%l, %i)`).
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
  // parameters; CallIface: those of the slot, without the receiver. With a signature the
  // declaration is identified by (name, signature); without, the name must be unique.
  std::string sig = {};
  // CallIface only (set by the linker): the dispatch color of the interface slot called, an index into
  // MethodTable::dispatch_ids; kNoColor otherwise.
  uint32_t color = kNoColor;
  // The `.try` calls only: where control goes on each outcome, and the register the error arrives in (kNoReg on
  // every other call). The result register (Instr::dst) is defined on the ok edge only, err_reg on the error edge.
  Reg err_reg = kNoReg;
  BlockId ok_block = 0;
  BlockId err_block = 0;
  bool operator==(const CallInfo&) const = default;
};

// Side table entry naming a class (`new Foo`) or a field (`Foo.x`) used by
// an instruction. Like CallInfo it keeps the names as written plus the
// resolved indices (filled by the parser or the linker).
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
// Inside the declaration, `T` is Type::param(index).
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

// Where instructions of a block come from in the source (docs/internals/ir.md "Source positions"): the position of
// the instructions from `instr` up to the block's next mark. A position does not carry into another block.
struct SourceMark {
  uint32_t instr = 0;   // index in the block of the first instruction
  uint32_t line = 0;    // 1-based; 0: these instructions have no position
  uint16_t column = 0;  // 1-based, counted in bytes (larger columns are stored as 65535)
  uint16_t file = 0;    // index into Function::sources

  bool same_position(const SourceMark& o) const { return line == o.line && column == o.column && file == o.file; }
  bool operator==(const SourceMark&) const = default;
};

struct Block {
  std::string label;
  std::vector<Instr> instrs;  // last one must be the only terminator
  std::vector<SourceMark> marks = {};  // sparse, by increasing `instr`

  // The position of instruction `i`; line 0 if it has none.
  SourceMark position(std::size_t i) const;
  // Appends `in` with the position of `at` (`at.instr` is ignored): how passes that rewrite blocks keep positions.
  void append(const Instr& in, const SourceMark& at);

  bool operator==(const Block&) const = default;
};

// A resolved source position (Function::source_pos).
struct SourcePos {
  std::string_view file;
  uint32_t line = 0;
  uint32_t column = 0;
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
  // A class's reader or writer of the stored property that implements a trait property's accessor slot.
  TraitGetter,
  TraitSetter,
};
inline constexpr uint8_t kGeneratedKinds = static_cast<uint8_t>(GeneratedKind::TraitSetter) + 1;

// The spelling of a generated kind in the text format.
constexpr std::string_view generated_kind_name(GeneratedKind g) {
  constexpr std::string_view names[kGeneratedKinds] = {"source",       "tuple",        "cell",       "lambda",
                                                       "structBox",    "structMethod", "structEquals",
                                                       "structHash",   "equalityDispatch", "globalInit",
                                                       "traitGetter",  "traitSetter"};
  return names[static_cast<uint8_t>(g)];
}

// Declaration metadata (docs/design/modules.md "Structured linking"). The declaring module is the `[module]` prefix of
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

// A cold exception handler of a function (docs/internals/ir.md "Exceptions"). An exception raised in blocks
// [start_block, end_block), by `throw` or by a call that does not return, that is an instance of `catch_class`
// continues at handler_block with the object in ex_reg. The first matching entry wins, so inner `try`s come first.
struct ExceptionHandler {
  BlockId start_block = 0;  // inclusive
  BlockId end_block = 0;    // exclusive
  std::string catch_class;
  BlockId handler_block = 0;
  Reg ex_reg = kNoReg;  // ref<catch_class>: holds the exception on entry to handler_block

  bool covers(std::size_t block) const { return block >= start_block && block < end_block; }
  bool operator==(const ExceptionHandler&) const = default;
};

enum class BindingKind : uint8_t { None = 0, Native = 1, C = 4, Intrinsic = 5 };

struct Function {
  std::string name;
  Type ret;                    // Void for no result
  uint16_t num_params = 0;     // params are regs[0 .. num_params)
  BindingKind binding_kind = BindingKind::None;
  bool is_extern() const { return binding_kind != BindingKind::None; }
  bool fallible = false;       // may return an error value instead of `ret` (ret.err); called only with a `.try` call
  uint32_t context_params = 0;  // bit i: parameter i is a context parameter (marked in signatures)
  // Generics (docs/internals/ir.md "Generics"): every type parameter visible in the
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
  std::vector<ExceptionHandler> handlers = {};  // exception handlers, innermost first
  std::vector<std::string> sources = {};         // the source files the blocks' marks name
  std::string binding_name = {};      // extern: empty means bind the native by its Kit name
  DeclMeta meta = {};

  const std::string& binding() const { return binding_name.empty() ? name : binding_name; }
  int32_t add_const(int64_t v);
  // The position `mark` stands for, if it is one.
  std::optional<SourcePos> source_pos(const SourceMark& mark) const {
    if (mark.line == 0 || mark.file >= sources.size()) return std::nullopt;
    return SourcePos{sources[mark.file], mark.line, mark.column};
  }
  int64_t const_value(const Instr& in) const {
    if (uses_const_pool(in)) {
      if (in.imm >= 0 && static_cast<std::size_t>(in.imm) < consts.size())
        return consts[static_cast<std::size_t>(in.imm)];
      return 0;
    }
    return static_cast<int64_t>(in.imm);
  }

  std::span<const RegInfo> params() const { return {regs.data(), num_params}; }
  // The open signature that identifies this function among same-named ones: `[p0, p1]` over all parameters.
  std::string sig() const;
  bool is_generic() const { return !type_params.empty(); }
  bool operator==(const Function&) const = default;
};

struct GlobalInfo {
  std::string name;
  Type type;  // any storage type: i32 i64 f64 bool u8 or a ref type
  // Lazy initialization (docs/design/modules.md): the function that initializes this
  // global (`global x: i32 init F`), run by the runtime on the first access;
  // "" if the global needs none (it starts as zero / null).
  std::string init = {};
  DeclMeta meta = {};
  bool operator==(const GlobalInfo&) const = default;
};

// A struct's field: a primitive at a fixed byte offset (docs/internals/ir.md "Structs").
struct StructField {
  std::string name;
  Type type;
  uint32_t offset = 0;
  DeclMeta meta = {};
  bool operator==(const StructField&) const = default;
};

struct PackedField {
  std::string name;
  Type type;
  uint32_t bit_offset = 0;
  uint16_t bit_width = 0;
  bool writable = false;
  bool operator==(const PackedField&) const = default;
};

struct PackedLayout {
  bool big_endian = false;
  uint16_t backing_bits = 0;
  std::vector<PackedField> fields;
  bool operator==(const PackedLayout&) const = default;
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
  // Generic structs (`struct Pair<#A, #B>`): unbounded parameters; the layout is
  // sequential per instantiation, so size, align and the offsets are 0 here.
  std::vector<TypeParam> type_params = {};
  // Custom equality, empty for field by field: `equals_fn(a, b: struct<S>): bool`
  // and `hash_fn(a: struct<S>): u64` (docs/internals/ir.md "Equality and hashing").
  std::string equals_fn, hash_fn;
  uint32_t equals_index = kUnresolved, hash_index = kUnresolved;  // into Module::functions
  DeclMeta meta = {};
  uint32_t box_class = kUnresolved;  // derived by the linker: the class whose `box` names this struct, if any

  std::optional<PackedLayout> packed = std::nullopt;

  uint32_t field_index(std::string_view field) const;  // kUnresolved if missing
  bool is_generic() const { return !type_params.empty(); }
  bool operator==(const StructInfo&) const = default;
};

struct FieldInfo {
  std::string name;
  Type type;  // any storage type: i32 i64 f64 bool u8 or a ref type
  bool readonly = false;  // stored to only while its object is constructed (docs/internals/ir.md "Readonly fields")
  DeclMeta meta = {};
  // The class's dynamic trailing inline array (docs/design/inline-fields.md): `type` is a primitive-element
  // `ref<Array<T>>` or `ref<ImmutableArray<T>>`, but the elements live in the object itself, after its fixed fields.
  // At most one per class, and it has no slot of its own: only the new.inline and field.array.* ops reach it.
  bool inline_array = false;
  bool operator==(const FieldInfo&) const = default;
};

// A trait method. As a declaration (ClassInfo::vdecls, of an interface only) it is a slot the interface introduces,
// identified by its name and open signature (the parameter types as written in the declaring type, `[p0, p1]` without
// the receiver). In the table the linker derives (ClassInfo::vtable) it is a final slot, numbered by the linker.
struct VMethodInfo {
  std::string name;
  std::vector<Type> params;            // parameter types excluding receiver `this`
  Type ret;                            // Void for void
  std::string impl;                    // implementing IR function (a declaration's own body: the default method of an interface), or "" if abstract
  uint32_t impl_index = kUnresolved;   // index into Module::functions (kUnresolved if impl is empty)
  DeclMeta meta = {};
  // Table entries only (set by the linker): `params` and `ret` are then in the table's own type-parameter context, and
  // the slot is still identified by the class that declared it and its open signature there.
  uint32_t decl_class = kUnresolved;   // index into Module::classes
  std::string decl_sig = {};
  // The method's own type parameters (a generic method). In `params` and `ret` they are numbered after the declaring
  // (in a table entry: the table's) class's own, and they keep the names of the declaration.
  std::vector<TypeParam> type_params = {};
  bool fallible = false;  // the slot and every implementation of it are fallible (Function::fallible)
  uint32_t context_params = 0;  // bit i: `params[i]` is a context parameter
  // Interface slots only (set by the linker): the selector's color, the same on every class that implements the
  // interface and different from that of any other interface slot such a class implements (a class's dispatch
  // table, MethodTable::dispatch_ids, is indexed by it). kNoColor: uncolored (see link_dispatch).
  uint32_t color = kNoColor;
  std::string sig() const;  // `[p0, p1]` over `params` (no receiver)
  std::string open_sig() const { return decl_sig.empty() ? sig() : decl_sig; }  // the declaration's signature
  bool operator==(const VMethodInfo&) const = default;
};

// `implement Iface<args>::name[sig] = impl`: how a class implements one slot of one of its interfaces.
struct IfaceEntryInfo {
  std::string name;
  std::string sig;                     // `[p0, p1]` as declared by the interface
  std::string impl;                    // "" if the class leaves the slot abstract
  uint32_t impl_index = kUnresolved;
  uint32_t slot = kUnresolved;         // index into the interface's vtable (set by the linker)
  bool operator==(const IfaceEntryInfo&) const = default;
};

// One implemented interface (`iface Name<args>`) and its entries. The linker fills `impls`, one function per slot of
// the interface: an explicit entry, else the interface's default method, else none.
struct IfaceImplInfo {
  std::string iface;                   // interface name (in Module::classes)
  std::vector<Type> iface_args = {};   // its type arguments (in the class's type-parameter context)
  uint32_t iface_index = kUnresolved;  // index into Module::classes
  std::vector<IfaceEntryInfo> entries = {};
  std::vector<std::string> impls = {};      // derived: one IR function name (or "" if abstract) per iface vtable slot
  std::vector<uint32_t> impl_indices = {};  // derived: resolved indices into Module::functions
  bool operator==(const IfaceImplInfo&) const = default;
};

// A class or interface (trait) declaration. There is no inheritance between classes. Field *layout* (offsets,
// padding) is not part of the IR; the runtime computes it (src/runtime/layout.h).
//
// Generic classes (`class Box<T>`) list their type parameters; field, vtable
// and interface types may mention them (Type::param, indices into
// type_params). The runtime creates one MethodTable and layout per
// instantiation.
// The most instances an immortal class has: const.obj keeps the index in the 16-bit Instr::a.
inline constexpr uint32_t kMaxImmortal = 0xFFFF;

struct ClassInfo {
  std::string name;
  std::vector<FieldInfo> fields;                 // own fields
  bool is_interface = false;
  std::vector<std::string> super_interfaces = {}; // interfaces extended by an interface
  std::vector<std::vector<Type>> super_interface_args = {};  // per super-interface (empty or one per its params)
  // Trait methods are declared, never numbered (docs/internals/ir.md "Trait dispatch"): `vdecls` are the slots an
  // interface introduces (a class declares none) and `iface_impls` the interface slots a class implements. The
  // linker derives the slot numbers:
  std::vector<VMethodInfo> vdecls = {};
  std::vector<IfaceImplInfo> iface_impls = {};   // classes: all implemented interfaces (transitively)
  std::vector<VMethodInfo> vtable = {};          // derived: an interface's slots (empty for a class)
  std::vector<TypeParam> type_params = {};       // generic classes: `class Box<T>`
  // A box (docs/design/structs.md §4, `box TYPE FIELD`): the struct or primitive value type it holds in its own
  // field `box_field`; void if the class is not a box.
  Type box_of = {};
  std::string box_field = {};
  uint32_t box_field_index = kUnresolved;        // derived by the linker: index into `fields`
  DeclMeta meta = {};
  // An immortal class (`class C immortal N [init F]`, docs/internals/ir.md "Immortal classes"): 0 for a normal heap
  // class, else the number of its instances, which exist for the whole run and are reached only by const.obj and
  // const.entries (1: a singleton object). `immortal_init` is the function that initializes them on first access;
  // "" if they are ready, zeroed, at load time.
  uint32_t immortal_count = 0;
  std::string immortal_init = {};
  uint32_t immortal_init_index = kUnresolved;  // index into Module::functions (set by the linker)

  uint32_t field_index(std::string_view field) const;  // kUnresolved if missing
  bool is_generic() const { return !type_params.empty(); }
  bool is_immortal() const { return immortal_count > 0; }
  bool is_singleton() const { return immortal_count == 1; }
  bool is_box() const { return !box_of.is_void(); }
  // The slot named `name`; `sig` ("" = any) is the open signature (signature_suffix) of its declaration.
  // kUnresolved if missing or, without `sig`, if several slots share the name.
  uint32_t vmethod_index(std::string_view name, std::string_view sig = {}) const;
  bool operator==(const ClassInfo&) const = default;
};

struct Module;

// The functions of a module that decodes each on first use (image/image.h).
class FunctionSource {
 public:
  virtual ~FunctionSource() = default;
  virtual std::size_t size() const = 0;
  virtual const Function& get(const Module& m, uint32_t index) const = 0;
  virtual uint32_t index_of(const Module& m, std::string_view ref) const = 0;  // as Module::index_of
  // The same for a reference of the module itself, which has linked before: it is known to name a function.
  virtual uint32_t linked_index(std::string_view ref) const = 0;
};

struct Module {
  // The modules declared (empty in hand-written KIR, which the linker does not check).
  std::vector<ModuleDef> modules = {};
  // Derived by the linker: the number of dispatch colors (VMethodInfo::color) interface calls are numbered with.
  uint32_t num_dispatch_colors = 0;
  // The program's entry function (`entry NAME` in the text format), e.g.
  // `[demo-app]main` for a kit.toml app; empty means `main`.
  std::string entry = {};
  std::vector<GlobalInfo> globals;
  std::vector<ClassInfo> classes;
  std::vector<StructInfo> structs;
  std::vector<Function> functions;
  // Where the functions are instead, if not null. Running code reaches them through function() either way.
  std::shared_ptr<const FunctionSource> source = nullptr;

  std::size_t function_count() const { return source ? source->size() : functions.size(); }
  const Function& function(uint32_t index) const { return source ? source->get(*this, index) : functions[index]; }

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

  bool operator==(const Module&) const = default;
};

// Splits a function reference `[mod]name[sig]` into the name and the signature suffix ("" if none).
std::pair<std::string_view, std::string_view> split_fn_ref(std::string_view ref);

}  // namespace kit
