# Kit language quick reference

Concise, example-driven reference for Kit (`.kit`) syntax and semantics.
For deep details see [language.md](language.md), [structs.md](structs.md),
[nullability.md](nullability.md), and [overloading.md](overloading.md).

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

A bodyless, non-generic `external fun` binds to a runtime native by default.
`@Native("name")` overrides that name. `@C` selects a [bundled C symbol](../../src/native/bundled.c) or a symbol from a project archive
with matching scalar types (`Int`, `UInt`, `Long`, `ULong`, `Double`, or `Unit` for the
result). `@Intrinsic("exit")` ends the current VM run with the given status. These bindings
are mutually exclusive. Use direct calls and wrap them in Kit functions to pass them as values.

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

```k
class SessionTag

@C("session_lookup")
external fun lookup(id: Int): NativePtr<SessionTag>?

@C("session_status")
external fun status(session: NativePtr<SessionTag>): Int
```

Pointer results must be nullable. C `NULL` becomes Kit `null`. Parameters may be
nullable or required. Each non-null result gets a fresh wrapper, so reference identity
compares wrappers. The wrapper neither owns the resource nor keeps it alive. Follow
the C library’s lifetime rules and never use a handle after its resource is freed.

When a C function transfers ownership to Kit, adopt its result exactly once with
`NativeHandle<T>`. Supply the matching destructor in a lambda. For example, using
the session tag and status function above,

```k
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

List static archives in the root app’s `kit.toml`, in linker order. Paths are relative to
the manifest. Libraries may declare `@C` functions, and the app supplies their archives.

```toml
[native]
static_libs = ["native/libexample.a", "native/libsupport.a"]
```

For these projects, `kit build`, `kit run`, and `kit test` use the matching `kit-native/`
directory beside `kit`. It can include [Clang and LLD](../design/c-interop.md#native-toolchain-distribution)
or use the host C/C++ toolchain. The built executable runs on its
own. `kit check` needs no linker. Match the [C ABI](../design/c-interop.md#4-c-abi-and-call-lowering-stage-1)
exactly because the linker cannot check C function signatures.

## 2. Types, literals, operators

| Kit type | Notes |
|---|---|
| `Int`, `Long`, `UInt`, `ULong`, `Double` | Arithmetic, bit ops (`and or xor shl shr ushr inv()`). **No `Float`.** |
| `Int8`, `Short`, `Byte`, `UShort` | Narrow ints: comparisons & conversions only, **no arithmetic**. `Byte` (`UInt8`, `UByte`) is unsigned, 0..255: the raw byte. `Int8` is −128..127. |
| `IntN`, `UIntN` | Widths 1 to 63; no generics or boxing. See below and [checked casts](#checked-integer-casts). |
| `Boolean`, `Char` | `Char` is 32-bit Unicode scalar (`.code`, `.toInt()`, `Int.toChar()`). |
| `String` | Immutable UTF-8 bytes; `.length` is **byte count**; use `.byteAt(i)` (no `s[i]`). |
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

Numeric enum operands convert through their backing values. Use `as?` for an
optional result such as `UInt3?`. An `Any` operand with a standard target tests
the type of the box (`x as Int`). An operand that a smart cast has made an
integer converts its value:

```kotlin
if (a is Int) {                 // a: Any
    val x = a as UInt8          // checked conversion of the Int
    val y = a as? UInt3
}
```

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
do { val t = step() } while (t > 0)             // condition sees body locals
```

## 6. Classes, constructor functions & inline arrays

Classes are **always final** (no class inheritance, no `open`/`abstract`/`sealed class`, no `super`).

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

**Nothing sees a partly built object.** There are no `init` blocks (an `init { }` is a compile error). A field
initializer, like a `constructor fun` body, has no `this`: it sees the constructor/trait parameters, the fields declared
*before* it (as plain values) and top-level declarations, but not `this`, not the class's methods or computed
properties (even abstract ones), and no lambda capturing those; reading a later field is an error. A primary
constructor is sugar for `constructor fun new(params): C = C { field = <initializer>, ... }`: parameters and
initializers are evaluated in source order, then the object is allocated and each field stored once. Code that needs
`this` after construction goes in a `constructor fun` (`val c = C { ... }; register(c); return c`).

**Constructor functions & object literals** (alternative to primary constructor; can return `C`, `C?`, `E!C`, `!C`):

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

**Inline array fields** (flat primitive `Array<T>` / `ImmutableArray<T>` inside the object, 1 allocation):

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

**Operator functions** (`operator` is required):

```kotlin
class Grid {
    operator fun get(x: Int, y: Int): Int = ...         // g[x, y]; any number of indices
    operator fun set(x: Int, y: Int, v: Int) { ... }    // g[x, y] = v, g[x, y] += v
    operator fun contains(v: Int): Boolean = ...        // v in g, v !in g
    operator fun plus(o: Grid): Grid = ...              // also minus times div rem; g += o
    operator fun plusAssign(v: Int) { ... }             // g += v
    operator fun unaryMinus(): Grid = ...               // also unaryPlus, not
    operator fun compareTo(o: Grid): Int = ...          // < <= > >=
    operator fun invoke(i: Int): Int = ...              // g(i)
}
```

## 7. Traits & delegation

`trait` and `sealed trait` are the **only** mechanism for polymorphism and shared state/behavior.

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
}
```

## 8. Structs (C#-style value types)

Copied on assignment, call, and return. Stored inline in locals, fields, and `Array<S>`. Cannot implement traits yet.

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

An object has no constructor, type parameters or `inline` property, and is never called (`Zero()` is an error).
Traits work as for classes (`: Trait`, `: Trait(args)`, `: Trait by field`). Unless declared, `toString()` is the
simple name and `hashCode()` an FNV-1a hash of the module-qualified name. Initialization is lazy; `is` tests do
not trigger it. An initializer has no `this` and cannot name the object itself (`'Config' cannot be used while it is
constructed`). `lateinit` cannot have the type of an object or a one-entry enum.
`error object` (§12) is an object too.

```kotlin
enum class Op(val prec: Int) {
    Add(1), Mul(2);                             // `;` required before methods/properties
    fun isHigh(): Boolean = prec > 1
}
// Built-ins: `Op.Add.name`, `Op.Add.ordinal`, `Op.entries` (ImmutableArray<Op>)
```

Entries are built in order on first use. An entry's arguments can name earlier entries only; the rest of the
initializer cannot name the enum's entries.

### Numeric enums and flags

```kotlin
enum Opcode { Add, Sub, Mul, Div }                // inferred UInt2
enum Operation : UInt2 { Add, Sub, Mul }
enum flags Permission : UInt3 { Read, Write, Execute }
enum flags Status : Byte { Ready = 0x01, Busy = 0x02, Error = 0x80 }

val op = 3 as Operation                          // valid unnamed value
val raw: UInt2 = op.raw
val flags = Permission.Read or Permission.Execute
println(flags)                                   // Permission(0x5)
println(flags.inv())                             // Write
```

The backing type is an unsigned integer. Each declaration has at least one entry
and takes no type parameters. Implicit enum tags start at zero and increment from
the previous entry. Implicit flag masks start at 1 and shift left one bit from
the previous entry. Use `= expression` for an explicit unsigned integer constant.
Flags must name distinct nonzero single bits. The compiler infers the smallest
width that covers the declared values when the backing type is omitted.

Every bit pattern of the backing width is valid. Integer casts to and from an enum
check the mathematical range. `as` throws `ArithmeticException` on overflow and
`as?` returns `null`. Use `truncate<T>(value)` to keep the low bits or use
conversion methods such as `op.toInt()` to convert with the backing type's
integer conversion rules. Equality and hashing use the raw bits. `toString()`
and `stringOf` print the entry name, with decimal fallback for enums and
hexadecimal fallback for flags.

Only flags support `or`, `and`, `xor` and `inv()`. The result has the same
flag type and `inv()` flips just the bits inside the backing width. Both forms
retain their own types in collections, nullable values, and boxes.

A `when` expression needs `else` unless its arms cover every possible bit
pattern, plus `null` for a nullable subject. The four named `Opcode` tags cover
its domain. The three named `Operation` tags leave a fourth pattern for the
fallback or an explicit arm such as `3 as Operation`. A 64-bit backing always
requires `else`.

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

## 11. Arrays & standard library (`std/`)

The standard library is split into packages; import the ones used. Scalar/`String`/`Any`
types and `println` are language builtins and need no import.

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

Packages: `kit.core` (language types, `StringBuilder`, conversions, exceptions),
`kit.collection` (`List`, `Map`, `Set`, `Deque`, `PriorityQueue`, `Counter`, `Grid`, `Result`),
`kit.text` (ASCII helpers), `kit.io` (`print`, files, `ByteBuffer`), `kit.json`, `kit.console`
(terminal and coloured output), and `kit.test` (assertions in test builds).
`kit.console` (`import kit.console.*`) currently has: terminal functions `isTty(fd)`,
`terminalWidth(fd): Int?`, `getEnv(name): String?`, `setEcho(on)` and `readLine(): String?`;
an immutable `Style` (top-level `plain`/`bold`/`dim`/`underline`/`red`/`green`/..., combine with
`+`, `Style.render(s)`) with `Color`; `ColorMode` (`Auto`/`Always`/`Never`, `parseColorMode`) and
`colorEnabled(...)` (`--color`, `NO_COLOR`, `CLICOLOR_FORCE`, `TERM=dumb`, tty); and `Stream`
with the instances `out`/`err`: `isTty`, `width` (80 if unknown), mutable `mode`, `usesColor()`,
`paint(style, s)`, colour shortcuts (`out.green("ok")`), `print`/`println` and `wrap(text, indent)`.
Command-line apps: declare arguments with `flag(name, about)`, `option(name, about, parser)` and
`positional(name, about, parser)` (parsers: `stringValue`, `intValue`, `longValue`, `doubleValue`,
`pathValue`, `boolValue`, `intRange(min, max)`, `choiceValue(names, values)`; chain `.short(c)`,
`.default("text")`, `.required()`, `.many()`), build a tree with
`Command("kit", "about").version("1")`, `.args(arrayOf(a, b))` (or `.arg(a)`), `.example(...)` and
`.action { m -> ... m.get(a) ... }`, compose commands as values (build each on its own, then
`root.subcommand(child)` or `root.subcommands(arrayOf(c1, c2))`, both returning the parent;
`root.subcommand(name, about)` is the shorthand that creates the child and returns it; attaching a
command twice, into itself or under a duplicate name or alias throws `IllegalArgumentException`),
then `exitProcess(root.run(args))`. `run` parses, prints help (`-h`, `--help`, `help CMD`), version
and usage errors (with did-you-mean) and returns the exit status (0, or 2 for a usage error);
`root.parse(args)` is the pure form returning `UsageError!ParseOutcome`. `--color=auto|always|never`
is built in. Shell completion: `root.completions()` (call it last on the root; returns the root) adds
`completions bash|zsh|fish`, which prints a script generated from the command tree (subcommands, aliases, options,
descriptions and a value hint per argument: `.hint(ValueHint.File|Dir|None)`, `.choices(arrayOf(...))`, or
`.complete { prefix -> ArrayList<String> }`, which the scripts call back through the hidden
`PROGRAM __complete -- WORDS...`; a `choiceValue` parser exposes its names itself), plus the pure
`completionScript(root, shell)` and `completeWords(root, words)`. Prompts are not implemented yet (see
[console design](../design/console.md)).
Other helpers: `stringFromBytes` (`InvalidUtf8!String`), `stringOf(x)`,
`parseInt`/`parseLong`/`parseDouble` (`ParseError!T`), `min(a, b)`/`max(a, b)`,
`Int`/`Long`/`UInt`/`ULong` `popcount()`/`leadingZeros()`/`trailingZeros()`,
`String.lines()` (CRLF/LF/CR), `String.trim()`, `String.split(sep)` (`Char` or `String`),
`String.splitWhitespace()`, `joinToString(parts, sep)`,
`isAsciiDigit`/`isAsciiLetter`/`hexDigitValue`, `print`/`println`/`eprint`/`eprintln`/`flushStdout`,
`readStdin`/`readStdinAll`/`readStdinText`, `currentDir`, `exitProcess`,
`readFileBytes`/`readFileText`/`writeFile`/`listDirectory`/`canonicalPath`/`File` (`IoError!T`),
`isFile`/`isDirectory`, and JSON (`std/kit/json/`: `parseJson`, `JsonValue`, `jsonObject`,
`jsonArray`, `JsonParseError`). `List.map`/`filter` return `List`; `Map` exposes read-only
`entries` (`List<MapEntry<K, V>>`) and `forEach`/`any`/`all`/`none`; `Counter<T>` tracks
non-negative frequencies with `add`, `remove`, `total`, `keys`, `entries`, `in`, `[]`, and
`topK`/`bottomK`; `Grid<T>` is a fixed rectangular 2D array with `width`, `height`,
`size`, `inBounds`, `fill`, and bounds-checked `grid[row, col]` get/set; JSON arrays/objects
expose read-only `items`/`entries` views.

## 12. Error values & exceptions

**Error values** — expected, typed, checked failures (`std/kit/core/Error.kit`, package `kit.core`):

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

**Exceptions** — unchecked faults & bugs (`std/kit/core/Exception.kit`, package `kit.core`):

```kotlin
require(n > 0, "n must be positive")                    // throws IllegalArgumentException
check(ready)                                            // throws IllegalStateException
throw IllegalStateException("bad").causedBy(prev)       // `throw` has type Nothing

val v = try {
    risky()
} catch (e: IndexOutOfBoundsException) {
    -1
} catch (e: Exception) {
    panic("unexpected: ${e.message}")                   // throws PanicException (no `finally`)
}
fun later(): Int = TODO("write me")                     // Nothing: panics "not implemented: write me"; `TODO()` has no reason
                                                        // `kit todos` lists every TODO call (needs `import kit.core.*`)
                                                        // and every `// TODO: text` comment line (same as `TODO("text")`)
```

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

## 14. Key gotchas (especially if you know Kotlin)

- **No class inheritance**: no `open`/`abstract`/`sealed class`, no `interface`, no `super`. Use `trait` / `sealed trait` and `: T by field`.
- **No `typealias`**: use `type Name = Type` (no type parameters).
- **Equality & hashing**: define `operator fun equals(other: Self): Boolean` + `override fun hashCode(): ULong` (not `Int`, not `equals(Any?)`). Calling unoverridden `hashCode()` traps (no identity hash). `a == 1` on `a: Any` is an error (use `a.equals(1)`).
- **No implicit numeric widening**: `Int + Long` is an error; convert explicitly. Narrow ints (`Byte`/`Short`/`UByte`/`UShort`) have no arithmetic.
- **No universal `toString()`**: unbounded `T` cannot be interpolated in `"$x"` or passed to `println(x)`.
- **Stricter overloading**: overloads must share the same return type (or same shape of a parameter); primary constructors cannot be overloaded (use `constructor fun`).
- **Not supported**: nested / `companion object`, `object : T {}` expressions, secondary constructors, default/named call arguments, `::foo` function references, `finally`, labels / non-local `return`, local functions, `Pair` (use tuples), `Unit` as a type argument, assignment through `?.`, `T : Any` bound.
- **Self-hosted compiler (`compiler/`, `driver/`)**: only use syntax supported by `bootstrap/kit.kimg` until a new seed is promoted.
