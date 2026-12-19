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
- **Standard hierarchy (`std/kit/core/Exception.kit`):** `Exception` base class (message, optional cause, stack trace) plus built-in subclasses for runtime faults: `NullPointerException`, `IndexOutOfBoundsException`, `ClassCastException`, `ArithmeticException`, `IllegalStateException`, `PanicException`, and `UnhandledErrorException(val error: Error)` (thrown by `try!`).
- **Runtime traps:** `!!`, out-of-bounds indexing, bad `as` cast, integer division by zero, `panic(...)`, and `try!` all throw standard exceptions through the same unwinder.
- **Uncaught exceptions:** unwind to the enclosing entry / `@Test` / `Task` boundary and report the exception message and stack trace, matching current trap behavior.

---

## 4. IR and `.kimg` representation

The specification is in [ir.md](../internals/ir.md#error-values) (error values) and
[ir.md](../internals/ir.md#exceptions) (exceptions). In short:

- A `fallible` flag on functions, virtual methods and function types. At run time an error is a
  non-null `ref`; exact error-set membership is enforced by Sema and recorded in declaration metadata.
- `error object` lowers to an [immortal class](../internals/ir.md#immortal-classes), so returning or
  matching one allocates nothing and `is` is a pointer compare. `error class` is an ordinary final class.
- `ret.err %e` returns on the error channel. Fallible calls are terminators with an ok and an error
  successor: `call.try`, `call.iface.try` and `closure.call.try`. `%v` is defined only on the ok edge and
  `%e` only on the error edge, which keeps GC roots and verifier liveness sound.
- `throw %ex` and a per-function handler table, innermost first. Handlers add no instructions to normal blocks.

`Instr` stays 16 bytes; the extra per-call data lives in `CallInfo` side tables.

---

## 5. JIT ABI and unwinding

Error values return on the `rdx` channel beside the normal `rax` result. A fallible call costs one test
after the call, and inlining a fallible callee removes that test. Exceptions use cold, table-driven
unwinding and cost nothing on the happy path. The x86-64 sequences and the unwinder are in
[jit.md](../internals/jit.md#error-values) and [jit.md](../internals/jit.md#errors-and-unwinding).

---

## 6. Deferred (explicitly out of scope for v1)

- **`finally` and `defer` / `errdefer`:** skipped for now (`finally` interacts intricately with `return`/`break`/`continue` and nested throws).
- **Debug error return traces:** optional Zig-style PC ring buffer on `Task`, written only on `err_bb` (zero happy-path cost), to be added once core error values work.
- **First-class storable `E!T` (Level 2B):** `std` `Result<T, error E>` covers storing outcomes in lists/channels for now; first-class `E!T` remains backwards-compatible with the `(rax, rdx)` ABI later.
- **Public `.klib` API policy on `!T`:** inferred `!T` is allowed everywhere initially.
- **Exception-block keyword:** `try { ... } catch (...) { ... }` is chosen for now; changing the keyword later is a parser-only tweak.

---

## 7. Implementation status

Shipped in E1–E6 (2026-12-15): the error-value and exception IR, the `.kimg` encoding, the verifier and
JIT ABI, error declarations and error sets in kitc, error-set polymorphism with `Result<T, error E>`,
the exception IR with the zero-cost unwinder, and exceptions in kitc with the std hierarchy. The details
live in [ir.md](../internals/ir.md) and [jit.md](../internals/jit.md). The phase checklist is no longer kept here.
