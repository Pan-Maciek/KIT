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
| `ref`  | GC reference (opaque for now), may be null | pointer bits, null = 0          |
| `void` | function return type only ("no value")     | none                            |

In memory, `kit::Type` is a small struct `{ TypeKind kind; const ClassInfo* cls; }`.
`cls` is reserved so that `ref` can later carry a class (for example
`ref<Point>` or `ref<i32[]>`) without changing any IR data structures. It is
always `nullptr` today.

## Functions, registers, blocks

- A **module** is a list of functions. Classes will be added later.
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
| `const.null` | `%d = const.null`     | `%d: ref`                      |
| `mov`        | `%d = mov %a`         | any type; `%d` and `%a` same type |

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

### Arrays (specified, not yet executable)

The verifier checks these ops, but the interpreter reports a runtime error
for them until there is a heap and a GC.

| opcode            | form                                  | types |
|-------------------|---------------------------------------|-------|
| `array.new.i32`   | `%d = array.new.i32 %len`             | `%len: i32` → `ref` |
| `array.len`       | `%d = array.len %arr`                 | `ref` → `i32` |
| `array.load.i32`  | `%d = array.load.i32 %arr, %i\|imm`   | `ref, i32` → `i32` |
| `array.store.i32` | `array.store.i32 %arr, %i\|imm, %v`   | `ref, i32, i32` (no result) |

### Profile sites

Any instruction can end with `!site N`, where N is a `uint32`. The site ID
names the instruction for a future profiler, for example to record call
targets or branch taken/not-taken counts for PGO in the optimizing tier.
Today nothing uses it. It is preserved through parse and print.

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
- `fun`, `regs` and `end` are keywords only where the grammar expects them.
  A block may be labelled `end:`, but nothing else may be named `end`.

### Grammar

```
module    := NL* (function NL*)* EOF
function  := 'fun' IDENT '(' [param (',' param)*] ')' [':' type] NL
             ('regs' param (',' param)* NL)*
             block+
             'end' (NL | EOF)
param     := REG ':' type
type      := 'i32' | 'i64' | 'f64' | 'bool' | 'ref' | 'void'
block     := IDENT ':' NL (instr NL)*
instr     := [REG '='] MNEMONIC operands ['!' 'site' NUMBER]
operands  := (depends on the opcode's shape, see the opcode tables)
```

### Canonical form

`kit fmt` prints the canonical form: two-space indentation, one `regs`
line, `, ` separators, return type omitted for `void`, f64 printed in its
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

- **Constants** go straight into the 64-bit `imm` field, so no constant pool
  is needed. This covers i64 and f64 too.
- **Calls** keep their variable-length data in a per-function side table,
  `std::vector<CallInfo> Function::calls`. Each entry holds the callee name,
  the resolved callee index into `Module::functions` (filled in by the parser
  or by `Module::link()`), and the argument register list.
- **Branch targets** are block indices. Registers and block indices are
  16-bit, so a function can have at most 65535 of each.

```cpp
struct Function { std::string name; Type ret; uint16_t num_params;
                  std::vector<RegInfo> regs; std::vector<Block> blocks;
                  std::vector<CallInfo> calls; };
struct Block    { std::string label; std::vector<Instr> instrs; };
struct Module   { std::vector<Function> functions; };
```

## Verifier

`kit::verify(module)` reports every problem it finds:

- duplicate function, register or label names
- `void` registers
- empty or unterminated blocks, and terminators in the middle of a block
- register indices that are out of range, and operand or destination types
  that do not match the opcode
- immediates that are not allowed, or out of range
- branch targets that are out of range
- a `br` condition that is not `bool`
- calls that are unresolved, or whose arity, argument types or result type
  do not match the callee
- a `ret` that does not match the function's return type

## Interpreter (current tier 0)

`kit::Interpreter` is a `switch`-based loop over the in-memory IR. It keeps
an explicit frame stack:

- a single `std::vector<uint64_t>` of slots, where each activation owns a
  window `[base, base + regs.size())`
- a `std::vector<Frame>` of `{fn, resume pc, slot base, caller dst register}`

A kit call does not use host recursion. A GC can walk `frames_` and use each
function's register types to find the `ref` slots. Recursion depth is capped
(`max_frames`) and overflowing it is a "stack overflow" error. Runtime errors
include a kit-level stack trace. The interpreter assumes its input has been
verified.
