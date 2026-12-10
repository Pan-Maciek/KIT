# kit IR specification

kit IR is the intermediate representation that the kit front end (for `.k`
source files) will lower to, and that every execution tier consumes: the
interpreter today, a baseline JIT and an optimizing JIT later. Its textual
form uses the `.kir` extension.

## Design rationale

**Register-based, non-SSA.** A function has a fixed set of *virtual
registers*, which are mutable, typed frame slots. An instruction reads
registers and writes at most one register. A register can be assigned any
number of times and there are no phi nodes. This is the model of Lua,
Dalvik, and LLVM IR before `mem2reg`.

Why not SSA, or a stack machine?

- **Easy AST lowering.** A Kotlin-style `var` becomes one register, and the
  front end allocates temporaries as it goes. It does not need dominance
  frontiers or phi placement.
- **Easy baseline JIT.** Each register maps 1:1 to a stack slot at
  `[frame + 8*i]`, so a template JIT can emit straight-line code for each
  instruction. Typed opcodes mean it never has to guess a width.
- **Precise GC roots for free.** Every register has one type for the whole
  function, so the set of slots that may hold a `ref` is a static per-function
  bitmap. The precise, moving GC will compute this bitmap once per function
  (`regs[i].type.is_ref()`) and use it to find and update roots in every
  frame. It does not need per-safepoint liveness maps at first.
- **Fast interpreter.** A register machine runs fewer instructions than a
  stack machine, and the interpreter never switches on types at runtime
  because every opcode is typed.
- **SSA later, internally.** The optimizing tier will build SSA (or a
  sea-of-nodes graph) from this IR. That is cheap because the CFG is explicit
  and registers are typed.

## Types

| type   | meaning                                    | slot encoding (64-bit)          |
|--------|--------------------------------------------|---------------------------------|
| `i32`  | 32-bit two's complement integer            | zero-extended low 32 bits       |
| `i64`  | 64-bit two's complement integer            | as is                           |
| `f64`  | IEEE-754 double                            | raw bits                        |
| `bool` | boolean                                    | 0 or 1                          |
| `ref?` / `ref` | untyped GC reference, nullable / non-null | pointer bits, null = 0   |
| `ref<T?>` / `ref<T>` | typed GC reference, nullable / non-null (see below) | pointer bits, null = 0 |
| `u8`   | byte; **storage only** (fields, array elements), not a register type | — |
| `void` | function return type only ("no value")     | none                            |

### Reference types

| spelling | meaning |
|----------|---------|
| `ref`, `ref?` | untyped reference: can hold any object (`ref?`: or null) |
| `ref<Node>`, `ref<Node?>` | instance of class `Node` (declared in the module) |
| `ref<String>`, `ref<String?>` | immutable UTF-8 string (`String` is built in and reserved) |
| `ref<E[]>`, `ref<E[]?>` | array whose elements have type E, where E is `i32`, `i64`, `f64`, `bool`, `u8`, `ref`, `String`, a class, or another array, each reference element optionally nullable: `ref<i32[]>`, `ref<u8[]>`, `ref<Node[]>`, `ref<Node?[]>`, `ref<String[]>`, `ref<ref?[]>`, `ref<i32[][]>` (array of `ref<i32[]>`), `ref<i32[]?[]>` (array of `ref<i32[]?>`) |

Inside `ref<...>`, a class name or `String` means "a reference to it", so
`ref<Node[]>` is an array of `ref<Node>`. `ref<i32>` (a reference to a
primitive) is not a type.

**Assignability.** `mov`, call arguments, `ret`, field stores and array stores
require the source type to equal the destination type, with two relaxations
(in `kit::is_assignable` and the verifier): a non-null ref goes where its
nullable twin is expected (`ref<Node>` → `ref<Node?>`, never the reverse),
and a class goes where one of its superclasses or interfaces is expected.
There are no other implicit conversions between ref types, not even from
`ref<Node>` to the untyped `ref`. Array element types are invariant,
nullability included (`ref<Node[]>` does not go where `ref<Node?[]>` is
expected, while `ref<Node[]>` → `ref<Node[]?>` is fine). `eq.ref` / `ne.ref`
compare any two refs by identity.

In memory, `kit::Type` is a small struct `{ TypeKind kind; bool nullable; const RefType* ref_type; }`.
`RefType` describes the referenced type (class / String / array plus element
type, which carries its own nullability). Ref types are **nominal and interned
process-wide**: every spelling maps to one immortal `RefType`, so `Type`
stays a trivially copyable value, compares by pointer, and does not depend on
a Module (`ref<Node>` parsed from two modules is the same Type). What `Node`
contains is the module's `ClassInfo`.

### Nullability

Every ref type is either **nullable** (`ref<T?>`, `ref?`) or **non-null**
(`ref<T>`, `ref`). In text, a type without `?` is non-null. Inside `ref<...>`
the suffixes apply innermost first: `?` makes the type so far nullable and
`[]` wraps it in an array, so `ref<Node?[]?>` is a nullable array of nullable
`Node`s. `?` on a primitive (`ref<i32?[]>`) is an error.

The verifier enforces nullability on **registers**:

- `const.null` only writes nullable registers.
- `new`, `const.str` and `array.new.*` produce non-null values.
- A nullable value never flows into a non-null register, parameter or return
  value (`mov`, call arguments and results, `ret`, loads).
- **`%d = nonnull %a`** is the checking conversion: `%d` gets `%a` with the
  nullability removed (`%d` may have any type that the non-null twin of
  `%a`'s type is assignable to). If `%a` is null it traps with
  `null reference in 'nonnull'`, like every other null dereference. Front ends
  lower `!!` and smart casts (`x != null`, then use `x` as non-null) to it.
- Operands that are dereferenced (the object of `field.*`, the array of
  `array.*`, the string of `string.len`, the receiver of `call.virt` /
  `call.iface`) may be nullable: those ops already trap on null.
- `cast %a, T` lets null through, so its result is `T` made nullable if `%a`
  is nullable (`%d` must accept that). `is.type %a, T` is false for null and
  ignores `T`'s `?`.

**Fields, array elements and globals: hint until proven.** Their nullability is
recorded and the verifier checks it like a register's (a non-null field only
takes non-null values, and only a non-null field may be loaded into a non-null
register). But a new object's fields, a new array's elements and globals start
out null before the code that initializes them runs, and a non-null register
read before its first write is null too (registers start zeroed; the verifier
does not check definite assignment). So the tiers must treat non-null
fields, elements and globals, and registers whose value came from one, as a
**hint**, not a guarantee, until the front end proves "no read before
initialization". kitc also relies on this to clear slots of generic
collections (`defaultValue<T>()` of a non-null `T`): it reads a never-written
register of type `T`.

Nullability is static only. The runtime erases it (`Type::erased()`):
`Node?[]` and `Node[]` share one MethodTable, `is.type` / `cast` targets
ignore it, and natives and host calls (`kit run` arguments) are matched by
erased types.

**IR built in C++ defaults to nullable.** `Type::ref()`, `Type::ref_class()`,
`Type::ref_string()` and `Type::ref_array()` return the *nullable* type; use
`.non_null()` for the non-null one. "Every ref may be null" is always sound,
so IR built without nullability in mind (the frozen C++ front end in
`src/front/`, older tests) stays valid without a separate pass. The C++ front
end's output therefore spells every ref with `?`; kitc emits precise
nullability (`T?` → `ref<T?>`, `T` → `ref<T>`).

## Classes

```
class Node
  field next: ref<Node>
  field value: i32
end
```

A class is a named list of instance fields. Field types are any non-void
type, including `u8`. Classes may be declared before or after their use and
may refer to each other. There are no methods, no inheritance and no virtual
calls yet; `ClassInfo` (in `Module::classes`) is where a parent class and
methods/vtable will be added. The IR does not fix field offsets; the runtime
computes the layout (see [memory.md](memory.md) §2).

## Functions, globals, registers, blocks

- A **module** is a list of globals, classes and functions.
- A **global** (`global name: type`) is a module-level static slot of any
  storage type (`i32`, `i64`, `f64`, `bool`, `u8`, or a ref type). Globals
  start zeroed / null and ref globals are scanned as GC roots. If a module
  defines a void zero-parameter function `__kit_init`, the interpreter runs
  it once before the first entry call.
- An **extern function** (`extern fun name(%a: T): R`) declares a runtime-
  implemented native function with no body, called with the ordinary `call`
  opcode. Built-in runtime natives live under `kit.rt.*`.
- A **function** has a name, typed parameters, an optional return type
  (no return type means `void`), extra registers, and a list of basic blocks.
- **Parameters are the first registers**: `regs[0 .. num_params)`. The other
  registers follow in declaration order. On entry, every non-parameter
  register holds zero (`0`, `0.0`, `false` or `null`). The GC relies on this
  because a `ref` slot is never garbage.
- Register, label and function names must be unique in their scope.
- The first block is the entry block. Each block is a non-empty list of
  instructions. The block ends with exactly one terminator (`jmp`, `br`,
  `ret`), and the terminator appears only at the end. There is no
  fall-through.
- Calls are direct and use the callee's name. Calls to a function defined
  later in the file and recursive calls are both fine.

## Opcodes

All opcodes are defined in one X-macro table, [`src/ir/ops.def`](../src/ir/ops.def).
Each row gives the mnemonic, operand shape, result type and operand types.
The parser, printer, verifier and interpreter are all driven by this table.

Notation: `%d` is the destination, and `%a`, `%b`, `%c` are register operands.
In the **Binary** and **Store** shapes, `%b` may be replaced by an
**immediate** of the operand's type, as in `%i = add.i32 %i, 1`.

### Constants and moves

| opcode       | form                  | notes                          |
|--------------|-----------------------|--------------------------------|
| `const.i32`  | `%d = const.i32 -5`   | `%d: i32`                      |
| `const.i64`  | `%d = const.i64 1`    | `%d: i64`                      |
| `const.f64`  | `%d = const.f64 1.5`  | also `inf`, `-inf`, `nan`      |
| `const.bool` | `%d = const.bool true`| `true` / `false`               |
| `const.null` | `%d = const.null`     | `%d`: any nullable ref type    |
| `mov`        | `%d = mov %a`         | any type; `%a` assignable to `%d` |
| `nonnull`    | `%d = nonnull %a`     | `%a`: any ref; `%d` gets it as non-null; traps on null (see "Nullability") |

### Integer arithmetic: `T` ∈ {`i32`, `i64`}

| opcode          | form                    | semantics |
|-----------------|-------------------------|-----------|
| `add.T` `sub.T` `mul.T` | `%d = op %a, %b\|imm` | wrapping two's complement |
| `div.T` `rem.T` | `%d = op %a, %b\|imm`   | truncating; divide by zero is a runtime error; `MIN / -1 = MIN`, `MIN % -1 = 0` (JVM-like) |
| `and.T` `or.T` `xor.T` | `%d = op %a, %b\|imm` | bitwise |
| `shl.T` `shr.T` `ushr.T` | `%d = op %a, %b\|imm` | shift amount masked to 5 or 6 bits; `shr` is arithmetic, `ushr` is logical |
| `neg.T`         | `%d = neg.T %a`         | wrapping |

### f64 arithmetic (IEEE 754)

`add.f64`, `sub.f64`, `mul.f64`, `div.f64`, `rem.f64` (C `fmod`) use the
form `%d = op %a, %b|imm`. `neg.f64` uses the form `%d = neg.f64 %a`.

### Bool logic

`not` (`%d = not %a`), and `and.bool`, `or.bool`, `xor.bool`
(`%d = op %a, %b|imm`). These do not short-circuit. The front end lowers
`&&` and `||` to branches.

### Comparisons (the result is always `bool`)

| opcode | operand types |
|--------|---------------|
| `eq.T` `ne.T` `lt.T` `le.T` `gt.T` `ge.T` | T ∈ {`i32`, `i64`, `f64`} (f64 follows IEEE: any comparison with NaN is false, except `ne`) |
| `eq.bool` `ne.bool` | `bool` |
| `eq.ref` `ne.ref`   | `ref` (identity; the second operand must be a register) |

### Conversions: `<from>.to.<to>`

| opcode       | semantics |
|--------------|-----------|
| `i32.to.i64` | sign-extend |
| `i64.to.i32` | truncate (wrap) |
| `i32.to.f64` | exact |
| `i64.to.f64` | round to nearest |
| `f64.to.i32` | truncate toward zero, saturating; NaN becomes 0 (JVM-like) |
| `f64.to.i64` | truncate toward zero, saturating; NaN becomes 0 |

### Calls and control flow

| opcode | form | notes |
|--------|------|-------|
| `call` | `%d = call f(%x, %y)` or `call f(%x)` | direct call; arity and argument types must match. The result may be dropped. A void callee must not have `%d`. |
| `jmp`  | `jmp label` | terminator |
| `br`   | `br %c, then_label, else_label` | `%c: bool`; terminator |
| `ret`  | `ret %a` or `ret` | `%a` must have the function's return type; plain `ret` is only allowed in void functions; terminator |

### Heap: objects, arrays, strings

`T` is a *storage suffix*: `i32`, `i64`, `f64`, `bool`, `u8` or `ref`. It
must match the stored type: `.ref` for every ref type, `.u8` for `u8`. A `u8`
load zero-extends into an `i32` register, and a `u8` store keeps the low 8
bits of an `i32`. For `.ref`, the loaded / stored register must have exactly
the field's or element's ref type.

| opcode | form | types / semantics |
|--------|------|-------------------|
| `new` | `%d = new Foo` | `%d: ref<Foo>`; all fields zero / null |
| `field.load.T` | `%d = field.load.T %o, Foo.x` | `%o: ref<Foo>`; `%d` has the field's type (`i32` for `u8`) |
| `field.store.T` | `field.store.T %o, Foo.x, %v` | `%v` has the field's type (`i32` for `u8`) |
| `array.new.T` | `%d = array.new.T %len` | `%len: i32`; `%d: ref<E[]>` with E stored as T (the array type comes from `%d`); elements zero / null |
| `array.len` | `%d = array.len %a` | `%a`: any array type → `i32` |
| `array.load.T` | `%d = array.load.T %a, %i\|imm` | `%a: ref<E[]>`, `%i: i32`; `%d: E` (`i32` for `u8`) |
| `array.store.T` | `array.store.T %a, %i\|imm, %v` | `%v: E` (`i32` for `u8`) |
| `const.str` | `%d = const.str "text"` | `%d: ref<String>`; the literal lives in the non-moving image area |
| `string.len` | `%d = string.len %s` | `%s: ref<String>` → `i32` byte length |
| `global.load.T` | `%d = global.load.T name` | `%d` has the global's type (`i32` for `u8`) |
| `global.store.T` | `global.store.T name, %v` | `%v` has the global's type (`i32` for `u8`) |

String literals use the escapes `\n`, `\t`, `\"`, `\\` and `\xNN` (any
byte); every other character is taken as is. The decoded bytes must be valid
UTF-8 (`"\xff"` is an error). The canonical form escapes `"`, `\`, newline,
tab and other control bytes (`\xNN`), and prints everything else verbatim.

**Runtime errors** (with a kit stack trace): using `null` as the object /
array / string operand (`null reference in 'field.load.i32'`) or as the
operand of `nonnull` (`null reference in 'nonnull'`), an array index
outside `[0, length)`, a negative `array.new` length, and running out of
memory (live data exceeds the heap limit). Ref stores go through the GC
write barrier.

### Temporary debug output

| opcode | form | output |
|--------|------|--------|
| `print.i32` `print.i64` `print.f64` `print.bool` | `print.T %v` | the value and a newline (f64 in shortest round-trip form) |
| `print.str` | `print.str %s` | the string's bytes and a newline; `null` prints `null` |

These exist only so programs can show results until there is a standard
library. Do not build on them.

### Profile sites

Any instruction can end with `!site N`, where N is a `uint32`. The site ID
names the instruction for a future profiler, for example to record call
targets, receiver types or allocation lifetimes for PGO in the optimizing
tier. kitc emits a site on every `new`, `array.new.*`, `call`, `call.virt`
and `call.iface`; the IDs are unique within a function and numbered from 0
in emission order (profiles key them by function and site, so they need not
be unique in the module). The C++ front end emits none. Nothing uses them
yet; they are preserved through parse, print and images.

## Text format

```
fun sum_to(%n: i32): i32
  regs %total: i32, %i: i32, %c: bool
entry:
  %total = const.i32 0
  %i = const.i32 0
  jmp loop
loop:
  %c = le.i32 %i, %n
  br %c, body, exit
body:
  %total = add.i32 %total, %i
  %i = add.i32 %i, 1         ; immediate operand
  jmp loop
exit:
  ret %total
end
```

### Lexical rules

- `;` starts a comment that runs to the end of the line.
- The format is line-oriented: each instruction, label, header and `regs`
  line ends with a newline. Blank lines are ignored.
- Identifiers match `[A-Za-z_][A-Za-z0-9_.]*`. Mnemonics, labels and
  function names may contain `.`.
- Registers are written `%name`, where the name uses the same characters as
  identifiers (`%0` is allowed).
- Numbers are an optional `-` followed by decimal digits. Floats also allow
  `.`, an exponent (`1e-9`, `1e+20`), `inf`, `-inf` and `nan`. A literal is
  read according to the type its opcode expects, so `add.f64 %x, 1` means
  `1.0`. Integer literals are range-checked for `i32`.
- String literals are written `"..."` on one line (see the escapes above).
- `fun`, `class`, `field`, `regs` and `end` are keywords only where the grammar expects them.
  A block may be labelled `end:`, but nothing else may be named `end`.

### Grammar

```
module    := NL* ((class | function) NL*)* EOF
class     := 'class' IDENT NL ('field' IDENT ':' type NL)* 'end' (NL | EOF)
function  := 'fun' IDENT '(' [param (',' param)*] ')' [':' type] NL
             ('regs' param (',' param)* NL)*
             block+
             'end' (NL | EOF)
param     := REG ':' type
type      := 'i32' | 'i64' | 'f64' | 'bool' | 'u8' | 'ref' ['?'] | 'void'
           | 'ref' '<' IDENT ('?' | '[' ']')* '>'
block     := IDENT ':' NL (instr NL)*
instr     := [REG '='] MNEMONIC operands ['!' 'site' NUMBER]
operands  := (depends on the opcode's shape, see the opcode tables)
```

### Canonical form

`kit fmt` prints the canonical form: classes first (in order), then
functions, two-space indentation, one `regs` line, `, ` separators, return type omitted for `void`, f64 printed in its
shortest round-trip form (always with a `.`, an exponent, `inf` or `nan`),
comments dropped, and one blank line between functions. Parsing text and
printing it again gives the canonical form, and parsing the canonical form
gives back an identical module. The tests check this round trip.

## In-memory encoding

```cpp
struct Instr {          // 24 bytes
  Op       op;          // uint8_t, from ops.def
  uint8_t  flags;       // kImmB: operand b is `imm`, not a register
  uint16_t dst;         // destination register, or kNoReg
  uint16_t a, b, c;     // operands (registers or block indices, by shape)
  uint32_t site;        // profile site id, or kNoSite
  int64_t  imm;         // immediate / constant / call side-table index
};
```

| shape  | fields used |
|--------|-------------|
| Const  | `dst`, `imm` (i32/i64 sign-extended; bool 0/1; f64 = `bit_cast<int64_t>(double)`; null = 0) |
| Mov, Unary | `dst`, `a` |
| Binary | `dst`, `a`, and `b` or `imm` (when `flags & kImmB`) |
| Store  | `a`, `b` or `imm`, `c` |
| Call   | `dst` (kNoReg if the result is dropped), `imm` = index into `Function::calls` |
| Jmp    | `b` = target block index |
| Br     | `a` = condition, `b` = then block, `c` = else block |
| Ret    | `a` = value, or kNoReg |
| ConstStr | `dst`, `imm` = index into `Function::strings` |
| New    | `dst`, `imm` = index into `Function::members` |
| FieldLoad | `dst`, `a` = object, `imm` = index into `Function::members` |
| FieldStore | `a` = object, `c` = value, `imm` = index into `Function::members` |
| Effect | `a` (print ops) |

- **Constants** go straight into the 64-bit `imm` field, so no constant pool
  is needed. This covers i64 and f64 too.
- **Calls** keep their variable-length data in a per-function side table,
  `std::vector<CallInfo> Function::calls`. Each entry holds the callee name,
  the resolved callee index into `Module::functions` (filled in by the parser
  or by `Module::link()`), and the argument register list.
- **Class and field operands** (`new Foo`, `Foo.x`) live in a per-function
  side table `Function::members` like calls do: each `MemberRef` keeps the
  class and field names plus the resolved indices into `Module::classes` and
  `ClassInfo::fields` (resolved by the parser or `Module::link()`).
- **String literals** are in `Function::strings` (deduplicated per function).
- **Branch targets** are block indices. Registers and block indices are
  16-bit, so a function can have at most 65535 of each.

```cpp
struct Function  { std::string name; Type ret; uint16_t num_params;
                   std::vector<RegInfo> regs; std::vector<Block> blocks;
                   std::vector<CallInfo> calls; std::vector<MemberRef> members;
                   std::vector<std::string> strings; };
struct Block     { std::string label; std::vector<Instr> instrs; };
struct ClassInfo { std::string name; std::vector<FieldInfo> fields; };
struct Module    { std::vector<ClassInfo> classes; std::vector<Function> functions; };
```

## Verifier

`kit::verify(module)` reports every problem it finds:

- duplicate class, field, function, register or label names; reserved class names
- `void` or `u8` registers; types naming unknown classes
- class / field operands that are unresolved; field and array element types
  that do not match the opcode's storage suffix; exact ref types for objects,
  arrays, strings and ref values (see "Reference types")
- string literals that are not valid UTF-8
- empty or unterminated blocks, and terminators in the middle of a block
- register indices that are out of range, and operand or destination types
  that do not match the opcode
- immediates that are not allowed, or out of range
- branch targets that are out of range
- a `br` condition that is not `bool`
- calls that are unresolved, or whose arity, argument types or result type
  do not match the callee
- a `ret` that does not match the function's return type
- nullability: `const.null` into a non-null register, and a nullable value
  where a non-null one is expected (see "Nullability")

## Interpreter (current tier 0)

`kit::Interpreter` is a `switch`-based loop over the in-memory IR. It keeps
an explicit frame stack:

- a single `std::vector<uint64_t>` of slots, where each activation owns a
  window `[base, base + regs.size())`
- a `std::vector<Frame>` of `{fn, resume pc, slot base, caller dst register}`

A kit call does not use host recursion. Each frame also points at its
function's `RefMap` (one bit per register, set for ref-typed registers), which
the GC uses to find and update the roots in every frame of every Task. Each
`Interpreter` owns a GC heap (`kit::Heap`) and the module's MethodTables. Recursion depth is capped
(`max_frames`) and overflowing it is a "stack overflow" error. Runtime errors
include a kit-level stack trace. The interpreter assumes its input has been
verified.
