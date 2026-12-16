# Error model: error values and exceptions

**Status: implemented (Phases E1–E6, 2026-12-15).**
Design #6 in [roadmap.md](../roadmap.md#design-track). Unblocks freezing the
optimizing T2 ABI.

## 1. Core principle: two separate mechanisms

Kit separates **expected failures** from **unexpected failures (bugs/defects)**,
optimizing each for the regime it actually lives in:

| | **Error values** | **Exceptions** |
|---|---|---|
| **For** | Expected, recoverable failures (`NotFound`, `Timeout`, `BadJson`) | Unexpected failures, broken invariants, runtime traps (`!!`, bounds, `as`, `panic`, `try!`) |
| **In signatures?** | Yes (`E!T` or inferred `!T`) | No |
| **Allocation / trace** | Zero-alloc singletons (`error object`); no stack trace by default | Heap `Exception` object with full Kit stack trace |
| **Performance target** | Cheap error path and cheap happy path (no unwinding) | Zero happy-path cost (cold unwind tables); throwing/catching may be expensive |
| **Control flow** | Flat expression-level (`try`, `try?`, `try!`, `try ... catch { ... }`) | Block-level (`try { ... } catch (e: ...) { ... }`) |

---

## 2. Error values

### 2.1 Declarations and root `Error`

Errors are declared before use and are **always reference types**:

```kotlin
error object NotFound
error object Denied
error class Timeout(val afterMs: Int)
error class ConfigError(val path: String, val cause: Error)
```

- `error object Name` — a prebaked singleton reference (zero allocation to return or match).
- `error class Name(...)` — a `final` heap class carrying payload fields.
- **No inheritance** to or from error classes (and no interface implementation for now).
- **Root `Error` type:** a built-in closed root type satisfied by every `error object` and `error class`. Normal classes cannot inherit from `Error`. It serves as the open "any error" set (for wrapping `cause: Error`, application entrypoints like `fun main(): Error!Unit`, and `UnhandledErrorException`).
- **Errors are ordinary values (Level 1):** an individual error type, an error set (`IoError`), or `Error` can be used as a normal value type in variables, parameters, fields, and collections (`val e: IoError`, `List<IoError>`, `fun toStatus(e: IoError): Int`), and matched exhaustively with `when`.

### 2.2 Error sets (Zig-style, structural)

```kotlin
error set IoError = { NotFound, Denied }
error set ConfigErrorSet = { IoError, Timeout }

fun readFile(path: String): IoError!Bytes
fun fetch(url: String): { NotFound, Timeout }!Page
fun helper(path: String): !Bytes     // inferred error set
```

- **Structural:** an `error set` is a set of concrete declared error types; two sets with the same members are interchangeable.
- **Flattening:** a set may list other error sets (`{ IoError, Timeout }` flattens to `{ NotFound, Denied, Timeout }`).
- **Subset widening:** any error type or smaller set automatically widens to any superset (`NotFound` → `IoError` → `{ IoError, Timeout }` → `Error`).
- **Empty set collapse:** the empty error set `{}` collapses: `{}!T` is identical to `T`.
- **Inferred `!T`:** allowed anywhere initially. Mutually recursive functions with `!T` resolve their error sets via a fixed-point union in Sema. (A policy for public `.klib` APIs may be tightened later.)

### 2.3 Consumption syntax (expression-level, flat)

`E!T` is a **call/return convention** (return-only, Level 2A): calling a fallible function must consume its error result at the call site via one of four forms:

```kotlin
// 1. Propagate error to caller (E!T -> T)
val bytes = try readFile(path)

// 2. Convert error to null (E!T -> T?; flattens E!U? -> U?)
val maybe = try? readFile(path)
val fallback = try? readFile(path) ?: defaultBytes

// 3. Escalate error to an exception (E!T -> T; throws UnhandledErrorException)
val mustWork = try! readFile(path)

// 4. Exhaustive when-style match over the error set (implicit `ex` in scope)
val data = try readFile(path) catch {
    is NotFound -> defaultBytes                                // fallback value of type T
    is Timeout  -> return RetryLater(ex.afterMs)               // `ex` smart-cast to Timeout
    is IoError  -> return ConfigError(path, cause = ex)        // matches whole set (`ex: IoError`)
}
```

Rules:
- Inside `catch { ... }`, **`ex`** is implicitly bound (like `it` in lambdas) and smart-cast per branch.
- Branches use `when`-style `is` tests: `is NotFound`, `is Timeout`, `is IoError`, `is Error`, or `else`.
- Matching against an `error set` (`is IoError`) covers every member of that set for exhaustiveness checking and types `ex` as `IoError`.
- Each branch either evaluates to a fallback value of type `T` or diverges (`return`, `break`, `continue`, `throw`).
- To store fallible outcomes in a `List` or send them over a channel, `std` provides a lightweight generic `Result<T, error E>` struct and `resultOf { ... }` helper (upgradeable to first-class storable `E!T` later without changing the ABI).

### 2.4 Error-set polymorphism (generics and lambdas)

Higher-order functions propagate their lambda's error set with an error-set type parameter defaulting to `{}`:

```kotlin
fun <T, R, error E = {}> List<T>.map(f: (T) -> E!R): E!List<R> {
    val out = ArrayList<R>(this.size)
    for (x in this) {
        out.add(try f(x))
    }
    return out
}
```

- When called with a non-failing lambda (`nums.map { it * 2 }`), `E` infers to `{}`, and `{}!List<Int>` collapses to plain `List<Int>` (no `try` required).
- When called with a failing lambda (`try paths.map { try readFile(it) }`), `E` infers to `IoError`, returning `IoError!List<Bytes>`.
- Multiple error parameters compose via flattening (`{ E1, E2 }!C`).
- Works for virtual/interface methods and non-inlined closures as well as top-level functions.

---

## 3. Exceptions

Exceptions represent unexpected failures and runtime traps. They are unchecked (not part of function signatures), allocate an `Exception` object with a captured Kit stack trace on throw, and pay **zero happy-path instructions**.

```kotlin
throw IllegalStateException("unreachable state: $s")

try {
    riskyOperation()
} catch (e: IndexOutOfBoundsException) {
    recover(e)
} catch (e: Exception) {
    log(e.stackTrace)
}
```

- **As implemented (E5):** Kit has no default arguments or secondary constructors, so every class takes its `message` (`Exception(message)`, `NullPointerException(message)`, ...); the cause is a `var`, set by `causedBy`. A fault becomes an object only where something would catch it; uncaught, it is reported as before.
- **Disambiguation:** 1-token lookahead after `try`: `try {` starts an exception block; `try <expr>`, `try?`, and `try!` are error-value expressions. (Syntax can be revisited later if needed; semantics are independent.)
- **Standard hierarchy (`std/kit/core/Exception.k`):** `Exception` base class (message, optional cause, stack trace) plus built-in subclasses for runtime faults: `NullPointerException`, `IndexOutOfBoundsException`, `ClassCastException`, `ArithmeticException`, `IllegalStateException`, `PanicException`, and `UnhandledErrorException(val error: Error)` (thrown by `try!`).
- **Runtime traps:** `!!`, out-of-bounds indexing, bad `as` cast, integer division by zero, `panic(...)`, and `try!` all throw standard exceptions through the same unwinder.
- **Uncaught exceptions:** unwind to the enclosing entry / `@Test` / `Task` boundary and report the exception message and stack trace, matching current trap behavior.

---

## 4. IR and `.kimg` representation

The IR delta is intentionally minimal and keeps `Instr` at 16 bytes ([ir.h](../../src/ir/ir.h)):

### 4.1 Error values in KIR

1. **Function / vmethod / closure flag:** `fallible: bool` on `Function`, `VMethodInfo`, and function types. At runtime every error is a `ref<Error>`; exact error-set membership is enforced by Sema and recorded in declaration metadata.
2. **Error singletons:** `error object Name` lowers to an [immortal class](../internals/ir.md#immortal-classes) (`immortal 1`, [objects](objects.md)), its instance loaded with `const.obj` and zero allocation. `error class Name` lowers as a normal final class. Every `is` test is `is.type` (a pointer compare for a singleton); `is IoError` is a branch chain of them.
3. **`ret.err %e`** (`Op::RetErr`, terminator): returns non-null `%e: ref<Error>` on the error channel. Only valid in `fallible` functions.
4. **Fallible call terminators:** `call.try`, `call.virt.try`, `call.iface.try`, `closure.call.try`:
   ```
   %v = call.try readFile(%p) -> ok_bb, err(%e) -> err_bb
   ```
   `CallInfo` carries `err_reg: Reg`, `ok_block: BlockId`, `err_block: BlockId` (leaving `Instr` at 16 bytes and preserving `in.a` for the closure operand on `closure.call.try`).
   - `%v` is only defined on the `ok_bb` edge; `%e` is only defined on the `err_bb` edge. This keeps verifier liveness and GC root scanning sound when `T` is a non-null ref or struct.

### 4.2 Exceptions in KIR

1. **`throw %ex`** (`Op::Throw`, terminator): `%ex: ref<Exception>` (non-null).
2. **Cold exception table on `Function`:**
   ```
   struct ExceptionHandler {
       BlockId start_block;   // inclusive
       BlockId end_block;     // exclusive (or inclusive block range)
       uint32_t catch_class;  // Module::classes index (Exception or subclass)
       BlockId handler_block;
       Reg ex_reg;            // ref<CatchClass> slot populated on catch
   };
   ```
   Ordered innermost-first (JVM/CLR model). Adds **zero instructions** to normal basic blocks.

---

## 5. JIT ABI and unwinding (x86-64)

### 5.1 Error-value ABI (`rax` + `rdx`)

Kit's internal calling convention ([jit.md](../internals/jit.md#code-generation)) returns the normal result in `rax` (or a caller-owned result buffer for large structs) and treats `rdx` as a free scratch register at call boundaries.

- **Normal `ret` in a fallible function:** clears `rdx` (`xor edx, edx` — 2 bytes, zero-cycle idiom on x86-64) and returns `rax`.
- **`ret.err %e`:** loads `%e` into `rdx` (non-null `Object*`) and returns.
- **Fallible call (`call*.try`):** immediately after `call_body_in_rax()` (and **before** `take_result(in)`, which may clobber `rdx` when copying structs):
  ```asm
  test rdx, rdx
  jnz  err_bb          ; predicted not-taken
  ; take_result(in) -> %v, fall through / jmp to ok_bb
  ```
  The entry of `err_bb` immediately spills `rdx` to `err_reg`'s frame slot (`mov [rbx + e_slot*8], rdx`) before any safepoint or allocation can occur, so the error reference is immediately GC-visible.
- **Error-polymorphic generic sharing:** `List<T>.map` compiles **one shared body** for all error sets `E`. Non-fallible functions called via a fallible `(T) -> E!R` closure clear `edx` (either directly on return or via a 1-instruction adapter thunk), so passing a non-failing lambda `{ it * 2 }` into a shared fallible `map` works with zero specialization overhead.
- **T2 inlining (`src/jit/inliner.cpp`):** inlining a fallible callee rewrites `ret %val` → `mov %v, %val; jmp ok_bb` and `ret.err %e` → `mov %err_reg, %e; jmp err_bb`, eliminating the `rdx` check completely.
- **T1/T2 profiling:** `err_bb` is a normal CFG edge, so T1 branch profiling and T2 cold-path layout work automatically.

### 5.2 Zero-cost exception unwinding

Builds directly on the existing `h_raise` / `EntryRecord` machinery ([jit.md](../internals/jit.md#errors-and-unwinding-chosen-for-j1)):

- `BodyCompiler` records a cold table of `[native_start_pc, native_end_pc) -> (catch_mt, handler_pc, ex_slot)` for functions with `ExceptionHandler` entries.
- On `throw` (or runtime fault), `h_throw`:
  1. Captures the Kit stack trace from `Task::Frame` chain (shared across T0, T1, and T2).
  2. Walks `Task::Frame`s upward to the innermost `EntryRecord` (stopping at C++/native boundaries so no C++ frames are jumped over, propagating across native frames via the existing `pending` slot).
  3. For each frame, looks up `Frame::pc` (or native return PC) in the compiled body's cold handler table and checks `is_instance(ex, catch_mt)`.
  4. On match: resets `Task::frame_top`, restores `rbx`/`r15` and native `rsp` for that activation, stores `ex` into `ex_slot`, and jumps to `handler_pc`.
  5. If no handler matches: unwinds to the entry trampoline as an uncaught exception.
- **T2 / SSA constraint:** in functions *with* exception handlers, any register read in a `handler_block` must be flushed to its frame slot before any potentially throwing instruction inside the corresponding `try` range. Functions *without* exception handlers pay zero optimization penalty.

---

## 6. Deferred (explicitly out of scope for v1)

- **`finally` and `defer` / `errdefer`:** skipped for now (`finally` interacts intricately with `return`/`break`/`continue` and nested throws).
- **Debug error return traces:** optional Zig-style PC ring buffer on `Task`, written only on `err_bb` (zero happy-path cost), to be added once core error values work.
- **First-class storable `E!T` (Level 2B):** `std` `Result<T, error E>` covers storing outcomes in lists/channels for now; first-class `E!T` remains backwards-compatible with the `(rax, rdx)` ABI later.
- **Public `.klib` API policy on `!T`:** inferred `!T` is allowed everywhere initially.
- **Exception-block keyword:** `try { ... } catch (...) { ... }` is chosen for now; changing the keyword later is a parser-only tweak.

---

## 7. Implementation phases

Each phase keeps `tools/check.sh` (both `build` and `build-asan`) and `self_host_bootstrap` green. New syntax is not used inside `compiler/` itself until after a bootstrap seed is promoted.

1. **E1 — Error-value IR, `.kimg`, verifier & JIT ABI**
   - Add `fallible` flag, `Op::RetErr`, `Op::CallTry`/`CallVirtTry`/`CallIfaceTry`/`ClosureCallTry`, and `CallInfo` error-edge fields in `src/ir/`, `compiler/ir/IrModule.k`, `compiler/image/`, `src/image/image.cpp`, `compiler/verify/`, and `tools/gen_op_table.py`.
   - Implement `rdx` return/check codegen in `src/jit/cpu/x64/calls.cpp` & `branches.cpp`, plus support in `src/jit/share/analysis.cpp`, `src/jit/ssa.cpp`, and `src/jit/inliner.cpp`.
   - Add KIR roundtrip, verifier, JIT, inliner, tier-up/deopt, and `KIT_GC_STRESS=1` tests.
2. **E2 — Error declarations, error sets & consumption in `kitc`**
   - Lexer/AST/Parser (`compiler/syntax/`): `error object`, `error class`, `error set`, `E!T`, `!T`, `try`, `try?`, `try!`, `try ... catch { ... }`.
   - Sema (`compiler/sema/`): built-in `Error` root type, structural error sets, flattening, subset widening, Level-1 error values (`val e: IoError`, `when (e)`), `!T` inference (including fixed-point for recursion), exhaustiveness and `ex` smart casts in `catch { ... }`.
   - Lowering (`compiler/lowering/`): prebaked `error object` singletons, `error class`, `call*.try`, `ret.err`, `is` checks on error sets.
   - End-to-end compiler and runtime integration tests (initially `try!` lowers to `trap` until E5).
3. **E3 — Error-set polymorphism & `std/kit/collection/Result.k`**
   - Generic `error E = {}` parameters on functions, methods, and function types; `{}!T == T` collapse; non-fallible closure ABI compatibility with `(T) -> E!R`.
   - Update `std/kit/collection/List.k` (`map`, `filter`, `forEach`, `fold`, etc.) and add `std/kit/collection/Result.k` (`Result<T, error E>`, `resultOf`).
4. **E4 — Exceptions IR, `.kimg`, verifier & zero-cost unwinder**
   - Add `Op::Throw` and `Function::handlers` in IR, `.kimg` reader/writer/printer, and verifier.
   - Emit cold handler PC ranges in `BodyCompiler`, teach `analysis.cpp` / `ssa.cpp` / `inliner.cpp` about handler edges, and evolve `h_raise` into `h_throw` unwinding across T0/T1/T2 frames with stack trace capture.
   - Add KIR, JIT, tier-up, inlining, deopt, native-boundary, and GC-stress unwinding tests.
5. **E5 — Exceptions in `kitc` & `std/kit/core/Exception.k`**
   - Add `Exception` hierarchy to `std/kit/core/Exception.k`.
   - Lexer/AST/Parser/Sema/Lowering for `throw` and `try { ... } catch (e: SomeException) { ... }`.
   - Wire `try!` and runtime traps (`!!`, bounds, `as`, div-by-zero, `panic`) to throw standard exceptions.
6. **E6 — Documentation & optional bootstrap promotion**
   - Update `docs/language/language.md`, `docs/internals/ir.md`, `docs/internals/jit.md`, and `docs/changes.md`.
   - Optionally promote a new bootstrap seed (`make kitc-next && make kitc-promote`) once stable so `compiler/` can adopt error values.
