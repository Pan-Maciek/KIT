# Kit language reference

Reference for Kit (`.kit`) syntax and semantics, example first, with the precise rules after each
example. The library catalogue is in [stdlib.md](stdlib.md). The runtime nullability contract is in
[nullability.md](nullability.md), and overload choice and return shapes are in
[overloading.md](overloading.md). The design of structs and their open decisions is in
[design/structs.md](../design/structs.md).

## 1. Files, packages, visibility, globals

```kotlin
package app.net

import app.util.Buffer
import app.util.Codec as WireCodec
import app.io.*                     // imports are explicit, including std packages:
                                    // import kit.core.*, kit.collection.*, kit.text.*, kit.io.*, kit.json.*

private val maxRetries = 3          // file-private; top-level globals init lazily per file
internal var debugMode = false      // visible within the declaring module
type Point2D = (x: Int, y: Int)     // type alias (no type params; NOT `typealias`)

fun add(a: Int, b: Int): Int = a + b
fun sq(x: Int) = x * x              // inferred return type (cannot be recursive)
fun log(msg: String) { println(msg) } // omitted return type is Unit

@C("native_add")
external fun add(a: Int, b: Int): Int

@Intrinsic("exit")
external fun exitProcess(code: Int): Nothing
```

- **Packages.** A file may start with `package a.b.c`. Its top-level declarations are named
  `a.b.c.Name` (in the IR too); `main` keeps its name. A simple name resolves to an explicit import,
  then the file's own package, then star imports (two different matches are an ambiguity error), then
  the root package. There is no implicit prelude. Scalar types, `String`, `Any` and `println` are
  builtins; everything else (`ArrayList`, `readFileText`, ...) comes from an imported package. Unresolved
  imports and conflicting explicit imports are errors. Fully qualified names work without an import
  (`val r: a.b.Rect`, `a.b.Rect(1, 2)`, `a.b.Kind.Big`); a local, property or top-level declaration
  whose name is the package's first name shadows the package.
- **Order.** Top-level declarations refer to each other in any order, including recursively.
  Top-level `val`/`var` properties are initialized lazily per file: the first use of any of a file's
  properties runs that file's initializers in source order. Using a later property of the same file in
  an initializer is a compile error; a cycle across files (or through functions) is a runtime error,
  "cyclic initialization". Ref globals are GC roots.
- **Visibility.** `private` on a top-level declaration means file-private; on a class or trait member it
  means class-private. `internal` means visible within the declaring module (see
  [modules.md](../design/modules.md)).
- **Functions.** A body is a block or `= expr`. An expression body without a declared return type takes
  the expression's type; such a function cannot call itself recursively. `external fun` without a body
  binds to a runtime native by default. `@Native("name")` overrides that name.
- **Bindings.** `@C` selects a [bundled C symbol](../../src/native/bundled.c) or a symbol from a project
  archive with matching scalar types (`Int`, `UInt`, `Long`, `ULong`, `Double`, or `Unit` for the
  result). `@Intrinsic("exit")` ends the current VM run with the given status. These bindings are
  mutually exclusive. Use direct calls and wrap them in Kit functions to pass them as values.

A non-null `kit.native.NativeBuffer` parameter passes a borrowed pointer to its bytes.
Declare the parameter as `NativeBuffer?` when C accepts `NULL`.
C must respect the allocation bounds and must not free the pointer. Passing a closed
buffer raises `IllegalStateException` before C runs.

Use `buffer.copyFrom(source, offset)` and `buffer.copyInto(destination, offset)`
to copy an entire byte array to or from native memory. The offset is measured in
bytes from the start of the native buffer. Both operations check the full range
before copying.

`NativeBuffer.fromCString(text)` copies UTF-8 bytes and adds a trailing NUL, included
in `size`. Embedded NULs raise `IllegalArgumentException`. After a C call,
`try buffer.readCString()` copies through the first NUL (excluding it), reporting
`UnterminatedCString` if no terminator fits within the buffer and Kit string length
limit, or `InvalidUtf8` for malformed text. Close the buffer when done. The copied
string stays valid after close.

Use `kit.native.NativePtr<T>` for opaque C resources. The type argument distinguishes
handles at compile time. An ordinary Kit class can serve as the tag.

```kotlin
class SessionTag

@C("session_lookup")
external fun lookup(id: Int): NativePtr<SessionTag>?

@C("session_status")
external fun status(session: NativePtr<SessionTag>): Int
```

Pointer results must be nullable. C `NULL` becomes Kit `null`. Parameters may be
nullable or required. Each non-null result gets a fresh wrapper, so reference identity
compares wrappers. The wrapper neither owns the resource nor keeps it alive. Follow
the C library's lifetime rules and never use a handle after its resource is freed.

When a C function transfers ownership to Kit, adopt its result exactly once with
`NativeHandle<T>`. Supply the matching destructor in a lambda. For example, using
the session tag and status function above,

```kotlin
@C("session_create")
external fun createSession(): NativePtr<SessionTag>?

@C("session_destroy")
external fun destroySession(session: NativePtr<SessionTag>)

fun newSessionStatus(): Int {
    val pointer = createSession() ?: return -1
    val handle = NativeHandle.adopt(pointer, { p -> destroySession(p) })
    return handle.use { p -> status(p) }
}
```

- `use` returns the block's value and closes the handle on return or exception.
  A cleanup exception takes precedence and retains the original exception as
  its cause when possible.
- `ptr` borrows the live pointer. `close()` invokes cleanup at most once across
  aliases. `release()` returns the pointer and transfers cleanup to the caller.
- Either operation sets `isClosed`. Reading `ptr` or calling `release()` on a
  closed handle throws `IllegalStateException`. Repeated `close()` calls do nothing.
- Cleanup is explicit. The GC does not call the destructor. Never adopt borrowed
  pointers or use a saved pointer after destruction.

List static archives in the root app's `kit.toml`, in linker order. Paths are relative to
the manifest. Libraries may declare `@C` functions, and the app supplies their archives.

```toml
[native]
static_libs = ["native/libexample.a", "native/libsupport.a"]
```

For these projects, `kit build`, `kit run`, and `kit test` use the matching `kit-native/`
directory beside `kit`. It can include [Clang and LLD](../design/c-interop.md#native-toolchain-distribution)
or use the host C/C++ toolchain. The built executable runs on its
own. `kit check` needs no linker. Match the [C ABI](../design/c-interop.md#4-c-abi-and-call-lowering)
exactly because the linker cannot check C function signatures.

## 2. Types, literals, operators

| Kit type | Notes |
|---|---|
| `Int`, `Long`, `UInt`, `ULong`, `Double` | Arithmetic, bit ops (`and or xor shl shr ushr inv()`). **No `Float`.** |
| `Int8`, `Short`, `Byte`, `UShort` | Narrow ints: comparisons & conversions only, **no arithmetic**. `Byte` (`UInt8`, `UByte`) is unsigned, 0..255: the raw byte. `Int8` is −128..127. |
| `IntN`, `UIntN` | Widths 1 to 63; no generics or boxing. See below and [checked casts](#checked-integer-casts). |
| `Boolean`, `Char` | `Char` is 32-bit Unicode scalar (`.code`, `.toInt()`, `Int.toChar()`). |
| `String` | Immutable UTF-8 bytes; `.length` is **byte count**; use `.byteAt(i)` (no `s[i]`). |
| `C` (class), `Array<T>`, `ImmutableArray<T>`, `ReadOnlyArray<T>` | Non-null references. See [§11](#11-arrays--collections). |
| `Any` | Root trait of every class and the supertype of every reference type. See [§14](#14-key-gotchas-especially-if-you-know-kotlin). |
| `T?` | Nullable ref (`Node?`) or unboxed optional (`Int?`, `Point?`, `T?`). |
| `(P...) -> R`, `((P...) -> R)?` | First-class closure type. |
| `(x: Int, y: Int)` | Named immutable tuple (structural `==`/hash, no `===`). |
| `Unit`, `Nothing` | `Unit` = void (cannot be a type arg); `Nothing` = `return`/`break`/`continue`/`throw`/`null!!`. |

The fixed-width names `Int16`, `Int32` and `Int64` denote `Short`, `Int` and
`Long`. `UInt16`, `UInt32` and `UInt64` denote `UShort`, `UInt` and `ULong`.
`Int8` is the signed 8-bit type. `UInt8`, `Byte` and `UByte` are one unsigned
8-bit type. Every spelling of a type gives the same type in overloads, arrays and
generic arguments. Diagnostics say `Int8` and `UInt8` for the 8-bit types and use
the shorter names for the others. Conversion methods follow the type names:
`(-1).toInt8()` is −1, while `(-1).toByte()`, `toUInt8()` and `toUByte()` give 255.

Converting a `Double` to an integer truncates toward zero and saturates, and NaN becomes 0.

**Primitives are values.** `Int?` is stored inline and has no identity (`===` is rejected on
primitives and tuples). A primitive converts to `Any` only by boxing (see §14). Std declares each
primitive as a class (`class Int { fun toString(): String = ... }` in `std/kit/core/Conversions.kit`),
so `toString()`, `hashCode()` and `equals()` are ordinary methods; only std can declare such a class.

Nonstandard widths from 1 to 63 are types of locals, fields, parameters,
results, top-level properties and lambda captures, including nullable ones
(`IntN?`, `UIntN?`). Each width is a distinct type, also across modules and in
overloads: `f(UInt3)`, `f(UInt4)` and `f(UInt8)` are three functions.
A signed `IntN` ranges from −2^(N−1) through 2^(N−1)−1. A `UIntN` ranges from
0 through 2^N−1. Widths 8, 16, 32 and 64 keep the standard rules above.

```kotlin
val opcode: UInt3 = 7
val next = opcode + 1          // UInt3, wraps to zero
val delta = truncate<Int3>(7)  // low three bits interpreted as signed, −1
val result: Int = delta.toInt()
```

Literals must fit. Use the same type for both operands of comparisons and
arithmetic. Each addition, subtraction, multiplication, signed negation,
increment and decrement wraps at the declared width. Bitwise `and`, `or`,
`xor` and `inv()` operate on that width. `truncate<T>(n)` explicitly converts
an integer to an integer type, retaining the low bits and extending negative
inputs with sign bits when widening.

Division rounds toward zero. A nonzero remainder has the sign of the
dividend. The minimum signed value divided by −1 wraps to itself with
remainder zero. Both `/` and `%` throw `ArithmeticException` for a zero divisor.

For a constrained width N, `shl`, `shr` and signed-only `ushr` take an `Int`
count reduced modulo N into 0 through N−1. For example, shifting by −1
means shifting by N−1. Left shifts discard bits beyond N. Right shifts
extend the sign for signed `shr` and fill with zeros for unsigned `shr` and
signed `ushr`. The result keeps its original type.

```kotlin
val x: Int3 = -2       // bits 110
val a = x shr 1        // -1 (111)
val b = x ushr 1       //  3 (011)
val c = x shl 3        // -2 (110)
```

A width is stored as the smallest same-signed integer of 8, 16, 32 or 64 bits:
`Int13` takes two bytes aligned to two, `UInt33` eight.

```kotlin
struct Pixel(val red: UInt5, val green: UInt6, val blue: UInt5)   // 3 bytes

fun next(x: UInt3): UInt3 = x + 1
fun sign(x: Int) = truncate<Int3>(x)          // an inferred width result
```

A width has no generic representation or run-time type. These are errors:

- a type argument (`List<UInt3>`, `Cell<Int9?>`, a tuple component, or `T`
  inferred as a width) and an array element (`Array<Int13>`, `arrayOf(x)`);
  a function type that names a width is excluded too. A concrete struct holding
  widths is an ordinary element: `List<Pixel>` and `Array<Pixel>` work.
- boxing to `Any`, and `is`, `as` or `when` with a width target from `Any`
- `external` parameters and results
- `asRef` byte views of a struct holding widths, and a `@FieldOffset` overlap
  with such a field
- ranges and string templates: convert first (`x.toInt()`)

A nullable width local works like an `Int?`: compare it with `null` or a
literal, smart-cast it, or use `?:`, `!!` and `?.` (`x?.toInt()`).

```kotlin
val dec = 1_000_000                 // Int (or Long if > Int range)
val big = 42L; val u = 10u; val ul = 10uL; val hex = 0xFF; val bin = 0b1010
val d = 2.5e-3; val c = '€'

// No implicit numeric widening, but untyped integer literals adapt to the other operand:
val x: Long = 10L
val y = x + 1                       // OK (literal adapts)
val z = x + dec.toLong()            // explicit conversion required between variables

// Comparison chains (middle operand evaluated once; one direction only):
if (0 <= dec < 100) { ... }

// Tuples & destructuring (locals only):
val p: (x: Int, y: Int) = (3, 4)    // field names inferred from expected type
val (px, _) = p                     // positional destructuring; `_` skips
val q = (x = 3, y = 4)
```

### Checked integer casts

`n as T` converts an integer to another integer type only if the mathematical
value fits, and otherwise throws `ArithmeticException` ("integer value out of
range for UInt3"). `n as? T` gives `null` then. `T` is a constrained width or a
standard integer type, and `n` has any non-nullable integer type.

```kotlin
val n = 8
val a = n as? UInt3             // UInt3?, null: 8 is outside 0..7
val b = n as UInt4              // UInt4, 8
val c = -1 as? UInt64           // ULong?, null: no bit reinterpretation
val d = b as? Int4 ?: -8        // Int4, -8: 8 is above 7
```

Numeric enum operands convert through their backing values. Use `as?` for an optional result such as
`UInt3?`. An `Any` operand with a standard target tests the type of the box (`x as Int`). An operand
that a smart cast has made an integer converts its value:

```kotlin
if (a is Int) {                 // a: Any
    val x = a as UInt8          // checked conversion of the Int
    val y = a as? UInt3
}
```

**Tuples.** A tuple type has two or more named fields, and field names are part of the type:
`(x: Int, y: Int)` and `(w: Int, h: Int)` are unrelated. A value is written `(x = 1, y = 2)`, or
`(1, 2)`, which takes its names from the expected type. Without an expected type, `(1, 2)` is an
unnamed tuple that can only be destructured or compared. Tuples are immutable, compare and hash by
contents, and have no identity. `val (a, b) = t` and `var (a, b) = t` declare locals only, not
top-level properties, `for` variables or lambda parameters. A tuple holding a struct prints the
struct's type name.

**Type aliases.** `type Name = Type` is another name for `Type`, not a new type. Aliases are
top-level, may be `private` or `internal`, may refer to each other without cycles, and have no type
parameters.

### Operators

Loosest to tightest:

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

Arithmetic and comparison need two operands of the same numeric type (literals adapt, see above).
Narrow integers support only `< <= > >= == !=`. `==` and `!=` work on any two values of the same
primitive type, or on references (structural for `String`). `===` and `!==` are identity.
`Double` follows IEEE 754 (`%` is `fmod`).

**Comparison chains.** `0 <= i < n` means `0 <= i && i < n`, with `i` evaluated once. Operands are
evaluated left to right, up to the first pair that fails. A chain goes one way, mixing only `<` with
`<=` or `>` with `>=`. Parentheses end a chain. `==` and `!=` do not chain: `a == b == c` is
`(a == b) == c`.

**Operator functions.** A member function declared `operator` is what an operator on its class,
struct, trait or object calls. An override of an operator is one. Overloads and generics resolve as
for a written-out call. An operator cannot be fallible.

| syntax | call |
|--------|------|
| `a + b`, `- * / %` | `a.plus(b)`, `minus`, `times`, `div`, `rem` |
| `-a`, `+a`, `!a` | `a.unaryMinus()`, `a.unaryPlus()`, `a.not()` |
| `a += b`, `-= *= /= %=` | `a.plusAssign(b)` (returns `Unit`; works on a `val`), else `a = a.plus(b)` |
| `a < b`, `<= > >=`, chains | `a.compareTo(b)` returns `Ordering`, tested against `Less`, `Equal` or `Greater` |
| `x in a`, `x !in a`, `in a ->` in `when` | `a.contains(x)` (returns `Boolean`; `x` is evaluated first) |
| `a[i]`, `a[i, j]` | `a.get(i, j)`, any number of indices |
| `a[i, j] = v` | `a.set(i, j, v)` |
| `a[i] += v`, `a[i]++` | `get`, then `set`; receiver and indices are evaluated once |
| `a(x, y)` | `a.invoke(x, y)` |

If a type has both `plus` and `plusAssign`, `+=` on a `var` is ambiguous (by name: the argument type
is not considered). `String + String` and primitive arithmetic are built in. Not supported: `++`
and `--` on objects (`inc`, `dec`), ranges of objects (`rangeTo`), `iterator` and `componentN`.

## 3. Strings & templates

```kotlin
val s = "hi $name, next=${n + 1}, literal=\$1"  // unbounded T not allowed in templates

// Raw strings (""" or more quotes): no escapes; $ prefix enables templates:
val raw = """
    C:\tmp "$5"
    """                             // closing indent stripped from every line
val tmpl = $"""
    Hello $name, total = ${n * 2}
    """
val multi = $$"""
    { "$schema": "x", "val": $${n} }
    """                             // needs $$ to interpolate
```

- **Escapes** in `"..."`: `\n`, `\t`, `\r`, `\b`, `\'`, `\"`, `\\`, `\$`, and `\uXXXX` (including
  surrogate pairs). Bytes must be valid UTF-8.
- **Templates**: `"$name"` and `"${expression}"`. A part can be a `String`, a primitive or a reference
  (its `toString()`); nullable references and `null` become `"null"`. An unbounded `T` cannot be used.
  Parts are evaluated left to right. Write `\$` for a literal `$` before a letter, `_` or `{`.
- **Raw strings** open and close with the same number (three or more) of quotes, so the text may hold
  shorter runs of quotes. There are no escapes. A `$` prefix makes a template: the number of `$` in the
  prefix is the number that starts a hole, and shorter runs are text (in `$"""`, `$$name` is `$` then
  `name`'s value).
- One-line raw strings cannot start or end with a quote. In a multi-line raw string, only blanks may
  follow the opening quotes, and the closing quotes sit on their own line. The line breaks next to the
  quotes are not part of the value; leave an empty line before the closing quotes to end with `\n`.
- The whitespace before the closing quotes is removed from every line. Each line must start with
  exactly it (tabs and spaces differ); a blank line may have less. Interpolated values are inserted as
  they are. A CRLF line break in the source is `\n` in the value.

## 4. Null safety & smart casts

```kotlin
fun lenOrZero(s: String?): Int {
    if (s == null) return 0         // smart-casts `s` to String below
    return s.length
}

val a = node?.next?.value ?: -1     // safe call + elvis (`?:` may return/break/continue)
val b = maybeNode!!                 // throws NullPointerException if null
val n: Int? = 42                    // unboxed optional; ==, !=, when, templates work directly
if (n != null) { val m = n + 1 }    // smart cast works on local val/var (invalidated on reassign)
```

- Every reference type is non-null; `T?` allows `null`, and `null` is assignable to any `T?`.
- Member access and calls on `T?` need `?.`, `!!` or a smart cast. `a?.b` and `a?.m(...)` short-circuit
  to `null` and chain. `a!!` traps with a null reference error.
- Smart casts narrow a local `T?` to `T` after `x != null` or `x == null`, in `&&`/`||`, after
  `if (x == null) return`, `x ?: return`, `x!!`, in a subjectless `when`, in `while (x != null)`, and
  after assigning a non-null value. Reassigning the variable, or assigning it anywhere in a loop,
  invalidates the smart cast. A captured `var` gets no smart cast.
- `a ?: b` gives `a` if non-null, otherwise `b` (which may be `return`, `break`, `continue` or `throw`).
- Nullable primitives (`Int?`, `Boolean?`, `Char?`, ...) are inline values. They need a null test, `!!`
  or `?:` to be used as the primitive; `==`, `!=`, `when` and templates take them directly.
- The runtime contract for nullable and non-null types (exact identity, checked reads) is in
  [nullability.md](nullability.md).

## 5. Control flow

```kotlin
val sign = if (x > 0) 1 else if (x < 0) -1 else 0

val label = when (val k = classify(x)) {        // subject optional; may bind `val`
    0, 1 -> "small"
    in 2..10 -> "mid"                           // ranges: `..`, `..<`, `downTo`, `step`
    else -> "other: $k"
}

// Exhaustive `when` (no `else` needed) on Boolean, enum class, and sealed trait (of classes and objects):
fun describe(s: Shape): String = when (s) {
    is Circle -> "r=${s.r}"                     // smart-cast to Circle
    is Rect -> "${s.w}x${s.h}"
}

for (i in 0..<n) { ... }
for (i in 10 downTo 0 step 2) { ... }
for (item in arr) { ... }
for (i in arr.indices) { ... }
while (cond) { ... }
```

- **`if` and `when`** are statements and expressions. As an expression, `if` needs an `else`, and
  `when` needs an `else` unless its arms are exhaustive: both `true` and `false` on a `Boolean`; all
  entries of an enum (plus `null` for `E?`); all subclasses of a sealed trait (an object case is
  `Name ->` or `is Name ->`). A `when` subject can be `Int`, `Long`, `Double`, `Boolean`, `Int8`,
  `Char`, `String`, an enum, or a nullable form of these, and can declare its value: `when (val y = f(x))`.
  A branch can list several conditions and use `in`/`!in`.
- **Ranges** (`a..b`, `a..<b`, `a downTo b`, each optionally with `step s`) have bounds of `Int`,
  `Long`, `UInt`, `ULong` or `Char`. A range is only a `for` iterable or the right side of `in`/`!in`
  (including `when` branches). `step` is not supported in `in` checks. A non-positive `step` throws
  `ArithmeticException`.
- **Loops** are `while` and `for` over a range, an array or `array.indices`; there is no `do { } while`
  (write `while (true) { ...; if (done) break }`). `break` and `continue` are unlabeled. `while (true)`
  with no `break` never completes, so a function ending in one needs no `return`.
- A local or a property must be initialized when declared (except `lateinit` properties). Parameters and
  `for` loop variables are read-only.
- Type inference for a local cannot start from a bare `null`.

## 6. Classes, constructor functions & inline arrays

Classes are **always final**: there is no class inheritance, and no `open`, `abstract`, `sealed class`,
`interface`, or `super`. Polymorphism and shared behavior come from traits (§7).

```kotlin
class Counter(val name: String, seed: Int) {    // `val`/`var` = property; plain = ctor-only param
    var count: Int = start(seed)                // initializers run in source order, before the object exists
    val double: Int = count * 2                 // sees params and EARLIER fields as plain values
    val isZero: Boolean get() = count == 0      // computed property
    lateinit var tag: String                    // non-null ref only; traps if read before set

    fun inc() { count++ }
    override fun toString(): String = "$name=$count"
    operator fun equals(other: Counter): Boolean = name == other.name && count == other.count
    override fun hashCode(): ULong = hashOf(name) * 31uL + count.toULong()
}
```

- Body members are `val`/`var` properties (stored, computed with `get()`/`set(v)`, or `lateinit var`)
  and `fun` methods. `override` marks an implementation of a trait member, and nothing else.
- In a method, `this` is the receiver. Its members, including those a trait provides, can be used
  unqualified.
- A class with a `(...)` primary constructor declares `val`/`var` parameters as properties. Plain
  parameters are visible only to property initializers.
- `equals` and `hashCode` for a class are declared as `operator fun equals(other: Self): Boolean` with
  `override fun hashCode(): ULong`. The compiler generates `equals(Any)` from the first one.

### Nothing sees a partly built object

There are no `init` blocks (`init { }` is a compile error). A field initializer, like a `constructor fun`
body, has no `this`: it sees the constructor and trait parameters, the fields declared *before* it (as
plain values) and top-level declarations. It cannot use `this`, the class's methods or computed
properties (even abstract ones), or a lambda capturing them; reading a later field is an error. The
diagnostic reads "'greet' is a member of 'Person' and cannot be used while it is constructed".

A primary constructor is sugar for `constructor fun new(params): C = C { field = <initializer>, ... }`:
parameters, trait arguments and initializers are evaluated in source order (the traits' fields first),
then the object is allocated and each field stored once. Code that needs `this` after construction
goes in a `constructor fun` (`val c = C { ... }; register(c); return c`).

### Constructor functions and object literals

A class or struct can declare `constructor fun`s instead of a primary constructor. The fields are then
declared in the body. A `constructor fun` can build an object with a literal, call another
constructor, or return an existing instance:

```kotlin
class Person {
    val name: String
    var age: Int = 0                            // has default -> optional in literal

    constructor fun new(name: String): Person = Person { name }          // shorthand: name = name
    constructor fun parse(name: String, age: Int): Person? {
        if (age < 0) return null                // fails before allocating
        return Person { name = name, age = age }
    }
}
val p1 = Person("Ada")                          // `Person(...)` calls `new`
val p2 = Person.parse("Bob", 30)                // named constructor on the type
val b  = Box<Int>.of(1)                         // generic named constructor (args also inferred)
```

- Declare the return type as `C` or `C?`, optionally with an explicit (`E!`) or inferred (`!`) error
  set. For example, `E!C?` can return an instance, return null for absence, or report an error.
- `Person { ... }` is an object literal only inside a `constructor fun` of `Person`. Elsewhere it is a
  call with a trailing lambda. Entries are separated by commas or newlines; a trailing comma is allowed;
  `{}` is an empty literal.
- Entries are `field = value`, the shorthand `field`, and a trait argument `Named(raw)`. The values are
  evaluated first, in the order written; then the initializers of the fields left out (the traits'
  first). Only then is the object allocated and every field stored once.
- A field with no initializer must be set by every literal. A `lateinit var` or a field with an
  initializer may be left out.
- Each parameterized trait is given exactly once, as an entry of the literal (not in the supertype
  list), and its fields are set only through its parameters. Traits without parameters need nothing.
- A class with `constructor fun`s has no primary constructor, and an enum class cannot have any.
- A `constructor fun` has no `this`, and the members of its class are not in scope.
- Generic classes work as `Box(1)`, `Box<Int>(1)`, `Box.of(1)`, `Box<Int>.of(1)` and `Box.of<Int>(1)`.
  Type arguments are inferred from the arguments and the expected type.
- **Overloading.** Constructor functions of the same name may be overloaded, and are chosen like
  functions ([overloading.md](overloading.md)). A primary constructor cannot be overloaded: a class has
  at most one, and a class with `constructor fun`s has none.
- A struct writes its fields in the body (`@FieldOffset(n)` for an explicit layout) and has either
  `(...)` or constructor functions.

### Inline array fields

Flat primitive `Array<T>` / `ImmutableArray<T>` stored inside the object, one allocation:

```kotlin
class Blob {
    private inline val data: ImmutableArray<UByte>

    constructor fun ofSize(n: Int, fill: UByte): Blob =
        Blob { data = ImmutableArray<UByte>(n) { i -> fill } }           // runs in place, no closure

    constructor fun slice(src: ReadOnlyArray<UByte>, from: Int, len: Int): Blob =
        Blob { data = ImmutableArray<UByte>.copyOf(src, from, len) }     // also `.copyConcat(a, b)`

    fun size(): Int = data.size                 // only `.size`, `.lastIndex`, `[i]`, `for`, `.indices`
}
```

The source of an inline field is an array, or another object's own inline array. The field is given in
the object literal. Its lambda runs in place, with no closure.

### Context parameters

A function or method may take arguments the caller does not write. They are declared in
`context(name: Type, ...)` in front of it and are ordinary parameters in the body.

```kotlin
class Log(val prefix: String)

context(log: Log)
fun note(text: String) { println("${log.prefix} $text") }

context(log: Log)
fun both(a: String, b: String) {
    note(a)                       // `log` is passed on
    note(b)
}

fun main() {
    using val log = Log(">")      // provides Log from here to the end of the block
    both("x", "y")
}
```

**Providers.** The value of a context argument is, from the closest: a `using val` local or a
context parameter of an enclosing scope (lambda bodies see the surrounding ones), otherwise a
`using val` property of `this`, from the class before its traits.

```kotlin
class Emitter(private using val log: Log) {   // also in a class body, a struct or a trait
    fun emit() { note("field") }
}
```

- A provider matches by **exact** static type: to provide a trait, declare the local with the trait's
  type (`using val log: Logger = ConsoleLogger()`).
- One scope, and one class, can provide a type once. A `using` property needs a declared type.
  There is no `using var`, and top-level properties cannot be `using`.
- A call cannot write a context argument. To pass another value, provide it in an inner block.
- Operators, constructor functions, `external` functions and `main` take no context. A context type
  cannot use the function's type parameters. Function types have no context, so a lambda cannot
  take one.
- An override repeats the trait method's context parameters, in the same order.

**Overloads.** Declarations may differ only in their context. Those whose context is not provided are
left out, then the ordinary parameters decide as usual, and between equally specific ones the one
with more context parameters wins. So `context(log: Log) fun show()` is preferred to `fun show()`
where a `Log` is provided, and two that need different single providers are ambiguous where both
are. The order of context parameters does not tell declarations apart.

## 7. Traits & delegation

`trait` and `sealed trait` are the **only** mechanism for polymorphism and for sharing state or behavior.
Classes, objects and enum classes implement any number of traits. A struct cannot implement a trait yet.
A trait can extend other traits (`trait B : A`).

```kotlin
sealed trait Expr {
    val tag: String                             // abstract property (impl with val/var or get(), no `override`)
    var cached: Int = 0                         // stored trait field (each implementing class gets its own)
    private var dirty: Boolean = false          // scoped to this trait (no name clash across traits)

    fun eval(): Int                             // abstract method
    fun show(): String = "$tag=${eval()}"       // default method
    final fun evalCached(): Int {               // non-overridable helper; still dispatches overrides
        cached = eval()
        return cached
    }
    protected fun onEval() {}                   // callable in trait & implementors (`override fun onEval()`)
}

trait Named(rawName: String) {                  // trait parameter: visible in the trait's field initializers only
    val label: String = checkedLabel(rawName)   // a pure function of the arguments (top-level `checkedLabel` may `require`)
}

trait Sized(val size: Int, private var cap: Int)  // `val`/`var` parameter = parameter + stored field of that name

class Lit(val value: Int) : Expr, Named("lit") {
    val tag: String = "lit"
    override fun eval(): Int = value
}

// A class with `constructor fun`s passes trait arguments in its literal (a primary-constructor class: `: Named("lit")`);
// every parameterized trait exactly once, and its fields are set only through its parameters:
class Tagged : Named {
    val id: Int
    constructor fun new(raw: String, id: Int): Tagged = Tagged { Named(raw), id }
}

// Trait delegation (`: T by field`) — wrapper owns none of T's fields; overrides win:
class LoggingExpr(val inner: Expr) : Expr by inner {
    override fun eval(): Int {
        println("eval")
        return inner.eval()
    }
}

// Property delegation (`val`/`var x by delegate`) — calls `getValue()` / `setValue(v)`:
class Holder {
    var count: Int by BoxDelegate(0)            // struct delegate is stored inline
    val config by lazy { loadConfig() }         // kit.core.lazy: computed on first read
}
```

**Members.**
- Every trait member needs a type. Abstract methods have no body. A `final fun` has a body and is called
  directly; it still dispatches the overridable calls inside it. A `protected` member can be used in the
  trait and by its implementors, which write `override fun`.
- Properties are abstract (`val size: Int`), computed (`val isEmpty: Boolean get() = size == 0`), or
  stored (`var x: Int = 0`, `lateinit var t: String`). An abstract property is implemented by a stored
  `val`/`var` of the same name and type (a constructor parameter will do), or by `get()` and `set(v)`.
  No `override` is written.
- Each class that implements a trait with stored fields has its own copy of them. Two traits cannot both
  have a public stored field of one name, unless they share the trait that declares it. A `private` or
  `protected` field is scoped to its trait, so two traits can each have a `private var dirty`.
- **Parameters** (`trait Resource(path: String)`) are seen only by the trait's field initializers. A trait
  is initialized only through its parameter list, so initializers are pure functions of the arguments
  and may validate them (`checkedLabel` may call `require`). A trait has no `init` block and no
  `constructor fun`. A sub-trait does not pass arguments; the class must, in its supertype list or in
  its literal. The field initializers of a trait run before the class's own, the traits it extends first.
- **Defaults.** A method the class declares wins over any trait default. A sub-trait's declaration
  replaces the defaults of the traits it extends. Defaults from unrelated traits conflict, and the
  class or trait must override the method ("inherits more than one implementation of 'describe'").
- **Delegation.** `class C(val inner: T) : T by inner` forwards `T` and the traits it extends to a
  non-null field of type `T`: a primary-constructor `val`, or a body field with a declared type. `C`
  stores none of `T`'s fields and passes none of its parameters. What `C` declares (`override fun`) wins.
  `final` methods of `T` run with `this` the wrapper, so what they call reaches the wrapper's overrides.
  Several traits may be delegated (`: Reader by r, Writer by w`). A member two delegates provide must be
  overridden. Only a trait can be delegated, and not together with arguments (`T(x) by f`).
- **Property delegation.** `val x by D` and `var x by D` (optionally with `: Type`) call
  `D.getValue()` and, for a `var`, `D.setValue(v)`. The delegate lives in a hidden field of the object. A
  struct delegate is stored inline and changed in place; a class delegate is a reference. It cannot be
  combined with `=`, `get()`/`set()`, `lateinit` or `inline`.
- A `catch` can name a trait: it takes the exceptions that implement it. A `throw` takes a value of a
  trait type, which must be an `Exception`.

## 8. Structs (C#-style value types)

Structs are value types with a layout close to their bytes. Values are copied on assignment, argument
passing and return, and stored inline in locals, fields and `Array<S>`.

```kotlin
struct Point(var x: Int, var y: Int) {
    fun bump() { x++ }                          // mutates in place on stored place; copy on val/rvalue
}

struct Pair<A, B>(val first: A, val second: B)  // generic struct (sequential layout)

@StructLayout(LayoutKind.Explicit)
struct Header(
    @FieldOffset(0) val tag: UByte,
    @FieldOffset(2) var length: UShort,
)

var p = Point(1, 2)
p.bump()                                        // p.x == 2
ref var r = p                                   // reference to stored struct (cannot be rebound)
r.y = 9                                         // mutates p.y

val bytes = Array<UByte>(16)
ref var hdr = bytes.asRef<Header>(0)            // little-endian zero-copy view (bounds-checked)
hdr.length = 64u.toUShort()

val boxed: Any = p                              // boxes into ValueType; `boxed is Point`, `boxed as Point`
```

- **Fields** are the primary-constructor parameters (all `val` or `var`) or the body fields of a struct
  with `constructor fun`s. A field can be a primitive, a reference (`String`, a class, an array, a
  function), a struct, or an optional of these (`Int?`, `Point?`). A nested struct is stored inline, so a
  struct cannot contain itself. A struct body holds methods and, with constructor funs, the fields.
- **Writing needs a stored struct**: a `var` or `ref var` local, a `var` property, an `Array` element
  (`pts[i].x = 5`), a byte view, or `this` in a method. Assigning a field of anything else (a `val`, a
  parameter, a call result, an `ImmutableArray` element) is a compile error.
- A method called on a stored struct changes it. Called on a `val`, a parameter or a copy, it works on
  its own copy.
- **`ref var p = place`** refers to a stored struct: `p.x = 1` and `p = Point(1, 2)` write the place. It
  cannot be rebound.
- **Equality.** `==` (`a.equals(b)`) compares field by field, with NaN equal to NaN. `hashCode()` combines
  the field hashes, and `toString()` is the struct's name. A struct replaces them as a class does: with
  `operator fun equals(other: ItsName): Boolean`, `override fun hashCode(): ULong` and
  `override fun toString()`. Collections and nested structs use them without boxing.
- **Boxing.** A struct converts to `Any` or `ValueType` by copying into a hidden class `Point.__box`.
  The box answers `equals`, `hashCode` and `toString` as the struct does, and equals only a box of an
  equal value of the same struct. `a is Point` tests it, and `a as Point` or a smart cast copies the
  value out. `==` between an `Any` and a struct is an error (use `equals`), and a `T` cannot be
  converted.
- **Layout.** Sequential by default: each field aligned to its size, and the struct's size a multiple of
  its widest field. `Boolean` and `Int8` take 1 byte, `Short` 2, `Int` and `Char` 4, `Long` and `Double` 8.
  With `@StructLayout(LayoutKind.Explicit)`, each field gives its `@FieldOffset`. Fields may overlap,
  except a reference, which must sit at a multiple of 8 and overlap nothing.
- **Byte views.** `bytes.asRef<Header>(offset)` on an `Array<UByte>` is the struct stored there, in
  little-endian order, read and written in place. `val h = bytes.asRef<Header>(0)` copies it out;
  `ref var h = ...` does not. It traps if the struct does not fit in the array. A byte view cannot hold
  references.
- **Type arguments.** A struct can be a type argument (`ArrayList<Point>`, `HashSet<Point>`,
  `HashMap<Point, String>`) and part of a function type. Such a container stores copies: `val p = list[0]`
  is a copy, and `list[0].x = 1` is an error.
- **Lambdas.** A lambda captures a struct `val` by copying it into the closure, and a `var` by sharing it.
  A lambda cannot capture a `ref var`, or `this` in a struct method.
- **`Point?`** is an optional struct, stored inline and never boxed. It needs a null test, `!!`, `?.` or
  `?:` before it is used as a `Point`. In a writable place (a `var`, a `var` property, an `Array`
  element), its struct can be changed in place (`p!!.x = 1`, `p?.bump()`). `==`, `!=` and templates take
  it as it is. `T?` with a struct argument (`HashMap<K, Point>.get`) is one too.
- **Generic structs** (`struct Pair<A, B>`) get a sequential layout for each instantiation. Explicit
  layouts, bounds on type parameters, and generic methods of a struct are not supported.
- Not supported yet: struct supertypes and trait implementation, `readonly struct` and `ref struct`.
- **`ref` parameters** (not supported yet). `fun bump(ref x: Int)` passes a place by reference and the
  call marks it, `bump(ref n)`, as in C#; the callee can read and write it. This is parsed and formatted,
  and the checker rejects it. `ref` is contextual, so it remains usable as a name.

Open decisions for structs (boxed mutation policy, reified generics, the managed ABI) are in
[design/structs.md](../design/structs.md).

### Packed structs

```kotlin
@BigEndian
packed struct Header : Byte {
    @BitOffset(0) var opcode: UInt5
    var flags: UInt3
    @BitOffset(0) var raw: Byte
}
```

Packed structs store integers, booleans and numeric enums or flags as bit
fields. Both body and primary-constructor fields are supported. A boolean
takes one bit and a numeric enum uses its logical backing width. Alignment is
one byte. Bit offsets are absolute, and each unannotated field starts at the
previous field's end. The default bit order is `@LittleEndian`. Use
`@BigEndian` to number from the most significant bit in each byte. See the
[bit mapping](../design/numeric-types.md#packed-storage-and-manual-layout).

An optional standard unsigned backing type fixes the byte size. Otherwise,
the size covers the highest occupied bit, up to 4096 bytes. Fields may
overlap, but writable fields cannot alias immutable bits. A `ref var` may
refer to the whole stored packed struct. Bit fields cannot be borrowed by
ordinary reference.

Construction starts with zero bytes. Positional and named arguments run in
source order, followed by declaration defaults in field order. An explicit
argument suppresses any default that overlaps its bits. Two explicit
arguments cannot overlap, and two defaults cannot overlap. Zero-initialized
array elements skip defaults. The array stride is `sizeOf<P>()` bytes.

Writes preserve every unrelated bit, including unknown padding. Overlapping
views see the change immediately. Field updates are non-atomic. Equality
and hashing ignore padding, including when a value is boxed or used as a
map key. Declare a reserved field for bits that should count toward equality.

```kotlin
var h = Header(opcode = 17, flags = 5)          // raw == 0x8d
h.raw = 0xff                                   // opcode == 31, flags == 7
h.flags++                                      // wraps to 0, raw == 0xf8

val bytes = Array<Byte>(sizeOf<Header>().toInt())
ref var view = bytes.asRef<Header>(0)
view = h                                       // copies all bytes, including padding
buffer.copyFrom(bytes, offset)                  // write to an open NativeBuffer
buffer.copyInto(bytes, offset)                  // read back into the same view
```

`asRef` aliases a mutable byte array at a checked byte offset. The native
buffer operations copy exactly the array length at a `Long` byte offset.
After editing the view, call `copyFrom` to write the changes back.

### Scoped types

A `scoped struct` or `scoped class` lives in the stack frame that made it, with no GC allocation.

```kotlin
scoped class Counter(var count: Int, val name: String) {
    fun bump() { count++ }
}

fun add(c: Counter, n: Int) { c.count += n }   // the caller sees the change

fun main() {
    val c = Counter(0, "hits")
    val same = c             // the same object
    add(same, 2)
    c.bump()                 // c.count is 3
}
```

A scoped struct is a value: `var other = s` copies it. A scoped class is a reference to one
object. Both are declared like structs: fields are `val`/`var` constructor parameters, with no body
properties or `init`.

They can be a local, a parameter and a method receiver. They cannot be a global, result
(including `constructor fun`), array element, type argument, part of a tuple or function type,
converted to `Any` or a trait, printed directly (call `toString()`), or passed to native code. They
have no `equals` or `hashCode`. Only a scoped class can be a field (of a scoped class, a
[link](#arenas)), be `T?`, or be compared: `==` and `===` both test identity. A `var` of a scoped
class holds parameters, arena objects and what their links lead to, not objects made in the frame.

A function that holds a scoped struct, or constructs a scoped object in its frame, is compiled by
the baseline JIT only, without inlining or SSA optimization. `scoped` is contextual, so it remains
an ordinary name elsewhere.

### Scoped parameters

`scoped` on a parameter of a function type promises that the function value does not outlive the
call. The body may only call it, or pass it to another `scoped` parameter: it cannot be stored,
returned or captured by a lambda that is not itself passed to a `scoped` parameter.

A lambda written directly as the argument of a `scoped` parameter may capture objects of a
`scoped class`. It cannot capture a `scoped struct` or another `scoped` function value.

```kotlin
val total = Counter(0, "sum")
list.forEach { total.count += it }   // `forEach` takes a `scoped` action
val f = { total.count }              // error: this lambda may outlive `total`
```

```kotlin
fun twice(scoped f: (Int) -> Int, x: Int): Int = f(f(x))

trait Walker {
    fun walk(scoped visit: (Int) -> Unit)   // every override must say `scoped` too
}
```

An override may add `scoped` where the trait has none.

### Arenas

`kit.memory.Arena` is a fixed block of memory outside the collected heap. A `scoped class` object
whose constructor call is written inside `arena.scope { }` is allocated there, and all of them are
freed together when the braces are left, however they are left.

```kotlin
import kit.memory.Arena

val arena = Arena(1L shl 20)      // capacity in bytes; it never grows
var sum = 0
arena.scope {
    for (i in 0..<1000) {
        val c = Counter(i)        // in the arena
        sum += c.count
    }
}                                 // gone; the next scope reuses the memory
```

- The class must hold no references (no `String`, array, class or function fields) and be
  non-generic. Links to scoped classes are not references in this sense.
- `scope` returns nothing: a result leaves through a `var` declared outside. `try` works inside it.
- A full arena panics with "arena exhausted".
- Constructions written in the braces use the arena, including those in lambdas passed on to `scoped`
  parameters. A function called from the block uses it too when what it makes has to outlive the call:
  see [functions that allocate](#functions-that-allocate).
- An object cannot be returned or stored outside the arena, so nothing can point into it afterwards.

**Links.** A field of a scoped class may have the type of a scoped class, such as `Node?`. A class
with such a field can only be constructed inside `arena.scope { }`.

```kotlin
scoped class Node(val value: Int, var next: Node?)

fun sum(head: Node?): Int {
    var cur = head
    var total = 0
    while (cur != null) {
        total += cur.value
        cur = cur.next
    }
    return total
}

arena.scope {
    var head: Node? = null
    for (i in 1..10) head = Node(i, head)
    println(sum(head))           // 55
}
```

A link joins only two objects of the same region, so nothing can point at a shorter-lived object.
One region is what a single function body or lambda constructs; another is what is reached from
one parameter. So `a.next = a.next?.next` compiles, but linking two parameters does not, and
neither does linking an object made in the braces with one from outside them or from a lambda
nested inside them. A lambda cannot capture a `var` of a scoped class.

#### Arrays in an arena

`ScopedArray<T>` is an `Array<T>` that lives in an arena: the same indexing, `size`, `indices`, `for`
loop and bounds checks. Its length is fixed when it is made.

```kotlin
scoped class Vertex(val id: Int, var edges: ScopedArray<Vertex?>)

arena.scope {
    val squares = ScopedArray<Int>(10) { i -> i * i }
    val ring = ScopedArray<Vertex>(4) { i -> Vertex(i, ScopedArray<Vertex?>(1)) }
    for (i in ring.indices) ring[i].edges[0] = ring[(i + 1) % ring.size]
    val grid = ScopedArray<ScopedArray<Double>>(3) { i -> ScopedArray<Double>(3) }
}
```

- `T` is a non-null number, `Boolean` or `Char`, a scoped class or another `ScopedArray`, the last two
  nullable or not. It cannot hold references into the GC heap.
- `ScopedArray<T>(n)` starts with zeros, `false` or `null`, so a non-null scoped element needs the
  initializer form, `ScopedArray<T>(n) { i -> ... }`. The initializer must be written as a lambda there.
- It is a scoped value like a scoped class object: it cannot leave its arena, a function can return one
  it makes (see below), a class can have a field of it, and its elements follow the rule for links.
- It is not an `Array<T>`: std functions on arrays do not take it, and it has no read-only views.

#### Functions that allocate

A function takes its caller's arena when an object or `ScopedArray` it constructs leaves it: it is returned,
or linked to a parameter's object. Constructing a class with links, or calling a function that takes the arena, does so too.
Nothing is written for this.

```kotlin
scoped class Node(var left: Node?, var right: Node?)

fun build(depth: Int): Node =
    if (depth == 0) Node(null, null) else Node(build(depth - 1), build(depth - 1))

arena.scope { val tree = build(10) }    // all 2047 nodes are in the arena
```

- Call it inside `arena.scope { }`, or from a function that can itself take the arena.
- In such a function every construction outside its own `scope` braces uses the arena, temporaries included.
- `main`, tests, trait methods, generic, fallible and `constructor fun` functions cannot take an arena,
  nor can a function of a generic class. They allocate only inside braces of their own.
- A scoped class result must be a new object or come from a parameter. The compiler infers which, and a
  result counts as living in that region at each call.
- A function that links two parameters, as in `a.next = b`, requires them to be in one region. This is
  checked at each call.

## 9. Objects & enums

```kotlin
sealed trait Expr { fun eval(): Int }
object Zero : Expr { override fun eval(): Int = 0 }  // `Zero` is a type and its only value
class Lit(val v: Int) : Expr { override fun eval(): Int = v }

private object Config {                              // top level only; `public` default, `internal`, `private`
    val host: String = "localhost"                   // `val`/`var` (stored or computed), `lateinit var`
    var retries: Int = checked(3)                    // initializers run on first use, once; no `this`, no own name
    fun url(): String = "http://$host"
}

fun f(e: Expr): Int = when (e) {
    Zero -> 0                                        // same as `is Zero`: an identity test, smart-casts
    is Lit -> e.v
}
```

- An object is a class with one instance. Its name is both its type and its value. It has no constructor,
  type parameters, `inline` property or `constructor fun`, and `Zero()` is an error. It may have traits
  (`: Trait`, `: Trait(args)`, `: Trait by field`) and methods.
- It is initialized on first use, trait fields first, then properties in source order. An object with
  nothing to initialize needs no check. `is` and `as` tests do not initialize it. An initializer has no
  `this` and cannot name the object (`'Config' cannot be used while it is constructed`).
- `toString()` is the simple name unless declared. `hashCode()` is the `String` hash of the
  module-qualified name, the same in every run. `equals` is identity unless `operator fun equals` is
  declared.
- `lateinit` cannot have the type of an object or of a one-entry enum. Arrays and fields of an object
  type store an ordinary reference.
- `error object Name` is an object that implements `Error` (§12).

```kotlin
enum class Op(val prec: Int) {
    Add(1), Mul(2);                             // `;` required before methods/properties
    fun isHigh(): Boolean = prec > 1
}
// Built-ins: `Op.Add.name`, `Op.Add.ordinal`, `Op.entries` (ImmutableArray<Op>)
```

- Each entry has `name` and `ordinal`, and `EnumName.entries` lists all entries in declaration order.
  `toString()` prints the entry's name.
- Entries are built in order, on first use of any entry. An entry's arguments can name only earlier
  entries. The rest of the initializer cannot name the enum's entries, `name`, `ordinal` or any member.
- `when` over an enum (or `E?` with `null`) needs no `else` when all entries are listed.

### Numeric enums and flags

```kotlin
enum Opcode { Add, Sub, Mul, Div }                // inferred UInt2
enum Operation : UInt2 { Add, Sub, Mul }
enum flags Permission : UInt3 { Read, Write, Execute }
enum flags Status : Byte { Ready = 0x01, Busy = 0x02, Error = 0x80 }

enum Sign : Int8 {
    Negative = -1, Zero, Positive;
    fun isNegative(): Boolean = this == Sign.Negative
}

val op = 3 as? Operation                         // null
val raw: UInt2 = Operation.Mul.raw               // 2
val flags = Permission.Read or Permission.Execute
println(flags)                                   // Permission(0x5)
println(flags.inv())                             // Write
```

**Ordinary numeric enums are closed.** Only declared tags are valid. Implicit tags start
at zero and increase by one after each entry. An explicit integer backing may be signed
or unsigned. Negative tags require an explicit signed backing. Without a backing the compiler
infers the smallest unsigned width that fits. Entries must be distinct and fit the backing.
A semicolon separates entries from instance methods. The same rules for methods apply to
flags. Neither form takes type parameters, extra fields or constructors.

**Flags are open.** Every bit pattern of the unsigned backing is valid, including zero and
unknown bits. Each named flag must be a distinct nonzero single bit. Implicit flags start at
1 and shift left one bit from the preceding flag. Only flags support `or`, `and`, `xor`
and `inv()`. The result has the same flag type and inversion stays within the backing width.

Integer casts check the mathematical range and, for ordinary enums, membership. A failing
`as` throws `ArithmeticException` and `as?` returns `null`. Conversion methods such as
`op.toInt()` follow the backing integer's conversion rules. Equality and hashing use the raw
value. Printing uses the entry name, with hexadecimal fallback for unnamed flag combinations.

A `when` over an ordinary enum is exhaustive when it covers all declared entries. Flags
require every bit pattern or an `else` branch. Nullable subjects also need a `null` arm
or `else`.

Zero-initialized arrays require zero to be valid throughout the element. Otherwise supply
an initializer such as `Array<Month>(n) { Month.January }`. A packed field without a valid
zero needs an explicit value or default. Enums with gaps cannot be destinations of
`truncate`, participate in overlapping fields or be read through mutable byte views.
For a protocol that must preserve unknown tags, store a raw integer and decode it with `as?`.

## 10. Generics & lambdas

```kotlin
class Box<T>(var value: T)
fun <T : Expr> runAll(items: List<T>): Int { ... }      // upper bound (single trait)
// Generic methods on traits/classes: `fun <R> map(f: (T) -> R): ArrayList<R>`
// Generic type tests infer args from subject: `when (x) { is Ok -> ... }`

val add: (Int, Int) -> Int = { a, b -> a + b }
val dbl: (Int) -> Int = { it * 2 }                      // implicit `it` for 1-arg lambda
val cb: ((Int) -> Unit)? = null
cb?.invoke(5)                                           // nullable fn call needs `?.invoke` or `!!`
list.filter { it > 0 }.map { it * 10 }                  // trailing lambda

// Lambdas capture `val`/params/`this` by value, `var` via shared heap cell.
// `return` inside a lambda returns from the lambda (no non-local return).
// Cannot capture `ref var` or `this` of a struct method.
```

- **Declarations.** Classes, traits and functions may declare type parameters. A bound is one trait or
  class (`<T : Expr>`). Bounds are not allowed on struct type parameters, and `T : Any` is rejected.
  Generic methods on classes and traits are allowed. An override declares the same type parameters with
  the same bounds.
- **Inference.** Type arguments come from the arguments and the expected type. A type test takes them
  from its subject: with `x: Outcome<List<Entry>>`, `x is Fail` and `when (x) { is Ok -> ... }` mean
  `Fail<List<Entry>>` and `Ok<List<Entry>>`. Each parameter must be determined by the subject. Otherwise
  the test is an error and nothing is guessed. With no subject, write the arguments.
- **Checking.** A generic declaration is checked once with its type parameters opaque: a `T` value
  supports only what its bound allows, plus `==`, `!=` and `hashOf`, which act as the type argument
  defines them.
- **Nullable `T?`** of an unbounded `T` means "`T` or absent" for any argument, reference, primitive or
  struct. On a `T?` only a null test, `!!`, `?:`, `==` and `hashOf` work, unless `T` has a bound.
- **`when` exhaustiveness** over a generic sealed trait needs every subclass covered for the subject's
  arguments. A generic subclass with a parameter the subject does not fix needs an `else`.
- **Function types** are `() -> Unit`, `(Int) -> Int`, `(x: Int, y: String) -> Boolean`, right-associative
  `(Int) -> (Int) -> Int`, and `((Int) -> Int)?`. They work in variables, parameters, properties, generic
  arguments, `is`/`as`, and `Array<(A) -> R>`.
- **Lambdas** may escape their scope. A single-parameter lambda with an expected function type and no
  `->` gets an implicit `it`. Trailing lambdas can follow the argument list or replace `()`. A lambda whose
  expected return type is `Unit` discards its value. `break` and `continue` cannot cross a lambda
  boundary. Function references (`::foo`) are not supported.

## 11. Arrays & collections

The library is split into packages; import the ones used. The full catalogue is in [stdlib.md](stdlib.md).

```kotlin
import kit.collection.*
import kit.core.*
import kit.io.*
import kit.text.*

val a = Array<Int>(4)                           // primitive arrays zero-initialized (unboxed)
val b = Array(4) { i -> i * i }
val c = arrayOf("x", "y")
val d = arrayOfNulls<String>(4)                 // Array<String?>
val imm: ImmutableArray<Int> = a.toImmutableArray()     // or a.unsafeFreeze() (no copy; drop `a`!)
val ro: ReadOnlyArray<Int> = imm                // supertype of Array<T> and ImmutableArray<T> (invariant)

val list = ArrayList<Int>()                     // List / MutableList / ArrayList
val reserved = ArrayList<Int>.withCapacity(10)  // empty, grows past 10 as needed
list.add(1)
val item = list.getOrNull(5)                    // null when out of bounds
val head = list.firstOrNull()                   // lastOrNull() also accepts an empty list
val stem = "file.kit".removeSuffix(".kit")          // removes one match, like removePrefix
val map = HashMap<String, Int>()                // Map / MutableMap / HashMap (`get` -> `Int?`)
val cached = map.getOrPut("x") { 42 }           // insert the computed value on a miss
val set = HashSet<String>()                     // Set / MutableSet / HashSet
val deque = ArrayDeque<Int>()                   // Deque / MutableDeque / ArrayDeque
deque.addLast(1)                                // addFirst/add/removeFirst/removeLast/...
val heap = PriorityQueue<Int> { a, b -> a < b } // min-heap ordered by "comes before"
heap.add(3)
val counts = Counter<String>()                  // frequency table; get -> 0 when absent
counts.add("x")
counts["y"] += 1
val grid = Grid<Int>(3, 2, 0)                   // fixed rectangular 2D grid
grid[1, 2] = 5                                  // bounds-checked get/set via [row, col]
val cell = grid[1, 2]
val sb = StringBuilder.withCapacity(16)         // initial capacity in UTF-8 bytes
val bb = ByteBuffer.withCapacity(8)             // empty, grows as needed
bb.putULong(42uL)
val n = readULong(bb.toImmutableArray(), 0)     // little-endian
bb.clear()                                      // reuse the allocation
```

- **Primitive arrays** are unboxed and zero-initialized: `Array<Int>(n)`, and likewise for `Long`,
  `Double`, `Boolean`, `Int8` and `Char`. Other element types need an initializer: `Array(n) { i -> ... }`,
  `Array<T>(n) { ... }` or `arrayOf(...)`. `Array<T>(n)` without an initializer is rejected when `T` is a
  non-null reference, including an object type and a struct that holds a reference. `arrayOfNulls<T>(n)`
  gives `Array<T?>`. Nullable primitive elements (`Array<Int?>`) are not supported.
- Members: `a[i]` (bounds-checked get and set; compound assignment and `++`/`--` on numeric elements),
  `size`, `lastIndex`, `for (x in a)`, `for (i in a.indices)`.
- **`ImmutableArray<T>`** has the same members, but cannot be written, and its contents never change.
  `a.toImmutableArray()` copies unless `a` is already immutable.
- **`unsafeFreeze()`** makes an `Array` immutable without a copy. It is unsafe: nothing stops a write
  through the old reference, and that write changes the "immutable" array. Use it only on an array you
  just built and drop.
- **`ReadOnlyArray<T>`** is the supertype of `Array<T>` and `ImmutableArray<T>`. Pass either where only
  reading is needed. It cannot be written or constructed. Its contents can still change if the object is
  an `Array`; `as Array<T>` gets the write access back then. `x is ImmutableArray<T>` tells them apart.
- `a.toArray()` copies any of the three into a new `Array`.
- Element types are invariant: a `ReadOnlyArray<String>` is not a `ReadOnlyArray<Any>`.
- Collections compare and hash by contents, so a mutable one must not change while it is a `HashMap`
  or `HashSet` key.

## 12. Error values & exceptions

Error values are expected, typed, checked failures. Exceptions are unchecked faults and bugs. The two
are separate ([errors.md](../design/errors.md)).

```kotlin
error object NotFound
error class BadInput(val line: Int, val msg: String)
error set LoadError = { NotFound, BadInput }            // structural union; smaller sets widen

fun load(path: String): LoadError!String {              // or inferred `!String`
    if (path.isEmpty()) return BadInput(0, "empty")     // return error directly on error channel
    val raw = try readFileText(path) catch {            // exhaustive `when`-style; implicit `ex`
        is NotFound -> return NotFound
        else -> return BadInput(0, "io error")
    }
    return raw
}

val text = try load("a.kit")                              // propagate to enclosing fallible fn
val opt: String? = try? load("a.kit")                     // error -> null (pairs with `?:`)
val must = try! load("a.kit")                             // throws UnhandledErrorException

// Error-polymorphic higher-order functions (`error E = {}` collapses `{}!T` to `T`):
fun <T, R, error E = {}> apply(x: T, f: (T) -> E!R): E!R = try f(x)
val res: Result<String, LoadError> = resultOf { try load("a.kit") } // store outcome as value
```

**Error values**
- `error object Name` is a singleton, `error class Name(...)` is a final class (no inheritance), and
  `error set Name = { A, B }` is a structural union. Nested sets flatten, and smaller sets widen
  automatically. Every error satisfies the root `Error` trait (`std/kit/core/Error.kit`).
- A fallible function declares `E!T`, or `!T` with an inferred set. A fallible call must be consumed:
  `try expr` propagates it, `try? expr` turns it into `null`, `try! expr` throws
  `UnhandledErrorException`, and `try expr catch { is NotFound -> ...; else -> ... }` matches it.
- Generic functions and types may take error-set parameters, `error E` or `error E = {}`. With `E = {}`,
  `{}!T` collapses to `T` (used by the `List` higher-order methods and `Result<T, error E>`).
- Error types and sets are ordinary values too: `val e: IoError`, `when (e) { ... }`.

**Exceptions**

```kotlin
require(n > 0, "n must be positive")                    // throws IllegalArgumentException
check(ready)                                            // throws IllegalStateException
throw IllegalStateException("bad").causedBy(prev)       // `throw` has type Nothing

val v = try {
    risky()
} catch (e: IndexOutOfBoundsException) {
    -1
} catch (e: Exception) {
    panic("unexpected: ${e.message}")                   // throws PanicException
}
fun later(): Int = TODO("write me")                     // Nothing: panics "not implemented: write me"; `TODO()` has no reason
                                                        // `kit todos` lists every TODO call (needs `import kit.core.*`)
                                                        // and every `// TODO: text` comment line (same as `TODO("text")`)
```

- `throw` takes a non-null `Exception` and has type `Nothing`. `try { } catch (e: T) { }` is an
  expression: the first clause whose class the exception is an instance of runs. A clause cannot name a
  generic class, or a class an earlier clause already covers. There is no `finally`.
- `Exception(message)` has `cause` (set with `causedBy`) and `stackTrace`. The compiler stores them: a class that
  implements `Exception` declares only `message`.
- Runtime faults are exceptions: `NullPointerException` (`!!`), `IndexOutOfBoundsException` (indexing,
  negative array length), `ClassCastException` (`as`), `ArithmeticException` (division by zero, a
  non-positive `step`, a checked integer cast out of range), and `PanicException` (`panic`).
  `IllegalArgumentException` and `IllegalStateException` come from `require` and `check`. A `String.substring`
  index inside a UTF-8 character throws `IllegalArgumentException`; an index or range out of bounds throws
  `IndexOutOfBoundsException`.
- Stack overflow and out of memory cannot be caught. An uncaught exception ends the program with its
  message and a stack trace, one line per call, innermost first: `  at NAME (FILE:LINE:COLUMN)`.
  When the compiler inlines an inline-array constructor and its initializer lambda, their frames
  may be absent from the trace. This applies to same-module calls and to `String.create`.

## 13. Tests (`kit test`)

```kotlin
@Test
fun adds() {
    assertThat(1 + 1).isEqualTo(2)                      // std/test/Assert.kit (test builds only)
    assertThat(resultOf { try parseInt("x") }).hasError(InvalidNumber)
    val ex = assertThrows { arrayOf(1)[5] }
    assertThat(ex is IndexOutOfBoundsException).isTrue()
}
```

- A test is a top-level `@Test` function with no parameters or type parameters, returning `Unit`.
  `kit test [<file.kit...>|project]` runs the tests of the given files or the project in `.`. Each test
  runs in a fresh runtime, so globals start over. A test fails if it stops with a runtime error (a failed
  assertion is a `panic`) or calls `exitProcess`.
- `--filter TEXT` runs the tests whose package-qualified name contains `TEXT`. The exit code is 1 if a
  test fails or none is found.
- In a project, tests live in the `tests` directories (default `test/`) or in the root module's sources.
  Dependencies' tests are not run.
- Test builds (`kit test`, `--with-tests`) also see `std-test`, the `kit.test` package. Other programs,
  including `kit run` on loose files, do not. The assertion catalogue is in [stdlib.md](stdlib.md#kittest).

## 14. Key gotchas (especially if you know Kotlin)

Differences from Kotlin, and features that are not supported.

**Types and values**
- **No class inheritance.** No `open`, `abstract`, `sealed class`, `interface`, `super`, or class
  supertype. Use `trait` / `sealed trait` and `: T by field`.
- **No `typealias`.** Use `type Name = Type` (no type parameters).
- **No implicit numeric widening.** `Int + Long` is an error, so convert explicitly. An integer literal
  takes the type of the other operand (`l + 1` with `l: Long`, `d * 2` with `d: Double`, `x == 0` with
  `x: Long`).
- **Narrow ints** (`Byte`, `Short`, `UByte`, `UShort`, `Int8`) support comparisons and conversions, but no
  arithmetic.
- **Primitives are values.** `Int?` has no identity, and `===` is rejected on primitives and tuples.
- **`String`** is measured in bytes: `length` is the UTF-8 byte count, and `s[i]` is not supported.
- **`Any`** is the root trait: `equals`, `hashCode()` and `toString()` are plain trait methods, not `open`
  ones. `toString()` defaults to the class's simple name. A primitive converts to `Any` by boxing, and
  `a is Int`, `a as Int`, `when` and smart casts read it back. The box equals only a box of an equal
  value of the same type (`a.equals(1L)` is false for an `Int`). `a == 1` with `a: Any` is an error;
  write `a.equals(1)`. `T : Any` is rejected.
- **No universal `toString()`.** A template or `println` rejects a value whose type is an unbounded `T`.

**Equality and hashing**
- Declare value equality as `operator fun equals(other: Self): Boolean` together with
  `override fun hashCode(): ULong`. Not `Int`, and not `equals(Any?)`. The compiler generates `equals(Any)`
  from it, so it cannot be written by hand.
- `==` handles `null` itself and uses the `operator fun equals`. Values of unrelated types are unequal.
  Without it, classes and arrays compare by identity.
- There is no identity hash. Calling the inherited `hashCode()` stops the program with
  "hashCode() is not implemented for ...". A class used as a `HashMap` or `HashSet` key, or passed to
  `hashOf`, must override it. Arrays and function values cannot be keys. Enum entries hash by ordinal.
  A tuple, struct or `ArrayList` hashes its parts, so those need `hashCode()` too.

**Overloading and constructors**
- Overloads must return the same type or the same shape of a parameter ([overloading.md](overloading.md)).
- Primary constructors cannot be overloaded; constructor functions can (§6).
- A method cannot be named `init`.

**Not supported**
- `companion object`, nested objects, and `object : T { }` expressions.
- `init { }` blocks, `this` in initializers, and secondary constructors.
- Default and named call arguments.
- Function references (`::foo`), local functions, labels, non-local `return`, `break` and `continue`.
- `finally`, `Pair` (use a tuple), `Unit` as a type argument, and assignment through `?.`.
- `iterator`, `componentN`, `inc`/`dec` and `rangeTo` on objects; `Float`.
- Property `override`. An abstract trait property is implemented by name, without `override`.
- `ref` and `inout` parameters; `readonly` and `ref` structs; structs implementing traits.
- Compile errors that point at traits: `open`, `abstract`, `super`, a class supertype.

## 15. Diagnostics and grammar

### Diagnostics

Errors are reported as `file:line:col: error: message`. Columns count bytes from 1. The lexer and
parser recover at statement and declaration boundaries, and the checker keeps going after an error, so
one run reports many errors. An ill-typed expression gets an internal error type that suppresses
follow-up errors. When there are syntax errors, type checking is skipped. Expressions and blocks nested
more than 256 levels deep are rejected.

### Grammar

A sketch of the syntax. It omits annotations and some modifiers. The parser in
[compiler/syntax](../../compiler/syntax) is authoritative.

Lexical structure: `//` and nested `/* */` comments. Statements end at a newline or `;`.

```
file        := (packageDecl | importDecl | topDecl | ';')*
topDecl     := funDecl | classDecl | structDecl | traitDecl | objectDecl | enumDecl
             | errorDecl | aliasDecl | globalProp
aliasDecl   := 'type' IDENT '=' type
errorDecl   := 'error' ('object' IDENT | 'class' IDENT '(' [ctorParam (',' ctorParam)*] ')'
             | 'set' IDENT '=' '{' IDENT (',' IDENT)* [','] '}')
context     := 'context' '(' IDENT ':' type (',' IDENT ':' type)* [','] ')'
globalProp  := ('val' | 'var') IDENT [':' type] '=' expr
funDecl     := [context] ['external'] 'fun' ['<' typeParam (',' typeParam)* '>'] IDENT
               '(' [param (',' param)* [',']] ')' [':' type]
               (block | '=' expr | (no body, if 'external'))
classDecl   := ['sealed'] 'class' IDENT ['(' [ctorParam (',' ctorParam)* [',']] ')']
               [':' superEntry (',' superEntry)*] ['{' (member (NL | ';'))* '}']
structDecl  := ['packed'] 'struct' IDENT ['<' typeParam (',' typeParam)* '>']
               ['(' [ctorParam (',' ctorParam)* [',']] ')'] ['{' (member (NL | ';'))* '}']
traitDecl   := ['sealed'] 'trait' IDENT ['<' typeParam (',' typeParam)* '>']
               ['(' [traitParam (',' traitParam)* [',']] ')'] [':' type (',' type)*]
               ['{' (member (NL | ';'))* '}']
objectDecl  := ['error'] 'object' IDENT [':' superEntry (',' superEntry)*] ['{' (member (NL | ';'))* '}']
enumDecl    := 'enum' ['class' | 'flags'] IDENT ['(' ctorParam (',' ctorParam)* ')'] [':' type]
               '{' entry (',' entry)* [';' (member (NL | ';'))*] '}'
entry       := IDENT ['(' args ')'] | IDENT '=' expr
superEntry  := type ['(' args ')'] ['by' IDENT]          // `T(x)` passes trait arguments; `by` delegates
ctorParam   := ['val' | 'var'] IDENT ':' type
traitParam  := ['val' | 'var'] IDENT ':' type
member      := funDecl | constructorFun | prop
             | ['private' | 'internal' | 'protected'] ['lateinit'] ('val' | 'var') IDENT [':' type]
               ( '=' expr | 'by' expr | ['get' '(' ')' ('=' expr | block)] ['set' '(' IDENT ')' block] )
constructorFun := ['private' | 'internal'] 'constructor' 'fun' IDENT '(' params ')' ':' type
               (block | '=' expr)
objectLit   := IDENT ['<' type (',' type)* '>'] '{' [litEntry (',' litEntry)* [',']] '}'   // inside its constructor fun
litEntry    := IDENT ['=' expr] | IDENT '(' args ')'   // a field, its shorthand, or a trait argument
param       := IDENT ':' type
type        := (IDENT ['<' type (',' type)* '>']
             | '(' [[IDENT ':'] type (',' [IDENT ':'] type)*] ')' ['->' type]) ['?']
                                              // no '->': a tuple, all fields named
block       := '{' (stmt (NL | ';'))* '}'
stmt        := ('val' | 'var') IDENT [':' type] '=' expr
             | ('val' | 'var') '(' IDENT (',' IDENT)* ')' '=' expr
             | 'while' '(' expr ')' (body | ';')
             | 'for' '(' IDENT [':' type] 'in' expr ')' (body | ';')
             | expr [assignOp expr]           // no newline before assignOp
assignOp    := '=' | '+=' | '-=' | '*=' | '/=' | '%='
body        := block | stmt                   // a body of if/when/loops
expr        := binary(0)                      // Pratt, precedence table in §2
prefix      := ('-' | '+' | '!' | '++' | '--') prefix | postfix
postfix     := primary ( ('.' | '?.') IDENT [callArgs | lambda | callArgs lambda]
                       | callArgs [lambda] | lambda | '[' expr ']' | '!!' | '++' | '--' )*
callArgs    := '(' [expr (',' expr)* [',']] ')'
lambda      := '{' [([IDENT [':' type] (',' IDENT [':' type])*] '->')] (stmt (NL | ';'))* '}'
primary     := INT | LONG | DOUBLE | CHAR | STRING | 'true' | 'false' | 'null' | 'this'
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
`.`, `?.`, `?:`, `&&`, `||`, or `else` (after an `if` branch). An operator at the end of a line continues onto the
next line. Inside parentheses and brackets, line breaks never matter.
Postfix `(`, `[`, `!!`, `++` and `--` must be on the same line as their
operand.
