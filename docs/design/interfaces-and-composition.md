# Interfaces and composition: replacing class inheritance

**Status: design draft (2026-12), nothing implemented.** Unifies
[inline-fields.md](inline-fields.md) (`private inline val`),
[object-construction.md](object-construction.md) (constructor functions and object literals),
[object-model.md](object-model.md) (compact headers and `Equatable`/`Hashable`), and
[structs.md](../language/structs.md) (struct interfaces and `byref`).

## 1. Thesis

Remove classic class inheritance (`open class`, `abstract class`, `sealed class`, `super` chains,
and class vtables). Every `class` is concrete and `final`.

Polymorphism, shared behavior, and flat memory composition are handled by **three orthogonal tools**:

| Mechanism | Role | Semantics |
|---|---|---|
| **`interface` / `sealed interface`** | Subtyping, polymorphism, default methods, property contracts (computed or stored) | Like Rust traits + Kotlin interface properties; closed-world uniform-offset field optimization |
| **`private inline val`** ([inline-fields.md](inline-fields.md)) | Flat owned storage (dynamic arrays like `String`, fixed buffers, owned helpers) | Strictly private to the class; zero heap indirection; no leaky method promotion |
| **Compact classes + constructor functions** ([object-construction.md](object-construction.md)) | Safe construction with zero inheritance baggage | `class P(val x: Int)` sugar when simple; `constructor fun` + object literal when custom |

### Empirical fit in Kit today

Across the entire self-hosted compiler (`compiler/`) and driver (`driver/`):
- There are **zero** `open class` declarations.
- All 10 hierarchies (`Expr`, `Stmt`, `SemType`, `IrInstr`, `IrImm`, `IrType`, `IrCallTarget`,
  `LVal`, `Deferred`, `TomlValue`) are `sealed class`es used as closed sum types (6 of them have no
  fields at all; 4 share 1–3 fields like `loc: SourceLoc`).
- In `std/`, the only `open class` hierarchy is `Exception` ([std/Exception.k](../../std/Exception.k));
  `Any`, `ValueType`, `Tuple`, and `Error` are marker/root types.

---

## 2. Interfaces as traits + properties (Rust-like, with stored-field sugar)

Kit's `interface` sits close to Rust's `trait` and Kotlin's `interface`:
- Both `class`es and `struct`s can implement any number of interfaces (no single-inheritance limit).
- Interfaces can inherit from other interfaces (`interface IoException : Exception`).
- Interfaces can provide **default methods** (shared behavior without an `abstract class`).
- `sealed interface` restricts all direct implementors to the defining module, preserving exhaustive
  `when (e) { is ... }` checks (replacing `sealed class`).

### Three kinds of interface properties

Interfaces support both **pure value/computed properties** (no backing field required) and
**default-backed stored fields** (convenience for hierarchies like `Exception`):

| Declaration on `interface I` | Meaning | Satisfied by | Backing field required? |
|---|---|---|---|
| `val x: T` / `var x: T` *(no default)* | Abstract property requirement (getter / getter+setter) | Stored field **or** custom `get()` / `set(v)` | **No** (works for computed values & `struct`s) |
| `val x: T get() = expr` | Default computed property | Inherited or overridden by `get()` or stored field | **No** |
| `var x: T = expr` / `val x: T = expr` *(default value)* | Default-initialized stored field requirement | Auto-synthesized field on implementing classes (may be overridden in literal/ctor) | **Yes** |

Examples:

```kotlin
// 1. Pure value semantics — no field required!
interface Sized {
    val size: Int
    val isEmpty: Boolean get() = size == 0
}

struct Rect(val w: Int, val h: Int) : Sized {
    val size: Int get() = w * h     // computed, zero extra storage
}

// 2. Closed ADT with a shared field (`sealed interface`)
sealed interface Expr {
    val loc: SourceLoc
    fun render(): String
}

class IntLit(val loc: SourceLoc, val value: Long) : Expr {
    fun render(): String = stringOf(value)
}

// 3. Exception hierarchy with default-backed `stackTrace` and default `toString()`
interface Exception {
    val message: String
    var stackTrace: String = ""

    fun toString(): String =
        if (message.isEmpty()) typeName(this) else "${typeName(this)}: $message"
}

interface IoException : Exception {
    val path: String
}

// Compact class syntax — `stackTrace` is synthesized with default "" automatically!
class NullPointerException(val message: String) : Exception
class FileNotFoundException(val path: String, val message: String) : IoException
```

Key properties of this design:
- **Value semantics stay first-class:** an interface property without a default value never forces a
  backing field on a `class` or `struct`. A type can compute it on the fly (`get() = ...`), store a
  different internal representation, or store a plain field.
- **Exception hierarchy stays ergonomic—and gets richer:** `catch (e: Exception)` and
  `catch (e: IoException)` work via `itables_fast`, `catch (e: FileNotFoundException)` is a
  1-instruction leaf `mt_off` compare, and an exception can belong to multiple categories
  (`class TimeoutIoException(...) : IoException, RetryableException`).
- **Compact class syntax stays:** `class Point(val x: Int, val y: Int)` and
  `class NullPointerException(val message: String) : Exception` remain sugar for generating fields +
  a default `constructor fun new(...)` ([object-construction.md §1](object-construction.md#1-constructor-functions-instead-of-constructors)).
  Custom validation or multi-way construction opts into explicit `constructor fun` + object literals:
  ```kotlin
  class FileNotFoundException : IoException {
      val path: String
      val message: String
      constructor fun new(path: String): FileNotFoundException =
          FileNotFoundException { path, message = "file not found: $path" }
  }
  ```
- **No inheritance problem in object construction:** every class is closed and owns all its fields
  directly, so object literals never need `super = Base.part(...)` chaining
  ([object-construction.md §2](object-construction.md#2-resolved-no-class-inheritance)).

---

## 3. Private inline composition (`private inline val`)

Shared *private* implementation state does **not** belong on interfaces (interface properties are
public/contractual). Instead, a class embeds owned state flat using **`private inline val`**
([inline-fields.md](inline-fields.md)):

```kotlin
class String {
    private inline val data: ImmutableArray<UByte>
    val length: Int get() = data.size
    fun byteAt(index: Int): UByte = data[index]
}
```

- **Strictly `private`:** inline fields are never exposed to callers and never implicitly promote
  methods Go-style. This keeps non-escaping interior storage completely invisible outside the class
  and avoids open-recursion surprises.
- **Zero indirection:** the inline payload (dynamic array, fixed-size array, or owned helper) lives
  in the same heap allocation as the owning class.

---

## 4. Layout alignment: keeping shared interface fields at 1 instruction

A natural worry about replacing `sealed class Expr(val loc: SourceLoc)` with
`sealed interface Expr { val loc: SourceLoc }` is performance: reading `e.loc` on a `sealed class`
is a single `mov dst, [e + 8]`, whereas an interface property naively requires an `itable` getter
call.

Because Kit computes `ClassLayout` in `TypeTable` at load time
([memory.md:25](../internals/memory.md)) and JIT-compiles against the closed-world `TypeTable`, we
get the best of both worlds **without restricting multiple interfaces or computed properties**:

1. **Deterministic layout heuristic in `TypeTable`:**
   When laying out a class that implements one or more interfaces with stored fields, place the
   stored fields of its **primary (first) field-bearing interface** first at `+8..` (grouping ref
   fields first within that prefix so `GcRun`s remain contiguous, then 8/4/2/1-byte fields in
   declaration order), followed by the class's remaining fields.
2. **Closed-world uniform-offset check:**
   For every interface property `I::p`, `TypeTable` records whether *every* loaded implementor of
   `I` satisfies `I::p` with a stored field at the **exact same byte offset** `off` (and same
   storage kind).
   - **Uniform offset (the common case — `Expr.loc`, `SemType.id/kind/nullable`, `Exception.message`,
     `Exception.stackTrace`):** the JIT compiles `i.p` directly to a **1-instruction `mov dst, [obj + off]`**
     (and `i.p = v` to a direct store + write barrier if ref)—zero `itable` lookup, zero call.
   - **Non-uniform (e.g., an implementor computes `p` via `get()`, or implements two field-bearing
     interfaces so the second's fields land at different offsets):** the JIT emits the standard
     `itable` getter/setter call transparently.
3. **Sound under separate compilation (`.klib`):**
   `.kimg` IR always emits a normal interface property access (or getter/setter call); uniform-offset
   devirtualization is purely a load-time / JIT optimization in `TypeTable` and `src/jit/`.

---

## 5. Runtime and compiler simplifications

Removing class inheritance deletes a substantial slice of runtime, IR, and compiler machinery:

- **Runtime (`src/runtime/`):**
  - Remove class vtables (`MethodTable::vtable`, `vtable_bodies`, `vtable_ids_off`)—all dynamic
    dispatch goes through `itables` / `itables_fast`.
  - `MethodTable::parent_off` is only needed for `Closure -> fn<...>` and
    `Array`/`ImmutableArray -> ReadOnlyArray` (no class-hierarchy `parent_off` walks).
  - `MethodTable::is_subtype_of` and JIT `emit_subtype_check`
    ([branches.cpp:31-80](../../src/jit/cpu/x64/branches.cpp#L31-L80)) treat **every class** as a
    1-instruction leaf check (`cmp dword [obj], mt_off`); only interface checks scan `itables_fast`.
  - `src/jit/share/exceptions.cpp` reads `Exception.message` and `Exception.stackTrace` cleanly
    (aligned at fixed offsets via `TypeTable` or looked up through `Exception`'s interface fields).
- **IR & JIT (`src/ir/`, `src/jit/`):**
  - Drop `call.virt` / `call.virt.t` (keep only `call` for direct class calls and `call.iface` /
    `call.iface.t` for interface dispatch).
  - Drop `super` call lowering, class override tables in `.kimg`, and `has_subclass` tracking for
    classes.
- **Compiler (`compiler/`):**
  - Remove `open`, `abstract`, `sealed class`, and `super`.
  - `SemaInheritance.k` and `SemaOverrides.k` simplify to interface implementation, default-method
    conflict detection, and `sealed interface` exhaustiveness.
  - `Any` becomes a lean root interface (pair with [object-model.md §1](object-model.md#weak-identity-proposed-default-for-classes):
    move `equals`/`hashCode` to `Equatable`/`Hashable`).

---

## 6. Migration order and open questions

### Suggested migration order

1. **Add interface properties (abstract + default-valued + computed `get()`), interface default
   methods, and `sealed interface`** alongside existing class inheritance.
2. **Migrate `std/` and `compiler/`/`driver/`:**
   - `std/Exception.k`: `open class Exception` → `interface Exception` + concrete exception classes.
   - `compiler/` & `driver/`: convert the 10 `sealed class`es to `sealed interface`s.
   - `std/Any.k`: convert `Any` (and `Error`) to interfaces.
3. **Delete classic class inheritance** (`open`/`abstract`/`sealed class`, `super`, class vtables,
   `call.virt`) and promote a new bootstrap seed (`make kitc-next && make kitc-promote`).
4. **Add uniform-offset interface field devirtualization** in `TypeTable` + JIT.
5. **Land `private inline val`** ([inline-fields.md](inline-fields.md)) and **constructor functions
   + object literals** ([object-construction.md](object-construction.md)) on top of the simplified
   all-`final` class model.

### Open questions

1. **`override` keyword on interface implementations:**
   Require `override` when overriding a default method or implementing an interface property (explicit,
   catches typos like Kotlin), or allow omitting it on compact primary-constructor parameters
   (`class IntLit(val loc: SourceLoc, val value: Long) : Expr`)?
2. **Calling an interface's default method from an overriding class:**
   When a class overrides a default method (e.g. a custom exception augmenting `Exception.toString()`),
   allow explicit qualification like `Exception.toString(this)` (or `super<Exception>.toString()`)?
3. **Default-valued interface fields on `struct`s:**
   Should a `struct` be allowed to implement an interface that has a default-valued field (synthesizing
   the field into the `struct` layout), or should `struct`s only implement interfaces whose properties
   have no default value (pure traits)?
4. **Diamond default methods / property names:**
   If `class C : I1, I2` and both `I1` and `I2` provide a default method `foo()` (or conflicting
   property types / conflicting default values for `x`), require `C` to explicitly resolve the
   conflict (same rule as Kotlin/Java/C#).
