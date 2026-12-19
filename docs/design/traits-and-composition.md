# Traits and composition: replacing class inheritance

**Status:** implemented (stages 2A-2E-2); structs cannot implement traits yet. See [change recipes](../changes.md#traits).
Related: [inline-fields.md](inline-fields.md) (`private inline val`, which owns the storage rules),
[construction.md](construction.md) (constructor functions and object literals),
[object-model.md](object-model.md) (headers and `Equatable`/`Hashable`), and [structs.md](structs.md)
(struct traits and `byref`).

## 1. Thesis

Classic class inheritance (`open class`, `abstract class`, `sealed class`, `super` chains, class vtables) is gone,
and `interface` is renamed to **`trait`** (and `sealed trait`). Every `class` is concrete and `final`.

`trait` (as in Rust and Scala) fits the model better than an interface does. A Kit trait has properties, encapsulated
state, trait parameters, `protected` hooks, `final` helpers and `sealed` closed hierarchies. The language keeps one
abstraction keyword.

Polymorphism, shared state and flat composition come from four orthogonal tools:

| Mechanism | Role | Semantics |
|---|---|---|
| **`trait` / `sealed trait`** | Subtyping, polymorphism, properties (computed or stored), `private`/`protected` state, trait parameters, `protected` hooks, default and `final` methods | Trait-style inheritance with uniform-offset fields and O(1) selector-colored dispatch |
| **`by` delegation** (traits and properties) | Explicit forwarding (`: HttpClient by inner`) and property delegates (`val x by Lazy { ... }`) | Compiler desugaring; `final fun` helpers dispatch on the wrapper; `struct` property delegates are flat inline |
| **`private inline val`** ([inline-fields.md](inline-fields.md)) | Flat owned array storage (`String`, `Matrix`, fixed buffers) | Strictly private to the class; no heap indirection; no method promotion |
| **Constructor functions and object literals** ([construction.md](construction.md)) | Construction style; `class P(val x: Int)` is sugar when simple | No `super(...)` or base-part chains |

---

## 2. Stateful traits

- Classes can implement any number of traits. Traits can extend traits (`trait IoException : Exception`).
- `sealed trait` restricts direct implementors to the defining module, which keeps `when (e) { is ... }` exhaustive.
- **Structs cannot implement a trait yet** (sema rejects it). A trait with stored fields could not be implemented by a
  struct in any case, because a struct's fields are its constructor parameters.

### Trait properties

| Declaration on `trait T` | Meaning | Satisfied by | Backing field? |
|---|---|---|---|
| `val x: U` / `var x: U` *(no default)* | Abstract property (getter, or getter and setter) | Stored field **or** computed `get()` / `set(v)` | **No** |
| `val x: U get() = expr` | Default computed property | Inherited, or overridden by `get()` or a stored field | **No** |
| `var x: U = expr` / `val x: U = expr` | Default-initialized stored field | Synthesized on implementors; may be overridden in a literal | **Yes** |
| `lateinit var x: U` | Stored field set after construction (e.g. `Expr.type`) | Synthesized on implementors | **Yes** |
| `private` / `protected` `val`/`var x: U = expr` | Encapsulated state (e.g. `closed`, `fd`) | Synthesized, scoped to `T` (no collisions across traits) | **Yes** |

### Trait parameters

A stateful trait may take parameters to initialize its private fields:

```kotlin
trait Resource(path: String) {
    private val fd: Int = openFile(path)     // pure init from parameters only (no `this`)
    fun read(): UByte = rtRead(fd)
    fun close() { rtClose(fd) }
}

// Compact class syntax
class ConfigFile(val path: String) : Resource(path)

// Constructor-function syntax
class ConfigFile : Resource {
    val name: String
    constructor fun new(name: String, path: String): ConfigFile =
        ConfigFile { Resource(path), name }
}
```

Rules:
- **No half-built `this`:** field initializers see the trait's parameters and its earlier fields, never `this` or a
  member.
- **Parameterized traits are initialized only through their parameters:** their fields cannot be set in an object
  literal, and each parameterized trait of a class is given exactly once.
- **No diamond ambiguity:** a sub-trait (`trait ManagedResource : Resource`) does not pass arguments to `Resource`.
  Only the concrete class supplies `Resource(path)`, so initialization runs exactly once.
- **Delegators skip it:** a class delegating `: Resource by inner` does not supply `Resource(path)` or allocate `fd`.

### Trait methods

- **Default methods** (`fun foo() { ... }`) are overridable. Open recursion dispatches through `this`'s trait table.
  Overriding a trait member that a function hides requires `override` (checked by sema).
- **`final fun` helpers** are direct, non-virtual calls and always run with `this` = the concrete receiver (including
  `by` wrappers). Their overridable calls dispatch dynamically.
- **`protected` hooks** (`protected fun load(key: K): V`) are implemented by classes and callable inside the trait's
  own methods, but not by external callers. This gives the Template Method pattern without an open class.
- **Validation is in the initializers.** A field initializer may validate its parameters by calling a top-level
  function that uses `require`.

### Examples

```kotlin
// 1. Pure value semantics: no stored field required
trait Sized {
    val size: Int
    val isEmpty: Boolean get() = size == 0
}

// 2. Stateful trait with private field and protected hook (Template Method)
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

// 3. Closed hierarchy with shared fields and lateinit (like compiler/syntax/Ast.kit)
sealed trait Expr {
    val loc: SourceLoc
    lateinit var type: SemType
    var mutates: Boolean = false
    fun render(): String
}

class IntLit(val loc: SourceLoc, val value: Long) : Expr {
    fun render(): String = stringOf(value)
}

// 4. Exception hierarchy (std/kit/core/Exception.kit)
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

---

## 3. Delegation (`by`)

### A. Trait delegation on classes (`: T by field`)

A class delegates one or more traits to its own stored `val` fields:

```kotlin
trait HttpClient {
    fun send(req: Request): Response
    fun close()
    final fun get(url: String): Response = send(Request("GET", url))
}

class LoggingHttpClient(private val inner: HttpClient) : HttpClient by inner {
    override fun send(req: Request): Response {
        log("sending ${req.url}")
        return inner.send(req)
    }
    // `close()` forwards to `inner.close()`.
    // `get(url)` is a `final fun`, so `loggingClient.get(url)` runs with `this = loggingClient`
    // and dispatches `this.send(...)` to LoggingHttpClient.send.
}

class BufferedSocket : Reader by r, Writer by w {
    private val r: Reader
    private val w: Writer

    constructor fun new(r: Reader, w: Writer) = BufferedSocket { r, w }
}
```

Rules:
- **Explicit and scoped:** only the public members of the named traits are forwarded.
- **`final fun` helpers** of the trait run with `this` = the wrapper, so their internal calls reach the wrapper's
  overrides. Overridable methods forward to `this.<field>.<method>(...)`.
- **Stateful traits:** `C : T by inner` does not synthesize `T`'s private or defaulted fields and does not pass `T(...)`
  parameters. All public calls forward to `inner`, which owns `T`'s state.
- **Collisions:** a member reached through two different delegates (or through a delegate and another trait) must be
  overridden explicitly.
- **Pure compiler desugaring:** the delegate can be a heap reference or a `struct` field.

Limits as implemented: generic methods, methods that can fail, and default methods with an inferred return type are
not forwarded (the class must implement them).

### B. Property delegation (`val x by Delegate(...)`)

Property delegation desugars to a synthesized private `var $<prop>$delegate` field and getter and setter calls on it:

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

Limits: `by` cannot be combined with `=`, `get()`/`set()`, `lateinit` or `inline`, and is not allowed in traits or
structs. Top-level properties cannot be delegated yet.

Why this matters: a `struct` delegate (`Lazy<T>`, `Clamped<Int>`, `Observable<T>`) is stored flat inside the owner,
with one allocation for the whole object and no pointer chasing. A `class` delegate is used when the delegate needs
identity, for example a reactive `Signal<T>` that observers hold a reference to.

---

## 4. Private inline array storage (`private inline val`)

Owned array storage is `private inline val`, documented in [inline-fields.md](inline-fields.md). It is strictly
`private`: it never leaks interior storage or promotes methods.

---

## 5. Performance: uniform-offset fields and O(1) trait dispatch

Two closed-world techniques keep trait calls cheap.

### A. Uniform-offset trait fields

- **Layout:** when a class implements field-bearing traits, `TypeTable` places the stored fields of its first
  field-bearing trait first, refs first, so the trait's fields sit at the same offsets in every implementor.
- **Uniform slot:** a trait slot is uniform when every loaded implementor backs it with a getter or setter over
  one field of a primitive or non-generic reference type, at one offset. The JIT then compiles the call as a plain
  `field.load` or `field.store`, with no receiver guess. `KIT_UNIFORM=0` turns this off.
- **Fallback:** a computed property, a `by` forwarder, a default accessor, or a trait field not placed first leaves the
  slot to the colored dispatch below.

### B. O(1) trait dispatch (selector coloring)

- **Coloring:** interface slots (selectors) are colored at load so that no class that can have instances uses one color
  twice. A `call.iface` is then one indexed load from the class's dispatch table.
- **Other paths:** `itables` remain for `is`/`as`, generic default methods and generic virtual methods. An interface
  that a class lists twice (rejected by the verifier, but possible in hand-written IR) is left uncolored and searched.

---

## 6. Runtime and compiler simplifications (shipped)

- Class vtables, `call.virt` / `call.virt.try`, class parents and `super` lowering are removed from the runtime, IR,
  linker, JIT and verifier. The retired opcode slots stay in [ops.def](../../src/ir/ops.def) so opcode numbers, and
  `bootstrap/kit.kimg`, stay valid.
- Every concrete class is a one-instruction leaf check for `is`.
- `MethodTable::parent_off` is kept only for `Closure -> fn<...>` and `Array` / `ImmutableArray -> ReadOnlyArray`.
- `Any` is still the root trait, and it still declares `equals` and `hashCode`
  ([std/kit/core/Any.kit](../../std/kit/core/Any.kit)). Moving them to `Equatable` and `Hashable` is decided
  ([object-model.md §1](object-model.md#1-identity)) but not started.

---

## 7. Open questions

1. **`override` on trait implementations.** Sema already requires `override` when a function hides a trait member.
   Open: may a compact primary-constructor parameter that implements a trait property omit it
   (`class IntLit(val loc: SourceLoc, val value: Long) : Expr`)?
2. **Stateful traits on structs.** Structs cannot implement traits yet. Should a struct implement a pure trait
   (abstract and computed properties, default methods)? Should a trait with defaulted or `private` stored fields be
   implementable by a struct, with those fields synthesized as constructor parameters?
3. **Diamond conflicts.** When `class C : T1, T2` and both define a default `foo()` (or conflicting property types or
   defaults for a public property `x`), `C` must resolve the conflict explicitly, as in Kotlin, Java and C#. `private`
   fields of `T1` and `T2` are scoped to their traits and never collide.
