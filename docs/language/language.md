# The kit language (front end v1)

> For a short, example-driven cheat sheet, see [reference.md](reference.md).

kit source files (`.kit`) use Kotlin syntax. Front end v1 supports
top-level functions, final classes (properties, non-virtual
methods), strings, `println`, primitive and reference arrays, and Kotlin
null safety (`T?`, `?.`, `?:`, `!!`, smart casts), on top of Kotlin's
primitive types (without `Float`) and control flow. Where
this document says nothing, kit behaves like Kotlin; the differences are
listed in [Differences from Kotlin](#differences-from-kotlin).

```kotlin
class Node(val value: Int, var next: Node?)

fun sum(list: Node?): Long {
    var total = 0L
    var cur = list
    while (cur != null) {
        total += cur.value.toLong()
        cur = cur.next
    }
    return total
}

fun main() {
    println("Hello, kit!")
}
```

```sh
kit run examples/split_bill.kit 1000 Ada Ben Cy
kit run examples/primes.kit 10000               # calls main(10000), prints 1229
kit run examples/linked_list.kit 100000         # classes + GC
kit run examples/binary_trees.kit 10            # classes + null safety + GC
kit run examples/sort.kit 1000                  # arrays + loops
kit run examples/fib.kit --entry fibLong 90     # any top-level function can be the entry
kit check examples/*.kit                        # compile and verify only
kit compile --emit-kir examples/linked_list.kit # print the lowered IR
```

## Supported subset

**Declarations.** Multiple `.kit` files can be compiled together into one
module. Top-level `fun`, `class`, `val`, and `var` declarations can refer
to each other in any order, including recursively.
- Functions take typed parameters and an optional return type (none means
  `Unit`). A body is either a block `{ ... }` or an expression `= expr`.
  An expression body without a declared return type gets the type of the
  expression (`fun sq(x: Int) = x * x`); a function whose return type is
  inferred cannot be called recursively, as in Kotlin.
- `external fun` (with an optional `@Native("ir.symbol")` annotation)
  declares a bodyless runtime-implemented native function.
- Top-level `val`/`var` properties become module globals, initialized
  lazily per file: the first use of any of a file's properties runs that
  file's initializers in source order (an `object`'s and an enum's
  initializer likewise, per class). Using a later property of the same file in an initializer is a
  compile error; a cycle across files (or through functions) is a runtime
  error "cyclic initialization". Ref globals are GC roots.
- `lateinit var name: Type` declares a class body property without an
  initializer. The type must be a non-null reference type. Reading it before
  it is assigned traps with a null reference error (`kit` has no
  `isInitialized`); `null` cannot be assigned to it. It is stored as a
  nullable field and checked on every read.
- `private` is supported on top-level declarations (file-private) and on
  class constructor properties, body properties, and methods (class-private).
  `internal` is accepted in the same places and means visible only inside
  the declaring module (see `kitc --module`, [modules.md](../design/modules.md)).
- **Packages and imports** ([modules.md](../design/modules.md)). A file may start with
  `package a.b.c`, followed by imports: `import a.b.Foo`,
  `import a.b.Foo as Bar`, `import a.b.*`. Top-level declarations of a
  packaged file are named `a.b.c.Name` (in the IR too); `main` keeps its
  name. A simple name resolves to an explicit import, then the file's own
  package, then star imports (two different matches are an ambiguity
  error), then the root package. There is no implicit prelude: the standard
  library lives in explicit packages and every file must import the ones it
  uses. `kit.core` holds the language-critical types and helpers (`Any`,
  `Error`, `Exception`, `ValueType`, `Tuple`, `String`, `StringBuilder`,
  conversions and primitive method classes), `kit.collection` holds `List`,
  `Map`, `Set` and `Result`, `kit.text` holds ASCII helpers, `kit.io` holds
  streams, files and `ByteBuffer`, `kit.json` holds JSON, and `kit.test`
  holds test assertions (visible to test builds). Built-in scalar types,
  `String`, `Any` and `println` are language builtins. Unresolved imports and
  conflicting explicit imports are errors. Fully qualified names also work
  without an import, in types (`val r: a.b.Rect`, `: a.b.Base()`) and
  expressions (`a.b.Rect(1, 2)`, `a.b.counter += 1`, `a.b.Kind.Big`); a
  local, property or top-level declaration with the package's first name
  shadows the package.
- Classes are always final (no class inherits from another, since stage 2E: the IR, linker, JIT and
  runtime have no class parent or vtable), and have an optional primary
  constructor, supertype list of traits, and body:
  `class Name(val x: Int, var y: Int, seed: Int) : Trait1, Trait2 by inner { ... }`.
  Primary constructor parameters marked `val`/`var` become properties; plain
  parameters are visible in body property
  initializers. Body members are `val`/`var` properties
  (always initialized; type optional) and `fun`
  methods (closed; `override` implements a trait method). In a method, `this` refers to the receiver,
  and properties/methods of `this` (including those a trait provides) can be used
  without qualifying them. **No code runs on a partly built object:** there are no `init` blocks (`init { }` is a
  compile error), and a property initializer has no `this` (the same scope as a `constructor fun` body). It sees the
  constructor and trait parameters, the properties declared before it as plain values, and top-level declarations;
  `this`, methods and computed properties of the class or its traits (abstract ones too) and lambdas capturing
  them are errors (`'greet' is a member of 'Person' and cannot be used while it is constructed`), and reading a later
  property is an error. A primary constructor is sugar for
  `constructor fun new(params): C = C { field = <initializer>, ... }`: parameters and initializers are evaluated
  in source order (the traits' fields first), then the object is allocated and every field stored once. Code that
  needs `this` after construction belongs in a `constructor fun`. `open`, `abstract`, `super` and a class
  supertype are compile errors that point at traits.
- **Constructor functions** ([design](../design/object-construction.md)): a class or struct can declare
  `constructor fun`s instead of a primary constructor. Its fields are declared in the body (a field with no
  initializer must be set by every object literal; a `lateinit var` or a field with an initializer may be left out),
  and `[private|internal] constructor fun name(params): C { ... }` builds it with an *object literal*:

  ```kotlin
  class Person {
      val name: String
      var age: Int = 0
      constructor fun new(name: String): Person = Person { name }               // shorthand: name = name
      constructor fun of(name: String, age: Int): Person = Person { name = name, age = age + 1 }
  }
  val a = Person("al")            // `Person(...)` calls `new`
  val b = Person.of("bo", 40)     // a named constructor: called on the type
  ```

  The return type is `C`, `C?`, `E!C` or `!C`, so a constructor can fail before it allocates. `Person { ... }` (fields
  separated by commas or newlines, a trailing comma allowed, `{}` for none) is an object literal only inside a
  `constructor fun` of `Person`; elsewhere it is a call with a trailing lambda (`Person({ ... })` always is). The
  values are evaluated first, in the order written (the trait arguments, then the fields) and then the initializers
  of the fields left out (the traits' first); only then is the object allocated and every field stored once. A
  constructor function has no `this`, and the members of its class are not in scope. A class with constructor
  functions has no primary constructor. It passes the arguments of its parameterized traits in the literal, as an
  entry `Named(raw)` (generic: `Box<T>(x)`) beside the fields: `Person { Named(raw), age = 3 }`. Each parameterized
  trait is given exactly once (not in the supertype list), and the fields of such a trait are set only through its
  parameters (setting one in the literal is an error). Traits without parameters work as before. Generic classes work as
  `Box(1)`, `Box<Int>(1)`, `Box.of(1)`, `Box<Int>.of(1)` and `Box.of<Int>(1)`; the type arguments are inferred from
  the arguments and from the expected type. A struct writes its fields in the body (`@FieldOffset(n)` for an
  explicit layout) and has either `(...)` or constructor functions. An `inline` field is given in the literal:
  `data = ImmutableArray<UByte>(n)`, `... (n) { i -> ... }` (the lambda runs in place, no closure),
  `ImmutableArray<UByte>.copyOf(src, from, len)` or `ImmutableArray<UByte>.copyConcat(a, b)` (sources are
  arrays, or another object's own `inline` array).
- **Traits:**
  - `sealed trait` defines a closed type hierarchy
    within the module; `when (x)` with `is Sub` branches checks
    exhaustiveness without needing an `else` branch.
  - A trait declares abstract methods and optional default methods (with
    bodies); traits may extend other traits (`trait B : A`), and
    classes (including `enum class`) may implement any number of traits.
  - `trait` (and `sealed trait`) is the only way to share behavior ([design](../design/traits-and-composition.md)). A trait may declare, beside its methods:
    - `final fun f() { ... }`: a helper that implementors cannot override; it is called directly, with `this`
      the receiver, and still dispatches overridable calls inside it.
    - `protected fun hook()`: callable in the trait and in the classes that implement it, not by other code.
      The implementing class writes `override fun hook()`.
    - properties: abstract (`val size: Int`, `var x: Int`), computed (`val isEmpty: Boolean get() = size == 0`,
      `var x: Int get() = ... set(v) { ... }`) and stored (`var x: Int = 0`, `lateinit var t: String`; also
      `private` and `protected` ones, which only the trait, and for `protected` its implementors, can name).
      Every property needs a type. An abstract property is implemented by a stored `val`/`var` of the same name
      and type (a constructor parameter will do) or by `get()` (and `set(v)` for a `var`), and no `override` is
      written. Each class that implements a trait with stored fields has its own copy of them. Two traits cannot
      both have a public stored field of one name (unless it comes from one trait they both extend); each
      `private` or `protected` field is scoped to its trait, so two traits can both have a `private var dirty`.
    - parameters, `trait Resource(path: String)`: only the field initializers of the trait see them (the
      initializers cannot use `this`). A trait is initialized only through its parameter list: parameters plus field
      initializers are a pure function from the arguments to its fields, evaluated before the object exists, so an
      initializer may validate (`val label: String = checkedLabel(raw)`, a top-level function that calls
      `require`). A trait has no `init` block and no `constructor fun`. A sub-trait does not pass arguments; the
      class does, and must: `class ConfigFile(val path: String) : Resource(path)`, or in the object literal of
      its `constructor fun`s: `ConfigFile { Resource(path), ... }`. The field initializers of a trait run before
      any of the class's own (the traits it extends first).
    - `class C(val inner: T) : T by inner` forwards the trait `T` (and the traits it extends) to a `val` field of the
      class, the primary-constructor `val` or a body field with a declared type, of a non-null type that is a `T`.
      `C` stores none of `T`'s fields, passes none of its parameters and implements none of its `protected` hooks:
      `inner` owns that state. What `C` declares itself (`override fun ...`) wins. `final` methods of `T` run with
      `this` the wrapper, so what they call goes to the wrapper's overrides. Several traits can be delegated
      (`: Reader by r, Writer by w`); a member that two delegates provide must be overridden. Only a trait can be
      delegated (not a class), and not together with arguments (`T(x) by f`).
    - `val x by D` and `var x by D` (optionally `: Type`) in a class: `x` reads `D.getValue()` and a `var` writes
      `D.setValue(v)`. The delegate is stored in a hidden field `$x$delegate` of the object, initialized like any other
      property; a `struct` delegate is stored inline and changed in place, a `class` one is a reference. It cannot be
      combined with `=`, `get()`/`set()`, `lateinit` or `inline`.
    A `struct` cannot implement a trait yet. A `catch` can name a trait: it takes the exceptions that implement
    it, and `throw` takes a value of a trait type, which is checked to be an `Exception` there. Computed
    properties (`val size: Int get() = ...`) also work in classes and structs.
  - A method declared by the class or a superclass wins over any default. Among defaults, a
    sub-interface's replaces the ones it extends, whichever interface the call goes through. A class
    or interface that gets different defaults from unrelated interfaces must override the method.
  - Open, abstract, override and interface methods may declare their own type parameters
    (`fun <R> map(f: (T) -> R): ArrayList<R>`). An override declares as many, with the same
    bounds; the names may differ. Type arguments are inferred or written against the method the
    static type shows, and each combination of receiver class and type arguments runs its own
    instantiation.
  - [Checked casts between integers](reference.md#checked-integer-casts):
    `n as T` throws `ArithmeticException` if the value does not fit `T`, and
    `n as? T` gives `null`.
  - Runtime type checks and casts: `x is T`, `x !is T`, `x as T`, `x as? T`
    on reference types, with flow-sensitive smart casts after `is`/`!is`,
    `as`, and inside `when` `is` branches. A generic class can be named
    without its type arguments when the subject's static type determines all
    of them, as in Kotlin: with `x: Outcome<List<Entry>>`, `x is Fail` and
    `when (x) { is Ok -> ... }` mean `Fail<List<Entry>>` and `Ok<List<Entry>>`.
    The arguments are matched through the subject's supertypes, so a subclass
    that reorders, fixes or adds type parameters works as long as every
    parameter is determined by the subject. Otherwise the test is an error
    (`cannot infer type argument 'A' of 'Ext' from 'Outcome<String>'`, or
    `'Ok' is not related to 'Other'`), and nothing is guessed. Without a
    subject (a `when` with no subject), the arguments must be written.
  - `when` is exhaustive over a generic sealed class when every subclass is
    covered for the subject's arguments, including generic subclasses, which
    are checked as the instances those arguments give. A generic subclass with
    a parameter the subject does not fix needs an `else` branch.
- `enum class` declares a closed set of singleton entries, optionally with
  primary constructor parameters, body properties, and
  methods (separated from entries by `;`):
  `enum class Op(val prec: Int) { Add(1), Mul(2); fun isHigh() = prec > 1 }`.
  Every enum entry has built-in `val name: String` and `val ordinal: Int`,
  and `EnumName.entries` provides an `ImmutableArray<EnumName>` of all
  entries in declaration order. `when (e)` on an enum subject (or nullable
  `E?` with `null`) checks exhaustiveness without requiring an `else`
  branch. The entries are built, one after another, on the first use of any:
  an entry's arguments can name only the entries before it, and the rest of
  the initializer (body properties) cannot name entries of
  the enum, nor `name`, `ordinal` or any member (it has no `this`).

- `object Name [: Traits] [{ ... }]` ([design](../design/objects.md)) declares
  a class with one instance, at the top level (`public`, `internal` or
  `private`). `Name` is both its type and the value. Its body has properties
  (stored, computed, `lateinit var`, delegated), methods and
  operator functions; it implements traits like a class does. It has no
  constructor, `constructor fun`, type parameters or `inline` property, and
  `Name()` is an error.
  - It is initialized on first use (trait fields, then properties in source
    order); an object with
    nothing to initialize needs no check at all. `x is Name` and `x as Name`
    do not initialize it. An initializer has no `this` and cannot name the
    object (`'Name' cannot be used while it is constructed`).
  - `when (x) { Name -> ... }` is the same as `is Name ->`: an identity test
    that counts for exhaustiveness of a sealed trait and smart-casts `x`.
  - Unless declared, `toString()` returns the simple name and `hashCode()` a
    64-bit FNV-1a hash of the module-qualified name (`[module]pkg.Name`), the
    same in every run. `equals` is identity unless an `operator fun equals`
    is declared.
  - `lateinit` cannot have the type of an object (or of a one-entry enum).
  - `error object Name` is an object that implements `Error`.

- **Structs** follow C#: value types with a layout close to the bytes.

  ```kotlin
  struct Point(var x: Int, var y: Int) {
      fun sum(): Int = x + y
      fun bump() { x++ }
  }

  @StructLayout(LayoutKind.Explicit)
  struct Header(
      @FieldOffset(0) val tag: UByte,
      @FieldOffset(2) var length: UShort,
      @FieldOffset(4) var id: UInt,
  )
  ```

  - The fields are the constructor parameters, all `val` or `var`, of
    primitive, reference (`String`, a class, an array, a function) or struct
    types, or optional ones (`Int?`, `Point?`, `String?`). A nested struct is
    stored inline, so a struct cannot contain itself. The body holds methods
    only. `Array<S>(n)` needs an initializer when `S` holds a non-null
    reference, and a byte view cannot be one holding references.
  - A struct can be **generic**: `struct Pair<A, B>(val first: A, val second: B)`.
    Each instantiation (`Pair<Int, Long>`, `Pair<String, Point>`) has its own
    sequential layout. A generic struct cannot have an explicit layout or
    generic methods of its own, and its type parameters take no bounds.
  - A struct has `equals`, `hashCode` and `toString` from `ValueType`, whose
    parent is `Any`. By default `a == b` (`a.equals(b)`) compares field by
    field, with NaN equal to NaN, `hashCode()` combines the fields' hashes and
    `toString()` is the struct's name. A struct replaces them as a class does,
    with `operator fun equals(other: ItsName): Boolean` together with
    `override fun hashCode(): ULong`, and `override fun toString()`. `==`,
    `hashOf`, the collections and a struct nested in another all use them,
    without boxing the struct.
  - **Boxing**, as in C#: a struct converts to `Any` or `ValueType`, which
    copies it into an object (`val a: Any = p`, an `ArrayList<Any>`). The box
    answers `equals`, `hashCode` and `toString` as the struct does; it equals
    only a box of an equal value of the same struct. `a is Point` tests for it,
    and `a as Point` or a smart cast gives a copy of the value.
    The box is a hidden class `Point.__box : ValueType` with the struct as its
    one field. Only structs
    derive from `ValueType`. `a as? Point` is a `Point?`; `==` between an
    `Any` and a struct is an error (use `equals`), and a `T` cannot be
    converted.
  - Layout is sequential by default: each field aligned to its size, the
    struct's size a multiple of its widest field's. With
    `@StructLayout(LayoutKind.Explicit)` every field gives its
    `@FieldOffset`, and fields may overlap, except a reference, which must be
    at a multiple of 8 and overlap nothing. `Boolean` and `Int8` take 1 byte,
    `Short` 2, `Int` and `Char` 4, `Long` and `Double` 8. A struct field has
    its struct's size and alignment.
  - **Values are copied** by assignment, argument passing and `return`.
    `Array<Point>(n)` is `n` zeroed points stored flat.
  - **Writing needs a stored struct**: a `var` or `ref var` local, a `var`
    class property, an `Array` element (`pts[i].x = 5`) or a byte view, and
    `this` inside a method. Assigning a field of anything else (a `val`, a
    parameter, a call result, an `ImmutableArray` element) is a compile error.
  - A method called on a stored struct changes it; called on a `val`, a
    parameter or another copy, it gets its own copy to change.
  - `ref var p = place` is a reference to a stored struct: `p.x = 1` and
    `p = Point(1, 2)` write the place. It cannot be rebound.
  - **Byte views**: `bytes.asRef<Header>(offset)` on an `Array<UByte>` is the
    struct stored there, in little-endian order, read and written in place.
    `val h = bytes.asRef<Header>(0)` copies it out; `ref var h = ...` does not.
    It traps if the struct does not fit in the array.
  - A struct can be a **type argument** (`ArrayList<Point>`, `HashSet<Point>`,
    `HashMap<Point, String>`, a generic function) and part of a function type.
    Such a container stores copies: `val p = list[0]` is a copy, and
    `list[0].x = 1` is an error. A tuple holding a struct prints the struct's
    type name, not its `toString()`.
  - A lambda can capture a struct: a `val` is copied into the closure, a `var`
    is shared with it. It cannot capture a `ref var`, or `this` in a struct
    method, because the closure may outlive the struct they refer to.
  - **`Point?`** is an optional struct, stored inline and never boxed; `T?`
    with a struct argument is one too (`HashMap<K, Point>.get`). It needs a
    null test, `!!`, `?.` or `?:` to be used as a `Point`. Stored in a `var`, a
    `var` property or an `Array`, its struct is written in place (`p!!.x = 1`,
    `p?.bump()`, `p.x = 1` after a null test). `==`, `!=` and templates take it
    as it is.
  - **Generic structs** (`struct Pair<A, B>`) use sequential layout, computed per
    instantiation at runtime; explicit layouts, bounds on type parameters and
    generic methods of a struct are not supported yet.
  - Not supported yet: supertypes and interfaces, `readonly struct`, `ref struct`,
    `ref` parameters.

**Types.**

| kit | IR | notes |
|-----|----|-------|
| `Int` | `i32` | |
| `Long` | `i64` | |
| `Double` | `f64` | |
| `Boolean` | `bool` | |
| `Int8`, `Short` | `i8`, `i16` | narrow signed integers: they compare and convert, but have no arithmetic |
| `Byte`, `UShort` | `u8`, `u16` | narrow unsigned integers, likewise. `Byte` (also `UInt8` and `UByte`) is the type of raw bytes (strings, files) |
| `UInt`, `ULong` | `u32`, `u64` | unsigned integers with arithmetic, comparisons and bit operations |
| `Char` | `char` | 32-bit Unicode scalar value (`'a'`, `'\n'`, `'€'`); widens to `i32` for arithmetic; `.code`, `.toInt()`, `.toInt8()`, `Int.toChar()` |
| `String` | `ref<String>` | immutable UTF-8 string |
| `C` (class) | `ref<C>` | non-null reference to an instance of class `C` |
| `Array<T>` | `ref<Array<E>>` | invariant array; primitive elements are unboxed (`Array<Int>` is `ref<Array<i32>>`). Nullable primitive elements are not supported |
| `ImmutableArray<T>` | `ref<ImmutableArray<E>>` | an array that cannot be written to ("Arrays" below) |
| `ReadOnlyArray<T>` | `ref<ReadOnlyArray<E>>` | read-only view: either of the two above |
| `(P...) -> R`, `((P...) -> R)?` | `ref<fn<(...) -> ...>>` | first-class function/closure type (and nullable twin) |
| `(x: A, y: B)` | `ref<__tuple.x.y<A, B>>` | named tuple (below) |
| `T?` | `ref<...?>` / `T?` | nullable/optional type: `Node?` → `ref<Node?>`, `Int?` → `i32?`, `Point?` → `struct<Point>?`, `T?` → `T?` (unboxed) |
| `Unit` | (none) | the "no value" type; a Unit function returns IR `void` |
| `Nothing` | (none) | type of `return`, `break`, `continue`, `null!!`; may be declared as a return type |

**Tuples.** `(x: Int, y: Int)` is a named tuple type, of two or more
fields. A value is written `(x = 1, y = 2)`, or `(1, 2)`, which takes its
field names from the expected type.

```kotlin
type Point = (x: Int, y: Int)

fun norm(p: Point): Int = p.x * p.x + p.y * p.y

fun main() {
    val p: Point = (3, 4)
    val (x, y) = p                      // by position; `_` skips a field
    println(norm((x = y, y = x)))       // 25
    println(p == (3, 4))                // true
}
```

- Field names are part of the type: `(x: Int, y: Int)` and
  `(w: Int, h: Int)` are unrelated.
- Tuples are immutable, compare and hash by contents, and have no identity,
  so `===` is rejected. They are heap objects for now and are meant to
  become value types.
- `(1, 2)` with no expected type is an unnamed tuple. It can only be
  destructured or compared; there is no syntax for its type.
- `val (a, b) = t` and `var (a, b) = t` declare locals only: not top-level
  properties, `for` variables or lambda parameters yet.

Each list of field names is a hidden generic class (`__tuple.x.y<T0, T1>`).
Every module part that uses one defines it, and the linker keeps one copy.

**Type aliases.** `type Name = Type` is another name for `Type`, not a new
type. Aliases are top-level, may be `private` or `internal`, may refer to
each other without cycles, and have no type parameters yet. Kotlin's
`typealias` is not supported.

**Null safety.** Every reference type is non-null by default; `T?` allows
`null`.
- `null` is assignable to any `T?`.
- Member access and method calls on `T?` require a safe call (`?.`), a
  non-null assertion (`!!`), or a smart cast.
- `a?.b` and `a?.m(...)` short-circuit to `null` if `a` is `null` and can
  be chained (`a?.next?.value ?: -1`).
- `a ?: b` evaluates to `a` if non-null, otherwise evaluates `b` (which
  may be `return`/`break`/`continue`).
- `a!!` returns the non-null value or traps at runtime with a null
  reference error.
- **Smart casts** narrow a local variable of type `T?` to `T` after
  `x != null` / `x == null`, `&&`/`||`, `if (x == null) return`,
  `x ?: return`, `x!!`, `when` without subject, `while (x != null)`, and
  assignment of a non-null value. Reassigning the variable (or assigning
  it anywhere inside a loop) invalidates the smart cast.
- **Nullable primitives** (`Int?`, `Boolean?`, `Char?`, …) are values stored
  inline, never boxed. `Int` converts to `Int?`; `Int?` needs a null test,
  `!!` or `?:` to be used as an `Int`, but `==`, `!=`, `when` conditions and
  string templates take it as it is (`"null"` when absent). `+=` and `++`
  work after a null test.

**Function types and lambdas.** First-class closures are supported via
function types and lambda literals:
- Function types: `() -> Unit`, `(Int) -> Int`, `(x: Int, y: String) -> Boolean`
  (optional parameter names), right-associative `(Int) -> (Int) -> Int`, and
  parenthesized nullable function types `((Int) -> Int)?`. Supported in
  variables, parameters, properties, globals, generic type arguments,
  `is`/`!is`, `as`/`as?`, and `Array<(A) -> R>`.
- Lambda literals: `{ a, b -> a + b }`, `{ x: Int -> x * 2 }`, `{ -> 42 }`,
  `{ }` (`() -> Unit`), `{ _, b -> b }` (`_` discard parameters), and
  multi-statement blocks whose last expression is the return value. A
  single-parameter lambda with an expected function type and no `->` binds an
  implicit `it` parameter (`{ it * 2 }`). When expected return type is `Unit`,
  any trailing expression value is discarded.
- Trailing lambdas: when a call's last argument is a lambda, it can follow
  the argument list on the same line (`foo(1) { it + 1 }`) or replace `()` if
  it is the only argument (`list.map { it * 2 }`, `runUnit { side++ }`).
- Calling function values: call local variables, parameters, class properties
  (`obj.cb(x)`, `obj?.cb(x)`), globals (`handler(x)`), or any expression
  (`makeAdder(10)(5)`, `arr[i](x)`) directly. Nullable function values require
  `f?.invoke(args)` or `f!!`.
- Captures and control flow: lambdas can escape their defining scope by
  default. `val` locals, parameters, and `this` are captured by value;
  captured mutable `var` locals are boxed into heap cells (`__kit_cell<T>`)
  shared across all closures capturing them (which disables smart casts on
  captured `var`s). `return` inside a lambda returns locally from the
  lambda; `break` and `continue` cannot cross a lambda boundary. Function
  references (`::foo`) and non-local `return` are not supported yet.

**Arrays.**
- Arrays of primitives are unboxed: `Array<Int>(n)` is zero-initialized (as
  for `Long`, `Double`, `Boolean`, `Int8` and `Char`; other element types
  need an initializer lambda).
- Arrays of any element type: `Array(n) { i -> ... }` / `Array<T>(n) { ... }`,
  `arrayOfNulls<T>(n)` (returns `Array<T?>`), and
  `arrayOf(...)` / `arrayOf<T>(...)`.
- Members: `a[i]` (get and set, bounds-checked; compound assignment and
  `++`/`--` work on numeric elements), `a.size`, `a.lastIndex`, and
  `for (x in a)` / `for (i in a.indices)`.
- **`ImmutableArray<T>`** has the same members except that it cannot be
  written to, and its contents never change. Create one with
  `ImmutableArray(n) { i -> ... }`, `ImmutableArray<Int>(n)` (zeros),
  `a.toImmutableArray()` (a copy, unless `a` is already immutable) or
  `a.unsafeFreeze()`.
- **`unsafeFreeze()`** makes an `Array` itself immutable without a copy, and
  returns it as an `ImmutableArray`. It is **unsafe**: nothing checks that the
  old reference is not written through afterwards, and such a write still
  changes the "immutable" array. Use it only on an array you just built and
  drop.
- **`ReadOnlyArray<T>`** is the supertype of `Array<T>` and
  `ImmutableArray<T>`: pass either without a copy where only reading is
  needed. It cannot be written to or constructed. Its contents can still
  change if the object is an `Array`, and `as Array<T>` gets the write access
  back then. `x is ImmutableArray<T>` tells the two apart.
- `a.toArray()` copies any of the three into a new `Array`.
- The element type is invariant for all three: a `ReadOnlyArray<String>` is
  not a `ReadOnlyArray<Any>`.

**Strings, SDK and output.**
- Double-quoted string literals with escapes `\n`, `\t`, `\r`, `\b`,
  `\'`, `\"`, `\\`, `\$`, and `\uXXXX` (including surrogate pairs). Bytes
  must be valid UTF-8.
- **String templates**: `"$name"` and `"${expression}"`, as in Kotlin (write
  `\$` for a literal `$` before a letter, `_` or `{`). A part can be a
  `String`, a primitive or a reference (its `toString()`); nullable
  references and `null` become `"null"`. An unbounded `T` cannot be used.
  Parts are evaluated left to right.
- **Raw strings**: three or more quotes open one and the same number close it,
  so the text may hold shorter runs of quotes. There are no escapes. A plain
  `"""..."""` is literal text; with a `$` prefix it is a template (Kotlin's
  syntax, C#'s layout rules):

  ```kotlin
  val text = """
      { "path": "C:\tmp", "price": "$5" }
      """
  val greeting = $"""
      Hello $name, that is ${price * 2}
      """
  val json = $$"""
      { "$schema": "x", "name": "$$name", "total": $${price * 2} }
      """
  ```

  - The number of `$` in the prefix is the number needed to start a hole
    (`$name`, `${expression}`). Shorter runs are text, and in a longer run the
    extra leading ones are too: in `$"""`, `$$name` is `$` then `name`'s value.
    Parts follow the template rules above.
  - **One line**: `"""say "hi" now"""`. The text cannot start or end with a
    quote (use more lines).
  - **Several lines**: nothing but blanks may follow the opening quotes, and the
    closing quotes are on their own line. The line breaks after the opening
    quotes and before the closing ones are not part of the value; leave an empty
    line before the closing quotes to end with `\n`.
  - The whitespace before the closing quotes is removed from every line. Each
    line must start with exactly it (tabs and spaces differ); a blank line may
    have less, and is then empty. This applies to the source text only:
    interpolated values are inserted as they are, and the lines inside `${ }`
    are code, free to be indented anyway.
  - A CRLF line break in the source is `\n` in the value.
- `Any` has `open fun toString()`, so declaring one needs `override`. The
  default is the class name (`app.Node`; `Array` for any array);
  no fields are read. An object prints its name and an enum its entry's name. Every tuple extends
  `Tuple`, which prints the elements (`(1, a)`, `(x = 1, y = 2)`); it reads
  them by reflection, so a `Char` element prints as its code. Collections
  have no `toString()` of their own yet.
- `String` is a regular class in the bundled SDK (`std/kit/core/String.kit`, package
  `kit.core`) backed by a `private inline val` byte array (one heap object,
  no trailing NUL). Methods include `length` (UTF-8
  byte length), `isEmpty()`, `isNotEmpty()`, `byteAt(i)`, `toByteArray()`, `equals(other)`,
  `compareTo(other)`, `hashCode()`, `plus(other)`, `substring(start, end)`,
  `substring(start)`, `startsWith`, `endsWith`, `removePrefix`, `removeSuffix`, `indexOf` (of a `Char`, a
  `String` or a `UByte` from an offset), `contains`, `trim()` (ASCII whitespace),
  `split(separator)` (a `Char` or a non-empty `String`; empty fields are kept),
  `splitWhitespace()` (runs of ASCII whitespace, no empty fields), and `lines()`
  (splitting on CRLF, LF or CR; a final terminator adds no empty line). Operators `==`/`!=` (structural
  equality), `+` (concatenation), and `when (s)` on `String` subjects work.
- `StringBuilder` (`std/kit/core/StringBuilder.kit`, package `kit.core`: `append` of a `String` or a
  `Int`, `Long`, `UInt`, `ULong`, `Double`, `Boolean` or `Char`, `appendByte` for a raw byte, `appendJoined`,
  and the top-level `joinToString(parts, separator)`); `stringFromBytes`
  (`InvalidUtf8!String`: the bytes must be valid UTF-8),
  `stringOf(x)` for a primitive (an `Int8` as a number; `byteToString` makes a
  one-byte string), `parseInt`/`parseLong`/`parseDouble` (`ParseError!Int`,
  `ParseError!Long`, `ParseError!Double`, where `error set ParseError = { InvalidNumber,
  NumberOverflow }`: the whole text must be a number with an optional sign, so `""`, `"-"`
  and `"12x"` are an `InvalidNumber`, and a value outside the range of the type is a
  `NumberOverflow`; a `Double` too small to represent is 0, not an error),
  `doubleToBits` (the 64-bit pattern of a double) and `isValidUtf8`
  (`std/kit/core/Conversions.kit`); bit-counting intrinsics `popcount()`, `leadingZeros()`
  and `trailingZeros()` on `Int`, `UInt`, `Long` and `ULong` (and top-level overloads for
  `Int`/`Long`); `min(a, b)` and `max(a, b)` for the numeric types (`std/kit/core/Math.kit`);
  `isAsciiDigit`/`isAsciiLetter`/`isAsciiLetterOrDigit`/`isAsciiHexDigit`/
  `hexDigitValue`, each of a `Char` or an `Int` (`std/kit/text/Ascii.kit`, package `kit.text`).
- Collections (package `kit.collection`): `List`/`MutableList`/`ArrayList`
  (`std/kit/collection/List.kit`). `List` requires only `size()` and `get(index)`; it provides
  default `isEmpty`, `isNotEmpty`, `indexOf`, `contains`, `toArray`, `first`, `last`,
  `getOrNull`, `firstOrNull`, `lastOrNull` and the
  higher-order methods `forEach`, `map`, `filter`, `any`, `all`, `none`, `fold`
  and `indexOfFirst`, which an implementing class may override. `map` and
  `filter` return `List` (`E!List<R>` / `E!List<T>`). They fail with the errors
  of their function argument and stop at the first one:
  `try paths.map { try readFile(it) }`; with a function that cannot fail they
  need no `try`. Each has an error parameter, so an override declares it too:
  `override fun <R, error E = {}> map(transform: (T) -> E!R): E!List<R>`.
  `MutableList` provides `addAll`, `remove(element)` and `pop`. `Deque`/`MutableDeque`/
  `ArrayDeque` (`std/kit/collection/Deque.kit`) provide `first`/`last`, `firstOrNull`/`lastOrNull`,
  `addFirst`/`addLast`/`add`, `removeFirst`/`removeLast` (and `...OrNull`) and `clear` in O(1)
  at both ends. `PriorityQueue<T>` (`std/kit/collection/PriorityQueue.kit`) is a binary heap
  ordered by a `(T, T) -> Boolean` "comes before" function passed to its constructor, with
  `add`, `peek`, `remove`/`removeOrNull`, `size`, `isEmpty`/`isNotEmpty` and `clear`.
  `Map`/`MutableMap`/`HashMap` (`std/kit/collection/Map.kit`) expose `MapEntry`, `entries()`,
  `containsValue`, `forEach`/`any`/`all`/`none` and `MutableMap.getOrPut(key) { ... }`;
  `Set`/`MutableSet`/`HashSet` (`std/kit/collection/Set.kit`) expose the same higher-order methods,
  along with `toList`; `hashSetOf()` matches `arrayListOf()`/`hashMapOf()`.
  `Counter<T>` (`std/kit/collection/Counter.kit`) is a mutable
  frequency table with `add`, `addAll`, `remove`, `clear`, `size`, `isEmpty`/`isNotEmpty`,
  `total`, `keys`, `entries`, `get`/`set`/`contains` operators (`c[x]`, `c[x] = n`, `x in c`),
  and `topK`/`bottomK` for the k largest or smallest counts. `Grid<T>` (`std/kit/collection/Grid.kit`)
  is a fixed rectangular 2D array with `width`, `height`, `size`, `inBounds`, `fill`, and
  bounds-checked `grid[row, col]` get/set. There is no `Pair` class: use a tuple.
- `Result<T, error E>` (`std/kit/collection/Result.kit`, package `kit.collection`): the outcome of a fallible call as a
  value, to store or pass around. `resultOf { try f() }` runs a function and
  keeps what it returns or fails with; `resultOk(value)` and `resultErr(e)`
  make one directly (from the expected type, or with type arguments).
  `isOk()`, `isError()`, `valueOrNull()`, `errorOrNull()`, and `unwrap()`,
  which fails with the stored error. A success holding `null` is not a
  failure. `T` cannot be `Unit`, like any type argument.
- `ByteBuffer` (`std/kit/io/ByteBuffer.kit`, package `kit.io`: `put` of a `UByte`, little-endian
  `putUShort`/`putUInt`/`putULong`, `putAll`, `clear()`, `toImmutableArray()`), with `readUShort`,
  `readUInt`, `readULong` and `copyOfRange` on arrays of `UByte`.
  `ByteBuffer.withCapacity(n)` and `StringBuilder.withCapacity(n)` reserve space for
  `n` bytes. Zero is valid. Negative capacities raise `IllegalArgumentException`.
- `std/kit/io/IO.kit` (package `kit.io`) provides `print`, `eprint`, `eprintln`, `exitProcess`, `isFile` and
  `isDirectory`, and the file system functions, which fail with typed errors
  (`error set IoError = { NotFound, PermissionDenied, IsDirectory, NotDirectory,
  InvalidUtf8, IoFailure }`; an `IoFailure(path, message)` is any other failure, with the
  system's description of it): `readFileBytes` (`IoError!Array<UByte>`),
  `readFileText` (`IoError!String`; a file that is not UTF-8 is an `InvalidUtf8`),
  `writeFile` (`IoError!Unit`, of a `String` or any array of `UByte`), `listDirectory`
  (`IoError!List<DirEntry>`, entries sorted by name; a symlink to a directory is not
  one), `canonicalPath` (`IoError!String`) and `File`, whose `readBytes`, `readText`,
  `writeBytes` and `writeText` do the same. Use `try? readFileText(path) ?: default`
  where the reason does not matter. std is a module of its own: it is compiled once (when kit is built) into a
  module part that every program is linked with; programs are type-checked against its
  sources. (Removing unused std code at link time is not done yet.)
- JSON (`std/kit/json/Json.kit`, package `kit.json`): `JsonValue` and its sealed implementations,
  `jsonObject`/`jsonArray` builders, `parseJson`, and `JsonParseError`. `JsonArray.items`
  and `JsonObject.entries` are read-only `List` views; `addAll` appends existing values.
- `println()` and `println(x)` for any value a string template accepts:
  primitives, `String`, `null`, objects, structs and enums, nullable or not
  (backed by the temporary `print.*` IR ops).
  `print` takes only a `String`.

**Variables.** `val` (read-only) and `var`, with an optional type
annotation; otherwise the type is inferred from the initializer (cannot
infer from bare `null`). Locals are block-scoped and may shadow outer
locals, parameters and class properties. Parameters and `for` loop
variables are read-only.

**Statements.** Assignment `x = e` and compound assignment `+= -= *= /= %=`
on `var` locals, `var` properties and array elements; `++`/`--` in prefix
and postfix form (also inside expressions, with Kotlin's value: postfix
yields the old value); `while`, `do { } while ()` (the condition sees the
body's locals); `for (i in range)`, `for (x in array)`, `for (i in
array.indices)`; unlabeled `break` and `continue`; `return`.

**Ranges.** `a..b`, `a..<b`, `a downTo b`, each optionally
followed by `step s`. The bounds are `Int`, `Long`, `UInt`, `ULong` or `Char`. A range can appear
only as a `for` iterable or right of `in` / `!in` (in expressions and
`when` branches). `step` is not supported in `in` checks.

**Literals.** Decimal, hex (`0xFF`) and binary (`0b101`) integers, with
`_` separators (`1_000_000`), the `L` suffix for `Long`, `u` for
`UInt` (or `ULong` if it does not fit) and `uL` for `ULong`; doubles
(`1.5`, `.5`, `1e9`, `2.5e-3`); `true`, `false`; `null`; `"..."`. An
integer literal without a suffix is an `Int` if it fits and a `Long`
otherwise, unless the expected type is another integer type that holds it.

**Operators**, from loosest to tightest:

| precedence | operators |
|------------|-----------|
| disjunction | `\|\|` (short-circuit) |
| conjunction | `&&` (short-circuit) |
| equality | `==` `!=` `===` `!==` |
| comparison | `<` `>` `<=` `>=` |
| named checks | `in` `!in` |
| elvis | `?:` |
| infix calls | `shl` `shr` `ushr` `and` `or` `xor`, `downTo` `step` |
| range | `..` `..<` |
| additive | `+` `-` |
| multiplicative | `*` `/` `%` |
| prefix | `-` `+` `!` `++` `--` |
| postfix | `++` `--` `.f` `?.f` `.f()` `?.f()` `f()` `[i]` `!!` |

Arithmetic and comparison need two operands of the same numeric type (see
below for literals); the narrow integers only support `< <= > >= == !=`. `==` and `!=`
work on any two values of the same primitive type, or on references
(structural for `String`, see below; `===`/`!==` are identity). Integer
arithmetic wraps; `/` and `%` truncate, and dividing by zero is a runtime
error. `Double` follows IEEE 754 (`%` is `fmod`).

**Comparison chains.** `0 <= i < n` means `0 <= i && i < n`, with `i`
evaluated once. Operands are evaluated left to right, up to the first pair that
fails. A chain goes one way, mixing only `<` with `<=` or `>` with `>=`, and
each pair follows the rules of its operator. Parentheses end a chain. `==` and
`!=` do not chain: `a == b == c` is `(a == b) == c`.

**Operator functions.** As in Kotlin, a member function declared `operator` is what an
operator on its class, struct or trait calls. An override of an operator is one.

| syntax | call |
|--------|------|
| `a + b`, `- * / %` | `a.plus(b)`, `minus`, `times`, `div`, `rem` |
| `-a`, `+a`, `!a` | `a.unaryMinus()`, `a.unaryPlus()`, `a.not()` |
| `a += b`, `-= *= /= %=` | `a.plusAssign(b)` (returns `Unit`; works on a `val`), else `a = a.plus(b)` |
| `a < b`, `<= > >=`, chains | `a.compareTo(b) < 0` (returns `Int`) |
| `x in a`, `x !in a`, `in a ->` in `when` | `a.contains(x)` (returns `Boolean`; `x` is evaluated first) |
| `a[i]`, `a[i, j]` | `a.get(i, j)`, any number of indices |
| `a[i, j] = v` | `a.set(i, j, v)` |
| `a[i] += v`, `a[i]++` | `get`, then `set`; receiver and indices are evaluated once |
| `a(x, y)` | `a.invoke(x, y)` |

Overloads, generics and trait dispatch work as for a written-out call. An operator cannot
be fallible. If a type has both `plus` and `plusAssign`, `+=` on a `var` is ambiguous
(by name: the argument type is not considered). `String + String` and arithmetic on
primitives are built in. `==` uses `operator fun equals` (below). Not supported: `++` and
`--` on objects (`inc`, `dec`), ranges of objects (`rangeTo`), `iterator` and `componentN`.

**Built-in member functions and properties.**

| receiver | members |
|----------|---------|
| any integer | `toInt8()`, `toShort()`, `toInt()`, `toLong()`, `toByte()` (also `toUInt8()`, `toUByte()`), `toUShort()`, `toUInt()`, `toULong()`, `toDouble()` |
| `Double` | `toInt()`, `toLong()`, `toUInt()`, `toULong()`, `toDouble()` |
| `Int`, `Long`, `UInt`, `ULong`, constrained integers | `inv()`; infix `and or xor` (same type), `shl shr` and, if signed, `ushr` (shift count is `Int`) |
| `Boolean` | `not()`; infix `and or xor` (not short-circuiting) |
| `String` | `length` (byte length) |
| arrays | `size`, `lastIndex`, `indices` (in `for`) |

For [constrained integer locals](reference.md), nullable ones included, arithmetic wraps at the declared
width N. Division truncates toward zero, including a wrapped result for the
signed minimum divided by −1. The remainder in that case is zero. Shift counts
are reduced modulo N into 0 through N−1 before shifting. Use `truncate<IntN>(x)`
or `truncate<UIntN>(x)` with a concrete width to retain the low N bits.

`Double` to integer conversions truncate toward zero and saturate, with NaN
becoming 0 (as on the JVM).

**`if` and `when`.** Both are statements and expressions. As an expression,
`if` needs an `else`, and `when` needs an `else` branch (or, with a
`Boolean` subject, both `true` and `false`). The value of a block branch is
its last expression. `when` takes an optional subject (`Int`, `Long`,
`Double`, `Boolean`, `Int8`, `Char`, `String`, or an `enum class`, including
nullable `String?` and `Enum?`), which can also be declared: `when (val y =
f(x)) { ... }`. A branch can list several conditions (`1, 2 -> ...`) and
use `in`/`!in` range checks. Without a subject, every condition is a
`Boolean`. As an expression, `when` is exhaustive with an `else` branch,
with both `true` and `false` on a `Boolean`, or with all entries (plus
`null` if nullable) on an `enum class`, or with all subclasses on a `sealed
trait` (an `object` case is `Name ->` or `is Name ->`). A `when` over a non-nullable
integer, `Char` or `enum class` subject whose conditions are all constants
lowers to one IR `switch` (a jump table at runtime); on an enum it switches
on the entry's `ordinal`. The unmatched path of an exhaustive `when` without
`else` cannot be taken and lowers to a `trap`.

**Lexical structure.** `//` and nested `/* */` comments. Statements end at
a newline or `;`.

## Tests

`kit test [<file.kit...>|project]` (default: the project in `.`) runs every top-level function
annotated `@Test`. Such a function takes no parameters or type parameters and returns `Unit`.
Each test runs in a fresh runtime, so globals start over. It fails if it stops with a runtime
error (a failed assertion is a `panic`) or calls `exitProcess`. `--filter TEXT` runs the tests
whose package-qualified name contains `TEXT`. The exit code is 1 if a test fails or none is found.

In a project, tests live in the `tests` directories (default `test/`) or in the root module's
sources; dependencies' tests are not run.

Test builds (`kit test`, `--with-tests`) also see the module `std-test` (`std/test/Assert.kit`):

| `assertThat(x)` where `x` is | checks |
|---|---|
| `Int`, `Long`, `UInt`, `ULong`, `Double` | `isEqualTo`, `isNotEqualTo`, `isGreaterThan`, `isLessThan` |
| `Boolean` | `isEqualTo`, `isTrue`, `isFalse` |
| `Char` | `isEqualTo`, `isNotEqualTo` |
| `String`, `String?` | `isEqualTo`, `isNotEqualTo`, `isNull`, `isNotNull`, `isEmpty`, `contains`, `startsWith`, `endsWith` |
| anything else | `isEqualTo`, `isNotEqualTo` (with `==`; the values are not printed) |

`assertThat` is [overloaded](overloading.md); every result implements `Assert<T>`.
`assertThat(result)` of a `Result<T, error E>` gives a `ResultAssert`: `isOk()`
returns the value and `isError()` the error (each fails the test otherwise, so the
test can inspect what they return), and `hasValue(v)` and `hasError(e)` compare
it: `assertThat(resultOf { try f() }).hasError(NotFound)`.
`assertThrows { ... }` runs the body, which must throw, and returns the
`Exception` (`assertThrows { a[9] }` is an `IndexOutOfBoundsException`, with its
`message` and `stackTrace`); a body that returns normally fails the test.
Other programs, including `kit run` on loose files, do not see `std-test`.

## Differences from Kotlin

- **No implicit numeric widening, and no mixed-type operators.** Kotlin has
  overloads such as `Int + Long -> Long` and `Double * Int -> Double`; kit
  rejects any mix of types: `a + b` with `a: Int, b: Long` is an error, so
  use `a.toLong() + b`. To keep everyday code short, an integer **literal**
  takes the type of the other operand: `l + 1` with `l: Long`, `d * 2` with
  `d: Double`, `1..n` with `n: Long`, and `x == 0` with `x: Long` all work.
  (Kotlin rejects the last one.)
- **Primitives are values.** `Int?` is an inline value, not a reference: it has
  no identity (`===` is rejected) and, behind `?.`, only the primitive's methods
  (`x?.toLong()`). A primitive is boxed only where it converts to `Any` (see
  **`Any`**).
- **Primitives have methods.** std declares each one like a class
  (`class Int { fun toString(): String = ... }` in `std/kit/core/Conversions.kit`), with
  `toString()`, `hashCode()` and `equals()` of the same type. They are direct
  calls that take the value as `this`; only std can declare such a class.
- **`String.length` is in UTF-8 bytes**, matching the runtime's UTF-8 string
  representation. String indexing (`s[i]`) is not supported yet.
- **No universal `toString()`.** A string template and `println` reject a value
  whose type is an unbounded type parameter, where Kotlin would print it.
- **`Any`** is the root trait every class implements and the supertype of every reference
  type (arrays and function values too). A primitive converts to `Any` by
  **boxing** it into an object, as a struct does (`val a: Any = 1`, an
  `ArrayList<Any>`); an `Int?` gives `null` or the box. `a is Int`, `a as Int`,
  `a as? Int`, `when` and smart casts read it back. The box answers `equals`,
  `hashCode` and `toString` as the value does, and equals only a box of an equal
  value of the same type (`a.equals(1L)` is false for an `Int`). `a == 1` with
  `a: Any` is an error (use `equals`), and a value of type `T` cannot be
  converted. `Any` has
  `equals` and `hashCode()`. `equals` is identity unless overridden. There is
  no identity hash: the inherited `hashCode()` stops the program with
  "hashCode() is not implemented for ...", so a class used as a `HashMap` or
  `HashSet` key (or passed to `hashOf`) declares
  `override fun hashCode(): ULong`. Arrays and function values cannot, so they
  cannot be keys. Enum entries hash by `ordinal`. Hashing a tuple, struct or
  `ArrayList` hashes its parts, so those need `hashCode()` too. `T : Any` is
  rejected.
- **`operator fun equals`.** A class or interface defines value equality with
  `operator fun equals(other: Point): Boolean` in `Point`, together with
  `override fun hashCode(): ULong`; `equals(Any)` is generated from it and cannot
  be written by hand. Classes cannot inherit one, so
  types that compare equal declare it in a common trait. `==` handles `null` itself and uses the
  object's `equals`; values of unrelated types are unequal. `===` is identity.
  Without `operator fun equals`, classes and arrays compare by identity.
  Tuples and std's `List`, `Set` and `Map` compare and hash by contents, so a
  mutable one must not change while it is a key in a `HashMap` or `HashSet`.
- **Overloading is stricter** ([overloading.md](overloading.md)): overloads
  must return the same type or the same shape of a parameter, and
  constructors cannot be overloaded. A method cannot be named `init`.
- **Error values** are expected, typed failures distinct from exceptions
  ([errors.md](../design/errors.md)). Declare them with `error object Name`
  (singleton reference) or `error class Name(val x: T, ...)` (final class;
  no inheritance); every error satisfies the built-in root `Error` type
  (`std/kit/core/Error.kit`). Structural sets are declared with `error set IoError =
  { NotFound, Denied }` or written inline `{ NotFound, Timeout }`; nested
  sets flatten and smaller sets widen automatically. Functions declare
  fallible returns with `E!T` or inferred `!T`, and generic functions/types
  may declare error-set parameters `error E` or `error E = {}` (where
  `{}!T` collapses to `T`, used by `List` higher-order methods and
  `Result<T, error E>`). Calling a fallible function requires consuming its
  error via `try expr` (propagate), `try? expr` (error → `null`, composable
  with `?:`), `try! expr` (throw `UnhandledErrorException`), or
  `try expr catch { is NotFound -> ...; is IoError -> ... }` (exhaustive
  `when`-style matching on implicit `ex`). Error types and error sets are
  also ordinary reference values (`val e: IoError`, `when (e) { ... }`).
- **Exceptions** are unchecked and separate from error values
  ([errors.md](../design/errors.md)). `throw e` takes a non-null `Exception`
  and has type `Nothing`. `try { } catch (e: T) { } catch (f: U) { }` runs the
  first clause whose class the exception is an instance of; it is an
  expression, like `if`. A clause may not name a generic class or one an
  earlier clause covers. There is no `finally`. std's `Exception(message)`
  has `cause` (set with `causedBy`) and `stackTrace`. Runtime faults are
  exceptions too: `NullPointerException` (`!!`),
  `IndexOutOfBoundsException` (indexing, negative array length),
  `ClassCastException` (`as`), `ArithmeticException` (integer division by
  zero, a non-positive `step`, a checked integer cast out of range), `PanicException` (`panic`), and `try!` throws
  `UnhandledErrorException`, whose `error` is the error. std also declares
  `IllegalArgumentException` and `IllegalStateException`, and the Kotlin-style
  preconditions `require(condition)` / `require(condition, message)` (throw
  `IllegalArgumentException`, default message "failed requirement") and
  `check(condition)` / `check(condition, message)` (throw
  `IllegalStateException`, default "check failed"). `String.substring` with an
  index inside a UTF-8 character throws `IllegalArgumentException`; an index or
  range out of bounds (also in `copyOfRange`) throws `IndexOutOfBoundsException`. Stack overflow and
  out of memory cannot be caught. An exception nothing catches ends the
  program with its message and stack trace.
- **Stack traces** list a line per call, innermost first: `  at NAME (FILE:LINE:COLUMN)`.
  std's files are named from `std/`, a project's from their module's directory, and a file
  given on the command line as it was given.
- **Generics.** Classes, interfaces and functions may declare type
  parameters, with an optional upper bound (`class Box<T>`,
  `fun <T : Getter<Int>> f(g: T)`); type arguments are inferred from
  arguments and the expected type where possible, and a type test
  (`is`, `!is`, `as`, `as?`, a `when` `is` branch) takes them from its
  subject (see Runtime type checks above). A generic declaration is
  type-checked once, with its type parameters as opaque types: on a `T`
  value only what its bound allows, plus `==`/`!=` and `hashOf`, which act
  as the type argument defines them (by value for primitives, content for
  `String`, `operator fun equals` and `hashCode()` for classes that have them;
  otherwise `==` is identity and `hashOf` stops the program).
  kitc emits generic IR: one class and one function body per declaration,
  instantiated by the runtime (`docs/internals/ir.md` "Generics"). Virtual and
  interface methods may declare their own type parameters (`open fun <U> ...`).
  `T?` of an unbounded `T` is "`T` or absent" for any argument — reference,
  primitive or struct (`HashMap<String, Int>.get` returns `Int?`,
  `HashMap<String, Point>.get` returns `Point?`). It is not necessarily a
  reference: on a `T?` only a null test, `!!`, `?:`, `==` and `hashOf` work,
  unless `T` has a bound.
- A local variable or property must be initialized when it is declared
  (except `lateinit` class properties).
- `while (true)` with no `break` counts as never completing, so a function
  body that ends in such a loop needs no `return`. A `do`-`while (true)` loop
  works the same way.
- Not supported yet, and reported as errors: `object`/companions,
  secondary constructors, property getters/setters and property overriding,
  non-local `return`/`break`/`continue`, function references (`::foo`),
  default and named arguments, labels, `finally`, local functions, and
  compound/plain assignment through `?.`.

## Diagnostics

Errors use the form `file:line:col: error: message`. Columns count bytes
from 1. The lexer and parser recover at statement and declaration
boundaries, and the checker keeps going after an error, so one run reports
many errors. An ill-typed expression gets an internal error type that
suppresses follow-up errors. When there are syntax errors, type checking
is skipped. Expressions and blocks nested more than 256 levels deep are
rejected, so hostile input cannot overflow the compiler's stack.

## Grammar sketch

```
file        := (funDecl | classDecl | aliasDecl | ';')*
aliasDecl   := 'type' IDENT '=' type
funDecl     := 'fun' IDENT '(' [param (',' param)* [',']] ')' [':' type]
               (block | '=' expr)
classDecl   := 'class' IDENT ['(' [ctorParam (',' ctorParam)* [',']] ')']
               ['{' (member (NL | ';'))* '}']
ctorParam   := ['val' | 'var'] IDENT ':' type
member      := funDecl | ('val' | 'var') IDENT [':' type] '=' expr
param       := IDENT ':' type
type        := (IDENT ['<' type (',' type)* '>']
             | '(' [[IDENT ':'] type (',' [IDENT ':'] type)*] ')' ['->' type]) ['?']
                                              // no '->': a tuple, all fields named
block       := '{' (stmt (NL | ';'))* '}'
stmt        := ('val' | 'var') IDENT [':' type] '=' expr
             | ('val' | 'var') '(' IDENT (',' IDENT)* ')' '=' expr
             | 'while' '(' expr ')' (body | ';')
             | 'do' [body] 'while' '(' expr ')'
             | 'for' '(' IDENT [':' type] 'in' expr ')' (body | ';')
             | expr [assignOp expr]           // no newline before assignOp
assignOp    := '=' | '+=' | '-=' | '*=' | '/=' | '%='
body        := block | stmt                   // a body of if/when/loops
expr        := binary(0)                      // Pratt, precedence table above
prefix      := ('-' | '+' | '!' | '++' | '--') prefix | postfix
postfix     := primary ( ('.' | '?.') IDENT [callArgs | lambda | callArgs lambda]
                       | callArgs [lambda] | lambda | '[' expr ']' | '!!' | '++' | '--' )*
callArgs    := '(' [expr (',' expr)* [',']] ')'
lambda      := '{' [([IDENT [':' type] (',' IDENT [':' type])*] '->')] (stmt (NL | ';'))* '}'
primary     := INT | LONG | DOUBLE | CHAR | STRING | 'true' | 'false' | 'null' | 'this' | 'super'
             | IDENT ['<' type (',' type)* '>' (callArgs [lambda] | lambda)]
             | '(' expr ')' | lambda
             | '(' [IDENT '='] expr (',' [IDENT '='] expr)+ ')'   // tuple
             | 'if' '(' expr ')' body [[';'] 'else' body]
             | 'when' ['(' (expr | 'val' IDENT [':' type] '=' expr) ')']
               '{' (whenBranch (NL | ';'))* '}'
             | 'return' [expr] | 'break' | 'continue'
whenBranch  := ('else' | whenCond (',' whenCond)* [',']) '->' body
whenCond    := expr | ('in' | '!in') expr
```

**Newlines.** The lexer marks each token that follows a line break.
Inside braces, a line break ends the expression unless the next token is
one that cannot start a statement and may continue a line in Kotlin:
`.`, `?.`, `?:`, `&&`, `||`, `else` (after an `if` branch), or `while`
(after a `do` body). An operator at the end of a line continues onto the
next line. Inside parentheses and brackets, line breaks never matter.
Postfix `(`, `[`, `!!`, `++` and `--` must be on the same line as their
operand.

## Front-end structure

`compiler/` (self-hosted `.kit` compiler, executed by the `src/cli/kitrt.cpp` host):

| file | contents |
|------|----------|
| `compiler/Diag.kit` | source positions and error collection |
| `compiler/syntax/Lexer.kit` | tokens with source positions, UTF-8 string escapes, and a "newline before" flag |
| `compiler/syntax/Ast.kit` | AST: `Expr`, `Stmt`, `FunDecl`, `ClassDecl`, `File` |
| `compiler/syntax/Parser.kit` | parser entry point (`parse`) and shared parser state |
| `compiler/syntax/ParserDecl.kit`, `ParserClass.kit` | declarations and class bodies (`DeclParser`, `ClassParser`) |
| `compiler/syntax/ParserStmt.kit` | statements (`StmtParser`) |
| `compiler/syntax/ParserExpr.kit` | Pratt parsing for binary operators, primaries and lambdas (`ExprParser`) |
| `compiler/syntax/ParserType.kit`, `ParserCursor.kit`, `ParserLookahead.kit`, `ParserModifiers.kit` | type syntax, token cursor, lookahead and declaration modifiers |
| `compiler/sema/Types.kit` | semantic types (primitives, `String`, classes, arrays, generics, `T?`, `Null`) |
| `compiler/sema/Sema.kit` | declarations, types, generics and class hierarchies (`Checker`) |
| `compiler/sema/SemaBody.kit` | type checking of bodies and initializers, calls and flow-sensitive smart casts (`BodyChecker`) |
| `compiler/sema/SemaExpr.kit`, `SemaStmt.kit`, `SemaCalls.kit`, `SemaMemberCalls.kit`, `SemaLambda.kit` | expressions, statements, calls, member calls and lambdas, under `BodyChecker` |
| `compiler/sema/SemaDecls.kit`, `SemaInheritance.kit`, `SemaGenerics.kit` | declarations, inheritance and generic instantiation, split out of `Sema.kit` |
| `compiler/sema/SemaMembers.kit` | member lookup (`MemberLookup`, `methodsNamed`) |
| `compiler/sema/SemaTables.kit` | the checker's declaration tables and instance bookkeeping |
| `compiler/sema/SemaFlow.kit` | per-body state: scopes, loops and smart-cast facts |
| `compiler/sema/SemaBinaryOps.kit` | binary operand compatibility and result types |
| `compiler/sema/GenericCall.kit` | argument checking order and overload selection |
| `compiler/sema/GenericTypeInference.kit` | unification of signature patterns with actual and expected types |
| `compiler/sema/OverloadResolution.kit` | applicability, specificity and candidate signatures |
| `compiler/sema/OverloadReturnCheck.kit` | return shapes shared by overloads |
| `compiler/lowering/DeclarationMetadata.kit` | module and declaration visibility metadata |
| `compiler/ir/IrModule.kit` | IR declarations and function bodies |
| `compiler/lowering/Lower.kit` | `FnLowerer`: dispatches checked AST to the lowering helpers below, and `!site` IDs |
| `compiler/lowering/FnEmitter.kit` | per-function instruction emission shared by the helpers |
| `compiler/lowering/LowerExpr.kit`, `LowerOps.kit` | unary and binary expressions, and operator spellings and literal immediates |
| `compiler/lowering/LowerAccess.kit`, `LowerPlaces.kit`, `LowerAssign.kit` | member and index reads, assignable places (including `__kit_cell<T>` boxes for captured mutable locals) and assignment |
| `compiler/lowering/LowerCalls.kit`, `LowerBuiltins.kit` | calls and compiler builtins |
| `compiler/lowering/LowerControlFlow.kit` | conditions, `if`, `when`, loops and `break`/`continue` |
| `compiler/lowering/LowerClosure.kit` | lambda lifting (`ClosureLowering.genLambda`) and closure calls |
| `compiler/lowering/ProgramLowering.kit` | module assembly, declarations, global initializers and function emission |
| `compiler/lowering/OpenSignatures.kit` | open generic signatures and call references |
| `compiler/lowering/StructLowering.kit` | struct boxes, equality and hashing |
| `compiler/lowering/EqualityLowering.kit` | equality dispatch and virtual method references |
| `compiler/entry/Main.kit` | CLI entry (`kit` / `kitc` main) |
| `bootstrap/kit.kimg` | checked-in binary seed used to bootstrap the `compiler/` project at build time |

## Lowering to IR

**Classes and methods.** Each class `C` becomes an IR `class C` whose
fields are its properties (constructor properties first, then body
properties, in source order). The primary
constructor lowers to an IR function `C.init(params): ref<C>` that evaluates the parameters,
trait arguments and body property initializers in source order (an object literal, see
[object-construction.md](../design/object-construction.md)), then emits `new C`, stores every
field once, and returns the object. Each method `m`
lowers to a direct IR function `C.m(%this: ref<C>, params)`. Because
source identifiers cannot contain `.`, these names cannot collide with
top-level functions.

**Nullability.** `T?` lowers to the nullable IR type and `T` to the
non-null one (`String?` → `ref<String?>`, `Array<Node?>` → `ref<Array<Node?>>`;
see ir.md "Nullability"); the IR verifier checks it on registers. Null tests
compare with `eq.ref`/`ne.ref` against a function-wide `const.null` register
of type `ref?`. Safe-call chains (`a?.b?.c`) branch directly to a shared
`isnull`/`elvis`/`npe` block on any null receiver, avoiding intermediate
temporaries where possible. `x!!` lowers to `nonnull`, which traps with a
null-reference error and a stack trace. Smart casts are Sema's (flow
sensitive); the IR is not, so wherever a nullable register flows into a
non-null slot (a smart-cast use of `x`, the non-null side of `?:`, an argument,
a store, a `return`), kitc re-types it with `nonnull` (which cannot trap
there). Optional primitives, structs and unbounded `T?` use `opt.none`,
`opt.lift`, `opt.is_none` and `opt.unwrap` (`docs/internals/ir.md` "Optional values").

**Integers and arrays.** Each integer type lowers to its IR type (`Char` to
`char`, widened to `i32` for arithmetic). Narrow values widen into the `.i32` ops by themselves; other
conversions use the `.to.` ops, and constants of the other widths are a
`const.i32` or `const.i64` converted. Primitive arrays lower to
`array.new.T` / `array.load.T` / `array.store.T` (`.i32` for `UInt`, `.i64`
for `ULong`), and `Array<T>` of a reference lowers to `.ref` array ops.
`for (x in arr)` and `for (i in arr.indices)`
evaluate `arr` once, read `array.len`, and loop with an index from `0` to
`len - 1`.

**Registers.** Each parameter and each local variable gets its own register,
named after the variable. Shadowed names get a suffix, as in `%x.1`.
Expression temporaries (`%t.N`) come from a per-type pool. A statement's
temporaries are released when the statement ends, so a function needs only
a few of them. `Unit` and `Nothing` values have no register. Unit calls drop
their result, and `ret` has no operand in Unit functions.

**Evaluation order** is left to right. A variable operand is used directly,
without a copy, unless a later operand of the same expression can assign it
(`x + x++`). In that case the operand is copied to a temporary first. When a
literal is the right operand, it becomes an immediate: `%i = add.i32 %i, 1`.

**Conditions** are lowered as jumping code: `&&`, `||`, `!` and range checks
in `if`, `while` and `when` conditions become branches directly. They never
become `and.bool`/`or.bool`, so the right operand is evaluated only when
needed. When `&&` or `||` is used as a value, both outcomes jump to blocks
that set the result.

**`if` / `when` as expressions** write the result register at the end of
each branch. When the result goes into a variable (`x = if (c) x + 1 else
0`), the branches write that variable directly.

**`for` range loops** evaluate the bounds (and step) once, into the loop
variable and a hidden `last` register. The loop tests `i == last` *before*
stepping, so `for (i in 0..Int.MAX_VALUE)` cannot overflow. For `..<`
the loop first checks `i < end` and then sets `last = end - 1`. With
`step`, `last` is rounded to the last element the loop actually reaches,
as Kotlin's `getProgressionLastElement` does. `continue` jumps to the
`i == last` test.

**Unreachable code** after `return`, `break` or `continue` is lowered into a
fresh block that nothing jumps to, so every block still ends in a
terminator. Each block left without a terminator gets a dummy `ret`. The
checker guarantees such blocks are unreachable. Blocks are laid out in the
order code was emitted into them, so the IR reads top to bottom.

**Verification.** `compile()` always runs the IR verifier on its output. A
verifier error is reported as an internal compiler error. The tests assert
that this never happens, both for every successful compile and for every
rejected input, including a list of malformed programs.
