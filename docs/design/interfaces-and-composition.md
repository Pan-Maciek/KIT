# Interfaces and composition: replacing class inheritance

**Status: design draft (2026-12), nothing implemented.** Unifies
[inline-fields.md](inline-fields.md) (`private inline val`),
[object-construction.md](object-construction.md) (constructor functions and object literals),
[object-model.md](object-model.md) (compact headers and `Equatable`/`Hashable`), and
[structs.md](../language/structs.md) (struct interfaces and `byref`).

## 1. Thesis

Remove classic class inheritance (`open class`, `abstract class`, `sealed class`, `super` chains,
and class vtables). Every `class` is concrete and `final`.

Polymorphism, shared state/behavior, and flat memory composition are handled by **four orthogonal
tools**:

| Mechanism | Role | Semantics |
|---|---|---|
| **`interface` / `sealed interface`** | Subtyping, polymorphism, default/`final` methods, `protected` hooks, public/private/protected properties | Scala/Rust-style traits with uniform-offset field alignment and O(1) selector-colored dispatch |
| **`by` delegation** (interfaces & properties) | Explicit forwarding (`: HttpClient by inner`, `: Reader by r, Writer by w`) and property delegates (`val x by Lazy { ... }`) | Pure compiler desugaring; `struct` property delegates are zero-allocation flat inline |
| **`private inline val`** ([inline-fields.md](inline-fields.md)) | Flat owned array storage (dynamic tails like `String`/`Matrix`, fixed buffers) | Strictly private to the class; zero heap indirection; no leaky method promotion |
| **Constructor functions + object literals** ([object-construction.md](object-construction.md)) | Primary construction style, with compact `class P(val x: Int)` sugar when simple | Zero inheritance baggage, zero `super(...)` / base-part chains |

### Empirical fit in Kit today

Across the entire self-hosted compiler (`compiler/`) and driver (`driver/`):
- There are **zero** `open class` declarations.
- All 10 hierarchies (`Expr`, `Stmt`, `SemType`, `IrInstr`, `IrImm`, `IrType`, `IrCallTarget`,
  `LVal`, `Deferred`, `TomlValue`) are `sealed class`es used as closed sum types (6 of them have no
  fields at all; 4 share 1–3 fields like `loc: SourceLoc`).
- In `std/`, the only `open class` hierarchy is `Exception` ([std/Exception.k](../../std/Exception.k));
  `Any`, `ValueType`, `Tuple`, and `Error` are marker/root types.

---

## 2. Stateful interfaces (traits with properties, visibility, and defaults)

Kit's `interface` combines the ergonomics of Scala traits, Rust traits, and Kotlin interfaces:
- Both `class`es and `struct`s can implement any number of interfaces (no single-inheritance limit).
- Interfaces can inherit from other interfaces (`interface IoException : Exception`).
- `sealed interface` restricts all direct implementors to the defining module, preserving exhaustive
  `when (e) { is ... }` checks (replacing `sealed class`).

### Interface properties

| Declaration on `interface I` | Meaning | Satisfied by | Backing field required? |
|---|---|---|---|
| `val x: T` / `var x: T` *(no default)* | Abstract property requirement (getter / getter+setter) | Stored field **or** computed `get()` / `set(v)` | **No** (preserves value semantics & works on `struct`s) |
| `val x: T get() = expr` | Default computed property | Inherited or overridden by `get()` or stored field | **No** |
| `var x: T = expr` / `val x: T = expr` *(public, default value)* | Default-initialized stored field | Auto-synthesized on implementing classes (may be overridden in literal/ctor) | **Yes** |
| `lateinit var x: T` | Uninitialized stored field (e.g. `Expr.type`) | Auto-synthesized on implementing classes (set after construction) | **Yes** |
| `private` / `protected` `var x: T = expr` | Encapsulated stateful trait field (e.g. `closed`, `dirty`) | Auto-synthesized (scoped to `I`, e.g. `I$x` — zero collisions across interfaces) | **Yes** |

### Interface methods & invariants

- **Default methods (`fun foo() { ... }`):** overridable shared behavior; open recursion works
  naturally through `this`'s `itable`.
- **Non-overridable helpers (`final fun isNumeric(): Boolean = ...`):** compiled as direct
  non-virtual calls (closed-world CHA can also devirtualize un-overridden default methods like
  `SemType`'s helpers).
- **`protected` hooks (`protected fun load(key: K): V`, `protected fun onClose()`):**
  implementable by implementing classes and callable inside the interface's own methods, but
  **not callable by external callers**—enabling the Template Method pattern without leaking internal
  hooks.
- **Optional `init { ... }` validation:** an interface may declare an `init { require(...) }` block
  that runs automatically right after any implementing class constructs its fields (before returning
  `this`).

### Examples

```kotlin
// 1. Pure value semantics — no field required!
interface Sized {
    val size: Int
    val isEmpty: Boolean get() = size == 0
}

struct Rect(val w: Int, val h: Int) : Sized {
    val size: Int get() = w * h     // computed, zero extra storage
}

// 2. Stateful interface with private field + protected hook (Template Method, no open class!)
interface Closeable {
    private var closed: Boolean = false    // scoped to Closeable; invisible outside

    fun isClosed(): Boolean = closed
    fun close() {
        if (closed) return
        closed = true
        onClose()
    }
    protected fun onClose()
    protected fun checkOpen() {
        if (closed) throw IllegalStateException("already closed")
    }
}

class Socket(val fd: Int) : Closeable {
    fun read(): UByte { checkOpen(); ... }
    protected fun onClose() { rtClose(fd) }
}

// 3. Closed ADT with shared fields + lateinit (`sealed interface`, like compiler/syntax/Ast.k)
sealed interface Expr {
    val loc: SourceLoc
    lateinit var type: SemType
    var mutates: Boolean = false
    fun render(): String
}

class IntLit(val loc: SourceLoc, val value: Long) : Expr {
    fun render(): String = stringOf(value)
}

// 4. Exception hierarchy (compact classes + constructor-function classes both work!)
interface Exception {
    val message: String
    var stackTrace: String = ""

    fun toString(): String =
        if (message.isEmpty()) typeName(this) else "${typeName(this)}: $message"
}

interface IoException : Exception {
    val path: String
}

class NullPointerException(val message: String) : Exception

class FileNotFoundException : IoException {
    val path: String
    val message: String
    constructor fun new(path: String): FileNotFoundException =
        FileNotFoundException { path, message = "file not found: $path" }
}
```

Constructor functions + object literals ([object-construction.md](object-construction.md)) are Kit's
primary construction style, while compact primary-constructor syntax (`class Point(val x: Int, val y: Int)`,
`class NullPointerException(val message: String) : Exception`) stays as sugar when no custom
constructor logic is needed. Every class is closed and owns all its fields directly, eliminating
inheritance "base parts" completely.

---

## 3. Delegation (`by`) for interfaces and properties

### A. Interface delegation on classes (`: I by field`)

A class can delegate one or more interfaces to its own `val` fields (declared either in the primary
constructor or in the class body):

```kotlin
// Single interface decorator (compact syntax)
class LoggingHttpClient(private val inner: HttpClient) : HttpClient by inner {
    fun send(req: Request): Response {
        log("sending ${req.url}")
        return inner.send(req)
    }
    // Un-overridden methods/properties of HttpClient forward to `inner`.
}

// Multiple interfaces + constructor function (resolves `r` and `w` against class fields)
class BufferedSocket : Reader by r, Writer by w {
    private val r: Reader
    private val w: Writer

    constructor fun new(r: Reader, w: Writer) = BufferedSocket { r, w }
}
```

Rules:
- **Explicit & scoped:** only members of the named interface(s) are forwarded—unrelated methods on
  the delegate's concrete type are never leaked.
- **Multiple interfaces:** a class may delegate different interfaces to different fields
  (`: Reader by r, Writer by w`), or several interfaces to one field (`: Reader by s, Writer by s`).
  If two delegated interfaces collide on a member (e.g., both extend `Closeable.close()`), the class
  must override it explicitly to disambiguate.
- **Pure compiler desugaring:** for every un-overridden member of `I`, the compiler emits a
  forwarding stub calling `this.<field>.<member>(...)`. Works for both heap-ref fields and `struct`
  fields with zero new runtime machinery.

### B. Property delegation (`val x by Delegate(...)`)

Property delegation desugars to a compiler-synthesized `private val $<prop>_delegate` field and
getter/setter calls:

```kotlin
struct Lazy<T>(
    private var init: (() -> T)?,
    private var value: T? = null,
    private var computed: Boolean = false
) {
    fun getValue(): T {
        if (!computed) {
            value = init!!()
            init = null
            computed = true
        }
        return value!!
    }
}

class Config {
    val host: String by Lazy { parseHost() }
    val port: Int by Lazy { parsePort() }
}
```

Why this is uniquely strong in Kit:
- **Zero-allocation `struct` delegates:** when the delegate is a `struct` (like `Lazy<T>`,
  `Clamped<Int>`, `Observable<T>`), `$host_delegate` and `$port_delegate` are stored **flat inline**
  inside `Config` using Kit's existing `struct` + `byref` machinery—1 allocation total, zero extra
  headers, zero pointer chasing, and because the synthesized field is `private`, it can never be
  accidentally copied.
- **Heap `class` delegates when identity is needed:** when a delegate needs heap identity (e.g. a
  reactive UI `Signal<T>` registered in a dependency graph so observers hold a ref to it), the
  delegate is simply a `class`—the delegate's own type (`struct` vs `class`) selects inline vs heap
  storage cleanly with no special cases.

---

## 4. Private inline array storage (`private inline val`)

For variable-length flat storage (where fixed-size `struct`s cannot apply), a class embeds owned
array storage via **`private inline val`** ([inline-fields.md](inline-fields.md)):

```kotlin
class String {
    private inline val data: ImmutableArray<UByte>
    val length: Int get() = data.size
    fun byteAt(index: Int): UByte = data[index]
}
```

- **Strictly `private`:** never leaks interior storage or promotes methods.
- **Zero indirection & zero GC scanning** for primitive inline payloads like `String`, `Matrix`,
  `BitSet`, and fixed buffers.

---

## 5. Performance: uniform-offset fields and O(1) interface dispatch

Replacing class inheritance with interfaces preserves (and simplifies) runtime performance via two
closed-world `TypeTable` / JIT techniques:

### A. Uniform-offset interface field alignment (1-instruction reads)

1. **Layout heuristic in `TypeTable`:** when laying out a class that implements field-bearing
   interfaces, place the stored fields of its **first field-bearing interface** first at `+8..`
   (grouping ref fields first within that prefix so `GcRun`s stay contiguous, then 8/4/2/1-byte
   fields in declaration order), followed by the remaining fields.
2. **Closed-world uniform-offset check:** for each interface property `I::p` (public, `protected`,
   or `private`), `TypeTable` checks whether *every* loaded implementor of `I` backs `I::p` with a
   stored field at the **exact same byte offset** `off` (and storage kind).
   - **Uniform offset (common case — `Expr.loc`, `Expr.type`, `SemType.kind`, `Exception.message`,
     `Closeable$closed`):** the JIT compiles `i.p` directly to **`mov dst, [obj + off]`** (zero
     `itable` lookup, zero call).
   - **Non-uniform (an implementor uses computed `get()`, or implements two field-bearing interfaces
     whose second prefix shifts):** the JIT falls back transparently to the `itable` getter/setter.
3. **Separate compilation (`.klib`):** `.kimg` IR emits a normal interface property access;
   devirtualization happens at load/JIT time against the closed-world `TypeTable`.

### B. O(1) interface dispatch (selector coloring + inline caches)

Today `call.iface` linearly scans `itables_fast` ([object.h:75-79](../../src/runtime/object.h#L75-L79)).
With class vtables removed, `MethodTable` needs only **one** dispatch table:
- **Closed-world selector coloring** ([memory.md:320](../internals/memory.md)): at load time,
  `TypeTable` assigns each interface method a global slot index such that no single class implements
  two methods with the same slot. Every `call.iface` becomes **1 indexed load** (`mt->dispatch[slot]`),
  matching C++/Java vtable dispatch in O(1) time.
- **T2 inline caches:** hot monomorphic/bimorphic interface sites can additionally cache
  `(last_mt_off, target)` for 1 compare + direct jump.

---

## 6. Runtime and compiler simplifications

- **Runtime (`src/runtime/`):**
  - Remove class vtables (`MethodTable::vtable`, `vtable_bodies`, `vtable_ids_off`)—all dynamic
    dispatch uses the single interface dispatch mechanism.
  - `MethodTable::parent_off` stays only for `Closure -> fn<...>` and
    `Array`/`ImmutableArray -> ReadOnlyArray` (no class-hierarchy `parent_off` walks).
  - Every concrete `class` is a 1-instruction leaf check (`cmp dword [obj], mt_off`) in
    `emit_subtype_check` ([branches.cpp:31-80](../../src/jit/cpu/x64/branches.cpp#L31-L80)).
  - `src/jit/share/exceptions.cpp` reads `Exception.message` and `Exception.stackTrace` cleanly via
    aligned interface fields.
- **IR & JIT (`src/ir/`, `src/jit/`):**
  - Drop `call.virt` / `call.virt.t` (keep direct `call` and `call.iface` / `call.iface.t`).
  - Drop `super` call lowering, class override tables in `.kimg`, and `has_subclass` for classes.
- **Compiler (`compiler/`):**
  - Remove `open`, `abstract`, `sealed class`, and `super`.
  - `SemaInheritance.k` and `SemaOverrides.k` simplify to interface implementation, `protected`
    visibility, default-method conflict detection, `by` delegation, and `sealed interface`
    exhaustiveness.
  - `Any` becomes a lean root interface (paired with [object-model.md §1](object-model.md#weak-identity-proposed-default-for-classes):
    move `equals`/`hashCode` to `Equatable`/`Hashable`).

---

## 7. Migration order and open questions

### Suggested migration order

1. **Extend interfaces:** abstract/computed/default-valued/`lateinit` properties, `private`/`protected`
   defaulted fields, default/`final`/`protected` methods, `sealed interface`, and `by` delegation
   (interfaces + properties), alongside existing class inheritance.
2. **Migrate `std/`, `compiler/`, and `driver/`:**
   - `std/Exception.k` → `interface Exception` + concrete exception classes.
   - `compiler/` & `driver/` → convert the 10 `sealed class`es to `sealed interface`s.
   - `std/Any.k` & `std/Error.k` → interfaces.
3. **Delete classic class inheritance** (`open`/`abstract`/`sealed class`, `super`, class vtables,
   `call.virt`) and promote a new bootstrap seed (`make kitc-next && make kitc-promote`).
4. **Optimize interface dispatch & fields:** uniform-offset field devirtualization and O(1) selector
   coloring in `TypeTable` + JIT.
5. **Land `private inline val` arrays** ([inline-fields.md](inline-fields.md), migrating `String`)
   and **constructor functions + object literals** ([object-construction.md](object-construction.md))
   on top of the simplified all-`final` class model. *(Phase 1 of `inline-fields.md` can also land
   independently before Step 1 if desired.)*

### Open questions

1. **`override` keyword on interface implementations:**
   Require `override` when overriding a default method or implementing an interface property
   (explicit, catches typos), or allow omitting it on compact primary-constructor parameters
   (`class IntLit(val loc: SourceLoc, val value: Long) : Expr`)?
2. **Calling an overridden interface default method:**
   When a class overrides a default method (e.g. a custom exception augmenting `Exception.toString()`),
   use `Exception.toString(this)` or `super<Exception>.toString()`?
3. **Stateful interfaces on `struct`s:**
   Should a `struct` be allowed to implement an interface with defaulted/private stored fields
   (synthesizing them into the `struct` layout), or only pure-trait interfaces (abstract/computed
   properties + default methods)?
4. **Diamond conflicts:**
   When `class C : I1, I2` and both `I1` and `I2` define a default method `foo()` (or conflicting
   property types/defaults for a public property `x`), require `C` to resolve the conflict explicitly
   (same rule as Kotlin/Java/C#). (`private` fields on `I1` and `I2` are scoped to their declaring
   interface and never collide.)
