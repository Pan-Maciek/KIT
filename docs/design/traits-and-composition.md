# Traits and composition: replacing class inheritance

**Status:** implemented (stages 2A-2E-2); structs cannot implement traits yet. See [change recipes](../changes.md#traits).
Related: [inline-fields.md](inline-fields.md) (`private inline val`, which owns the storage rules),
[construction.md](construction.md) (constructor functions and object literals),
[object-model.md](object-model.md) (headers and `Equatable`/`Hashable`), and [structs.md](structs.md)
(struct traits and `byref`).

## 1. Thesis

Classic class inheritance (`open class`, `abstract class`, `sealed class`, `super` chains, class vtables) is gone,
and `interface` is renamed to **`trait`** (and `sealed trait`). Every `class` is concrete and `final`.

`trait` (as in Rust and Scala) fits the model better than an interface does. A Kit trait has abstract and computed
properties, `protected` hooks, `final` helpers and `sealed` closed hierarchies, and no state. The language keeps one
abstraction keyword.

Polymorphism, shared behavior and flat composition come from four orthogonal tools:

| Mechanism | Role | Semantics |
|---|---|---|
| **`trait` / `sealed trait`** | Subtyping, polymorphism, abstract and computed properties, `protected` hooks, default and `final` methods | Stateless traits with O(1) selector-colored dispatch |
| **`by` delegation** (traits and properties) | Explicit forwarding (`: HttpClient by inner`) and property delegates (`val x by Lazy { ... }`) | Compiler desugaring; `final fun` helpers dispatch on the wrapper; `struct` property delegates are flat inline |
| **`private inline val`** ([inline-fields.md](inline-fields.md)) | Flat owned array storage (`String`, `Matrix`, fixed buffers) | Strictly private to the class; no heap indirection; no method promotion |
| **Constructor functions and object literals** ([construction.md](construction.md)) | Construction style; `class P(val x: Int)` is sugar when simple | No `super(...)` or base-part chains |

---

## 2. Traits

- Classes can implement any number of traits. Traits can extend traits (`trait IoException : Exception`).
- `sealed trait` restricts direct implementors to the defining module, which keeps `when (e) { is ... }` exhaustive.
- **Structs cannot implement a trait yet** (sema rejects it).

### A trait has no state

A trait declares what its implementors provide; each class stores its own fields. Parameters (`trait T(p: Int)`,
`: T(1)`), field initializers, `lateinit` and `by` are compile errors in a trait.

| Declaration on `trait T` | Meaning | Satisfied by |
|---|---|---|
| `val x: U` / `var x: U` | Abstract property (getter, or getter and setter) | Stored field **or** computed `get()` / `set(v)` |
| `val x: U get() = expr` | Default computed property | Inherited, or overridden by `get()` or a stored field |

Stored trait fields and trait parameters were removed: they made construction of a class depend on every trait it
implements (initialization order, arguments in object literals, field collisions), and each node or object that
shared them could not choose its own layout.

The one exception is `Exception`: it declares `var cause: Exception?` and `var stackTrace: String`, and the compiler
stores them in every class that implements it (`null` and `""` at construction).

### Trait methods

- **Default methods** (`fun foo() { ... }`) are overridable. Open recursion dispatches through `this`'s trait table.
  Overriding a trait member that a function hides requires `override` (checked by sema).
- **`final fun` helpers** are direct, non-virtual calls and always run with `this` = the concrete receiver (including
  `by` wrappers). Their overridable calls dispatch dynamically.
- **`protected` hooks** (`protected fun load(key: K): V`) are implemented by classes and callable inside the trait's
  own methods, but not by external callers. This gives the Template Method pattern without an open class.
- **Validation belongs to the class.** It runs in the class's field initializers or `constructor fun`.

### Examples

```kotlin
// 1. Abstract and computed properties
trait Sized {
    val size: Int
    val isEmpty: Boolean get() = size == 0
}

// 2. A protected hook (Template Method); the class stores the flag
trait Closeable {
    var closed: Boolean

    fun close() {
        if (closed) return
        closed = true
        onClose()
    }
    protected fun onClose()
}

class Socket(val fd: Int) : Closeable {
    var closed: Boolean = false
    override protected fun onClose() { rtClose(fd) }
}

// 3. Closed hierarchy with shared properties (like compiler/frontend/syntax/Ast.kit)
sealed trait Expr {
    val loc: SourceLoc
    fun render(): String
}

class IntLit(val loc: SourceLoc, val value: Long) : Expr {
    override fun render(): String = stringOf(value)
}

// 4. Exception hierarchy (std/kit/core/Exception.kit)
trait Exception {
    val message: String
    var cause: Exception?         // stored by the compiler
    var stackTrace: String        // stored by the compiler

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
- **Properties:** `C : T by inner` forwards `T`'s abstract properties to `inner`, which stores them.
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

### A. Uniform-offset accessors

A trait slot is uniform when every loaded implementor backs it with a getter or setter over one field of a primitive
or non-generic reference type, at one offset. So that it happens, the loader puts the fields behind a class's trait
properties first, in the trait's slot order, whatever order the class declares them in. It does so for a class with
one trait (and that trait's supertraits); a class with unrelated traits keeps its declaration order. The JIT then
compiles the call as a plain `field.load` or
`field.store`, with no receiver guess. `KIT_UNIFORM=0` turns this off. A computed property, a `by` forwarder, a
default accessor, or fields at different offsets leave the slot to the colored dispatch below.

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
2. **Traits on structs.** Structs cannot implement traits yet.
3. **Diamond conflicts.** When `class C : T1, T2` and both define a default `foo()` (or conflicting property types),
   `C` must resolve the conflict explicitly, as in Kotlin, Java and C#.
