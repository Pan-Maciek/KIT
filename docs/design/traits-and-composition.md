# Traits and composition: replacing class inheritance

**Status: design draft (2026-12). Stage 2A (traits beside classes: syntax, checking, lowering), stage 2B (`by`
delegation of traits and properties), stage 2C (selector-colored interface dispatch, uniform-offset trait fields,
`Any` as a trait in the runtime), stage 2D (std/compiler/driver migrated to traits) and stage 2E-1 (frontend and
lowering reject/replace classic inheritance with traits) and stage 2E-2 (class vtables, `call.virt`/`call.virt.try`
and class `parent` removed from the C++ runtime, IR, linker, JIT, VM and Kit verifier) are implemented; see
[change recipes](../changes.md#traits).** Unifies
[inline-fields.md](inline-fields.md) (`private inline val`),
[object-construction.md](object-construction.md) (constructor functions and object literals),
[object-model.md](object-model.md) (compact headers and `Equatable`/`Hashable`), and
[structs.md](../language/structs.md) (struct traits and `byref`).

## 1. Thesis

Remove classic class inheritance (`open class`, `abstract class`, `sealed class`, `super` chains,
and class vtables) and rename `interface` to **`trait`** (and `sealed trait`). Every `class` is
concrete and `final`.

Using the keyword **`trait`** (as in Rust and Scala) sets the right mental model immediately: Kit
traits are richer than Java/C# stateless interfaces—they support properties, encapsulated state,
trait parameters, `protected` hooks, `final` helpers, and `sealed trait` closed ADTs—while keeping
only **one** abstraction keyword in the language (no split between `interface` and `trait`).

Polymorphism, shared state/behavior, and flat memory composition are handled by **four orthogonal
tools**:

| Mechanism | Role | Semantics |
|---|---|---|
| **`trait` / `sealed trait`** | Subtyping, polymorphism, properties (computed or stored), `private`/`protected` state, trait parameters, `protected` hooks, default & `final` methods | Scala/Rust-style traits with uniform-offset field alignment and O(1) selector-colored dispatch |
| **`by` delegation** (traits & properties) | Explicit forwarding (`: HttpClient by inner`, `: Reader by r, Writer by w`) and property delegates (`val x by Lazy { ... }`) | Pure compiler desugaring; `final fun` helpers dispatch on the wrapper; `struct` property delegates are zero-allocation flat inline |
| **`private inline val`** ([inline-fields.md](inline-fields.md)) | Flat owned array storage (dynamic tails like `String`/`Matrix`, fixed buffers) | Strictly private to the class; zero heap indirection; no leaky method promotion |
| **Constructor functions + object literals** ([object-construction.md](object-construction.md)) | Primary construction style, with compact `class P(val x: Int)` sugar when simple | Zero inheritance baggage, zero `super(...)` / base-part chains |

### Empirical fit in Kit today

Across the entire self-hosted compiler (`compiler/`) and driver (`driver/`):
- There are **zero** `open class` declarations.
- All 10 hierarchies (`Expr`, `Stmt`, `SemType`, `IrInstr`, `IrImm`, `IrType`, `IrCallTarget`,
  `LVal`, `Deferred`, `TomlValue`) are `sealed class`es used as closed sum types (6 of them have no
  fields at all; 4 share 1–3 fields like `loc: SourceLoc`).
- In `std/`, the only `open class` hierarchy is `Exception` ([std/kit/core/Exception.kit](../../std/kit/core/Exception.kit));
  `Any`, `ValueType`, `Tuple`, and `Error` are marker/root types.

---

## 2. Stateful traits (properties, visibility, parameters, and methods)

- Both `class`es and `struct`s can implement any number of traits (no single-inheritance limit).
- Traits can extend other traits (`trait IoException : Exception`).
- `sealed trait` restricts all direct implementors to the defining module, preserving exhaustive
  `when (e) { is ... }` checks (replacing `sealed class`).

### Trait properties

| Declaration on `trait T` | Meaning | Satisfied by | Backing field required? |
|---|---|---|---|
| `val x: U` / `var x: U` *(no default)* | Abstract property requirement (getter / getter+setter) | Stored field **or** computed `get()` / `set(v)` | **No** (preserves value semantics & works on `struct`s) |
| `val x: U get() = expr` | Default computed property | Inherited or overridden by `get()` or stored field | **No** |
| `var x: U = expr` / `val x: U = expr` *(public, default value)* | Default-initialized stored field | Auto-synthesized on implementing classes (may be overridden in literal/ctor) | **Yes** |
| `lateinit var x: U` | Uninitialized stored field (e.g. `Expr.type`) | Auto-synthesized on implementing classes (set after construction) | **Yes** |
| `private` / `protected` `val`/`var x: U = expr` | Encapsulated stateful trait field (e.g. `closed`, `dirty`, `fd`) | Auto-synthesized (scoped to `T`, e.g. `T$x` — zero collisions across traits) | **Yes** |

### Trait parameters (Scala 3 model)

When a stateful trait needs parameters to initialize its private fields (e.g. opening a handle), it
may declare trait parameters:

```kotlin
trait Resource(path: String) {
    private val fd: Int = openFile(path)     // pure init from parameters only (no `this`)
    fun read(): UByte = rtRead(fd)
    fun close() { rtClose(fd) }
}

// Compact class syntax
class ConfigFile(val path: String) : Resource(path)

// Constructor-function + object-literal syntax
class ConfigFile : Resource {
    val name: String
    constructor fun new(name: String, path: String): ConfigFile =
        ConfigFile { Resource(path), name }
}
```

Rules:
- **No half-built `this`:** field initializers see the trait's parameters and its earlier fields (as
  values), never `this` or a member (not even an abstract one).
- **Parameterized traits are initialized only through their parameters:** their fields cannot be set
  in an object literal; each parameterized trait of a class is given exactly once.
- **No diamond ambiguity:** sub-traits (`trait ManagedResource : Resource`) do *not* pass arguments
  to `Resource`; only the concrete `final` class supplies `Resource(path)`, so initialization runs
  **exactly once**.
- **Delegators skip it:** a class delegating `: Resource by inner` does not supply `Resource(path)`
  or allocate `fd` (see §3A).

### Trait methods & invariants

- **Default methods (`fun foo() { ... }`):** overridable shared behavior; open recursion dispatches
  through `this`'s trait table.
- **Non-overridable helpers (`final fun get(url: String) = send(...)`):** compiled as direct
  non-virtual calls. Because implementors cannot override a `final fun`, it **always runs with
  `this` = the concrete receiver** (including `by` wrappers!) and dynamically dispatches any
  overridable calls inside it. Closed-world CHA can also devirtualize un-overridden default methods
  (like `SemType`'s helpers).
- **`protected` hooks (`protected fun load(key: K): V`, `protected fun onClose()`):**
  implementable by implementing classes and callable inside the trait's own methods, but **not
  callable by external callers**—enabling the Template Method pattern without leaking internal hooks.
- **Validation is in the initializers:** a trait has no `init { ... }` block (no code runs on a
  partly built object). A field initializer may validate its parameters by calling a top-level
  function that uses `require` (`val label: String = checkedLabel(rawName)`); the parameters and the
  initializers are a pure function from the arguments to the trait's fields, evaluated before the
  implementing class is allocated.

### Examples

```kotlin
// 1. Pure value semantics — no field required!
trait Sized {
    val size: Int
    val isEmpty: Boolean get() = size == 0
}

struct Rect(val w: Int, val h: Int) : Sized {
    val size: Int get() = w * h     // computed, zero extra storage
}

// 2. Stateful trait with private field + protected hook (Template Method, no open class!)
trait Closeable {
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

// 3. Closed ADT with shared fields + lateinit (`sealed trait`, like compiler/syntax/Ast.kit)
sealed trait Expr {
    val loc: SourceLoc
    lateinit var type: SemType
    var mutates: Boolean = false
    fun render(): String
}

class IntLit(val loc: SourceLoc, val value: Long) : Expr {
    fun render(): String = stringOf(value)
}

// 4. Exception hierarchy (compact classes + constructor-function classes both work!)
trait Exception {
    val message: String
    var stackTrace: String = ""

    fun toString(): String =
        if (message.isEmpty()) typeName(this) else "${typeName(this)}: $message"
}

trait IoException : Exception {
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

## 3. Delegation (`by`) for traits and properties

### A. Trait delegation on classes (`: T by field`)

A class can delegate one or more traits to its own `val` fields (declared either in the primary
constructor or in the class body):

```kotlin
trait HttpClient {
    fun send(req: Request): Response
    fun close()
    final fun get(url: String): Response = send(Request("GET", url))
}

// Single trait decorator (compact syntax)
class LoggingHttpClient(private val inner: HttpClient) : HttpClient by inner {
    override fun send(req: Request): Response {
        log("sending ${req.url}")
        return inner.send(req)
    }
    // `close()` forwards to `inner.close()`.
    // `get(url)` is a `final fun` on HttpClient, so `loggingClient.get(url)` runs with
    // `this = loggingClient` and dispatches `this.send(...)` to LoggingHttpClient.send!
}

// Multiple traits + constructor function (resolves `r` and `w` against class fields)
class BufferedSocket : Reader by r, Writer by w {
    private val r: Reader
    private val w: Writer

    constructor fun new(r: Reader, w: Writer) = BufferedSocket { r, w }
}
```

Rules:
- **Explicit & scoped:** only public members of the named trait(s) are forwarded—unrelated methods
  on the delegate's concrete type are never leaked.
- **`final fun` vs overridable forwarding:**
  - `final fun` helpers on `T` (like `HttpClient.get`, `Reader.readLine`, `Sized.isEmpty`) run with
    `this = wrapper`, so internal calls dynamically dispatch to the wrapper's overrides!
  - Overridable methods on `T` forward cleanly to `this.<field>.<method>(...)` (single `this`
    receiver, zero double-receiver overhead).
- **Stateful & parameterized traits:** when `class C : T by inner`, `C` does **not** synthesize
  `T`'s `private`/defaulted fields, does **not** pass `T(...)` parameters, and is **not** required
  to implement `T`'s `protected` hooks—all public calls forward to `inner`, which already owns
  `T`'s state.
- **Multiple traits:** a class may delegate different traits to different fields
  (`: Reader by r, Writer by w`), or several traits to one field (`: Reader by s, Writer by s`).
  If two delegated traits collide on a member (e.g., both extend `Closeable.close()`), the class
  must override it explicitly to disambiguate.
- **Pure compiler desugaring:** works for both heap-ref fields and `struct` fields with zero new
  runtime machinery.

*Implemented (stage 2B).* The delegate is a stored, non-null `val` of the class (a constructor `val` or a body field with
a declared type) whose type is a `T`. The class gets a generated method for every slot of `T` and of the traits it extends
(`FunSym.delegateProp`, `delegateTarget`; lowered by `FnLowerer.lowerDelegateForward` as `this.field.m(args)` through the
trait's slot): that includes the accessors of `T`'s `private`/`protected` fields and its `protected` hooks, so a `final fun`
of `T` run on the wrapper finds its state in the delegate. Whatever the class declares itself wins (it needs `override`, as
for any trait member). Not forwarded yet: generic methods, methods that can fail and default methods whose return type is
inferred (the class implements them). A member reached through two different delegates (or through a delegate and another
trait) must be overridden; the hidden members of a shared super-trait follow the first delegate.

### B. Property delegation (`val x by Delegate(...)`)

Property delegation desugars to a compiler-synthesized `private var $<prop>$delegate` field (a `var`, because a `struct`
delegate is changed in place by its own methods) and getter/setter calls:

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

*Implemented (stage 2B).* The parser makes the hidden field and a computed property `x` whose accessors are
`get() = this.$x$delegate.getValue()` and, for a `var`, `set(v) { this.$x$delegate.setValue(v) }`; the rest is the stage-2A
machinery for computed properties, so a delegated property also implements a trait's abstract one. Without `: Type`, `x` has
the type `getValue()` returns (for a `var`, `setValue` takes it); a declared type is checked against it. `by` cannot be
combined with `=`, `get()`/`set()`, `lateinit` or `inline`, and is not allowed in traits and structs. Top-level properties
cannot be delegated yet.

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

## 5. Performance: uniform-offset fields and O(1) trait dispatch

Replacing class inheritance with traits preserves (and simplifies) runtime performance via two
closed-world `TypeTable` / JIT techniques:

*Implemented (stage 2C; classes lose their parent in stage 2E-2, so a class lays out only its own fields). What differs
from the sketch is noted below.*

### A. Uniform-offset trait field alignment (1-instruction reads)

1. **Layout heuristic in `TypeTable`:** when laying out a class that directly implements
   field-bearing traits, place the stored fields of its **first field-bearing trait** first at
   `+8..` (grouping ref fields first within that prefix so `GcRun`s stay contiguous, then
   8/4/2/1-byte fields in declaration order), followed by the remaining fields.
2. **Closed-world uniform-offset check:** for each trait property `T::p` (public, `protected`, or
   `private`), `TypeTable` checks whether *every* loaded direct implementor of `T` backs `T::p`
   with a stored field at the **exact same byte offset** `off` (and storage kind).
   *(Note: delegators `: T by inner` forward `T`'s public getters to `inner` and never run `T`'s
   default methods on themselves, so they never break uniform-offset alignment of `T`'s `private`
   fields.)*
   - **Uniform offset (common case — `Expr.loc`, `Expr.type`, `SemType.kind`, `Exception.message`,
     `Closeable$closed`):** the JIT compiles `t.p` directly to **`mov dst, [obj + off]`** (zero
     table lookup, zero call).
   - **Non-uniform (an implementor uses computed `get()`, or implements two field-bearing traits
     whose second prefix shifts):** the JIT falls back transparently to the trait getter/setter.
3. **Separate compilation (`.klib`):** `.kimg` IR emits a normal trait property access;
   devirtualization happens at load/JIT time against the closed-world `TypeTable`.

*As built:* `TypeTable::make_class` finds the stored fields behind the generated `traitGetter` / `traitSetter` functions
of the first interface of the class that has any (`trait_prefix_fields`) and `compute_class_layout` places them first
(`leading`): refs, then by decreasing alignment, so two `GcRun`s. (Classes no longer have a parent prefix.) At
JIT construction `JitImpl::find_uniform_accessors` visits every class that can have instances and every slot of its
interfaces; a slot is *uniform* when all of them implement it by a getter (`field.load` of `this`, optionally `nonnull`
for a `lateinit` property, then `ret`) or a setter (`field.store` of its parameter) whose field is a primitive or a
reference of a non-generic class, at one byte offset and storage kind, and neither the class nor the interface is
generic. `BodyCompiler::emit_uniform_accessor` then compiles the `call.iface` as `field.load` / `field.store` would be
(null check of the receiver, the getter's own null trap for `lateinit`, the card-marking store barrier for refs): all
tiers, no receiver bet. An implementor with `get()` / `set()`, a `by` forwarder, a default accessor, or the trait's
fields not first leaves the slot to the colored dispatch below. `JitOptions::uniform_fields` / `KIT_UNIFORM=0` turns it
off.

### B. O(1) trait dispatch (selector coloring + inline caches)

Today `call.iface` linearly scans `itables_fast` ([object.h:75-79](../../src/runtime/object.h#L75-L79)).
With class vtables removed, `MethodTable` needs only **one** dispatch table:
- **Closed-world selector coloring** ([memory.md:320](../internals/memory.md)): at load time,
  `TypeTable` assigns each trait method a global slot index such that no single class implements
  two methods with the same slot. Every trait call becomes **1 indexed load** (`mt->dispatch[slot]`),
  matching C++/Java vtable dispatch in O(1) time.
- **T2 inline caches:** hot monomorphic/bimorphic trait sites can additionally cache
  `(last_mt_off, target)` for 1 compare + direct jump.

*As built (stage 2C):* `link_dispatch` colors the interface slots (`VMethodInfo::color`, `Module::num_dispatch_colors`,
`CallInfo::color`): a *selector* is an interface slot, two conflict when a class that can have instances implements
both interfaces, and interfaces are colored greedily, whole (the slots of an interface take the lowest colors no
implementor has used). `Any`, if an interface, goes first (colors `0..N-1`, shared by arrays and closures, which
`adopt_any` gives an `Any` entry and table). Every non-abstract class `MethodTable` has `dispatch_ids_off`: `u32`
`[num_dispatch_colors]` of body ids, `kNoBodyId` until the slow path (`Vm::dispatch`) fills the entry. `call.iface` is
`mov eax, [mt + dispatch_ids_off + color*4]`. `itables` / `itables_fast` stay for `is.type` / `cast`, generic default
methods and generic virtual methods. An interface that some class lists twice (two instantiations: the verifier rejects
it, hand-written IR can still say it) is left uncolored (`kNoColor`) and its calls search `itables_fast` as before.

---

## 6. Runtime and compiler simplifications

*Implemented (stage 2E-2): the Runtime and IR & JIT items below are done. `ops.def` keeps the slots of the removed
opcodes as `retired.call.virt` / `retired.call.virt.try` so opcode numbers (and `bootstrap/kit.kimg`) stay valid; the
`.kimg` reader rejects them, and a class with a non-empty parent, overrides or virtual declarations is `corrupt`. The
`.kimg` section layout is unchanged (the writer emits an empty parent and no overrides).*

- **Runtime (`src/runtime/`):**
  - Remove class vtables (`MethodTable::vtable`, `vtable_bodies`, `vtable_ids_off`)—all dynamic
    dispatch uses the single trait dispatch mechanism.
  - `MethodTable::parent_off` stays only for `Closure -> fn<...>` and
    `Array`/`ImmutableArray -> ReadOnlyArray` (no class-hierarchy `parent_off` walks).
  - Every concrete `class` is a 1-instruction leaf check (`cmp dword [obj], mt_off`) in
    `emit_subtype_check` ([branches.cpp:31-80](../../src/jit/cpu/x64/branches.cpp#L31-L80)).
  - `src/jit/share/exceptions.cpp` reads `Exception.message` and `Exception.stackTrace` cleanly via
    aligned trait fields.
- **IR & JIT (`src/ir/`, `src/jit/`):**
  - Drop `call.virt` / `call.virt.t` (keep direct `call` and trait dispatch `call.iface` /
    `call.iface.t`).
  - Drop `super` call lowering, class override tables in `.kimg`, and `has_subclass` for classes.
- **Compiler (`compiler/`):**
  - Remove `open`, `abstract`, `sealed class`, `interface`, and `super`; replace with `trait` and
    `sealed trait`.
  - `SemaInheritance.kit` and `SemaOverrides.kit` simplify to trait implementation, `protected`
    visibility, trait parameters, default-method conflict detection, `by` delegation, and
    `sealed trait` exhaustiveness.
  - `Any` becomes a lean root trait (paired with [object-model.md §1](object-model.md#weak-identity-proposed-default-for-classes):
    move `equals`/`hashCode` to `Equatable`/`Hashable`).

---

## 7. Migration order and open questions

### Suggested migration order

1. **Introduce `trait` / `sealed trait`** (initially aliasing/superseding `interface`):
   abstract/computed/default-valued/`lateinit` properties, `private`/`protected` defaulted fields,
   trait parameters, default/`final`/`protected` methods, and `by`
   delegation (traits + properties), alongside existing class inheritance.
2. **Migrate `std/`, `compiler/`, and `driver/`:**
   - `std/kit/core/Exception.kit` → `trait Exception` + concrete exception classes.
   - `compiler/` & `driver/` → convert the 10 `sealed class`es to `sealed trait`s and existing
     `interface`s to `trait`s.
   - `std/kit/core/Any.kit` & `std/kit/core/Error.kit` → traits.
3. **Delete classic class inheritance** (`open`/`abstract`/`sealed class`, `interface`, `super`,
   class vtables, `call.virt`) and promote a new bootstrap seed (`make kitc-next && make kitc-promote`).
4. **Optimize trait dispatch & fields:** uniform-offset field devirtualization and O(1) selector
   coloring in `TypeTable` + JIT.
5. **Land `private inline val` arrays** ([inline-fields.md](inline-fields.md), migrating `String`)
   and **constructor functions + object literals** ([object-construction.md](object-construction.md))
   on top of the simplified all-`final` class model. *(Phase 1 of `inline-fields.md` can also land
   independently before Step 1 if desired.)*

### Open questions

1. **`override` keyword on trait implementations:**
   Require `override` when overriding a default method or implementing a trait property (explicit,
   catches typos), or allow omitting it on compact primary-constructor parameters
   (`class IntLit(val loc: SourceLoc, val value: Long) : Expr`)?
2. **Calling an overridden trait default method:**
   When a class overrides a default method (e.g. a custom exception augmenting `Exception.toString()`),
   use `Exception.toString(this)` or `super<Exception>.toString()`?
3. **Stateful traits on `struct`s:**
   Should a `struct` be allowed to implement a trait with defaulted/`private` stored fields
   (synthesizing them into the `struct` layout), or only pure traits (abstract/computed properties +
   default methods)?
4. **Diamond conflicts:**
   When `class C : T1, T2` and both `T1` and `T2` define a default method `foo()` (or conflicting
   property types/defaults for a public property `x`), require `C` to resolve the conflict explicitly
   (same rule as Kotlin/Java/C#). (`private` fields on `T1` and `T2` are scoped to their declaring
   trait and never collide.)
