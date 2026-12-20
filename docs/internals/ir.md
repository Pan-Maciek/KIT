# kit IR specification

kit IR is the intermediate representation that the kit front end (for `.kit`
source files) will lower to, and that every execution tier consumes: the
baseline JIT today, an optimizing JIT later. Its textual
form uses the `.kir` extension.

## Design rationale

**Register-based, non-SSA.** A function has a fixed set of *virtual
registers*, which are mutable, typed frame slots. An instruction reads
registers and writes at most one register. A register can be assigned any
number of times and there are no phi nodes. This is the model of Lua,
Dalvik, and LLVM IR before `mem2reg`.

Why not SSA, or a stack machine?

- **Easy AST lowering.** A Kotlin-style `var` becomes one register, and the
  front end allocates temporaries as it goes. It does not need dominance
  frontiers or phi placement.
- **Easy baseline JIT.** Each register maps 1:1 to a stack slot at
  `[frame + 8*i]`, so a template JIT can emit straight-line code for each
  instruction. Typed opcodes mean it never has to guess a width.
- **Precise GC roots for free.** Every register has one type for the whole
  function, so the set of slots that may hold a `ref` is a static per-function
  bitmap. The precise, moving GC will compute this bitmap once per function
  (`regs[i].type.is_ref()`) and use it to find and update roots in every
  frame. It does not need per-safepoint liveness maps at first.
- **Simple templates.** Every opcode is typed and registers are frame slots,
  so the baseline JIT compiles one instruction at a time without inferring
  types.
- **SSA later, internally.** The optimizing tier will build SSA (or a
  sea-of-nodes graph) from this IR. That is cheap because the CFG is explicit
  and registers are typed.

## Types

| type   | meaning                                    | slot encoding (64-bit)          |
|--------|--------------------------------------------|---------------------------------|
| `i32`  | 32-bit two's complement integer            | zero-extended low 32 bits       |
| `i64`  | 64-bit two's complement integer            | as is                           |
| `f64`  | IEEE-754 double                            | raw bits                        |
| `bool` | boolean                                    | 0 or 1                          |
| `ref?` / `ref` | untyped GC reference, nullable / non-null | pointer bits, null = 0   |
| `ref<T?>` / `ref<T>` | typed GC reference, nullable / non-null (see below) | pointer bits, null = 0 |
| `#T` / `#T?` | a type parameter of the enclosing generic class or function (see "Generics") | that of its argument |
| `i8` / `u8` | signed / unsigned 8-bit integer          | sign- / zero-extended to 32 bits |
| `i16` / `u16` | signed / unsigned 16-bit integer       | sign- / zero-extended to 32 bits |
| `u32`  | unsigned 32-bit integer                    | zero-extended low 32 bits       |
| `u64`  | unsigned 64-bit integer                    | as is                           |
| `char` | Unicode scalar value, 32 bits              | zero-extended low 32 bits       |
| `iN` / `uN` | constrained integer of N bits (see "Constrained integers") | that of its storage integer |
| `struct<S>` | a value of struct `S` (see "Structs and byrefs") | the struct's bytes, in the frame |
| `byref<E>` | address of an `E` (a primitive, reference or struct) | two slots: object (or null) and byte offset |
| `void` | function return type only ("no value")     | none                            |

### Integer types

Every integer type is a register, parameter, field, element and type-argument
type, and each is distinct: `Box<char>`, `Box<u32>` and `Box<i32>` are
different classes at run time, as are their arrays.

**Widening is implicit.** A value goes where a type that holds all its values
in the same slot bits is expected (`mov`, operands, arguments, returns,
stores):

| from | to |
|---|---|
| `i8` | `i16`, `i32` |
| `u8` | `i16`, `u16`, `i32`, `u32` |
| `i16` | `i32` |
| `u16`, `char` | `i32`, `u32` |

Everything else needs a conversion (see "Conversions"). Type arguments and
array element types stay invariant.

**Arithmetic** is `i32`, `u32`, `i64`, `u64` and `f64`. Narrow operands
widen into the `.i32` or `.u32` ops; to keep a narrow result, convert it
back. The unsigned ops are `add sub mul div rem and or xor shl shr eq ne lt
le gt ge` with `.u32` / `.u64`; `shr` is logical, and `div` / `rem` trap on
zero like the signed ones.

**Storage ops** are chosen by width and extension: `.i8 .u8 .i16 .u16 .i32
.i64`, with `u32` and `char` using `.i32` and `u64` using `.i64`. Stores to
8- and 16-bit storage take an `i32` and truncate it.

### Constrained integers

`i1`..`i63` and `u1`..`u63`, except the widths 8, 16 and 32, are the IR types
of `.kit`'s `IntN` / `UIntN`. A width is **stored** as the same-signed integer
of 8, 16, 32 or 64 bits that holds it (`i13` as `i16`), which is its size and
alignment in structs and objects and the suffix of its storage ops
(`field.load.i16`; `.t` when nullable). Its **carrier**, in which arithmetic
runs, is 32 bits for widths below 32 and 64 bits otherwise.

A width is a type of its own. Registers, parameters, results, fields, globals,
captures and struct fields keep it, and signatures spell it, so `f[u3]`,
`f[u4]` and `f[u8]` are different functions, also across linked modules.
Nothing widens or converts implicitly:

- `mov` goes between `uN` and exactly its storage type, either way
  (`%b = mov %x` with `b:u8`, `x:u3`); the carrier then widens from the
  storage type. No other op takes a width register as a number, nor does
  `switch`. Ops that keep a type (loads, stores, calls, `ret`, `opt.*`,
  `call.t`) take it as it is.
- A width is not a type argument or an array element, nor is a function type
  that names one. No box holds one, `is.type`, `cast` and `ref.view` of a
  struct holding one are rejected, and `extern` functions cannot use one.
  In an explicit struct layout nothing overlaps such a field.

A width proves nothing about the bits. The storage integer may hold any value,
for instance one a host passed in, so kitc masks or sign-extends every value it
reads into a carrier and every carrier it writes back. Neither the verifier nor
the JIT infers a range from the type.

### Reference types

| spelling | meaning |
|----------|---------|
| `ref`, `ref?` | untyped reference: can hold any object (`ref?`: or null) |
| `ref<Node>`, `ref<Node?>` | instance of class `Node` (declared in the module) |
| `ref<Box<i32>>`, `ref<Map<String, T?>>` | instance of an instantiation of a generic class (see "Generics") |
| `ref<String>`, `ref<String?>` | immutable UTF-8 string (`String` is built in and reserved) |
| `ref<Array<E>>`, `ref<Array<E>?>` | array whose elements have type E, where E is a primitive (`i32`, `u8`, `char`, ...), `ref`, `String`, a class, a function type, or another array, each reference element optionally nullable: `ref<Array<i32>>`, `ref<Array<u8>>`, `ref<Array<Node>>`, `ref<Array<Node?>>`, `ref<Array<String>>`, `ref<Array<ref?>>`, `ref<Array<Array<i32>>>` (array of `ref<Array<i32>>`), `ref<Array<Array<i32>?>>` (array of `ref<Array<i32>?>`) |
| `ref<fn<(P...) -> R>>`, `ref<fn<(P...) -> R>?>` | closure reference taking parameters `P...` and returning `R` (`void` or a register type; parameter/return reference types omit outer `ref<...>`, e.g. `ref<fn<(Box<i32>, String?) -> void>>`) |

**Array kinds.** `ref<Array<E>>` is the mutable array,
`ref<ImmutableArray<E>>` the **immutable** one and `ref<ReadOnlyArray<E>>`
the **read-only view** (`Array<T>`, `ImmutableArray<T>` and
`ReadOnlyArray<T>` in `.kit`); the three names are reserved. All have one object
layout. `array.len` and `array.load.*` accept any of them, while
`array.new.*`, `array.store.*` and `array.freeze` need a `ref<Array<E>>`.
`ref<Array<E>>` and `ref<ImmutableArray<E>>` go where `ref<ReadOnlyArray<E>>` is
expected (same `E`), and nowhere else. An object is always mutable or
immutable, with its own MethodTable, so a `cast` cannot turn an immutable
array into a mutable one. `ref<ReadOnlyArray<E>>` is only a static type, and
an `is.type` / `cast` target matching both.

`%d = array.freeze %a` makes `%a` immutable in place: it rewrites the
header's type and returns the same object. It is **unsafe**: nothing
checks that `%a` (or a copy of it) is not written through afterwards, and
such a write still succeeds.

Inside `ref<...>`, a class name or `String` means "a reference to it", so
`ref<Array<Node>>` is an array of `ref<Node>`. `ref<i32>` (a reference to a
primitive) is not a type, and neither is `ref<T>` for a type parameter (write
`T`). Type arguments use the same element syntax: `ref<Box<String>>` is a box
of non-null `ref<String>`, `ref<Box<Array<i32>?>>` a box of nullable `ref<Array<i32>>`.

**Assignability.** `mov`, call arguments, `ret`, field stores and array stores
require the source type to equal the destination type, with two relaxations
(in `kit::is_assignable` and the verifier): a non-null ref goes where its
nullable twin is expected (`ref<Node>` → `ref<Node?>`, never the reverse),
and a class goes where one of the interfaces it implements is expected.
There are no other implicit conversions between ref types, not even from
`ref<Node>` to the untyped `ref`. Array element types are invariant,
nullability included (`ref<Array<Node>>` does not go where `ref<Array<Node?>>` is
expected, while `ref<Array<Node>>` → `ref<Array<Node>?>` is fine). `eq.ref` / `ne.ref`
compare any two refs by identity.

In memory, `kit::Type` is a small struct `{ TypeKind kind; bool nullable; const RefType* ref_type; }`.
`RefType` describes the referenced type (class / String / array / function / type param). Ref types are **nominal and interned
process-wide**: every spelling maps to one immortal `RefType`, so `Type`
stays a trivially copyable value, compares by pointer, and does not depend on
a Module (`ref<Node>` parsed from two modules is the same Type). What `Node`
contains is the module's `ClassInfo`.

### Nullability

Every ref type is either **nullable** (`ref<T?>`, `ref?`) or **non-null**
(`ref<T>`, `ref`), and a primitive may be **optional** (`i32?`, see "Optional
values"). In text, a type without `?` is non-null. Inside `ref<...>`
`?` follows the type it makes nullable, so `ref<Array<Node?>?>` is a nullable
array of nullable `Node`s. `?` on a struct or byref is an error.

The verifier enforces nullability on **registers**:

- `const.null` only writes nullable registers.
- `new`, `const.str` and `array.new.*` produce non-null values.
- A nullable value never flows into a non-null register, parameter or return
  value (`mov`, call arguments and results, `ret`, loads).
- **`%d = nonnull %a`** is the checking conversion: `%d` gets `%a` with the
  nullability removed (`%d` may have any type that the non-null twin of
  `%a`'s type is assignable to). If `%a` is null it traps with
  `null reference in 'nonnull'`, like every other null dereference. Front ends
  lower `!!` and smart casts (`x != null`, then use `x` as non-null) to it.
- Operands that are dereferenced (the object of `field.*`, the array of
  `array.*`, the string of `string.len`, the receiver of
  `call.iface`) may be nullable: those ops already trap on null.
- `cast %a, T` lets null through, so its result is `T` made nullable if `%a`
  is nullable (`%d` must accept that). `is.type %a, T` is false for null and
  ignores `T`'s `?`.

**Registers: kitc's guarantee, not the verifier's.** kitc writes every non-null
ref register (and every register of a type parameter `T`, whose argument may be
a non-null ref) before it reads it, so such a register is never null. The
verifier does not check this (it only checks byref registers, see "Definite
assignment"): a register starts out zeroed, which is memory safe, and a
dereference of a null one traps like any other.

**Fields, array elements and globals: checked on load.** Their nullability is
recorded and the verifier checks it like a register's (a non-null field only
takes non-null values, and only a non-null field may be loaded into a non-null
register). But a new object's fields, a new array's elements and a global
without an initializer start out null. kitc never lets code see an object before
every field is stored (there are no `init` blocks and no `this` in initializers; see
[reference.md](../language/reference.md)), but the verifier does not check that. So a load whose destination is non-null
(`field.load`, `array.load`, `global.load`, `ref.load` of a ref, with `T`
closed) checks what it read and traps with `uninitialized non-null value in
'...'` if it is null, also when the result is unused. A load into a nullable
register checks nothing.

**`default`** writes the zero value of its destination's type, which is
`null` for every ref type, non-null ones and type parameters instantiated
with a non-null ref included. It is the one explicit way to put null into
non-null storage, and exists for clearing slots (kitc's `defaultValue<T>()`:
generic collections drop references when they remove elements). The verifier
does not restrict where such a register is read; kitc only uses it as the value
of a `field.store` or `array.store`, so the null does not reach a call, a
return or another register.

Nullability is part of runtime identity. `Array<Node?>` and `Array<Node>` have
distinct MethodTables, and so do `Box<String?>` and `Box<String>`. `is.type` and
`cast` test that exact instantiated type. An outer `?` on a reference is not a
different object: `Box<String>?` shares the MethodTable of `Box<String>`. A
non-null reference widens to that nullable twin. Host and native calls accept
the widening and a read-only array view of the same element type, and reject
null for a non-null target.

**IR built in C++ is non-null by default.** `Type::ref_class()`, `Type::ref_string()`,
`Type::ref_array()` and `Type::ref_func()` return the non-null type; `Type::ref()`
(untyped `ref?`) is the nullable exception, and `with_nullable(true)` gives the
nullable twin of any ref. kitc emits the same precise nullability (`T?` →
`ref<T?>`, `T` → `ref<T>`).

### Optional values

`i32?`, `i64?`, `f64?`, `bool?` and the other primitives with `?` are values that
may be absent. They are stored inline, never boxed: a presence byte at offset 0
and the payload at offset `size / 2`, where `size` is twice the payload's size
(`bool?` is 2 bytes, `i64?` is 16) and the alignment is the payload's. They hold
no references. They go wherever a type goes: registers, parameters, results,
fields, array elements, captures and type arguments (`Box<i64?>`). `void?` and
byref types cannot be optional. Struct fields can be optional (of a primitive or
a struct); globals and `extern` functions cannot have an optional primitive or
struct type, so kitc keeps a `.kit` top-level property of such a type, or of a
struct type, in a one-element array. An optional constrained integer (`u3?`),
which no array can hold, is kept in a cell class of its own
(`__kit_cell.u3.opt`), as is a captured `var` of a width (`__kit_cell.u3`).

**`struct<P>?`** is an optional struct, also inline. The struct is at offset 0, so
its fields are where they were, and the presence byte takes the first byte no
field covers (inner or tail padding; nested structs count as covered in full).
Only a struct with no such byte grows: the byte goes after it and the size rounds
up to the alignment. So `struct {i8, i32}?` is 8 bytes and `struct {i32, i32}?`
is 12. `opt.unwrap` clears the byte in the copy when it was in padding.
`ref.local`, `ref.field` and `ref.elem` on a `struct<P>?` may give a
`byref<struct<P>>` to the struct inside. Field writes through it leave presence
alone; a whole-struct `ref.store.t` through it may overwrite a presence byte kept
in padding, so kitc never emits one. `ref.field` on an optional struct field may
also give a byref to the optional itself (`byref<i32?>`, `byref<struct<P>?>`),
which is how struct fields of these types are read and written. A call of a
struct's own `equals` or `hash` through `call.t` happens only for present values.

Nothing converts implicitly: `i32` does not go where `i32?` is expected (nor
`i32?` where `i64?` is), and no arithmetic or comparison takes an optional.
`call.t Any::equals` and `Any::hashCode` accept one (two absent values are
equal; a present value equals and hashes like its payload).

The `opt.*` ops work on optional primitives and on nullable references, which
are already a single pointer with null as absence:

| opcode | form | semantics |
|--------|------|-----------|
| `opt.none` | `%d = opt.none` | `%d`: any optional or nullable type; absent |
| `opt.lift` | `%d = opt.lift %a` | `%a` is `%d`'s payload, or already of `%d`'s type (then it is copied) |
| `opt.is_none` | `%d = opt.is_none %a` | `%d: bool`; true if `%a` is absent |
| `opt.unwrap` | `%d = opt.unwrap %a` | the payload; traps with `null reference in 'opt.unwrap'` if absent |

**`T?` of an unbounded type parameter is an optional** too: what `T` is, a
reference or a value, is only known per instantiation, so generic code uses
`opt.lift` (`T` does not flow into `T?` by itself), `opt.is_none`,
`opt.unwrap` and `opt.none` on it, and `.t` ops to store it. For a reference
argument they work on the pointer; for a primitive or struct on the inline value; and
when `T` is already nullable, `T?` is `T` (unwrapping it still traps on
absence). Ref ops (`eq.ref`, `nonnull`, `const.null`, `cast`, `is.type`) reject
it. `T?` of a *bounded* `T` is an ordinary nullable reference. kitc lowers
`.kit`'s `Int?` and `T?` to these.

## Classes

```
class Node
  field next: ref<Node>
  field value: i32
end
```

A class is a named list of instance fields. Field types are any non-void
type. Classes may be declared before or after their use and
may refer to each other. A class is final and has no parent (a trait lowers to an `interface`, and a class
`iface`s the interfaces it implements); an `interface` may extend other interfaces. The IR does not fix field offsets; the runtime
computes the layout (see [memory.md](memory.md) §2). Classes and interfaces
may be generic (see "Generics").

### Trait (interface) dispatch

The IR records declarations and relationships, never slot numbers. Only an
`interface` declares virtual methods; there are no class vtables, class
`override`s or `call.virt` (removed in stage 2E-2 of the
[traits design](../design/traits-and-composition.md)):

```
interface Shape
  virtual area(): i32
  virtual name(): ref<String> = Shape::name[ref<Shape>]    ; a default method
end

class Square
  iface Shape
  implement Shape::area[] = Square::area[ref<Square>]     ; name: the default
end
```

- `virtual name(types): ret = impl` (interfaces only) declares a new slot. Without `= impl` it is
  abstract; the implementation is the default method.
- `iface I<args>` lists an implemented interface (all of them, transitively).
  `implement I<args>::name[sig] = impl` under it binds one slot that interface declares.
  A slot without an entry takes the interface's default.

`link()` (the final link of a program) derives the tables: an interface's table is
its declarations sorted by (name, signature), a class's `iface_impls` resolve each slot to
an implementation, and `link_dispatch` colors the slots (selector coloring), so a
`call.iface` is one indexed load in the receiver's `dispatch_ids` array. So reordering declarations
changes nothing, and adding one to a library needs no recompilation of its consumers. A slot is
identified by the declaring interface, name and open signature: `put(T)` and `put(i32)` stay two slots in
`Box<i32>`.

**Generic virtual methods.** A declaration may have its own type parameters,
`virtual map<#R>(ref<fn<(#T) -> #R>>): ref<List<#R>>`. They are numbered after
the class's, in signatures too. Each implementation has as many of its own after
its `this` parameters, with the same bounds; they match by position, not by name.
A call names the class's type arguments and then the method's:
`call.iface Source<i32>::map<String>[ref<fn<(#0) -> #1>>](%s, %f)`. The linker
gives such a method one ordinary slot, however many type arguments it is called
with. A slot renames the method's parameters `$0`, `$1`, ... so that an
implementor's parameters cannot capture them.

`call.iface I::m[sig]` names the slot with that signature in the declaring interface `I`. Lazily created
MethodTables of generic instantiations copy the tables derived for the generic class.

### Immortal classes

```
class Zero immortal 1
end

class Op immortal 2 init Op::__init
  field ordinal: i32 readonly
end
```

`class C immortal N [init F]` (design: [objects.md](../design/objects.md)) has exactly `N` instances
(1 to 65535) that exist for the whole run: `N = 1` is a singleton object, `N >= 1` the entries of an enum.
It is otherwise a class: fields, `iface` entries, dispatch, `is.type` / `cast` and `Any` work as usual.
Nothing allocates one: `new` is rejected, and the instances are reached with

- `%d = const.obj C, k`: instance `k` (`0 <= k < N`; `, 0` may be left out in text), a non-null `ref<C>`;
- `%d = const.entries C`: the `ImmutableArray<C>` of all `N` in order, non-null.

The class is concrete, not generic, not a box and has no inline array. `F`, if given, initializes the
instances on first access; without it they are ready, zeroed, when the module loads. `F` returns nothing,
is not generic, extern or fallible, and takes `ref<C>` (the instance) when `N = 1`, or
`ref<ImmutableArray<C>>` (the entries) when `N > 1`. Only the runtime runs it; kitc never calls it
(the verifier does not check that).

kitc emits `object` and `error object` as `immortal 1` and an `enum class` with `N` entries as `immortal N`
(an enum without entries is an ordinary class). `F` is `C::__init`, omitted when there is nothing to run. An
enum's `F` with `N > 1` loops over the entries: it loads entry `k` from `%entries`, switches on `k` to evaluate that
entry's arguments, and stores the name, the ordinal and the body's fields. `F` first evaluates every value of the
entry (field initializers have no `this`), then stores them all, so it never reads `%this`; a `val` field is `readonly`
(a trait's fields are writable, as in a class).

**Initialization** is lazy and per VM: the first `const.obj` or `const.entries` of `C` that runs calls `F`, then
gives the address. One that runs while `F` is running (in `F` itself or in what it calls) is the error
`cyclic initialization of 'C'`. If `F` does not return (a fault, a `throw` that leaves it, `Process.exit`), `C`
is uninitialized again and the next access runs `F` again, on the instances as `F` left them. `is.type`,
`cast` and a dead `F`-less access never run `F`.

### Readonly fields

`field name: type readonly` declares a field that is stored to only while its
object is constructed; kitc marks every `val` property so. The same rule covers an
inline `ImmutableArray` (see below), whose elements are stored with `field.array.store`.

The **verifier does not enforce this**: it accepts a `field.store` or `field.array.store` to a readonly
field anywhere, and checks only the store's kind and width like any other store. The rule is kept by
kitc's sema, which rejects assignment to a `val` property (`'x' is a val and cannot be reassigned`,
`SemaAssign.kit`; tested in `tests/diagnostics/`) and to an element of an `ImmutableArray`. Only
construction code lowered by kitc stores to a readonly field. The flag is the one thing the verifier still
uses: `ref.field` of a readonly field is rejected, since the byref would allow writes to it.

The flag is shallow: a readonly reference field can point to a mutable object. Because the verifier does not
prove that a readonly field is stored once before its object escapes, a tier must not treat a load of one as
immutable, or drop the null check on a non-null one (see "Nullability"), on the strength of the flag alone.

### Inline array fields

`field name: ref<Array<E>> inline` (or `ref<ImmutableArray<E>>`, normally also `readonly`) declares the class's
**inline array**: its elements are not a separate object but live in the instance itself, after the fixed
fields, and its length is fixed when the object is allocated. Stage 1A of
[inline-fields.md](../design/inline-fields.md) restricts it:

- `E` is a primitive (`i8 u8 i16 u16 i32 i64 f64 bool`), the type is non-null and not a `ReadOnlyArray`;
- at most one per class; the class is not an interface or generic (a class has no parent, which keeps `object_size` a single formula);
- an object is created with `new.inline` (a plain `new` is rejected) and the array is reached only by
  `field.array.len`, `field.array.load.T` and `field.array.store.T` on the object: `field.load`, `field.store` and
  `ref.field` of the field itself are rejected, so the "array" is never a value of its own.

`String` is declared as the single inline `ref<ImmutableArray<u8>>` field (`std/kit/core/String.kit` builds it with
`internal constructor fun`s). A mutable `ref<Array<u8>>` inline field and the legacy two-field
`(bytes, length)` layout are both rejected.

## Structs and byrefs

```
struct Header size 8 align 4
  field tag: u8 at 0
  field length: u16 at 2
  field id: u32 at 4
end
```

A struct is a value type with an explicit byte layout. The front end computes
the layout (sequential with natural alignment, or the offsets the source gives);
the IR states it, so every tier and every image agrees on it. `size` is
1..4096, `align` is 1, 2, 4 or 8 and divides `size`, and every field lies inside
`size`. Fields may overlap (a union). **Fields are primitives, references or
other structs** (never the struct itself, directly or not). A reference field
sits at a multiple of 8, a struct holding references (directly or in a nested
struct) has `align 8`, and no field overlaps a field that holds references, so
the GC finds every reference slot from the layout alone. `ref.view` cannot view
bytes as such a struct. `ref.field` on a struct-typed field gives a
`byref<struct<S>>`.

The compiler lowers numeric enums and flags to structs with a single unsigned
field, `raw`. Their nominal IR names include the backing width (for example
`Operation$enum.u2`) so references in separate module parts carry the width
even in signatures that merely pass values along.

Packed structs carry physical byte fields and a separate logical layout:

```
struct HeaderBits size 1 align 1
  field __b0: u8 at 0
  packed big backing u8
  bitfield var opcode: u5 at 0 width 5
  bitfield var flags: u3 at 5 width 3
end
```

`packed` records `little` or `big` endian order and the explicit backing
(`u8`, `u16`, `u32`, `u64`) or `inferred`. Each `bitfield` records the
logical offset and width, type and mutability. Packed structs have no type
parameters, have alignment 1, and have one `u8` field named `__bN` at each
byte offset N. They have no GC reference slots. Size is the backing extent or
the greatest field end rounded up to bytes. A mutable bit field may overlap
other mutable fields. Immutable fields may only alias other immutable fields.
See [packed bit order](../design/numeric-types.md#packed-storage-and-manual-layout).

A struct with its own equality names the functions after its fields:

```
struct Key size 8 align 4
  field x: i32 at 0
  field tag: i32 at 4
  equals Key::__structEquals
  hash Key::__structHash
end
```

`equals` takes two `struct<Key>` and returns `bool`; `hash` takes one and
returns `u64`. They are generic only for a generic struct (below). A struct
holding a field of a struct that has one of them must have it too, and so must
a struct holding references. See "Equality and hashing".

**Generic structs.** `struct Pair<#A, #B>` declares unbounded type parameters
and no `size`, `align` or offsets: each closed instantiation (`struct<Pair<i32,
i64>>`) is laid out by the runtime, sequentially, each field at the next
multiple of its alignment, the alignment the widest field's and the size a
multiple of it (here 16 and 8). Fields may also have the parameters' types
(`#A`, `#A?`). A generic struct always names `equals` and `hash`, generic in
the same parameters and taking `struct<Pair<#A, #B>>` (an argument may be a
reference, which the runtime's field by field equality does not compare).
A member names the instantiation (`ref.field %p, Pair<i32, i64>::first`, a
`byref<i32>`; in generic code `Pair<#T, i64>::first` is a `byref<#T>`, read
and written with `ref.load.t` / `ref.store.t`). A struct's methods are
ordinary generic functions with the struct's parameters first (not `this`
parameters: no dispatch binds them). Its box is a class generic in the same
parameters, `class Pair.__box<#A, #B>` with `box struct<Pair<#A, #B>> value`.
A struct cannot contain itself through a type argument either.

```
struct Pair<#A, #B>
  field first: #A
  field second: #B
  equals Pair::__structEquals[struct<Pair<#A, #B>>, struct<Pair<#A, #B>>]
  hash Pair::__structHash[struct<Pair<#A, #B>>]
end
```

A `struct<S>` register, parameter, result, class field or array element holds the
struct itself. `mov`, argument passing, `ret` and the `.t` storage ops
(`field.load.t`, `field.store.t`, `array.load.t`, `array.store.t`,
`array.new.t`) copy all `size` bytes; `default` gives zeros. A parameter is the
callee's own copy. Arrays of structs are flat.

**Byrefs.** There are no `struct.get` / `struct.set` ops: as in CIL, code takes
the address of a struct or of one of its fields and loads or stores through it.
A `byref<E>` points into the frame, or into a heap object, which it keeps alive
and follows when the GC moves it. A byref cannot outlive its frame, so it is
allowed only in registers and parameters: not in results, fields, array
elements, globals, captures, function types, virtual method slots or type
arguments. A struct itself is allowed in all of these but globals, type
arguments included; a capture holds a copy of it. Like a non-null ref it must be written before it is read, and it has
no `default`.

| opcode | form | types / semantics |
|--------|------|-------------------|
| `ref.local` | `%r = ref.local %s` | `%s: struct<S>` → `byref<struct<S>>`: the address of the register |
| `ref.field` | `%r = ref.field %o, C::f` | `%o: ref<C>` (the field is not `readonly`) or `byref<struct<C>>` → `byref` of the field's type; traps on null |
| `ref.elem` | `%r = ref.elem %a, %i` | `%a: ref<Array<E>>` (mutable), E primitive or struct → `byref<E>`; bounds-checked |
| `ref.view` | `%r = ref.view %a, %off` | `%a: ref<Array<u8>>` → `byref<struct<S>>` over the bytes at `off`, in place; checks that all of `S` is inside the array. Any offset is allowed |
| `ref.load.T` | `%d = ref.load.T %r` | `T` is `i8 u8 i16 u16 i32 i64 f64 bool` and matches `E` as for `field.load.T`; `ref.load.bool` gives `false` or `true` for any byte |
| `ref.store.T` | `ref.store.T %r, %v` | as `field.store.T` |
| `ref.load.ref` `ref.store.ref` | as above | load or store a reference through a `byref` to a reference type; the store has a GC barrier |
| `ref.load.t` `ref.store.t` | as above | copy a whole struct (CIL `ldobj` / `stobj`) |

The bytes of a struct are in machine (little-endian) order, so a view over an
`Array<u8>` reads a binary format directly.

Functions with `struct` or `byref` registers (in this instantiation), struct
captures or whole-struct `.t` ops are compiled by the baseline JIT
only for now: they are not inlined, not optimized by the SSA tier, and their
loops keep no registers pinned. `kit::Vm::call` cannot pass or return structs.

**Boxes.** A struct or primitive converts to `Any` through an ordinary class
that holds one copy of it. There are no `box` / `unbox` ops: boxing is `new` and
`field.store.t`, a type test is `is.type` on the box class, and unboxing is a
checked `cast` and `field.load.t`. The class says what it boxes:

```
class Point.__box
  box struct<Point> value
  field value: struct<Point>
  iface ValueType
  iface Any
  implement Any::equals[ref<Any>] = Point.__box::equals[ref<Point.__box>, ref<Any>]
end
```

`box TYPE FIELD` names the value type and the field holding it. The verifier
requires a non-generic concrete class that implements `ValueType` (a struct's box) or
`Any` (a primitive's), with exactly that one field, and at most one box per type.
Only the declared box class carries the link, so a lookalike class cannot pass for
another value's box. The runtime finds a struct's box through this link
(`StructInfo::box_class`), never by its name.

## Generics

Classes, interfaces and functions may declare **type parameters**; the IR
keeps them (it is not monomorphized) and the runtime instantiates them
(reified, as in .NET).

```
interface Getter<#T>
  virtual get(): #T
end

class Box<#T>
  field value: #T
  iface Getter<#T>
  implement Getter<#T>::get[] = Box.get
end

class IntBox                           ; a class has no parent: it implements an instantiation
  field value: i32
  iface Getter<i32>
  implement Getter<i32>::get[] = IntBox.get
end

fun Box.get<this #T>(%this: ref<Box<#T>>): #T   ; context from the receiver
  regs %v: #T
entry:
  %v = field.load.t %this, Box<#T>::value
  ret %v
end

fun Box.make<#T>(%v: #T): ref<Box<#T>>          ; context from the caller
  regs %b: ref<Box<#T>>
entry:
  %b = new Box<#T>
  field.store.t %b, Box<#T>::value, %v
  ret %b
end

fun sum<#G: ref<Getter<i32>>>(%a: #G, %b: #G): i32   ; a bounded type parameter
  regs %x: i32, %y: i32
entry:
  %x = call.iface Getter<i32>::get(%a)
  %y = call.iface Getter<i32>::get(%b)
  %x = add.i32 %x, %y
  ret %x
end
```

**Type parameters.** `class Name<#T, #U: bound>`, `interface Name<#T>` and
`fun name<#T, #U: bound>(...)` declare them; inside the declaration `#T` is a
type (`TypeKind::Param`, an index into the list). A **bound** is a ref type
(it may mention the parameters: `T: ref<Comparable<T>>`); an argument must
be a subtype of it. Without a bound, an argument may be any register type
(a primitive or a ref type). Type-parameter names must not
be type keywords. A parameter may share a class's name (linked modules: std's
`HashMap<#K, #V>` next to an app's `class K`), but then shadows it: the declaration
cannot refer to that class.

**Types that mention parameters.** `T` and `T?` are register, parameter,
return, field and array-element types (`ref<Array<T>>`, `ref<Array<T?>>`), and may be
type arguments (`ref<Box<T>>`, `ref<Map<String, T?>>`). `T?` is "T or absent":
for an unbounded `T` it is an optional of whatever `T` is (see "Optional
values"). A `T` argument may itself be nullable (`Box<String?>`, `Box<i32?>`):
nullability is never erased in the IR.

**Instantiated classes.** `ref<Box<i32>>`, `ref<Box<T>>`, nested to any
depth. A class operand names its instantiation too: `new Box<T>`,
`field.load.t %b, Box<T>::value`,
`call.iface Getter<T>::get(%g)`. An interface entry may be an
instantiation (`iface Getter<A>`, in the class's
own parameters). Subtyping follows interfaces with their
arguments substituted (`IntBox` is a `Getter<i32>`); type
arguments are **invariant**, nullability included (`Box<String>` is not a
`Box<String?>`).

**Generic functions.** `fun name<#T>(...)`. A `call` names one type argument
per type parameter of the callee: `call id<i32>(%x)`,
`call Vec.push<#T>(%v, %x)`. Inside generic code the arguments may mention
the caller's own parameters; they are resolved against the caller's
instantiation. A function whose first `num_this_tparams` parameters are
written `this T` is a **method of a generic class**: those parameters are
exactly the receiver class's (same names and bounds, in order), parameter 0
is the receiver `ref<C<T, ...>>`, and their instantiation comes from the
receiver. Further parameters (`fun Vec.map<this T, U>`) come from the
caller. A direct `call` of such a method names all its type arguments,
which must agree with the receiver's type (the verifier checks the receiver
argument against `ref<C<args>>`). `call.iface` names the
instantiation of the slot's interface, followed by the method's own
type arguments if the method is generic (see "Trait (interface) dispatch"). Extern
functions cannot be generic.

**Bounded calls and operations on `T`.** A value of type `T` is a subtype of
`T?` and of `T`'s bound (made nullable for `T?`), and of nothing else. So
with `G: ref<Getter<i32>>`, `%g: G` can be the receiver of
`call.iface Getter<i32>.get`, and with a class bound the object of
`field.*`. `T` with a bound (and its `T?`) is known to be a
reference: `eq.ref`, `ne.ref`, `nonnull`, `is.type`, `cast` and `const.null`
(only into `T?`) accept it. An unbounded `T` may be a primitive, so these
reject it and its `T?`; only `mov`, calls (`call.t` included), `ret`,
`default` and the `opt.*` ops handle them (see "Equality and hashing" and
"Optional values").

**`Any`.** `ref<Any>` is built in: every reference type, nullability aside, is
a subtype of it, arrays and function types included, and `is.type` with it is
true for every non-null object. A module may declare `interface Any` (no fields) to give it
virtual methods: classes then `iface Any`, and a
`call.iface Any::m` on an array or function value runs `Any`'s own
implementation (`adopt_any` gives arrays and closures an `Any` dispatch table).

**Equality and hashing.** `%b = call.t Any::equals(%x, %y)` and
`%h = call.t Any::hashCode(%x)` (operands of one type: a type parameter, `T` or
`T?`, a primitive or a struct; `bool` / `u64` result) call a method of `Any` on
values that need not be objects, resolved per instantiation, so generic
collections need no boxing:

- 32-bit and narrower integers: `eq.i32`; hash `x ^ (x >>> 16)`, zero-extended (= `hash.i32`)
- `i64`/`u64`: `eq.i64`; hash `x ^ (x >>> 32)` (= `hash.i64`)
- `f64`: like `eq.f64`, but NaN equals NaN; hash `hash.i64` of `f64.to.i64 x`
  (= `hash.f64`)
- `bool`: `eq.bool`; hash `1231` / `1237` (= `hash.bool`)
- a reference: `equals` is true for the same reference and false if just one
  is null, else the object's virtual `equals`; `hashCode` is `0` for null,
  else the object's virtual `hashCode`.
- a struct with `equals` / `hash` lines: a direct call of that function;
- any other struct: `equals` compares the fields, each as above; `hashCode`
  starts at `1` and takes `h * 31 + hash(field)` in field order, a nested
  struct hashing the same way. Bytes no field covers do not count.

The module must declare `class Any` with those two slots. Only these two
methods are supported so far. The VM quickens `call.t` per
instantiation into the concrete op or into internal virtual calls
(`$eq.virt` / `$hash.virt`, `$eq.f64.same`, `$eq.struct` / `$hash.struct`),
which never appear in IR text or images.

**`.t` ops.** `field.load.t`, `field.store.t`, `array.new.t`,
`array.load.t` and `array.store.t` access storage whose type is a type
parameter of **unknown kind** (an unbounded `T` or its `T?`), or an optional
value: the width depends on the instantiation. They are required there and
rejected everywhere else (structs aside), where the concrete suffix is
required (`.ref` for a bounded `T`, `.i32` for `Box<i32>.value` even in
generic code).

**Reified type tests.** `is.type` and `cast` targets may mention type
parameters (`is.type %o, ref<Box<T>>`); the test is exact per
instantiation, nullability of the arguments included (`Box<String?>` does not
pass `is.type %o, ref<Box<String>>`). Classes have no parent, so only the exact
instantiation passes: `IntBox` is a `Getter<i32>` through its `iface`, not a `Box<i32>`.

**Runtime model:**

- **One MethodTable per exact instantiation**, created lazily on first use and
  cached, with its own layout: `Box<i32>` has an `i32` field at offset 8,
  `Box<String>` a ref field the GC scans. MethodTables are keyed by the closed
  referenced type, so nullability of type arguments, elements and signatures is
  part of the key. The outer nullable bit is not: `Box<String>?` shares
  `Box<String>`. `MethodTable::type_args` holds the exact arguments. A
  closure's MethodTable points at its `fn<...>` instantiation's.
- **Generic context.** A method with `this` parameters takes its
  instantiation from the receiver's MethodTable: the MethodTable of
  the method's class (the receiver's own, as classes have no parent). Other type parameters come
  from the caller as a hidden *instantiation descriptor*: the closed type
  arguments, computed from the call's type arguments and the caller's own
  instantiation. In the VM the descriptor selects the callee's
  per-instantiation body and travels in the frame (`Task::Frame::body`),
  not in a register slot.
- **Quickening.** On the first call of a (function, instantiation), the
  VM builds an `FnBody`: a copy of the blocks with every `.t` op
  rewritten to its concrete width, the RefMap of the instantiated register
  types, and the MethodTables / field offsets of every class, array and
  type-test operand, all resolved for that instantiation. Bodies are cached
  per (function, exact type arguments); call sites cache the resolved
  callee body (per call for `call`, per MethodTable slot for
  `call.iface`), so after the first call generic code runs like
  monomorphic code. The copy keeps the IR's block and instruction indices,
  so a pc maps back to the IR instruction. Non-generic functions have one
  body that runs the IR's own instructions.
- Each `Task::Frame` points at its body and its RefMap, so the GC scans the
  frame with the instantiation's ref map.

**Invalid instantiations** (a byref where a `T?` needs one) are a runtime error
when the MethodTable or body is first built. Bounds are checked statically at
every use, so they cannot fail at runtime.

## Functions, globals, registers, blocks

- A **module** is a list of globals, classes and functions.
- A **global** (`global name: type`) is a module-level static slot of any
  storage type (any primitive or a ref type). Globals
  start zeroed / null and ref globals are scanned as GC roots. If a module
  defines a void zero-parameter function `__kit_init`, the VM runs
  it once before the first entry call.
- **Lazy initialization** (`global name: type init F`): `F` (a non-generic
  function with no parameters and no result) initializes the global. The
  runtime runs `F` on the first `global.load` / `global.store` of any global
  that names it, then executes that instruction again. While `F` runs,
  stores to its globals mark them initialized, and loading one of them before
  it was stored is a runtime error ("cyclic initialization"), so code never
  sees an uninitialized value. kitc emits one `F` per source file
  (`[module]__init.<file id>`); objects and enum classes are
  [immortal classes](#immortal-classes) with their own initializers.
  Compiled code tests a ready flag only for globals that were not yet
  initialized when it was compiled.
- An **extern function** (`extern fun name(%a: T): R`) has no body and uses the ordinary
  `call` opcode. Its optional binding line selects a runtime native (`native`),
  a bundled scalar C symbol (`c`), or a JIT intrinsic (`intrinsic`). Without a
  binding line it names a runtime native by its Kit name. The `exit` intrinsic
  takes one `i32` and unwinds the VM entry. Its IR result type is `void`.
- A **function** has a name, typed parameters, an optional return type
  (no return type means `void`), extra registers, and a list of basic blocks.
- **Parameters are the first registers**: `regs[0 .. num_params)`. The other
  registers follow in declaration order. On entry, every non-parameter
  register holds zero (`0`, `0.0`, `false` or `null`). The GC relies on this
  because a `ref` slot is never garbage.
- **Definite assignment.** A `byref` register must be written on every path
  from the entry before it is read; parameters count as written. The verifier
  checks this with a forward "must" dataflow over the CFG (unreachable blocks
  are not checked). Every other register may be read unwritten and gives its
  zero; kitc still writes non-null refs and `T` registers first, but the
  verifier does not enforce it. Use `default` to give a register its zero
  explicitly (see "Nullability").
- Register, label and function names must be unique in their scope.
- The first block is the entry block. Each block is a non-empty list of
  instructions. The block ends with exactly one terminator (`jmp`, `br`,
  `switch`, `ret`, `ret.err`, `throw`, `trap`, or a `.try` call), and the terminator appears only at the
  end. There is no fall-through. `throw` has no successor in the block graph; the exceptional
  edges to handler blocks are described by the function's handler table ("Exceptions").
- Calls are direct and use the callee's name. Calls to a function defined
  later in the file and recursive calls are both fine.

## Modules and metadata

A program records which modules it was built from and what another module may
use of each declaration ([modules.md](../design/modules.md) "Structured linking"):

```
module "metrics-core" "0.1.0" deps "util"

meta private file "Registry.kit"
global [metrics-core]count: i32

meta internal
fun [metrics-core]reset()
...

meta private file "IO.kit"
native kit.rt.stdoutWrite
extern fun [std]rtStdoutWrite(%bytes: ref<ReadOnlyArray<u8>>, %len: i32)
```

- `module "name" "version" [deps "a", "b"] [implicit]` declares a module (`""`:
  no version). `implicit` marks the module of the unprefixed names, which sees
  every module.
- A declaration belongs to the module of its `[module]` prefix, else to the
  implicit one. The built-in types `Any` and `String` are std's.
- `meta public|internal|private [kind] [owner "Type"] [file "Name.kit"]` precedes a
  global, struct, class, function, field or `virtual` method; without it a declaration
  is public source. `private` is file-private for a top-level declaration (`file`
  names it) and class-private for a member.
- `kind` says why the compiler generated a declaration: `tuple`, `cell`,
  `lambda`, `structBox`, `structMethod`, `structEquals`, `structHash`,
  `equalityDispatch`, `globalInit`, `traitGetter`, `traitSetter` or `traitInit`. `owner` names the type it
  was generated for. (A class's `traitGetter` and `traitSetter` read and write the stored property that
  implements the `get$x` and `set$x` slot of a trait property; `traitInit` is reserved: kitc no longer emits trait
  initializer functions, a trait's field initializers run inline in the constructor of the class that implements it.)
  Nothing is recognized by its name.
- `native <binding>`, `c <symbol>` or `intrinsic <name>` can precede an `extern fun`.

The linker also numbers the dispatch *colors* of interface slots (`VMethodInfo::color`, `Module::num_dispatch_colors`) and
sets `CallInfo::color` of each `call.iface`; they are derived, never written in text or images. `Any`, if declared, is an interface (a trait) with no
type parameters or fields (the verifier rejects a class `Any`).

The [linker](../../compiler/image/ImageLinker.kit) rejects a module given twice or a missing dependency, and a
reference from one module to another's declaration (call, field or global
access, `new`, supertype) that is not public or whose module is not a
dependency, directly or transitively (std always is one). Method tables may name
implementations of any visibility, such as an interface's default method. A `tuple` declaration belongs to no
module: every part that uses a shape defines it and one copy is kept. Parts
without `module` lines are not checked. Types expected across parts (parameters,
results, fields) are checked by the verifier on the linked program.

## Opcodes

All opcodes are defined in one X-macro table, [`src/ir/ops.def`](../../src/ir/ops.def).
It has a base opcode per operation (`kit::Op`, one byte) and, for the
parameterized operations, one *spelling* row per type: a spelling gives the
mnemonic, the operation family, the modifier stored in `Instr::mod`, operand
shape, result type and operand types. A base with one spelling is
unparameterized and its modifier is zero. The printers, the Kit
image encoder and verifier (through the generated [`OpTable.kit`](../../compiler/image/OpTable.kit)) and the
VM are all driven by this table. The **family** is the operation without its
type (`eq.i32` and `eq.u64` are both `Eq`), so code that treats the types of an
operation alike asks `op_family` instead of listing opcodes; code that needs the
exact spelling asks `op_info(instr)`.

Notation: `%d` is the destination, and `%a`, `%b`, `%c` are register operands.
In the **Binary** and **Store** shapes, `%b` may be replaced by an
**immediate** of the operand's type, as in `%i = add.i32 %i, 1`.

### Constants and moves

| opcode       | form                  | notes                          |
|--------------|-----------------------|--------------------------------|
| `const.i32`  | `%d = const.i32 -5`   | `%d: i32`                      |
| `const.i64`  | `%d = const.i64 1`    | `%d: i64`                      |
| `const.f64`  | `%d = const.f64 1.5`  | also `inf`, `-inf`, `nan`      |
| `const.bool` | `%d = const.bool true`| `true` / `false`               |
| `const.null` | `%d = const.null`     | `%d`: any nullable ref type (or a bounded `T?`) |
| `default`    | `%d = default`        | `%d`: any type; its zero value: `0`, `0.0`, `false`, `null` (also for non-null refs and `T`, see "Nullability") |
| `mov`        | `%d = mov %a`         | any type; `%a` assignable to `%d` |
| `nonnull`    | `%d = nonnull %a`     | `%a`: any ref; `%d` gets it as non-null; traps on null (see "Nullability") |

### Integer arithmetic: `T` ∈ {`i32`, `i64`}

| opcode          | form                    | semantics |
|-----------------|-------------------------|-----------|
| `add.T` `sub.T` `mul.T` | `%d = op %a, %b\|imm` | wrapping two's complement |
| `div.T` `rem.T` | `%d = op %a, %b\|imm`   | truncating; divide by zero is a runtime error; `MIN / -1 = MIN`, `MIN % -1 = 0` (JVM-like) |
| `and.T` `or.T` `xor.T` | `%d = op %a, %b\|imm` | bitwise |
| `shl.T` `shr.T` `ushr.T` | `%d = op %a, %b\|imm` | shift amount masked to 5 or 6 bits; `shr` is arithmetic, `ushr` is logical |
| `neg.T`         | `%d = neg.T %a`         | wrapping |

### f64 arithmetic (IEEE 754)

`add.f64`, `sub.f64`, `mul.f64`, `div.f64`, `rem.f64` (C `fmod`) use the
form `%d = op %a, %b|imm`. `neg.f64` uses the form `%d = neg.f64 %a`.

### Bool logic

`not` (`%d = not %a`), and `and.bool`, `or.bool`, `xor.bool`
(`%d = op %a, %b|imm`). These do not short-circuit. The front end lowers
`&&` and `||` to branches.

### Comparisons (the result is always `bool`)

| opcode | operand types |
|--------|---------------|
| `eq.T` `ne.T` `lt.T` `le.T` `gt.T` `ge.T` | T ∈ {`i32`, `i64`, `f64`} (f64 follows IEEE: any comparison with NaN is false, except `ne`) |
| `eq.bool` `ne.bool` | `bool` |
| `eq.ref` `ne.ref`   | `ref` (identity; the second operand must be a register) |

`hash.i32` `hash.i64` `hash.f64` `hash.bool` (`%h = hash.i32 %x`, result
`u64`) hash a primitive (see "Equality and hashing").
References have no identity hash: hash one with `call.t Any::hashCode`.

### Conversions: `<from>.to.<to>`

| opcode       | semantics |
|--------------|-----------|
| `i32.to.i64` | sign-extend |
| `i64.to.i32` | truncate (wrap) |
| `i32.to.f64` | exact |
| `i64.to.f64` | round to nearest |
| `f64.to.i32` | truncate toward zero, saturating; NaN becomes 0 (JVM-like) |
| `f64.to.i64` | truncate toward zero, saturating; NaN becomes 0 |
| `i32.to.i8`, `i32.to.i16` | truncate, then sign-extend |
| `i32.to.u8`, `i32.to.u16` | truncate |
| `i32.to.u32`, `u32.to.i32`, `i32.to.char` | same bits (`char` is not range-checked) |
| `i64.to.u64`, `u64.to.i64` | same bits |
| `u32.to.i64`, `u32.to.u64` | zero-extend |
| `u64.to.u32` | truncate |
| `u32.to.f64`, `u64.to.f64` | exact / round to nearest |
| `f64.to.u32`, `f64.to.u64` | truncate toward zero, saturating (negative values and NaN become 0) |

### Calls and control flow

| opcode | form | notes |
|--------|------|-------|
| `call` | `%d = call f(%x, %y)` or `call f(%x)`, `call id<i32>(%x)` | direct call; arity and argument types must match. The result may be dropped. A void callee must not have `%d`. A generic callee takes one type argument per type parameter (see "Generics"). |
| `call.iface` | `%d = call.iface Getter<i32>::get(%g)` | trait (interface) call through the receiver's dispatch table (one indexed load by the slot's color); traps on a null receiver. There is no `call.virt`: its opcode slot is retired (`retired.call.virt`) and the image reader rejects it |
| `jmp`  | `jmp label` | terminator |
| `br`   | `br %c, then_label, else_label` | `%c: bool`; terminator |
| `switch` | `switch %v, default_label, [k0 -> b0, ...]` | `%v: i32`, `u32`, `char`, or narrower integer (`i8`, `u8`, `i16`, `u16`); `i32` keys (unique); terminator |
| `ret`  | `ret %a` or `ret` | `%a` must have the function's return type; plain `ret` is only allowed in void functions; terminator |
| `ret.err` | `ret.err %e` | returns the error `%e` from a fallible function (see "Error values"); terminator |
| `call.try`, `call.iface.try` | `%d = call.try f(%x) -> ok, err(%e) -> bad` | `call`, `call.iface` of a fallible target; terminator (see "Error values") |
| `trap` | `trap "message"` | immediately raises a runtime error with the message (valid UTF-8) and a kit stack trace; terminator |

### Heap: objects, arrays, strings

`T` is a *storage suffix*: `i8`, `u8`, `i16`, `u16`, `i32`, `i64`, `f64`,
`bool` or `ref`. It must match the stored type: `.ref` for every ref type,
`.i32` for `u32` and `char`, `.i64` for `u64` (see "Integer types"). A load
gives a value of the stored type; a store to 8- or 16-bit storage takes an
`i32` and keeps its low bits. For `.ref`, the loaded / stored
register must have exactly the field's or element's ref type.

| opcode | form | types / semantics |
|--------|------|-------------------|
| `new` | `%d = new Foo`, `%d = new Box<T>` | `%d: ref<Foo>`; all fields zero / null |
| `const.obj` | `%d = const.obj Op, k` | instance `k` of an [immortal class](#immortal-classes); `%d: ref<Op>` |
| `const.entries` | `%d = const.entries Op` | `%d: ref<ImmutableArray<Op>>`, the instances of an immortal class |
| `field.load.T` | `%d = field.load.T %o, Foo::x` | `%o: ref<Foo>`; `%d` has the field's type |
| `field.store.T` | `field.store.T %o, Foo::x, %v` | `%v` has the field's type (an `i32` if 8 or 16 bits) |
| `array.new.T` | `%d = array.new.T %len` | `%len: i32`; `%d: ref<Array<E>>` with E stored as T (the array type comes from `%d`); elements zero / null |
| `array.len` | `%d = array.len %a` | `%a`: any array type → `i32` |
| `array.freeze` | `%d = array.freeze %a` | `%a: ref<Array<E>>`; `%d: ref<ImmutableArray<E>>`, the same object; unsafe, see "Array kinds" |
| `array.load.T` | `%d = array.load.T %a, %i\|imm` | `%a`: any array type with element `E`, `%i: i32`; `%d: E` |
| `array.store.T` | `array.store.T %a, %i\|imm, %v` | `%v: E` (an `i32` if 8 or 16 bits) |
| `new.inline` | `%d = new.inline %len` | `%d: ref<C>`, `C` a class with an [inline array](#inline-array-fields); `%len: i32`; allocates the object with `%len` zeroed elements (traps if negative) |
| `field.array.len` | `%d = field.array.len %o` | `%o: ref<C>`, `C` a class with an inline array → `i32` |
| `field.array.load.T` | `%d = field.array.load.T %o, %i\|imm` | `%o: ref<C>` as above, `%i: i32`; `%d: E`, the inline array's element type; bounds-checked like `array.load.T` |
| `field.array.store.T` | `field.array.store.T %o, %i\|imm, %v` | `%v: E`; bounds-checked; an `ImmutableArray` is written only where a readonly field may be (see "Readonly fields") |
| `field.load.t` `field.store.t` `array.new.t` `array.load.t` `array.store.t` | as above | storage of an unbounded type parameter `T` (see "Generics", `.t` ops) |
| `const.str` | `%d = const.str "text"` | `%d: ref<String>`; the literal lives in the non-moving image area |
| `string.len` | `%d = string.len %s` | `%s: ref<String>` → `i32` byte length |
| `global.load.T` | `%d = global.load.T name` | `%d` has the global's type |
| `global.store.T` | `global.store.T name, %v` | `%v` has the global's type (an `i32` if 8 or 16 bits) |

String literals use the escapes `\n`, `\t`, `\"`, `\\` and `\xNN` (any
byte); every other character is taken as is. The decoded bytes must be valid
UTF-8 (`"\xff"` is an error). The canonical form escapes `"`, `\`, newline,
tab and other control bytes (`\xNN`), and prints everything else verbatim.

**Runtime errors** (with a kit stack trace): using `null` as the object /
array / string operand (`null reference in 'field.load.i32'`) or as the
operand of `nonnull` (`null reference in 'nonnull'`), an array index
outside `[0, length)`, a negative `array.new` length, and running out of
memory (live data exceeds the heap limit). Ref stores go through the GC
write barrier.

### Temporary debug output

| opcode | form | output |
|--------|------|--------|
| `print.i32` `print.i64` `print.f64` `print.bool` | `print.T %v` | the value and a newline (f64 in shortest round-trip form) |
| `print.str` | `print.str %s` | the string's bytes and a newline; `null` prints `null` |

These exist only so programs can show results until there is a standard
library. Do not build on them.

### Profile sites

The text parser accepts and ignores an optional trailing `!site N` on an
instruction, so older `.kir` files still load (`tests/data/ir/fib.kir`). `Instr` has no
per-instruction `site` field, so the parser drops the number. kitc's printer
(`compiler/ir/IrPrinter.kit`, via `IrInstr.renderWithSite`) writes `!site N` after each
call, `new`, `array.new`, `new.inline` and closure instruction that lowering numbered
(`FnEmitter.site()`), so `kit compile --emit-kir` output carries them. The C++ printer
(`src/ir`) never prints them.

### Closures

First-class closures (`P3a`, see `ops.def`):

| opcode | form | meaning |
|---|---|---|
| `closure.new` | `%d = closure.new body[<targs>](%c0, ...)` | allocates a closure running `body` (a 0-capture site returns an immutable image-heap singleton); captures `%c0, ...` match `body`'s `captures` clause; result type is `ref<fn<(P1...) -> R>>` (omitting parameter 0 `%env`) |
| `closure.cap` | `%d = closure.cap %env, idx` | reads capture slot `idx` from parameter 0 (`%env`) inside a capturing function (`LoadRef` barrier when the capture type is a ref) |
| `closure.call` | `[%d =] closure.call %c(%a0, ...)` | traps if `%c` is null; invokes `%c`'s body passing `%c` as parameter 0 (`%env`) and `%a0, ...` as parameters `1..` |
| `closure.call.try` | `[%d =] closure.call.try %c(%a0, ...) -> ok, err(%e) -> bad` | `closure.call` of a fallible function type; terminator |

A closure body function may declare optional captures right after its return type:

```
fun lam(%env: ref, %x: i32): i32 captures i32, ref<Box>
```

The body always takes `%env: ref` (or `ref?`) as parameter 0 and cannot declare
`this` type parameters or be `extern`. Capturing bodies (`!captures.empty()`)
cannot be invoked via direct `call`. `fn` is reserved and cannot be used as a
class or type-parameter name. At runtime, `is.type` / `cast` on `ref<fn<(...) -> R>>`
match against the instantiated function signature, including nullability of
parameters and the result.

## Error values

A function, a virtual method and a function type may be **fallible**: written `!` before the
result type (`fun read(%p: ref<String>): !i32`, `virtual next(): !void`,
`ref<fn<(i32) -> !i32>>`). A fallible target returns either its result or an **error**, a non-null
reference. The design is in [errors.md](../design/errors.md).

- `ret.err %e` returns the error `%e`, a non-null ref of any kind. It is only allowed in a fallible
  function; `ret` in one returns normally.
- A fallible target is only called with a `.try` form (`call.try`,
  `call.iface.try`, `closure.call.try`), and any other target only with the plain form. The call is
  a terminator with two successors, which must differ:

  ```
  %v = call.try parse(%s) -> ok, err(%e) -> bad
  ```

  `%v` is written only on the edge to `ok`, and `%e` only on the edge to `bad`: on the other edge
  each keeps what it held, and definite assignment (of byrefs) treats them so. `%e` has type `ref` (or
  `ref?`); `cast` and `is.type` recover the class.
- Fallibility is part of a signature. It is not converted: an implementation is fallible exactly
  when its slot is, and `fn<(P) -> R>` and `fn<(P) -> !R>` are different types.
- The runtime has no error edge of its own, so these cannot be fallible: the entry function, global
  initializers, struct `equals` / `hash` functions, the methods of `Any`, and extern functions. The
  host cannot call a fallible function.

## Exceptions

`throw %e` raises the object `%e`, a non-null class reference (`ref` or `ref<C>`), and ends its
block. An instruction may leave its function by an exception: `throw`, a call, a lazy global access,
or one that faults (null, bounds, division by zero, bad cast, `trap`), which the runtime turns into
an exception of std ([jit.md](jit.md#exceptions)). The design is in [errors.md](../design/errors.md).

A function has a table of **handlers**, ordered innermost first. In the text format they follow the
last block, one per line:

```
fun main(): i32
  regs %ex: ref<Boom>, %code: i32
entry:
  jmp try
try:
  call risky()
  jmp done
recover:
  %code = field.load.i32 %ex, Boom::code
  ret %code
done:
  ret 0
  catch Boom [try, try] -> recover(%ex)
end
```

- `catch C [first, last] -> label(%r)` covers the blocks from `first` to `last` in the order of the
  text, both included. In memory and in images it is the index range `[start_block, end_block)`.
- An exception raised inside a covered block goes to the first handler in the table whose range
  holds that block and whose class `C` the object is an instance of. `%r` receives the object and
  execution continues at `label`. Without such a handler it goes on to the caller, and an exception
  nothing takes ends the entry call with `uncaught exception C[: message]` and the stack trace
  (`message` is the class's `ref<String>` field of that name, if it has one).
- `C` is a class that is neither an interface nor generic. There is no catch-all: the root class of
  the hierarchy catches everything in it. `%r` is `ref` or a type that can hold a `C`. The handler
  block is not the entry block.
- A handler block sees every other register as it was when the exception was raised: an instruction
  that did not finish has not written its destination.
- For definite assignment each covered block has an edge to the handler, taken before the block's
  first instruction, on which `%r` is assigned. A register the handler reads must therefore be
  assigned on entry to every block the handler covers.
- A global initializer that an exception leaves stays "in progress": a later access reports a cyclic
  initialization.

## Source positions

Instructions carry the file, line and column they were lowered from, as a sparse side table: a
block's `marks`, by increasing instruction index, each giving the position of the instructions
from there up to the block's next mark. `Block::position(i)` reads it. A position does not carry
into the next block, and line 0 (also: before a block's first mark) means no position. Columns
count bytes from 1 and stop at 65535. `file` indexes `Function::sources`; a function has more
than one file when code from another was lowered or inlined into it.

- **What gets one.** The position of the innermost expression or statement being lowered
  (`FnEmitter::loc` in [compiler/lowering](../../compiler/lowering/FnEmitter.kit)): a binary
  operation's is its operator. Hand-built IR, text IR and generated equality and box functions
  have none. The text format does not spell positions, so printing a module drops them.
- **File names** do not depend on where the sources lie: std's start at `std/`, a project's are
  relative to their module's directory, a file below a `--source-root` of `kit compile` is
  relative to that, and any other file is named as its path was given.
- **Passes that move instructions** (inlining, SSA) keep their positions, so they append with
  `Block::append` rather than pushing to `instrs`.
- **Stack traces** print a line per frame, `  at NAME (FILE:LINE:COL)`, for the instruction that
  faulted or is calling out; `  at NAME (block 'LABEL')` for code without positions.

The image stores the table per function ([image.md](image.md)).

## Text format

```
fun sum_to(%n: i32): i32
  regs %total: i32, %i: i32, %c: bool
entry:
  %total = const.i32 0
  %i = const.i32 0
  jmp loop
loop:
  %c = le.i32 %i, %n
  br %c, body, exit
body:
  %total = add.i32 %total, %i
  %i = add.i32 %i, 1         ; immediate operand
  jmp loop
exit:
  ret %total
end
```

### Lexical rules

- `;` starts a comment that runs to the end of the line.
- The format is line-oriented: each instruction, label, header and `regs`
  line ends with a newline. Blank lines are ignored.
- Identifiers match `[A-Za-z_][A-Za-z0-9_.$]*`. Mnemonics, labels and
  function names may contain `.`; `$` separates the parameter types in an
  overloaded function's name ([overloading.md](../language/overloading.md)).
- Symbol names may be module-qualified ([modules.md](../design/modules.md)):
  `[module]package.Name::member`. `[module]` (letters, digits, `_`, `.`,
  `-`) names the module, `::` separates a class from its members (methods,
  fields, `init`, `__init`). Field references and
  `call.iface` targets are `Class::member` (or `Class<args>::member`).
  kitc prefixes the declarations of std and of named modules
  (`[std]ArrayList`, `[metrics-core]metrics.Counter`); the built-in `Any` and
  `String` classes, tuple classes, `__kit_init` and the declarations of the
  implicit `app` module stay unprefixed.
- An optional first line `entry NAME` names the entry function (default
  `main`), e.g. `entry [demo-app]main` for a kit.toml app.
- Registers are written `%name`, where the name uses the same characters as
  identifiers (`%0` is allowed).
- Numbers are an optional `-` followed by decimal digits. Floats also allow
  `.`, an exponent (`1e-9`, `1e+20`), `inf`, `-inf` and `nan`. A literal is
  read according to the type its opcode expects, so `add.f64 %x, 1` means
  `1.0`. Integer literals are range-checked for `i32`.
- String literals are written `"..."` on one line (see the escapes above).
- A type parameter is written `#Name` where it is declared and where it is used, like a
  register's `%`. The sigil is required. Inside `[...]` an open signature names the type
  parameters of the declaration it identifies: a function's own (class parameters first,
  then the method's), or the declaring class's for a virtual method. So `ArrayList::add[ref<ArrayList<#T>>, #T]`
  uses `ArrayList`'s `T`, and `implement MutableList<#T>::add[#T]` uses `MutableList`'s.
  The linker resolves each name to its position in that declaration (`canonicalize_decl_sigs`,
  `canonicalize_call_sigs`), and the printer writes the names back. Identity stays positional
  (`Function::sig()` is `[#0]`), and the ordinal form `#N` is still accepted as input.
- `fun`, `class`, `field`, `regs` and `end` are keywords only where the grammar expects them.
  A block may be labelled `end:`, but nothing else may be named `end`.

### Grammar

```
module    := NL* (moduledef NL+)* ['entry' IDENT (NL+ | EOF)] ((global | struct | class | function) NL*)* EOF
moduledef := 'module' STRING STRING ['deps' STRING (',' STRING)*] ['implicit']
meta      := 'meta' ('public' | 'internal' | 'private') [IDENT] ['owner' STRING] ['file' STRING] NL
             ; optional before struct, global, class, function, field and virtual
binding   := ('native' | 'c' | 'intrinsic') IDENT NL                ; optional before an extern function
struct    := 'struct' IDENT 'size' NUMBER 'align' NUMBER NL ('field' IDENT ':' type 'at' NUMBER NL)* smember* 'end' (NL | EOF)
           | 'struct' IDENT tparams NL ('field' IDENT ':' type NL)* smember* 'end' (NL | EOF)   ; generic: laid out per instantiation
smember   := 'equals' IDENT sig NL | 'hash' IDENT sig NL
global    := 'global' IDENT ':' type ['init' IDENT] NL
class     := 'class' IDENT [tparams] ['immortal' NUMBER ['init' IDENT [sig]]] NL member* 'end' (NL | EOF)
           | 'interface' IDENT [tparams] ['extends' IDENT [targs] (',' IDENT [targs])*] NL member* 'end' (NL | EOF)
member    := 'box' type IDENT NL                ; a box: the struct or primitive it holds, and its field
           | 'field' IDENT ':' type ['readonly'] ['inline'] NL
           | 'virtual' IDENT '(' [type (',' type)*] ')' [':' ['!'] type] ['=' IDENT [sig]] NL
           | 'iface' IDENT [targs] NL
           | 'implement' IDENT [targs] '::' IDENT sig ['=' IDENT [sig]] NL   ; after its 'iface' line
function  := ['extern'] 'fun' IDENT [tparams] '(' [param (',' param)*] ')' [':' ['!'] type] ['captures' type (',' type)*] NL
             ('regs' param (',' param)* NL)*
             block+
             handler*
             'end' (NL | EOF)               ; extern functions have only the header line
handler   := 'catch' IDENT '[' IDENT ',' IDENT ']' '->' IDENT '(' REG ')' NL
sig       := '[' [type (',' type)*] ']'     ; open signature; '#T' (or '#N') for the declaration's type parameters
tparams   := '<' tparam (',' tparam)* '>'
tparam    := ['this'] '#'IDENT [':' type]     ; 'this' parameters first, functions only; used as '#IDENT'
targs     := '<' elem (',' elem)* '>'
param     := REG ':' type
type      := prim | 'ref' ['?'] | 'void'
prim      := 'i8' | 'u8' | 'i16' | 'u16' | 'i32' | 'u32' | 'i64' | 'u64' | 'char' | 'f64' | 'bool'
           | ('i' | 'u') WIDTH                 ; 1..63 except 8, 16 and 32 ("Constrained integers")
           | TPARAM ['?']
           | 'ref' '<' elem '>'
           | 'struct' '<' IDENT '>' | 'byref' '<' prim-or-struct '>'
elem      := (prim | 'ref' | TPARAM | fn_elem | array_elem | IDENT [targs]) ['?']
array_elem := ('Array' | 'ImmutableArray' | 'ReadOnlyArray') '<' elem '>'
fn_elem   := 'fn' '<' '(' [elem (',' elem)*] ')' '->' ('void' | elem) '>'
block     := IDENT ':' NL (instr NL)*
; const.obj: IDENT [targs] [',' NUMBER]   (the instance index, 0 if left out)
instr     := [REG '='] MNEMONIC operands ['!' 'site' NUMBER]  ; `!site` parsed and ignored
operands  := (depends on the opcode's shape, see the opcode tables)
callee    := IDENT [targs]                     ; call
           | IDENT targs '::' IDENT | IDENT    ; call.iface: Interface<args>::method or Class::method
member    := IDENT [targs] ('::' IDENT)?       ; new Box<T>, Box<T>::value (or Box::value without arguments)
```

`TPARAM` is a type parameter in scope (of the class or function); inside
`ref<...>` an identifier that is not a primitive, `Array`, `ImmutableArray`,
`ReadOnlyArray`, `fn`, or a type parameter names a class (`Array<E>`,
`ImmutableArray<E>`, and `ReadOnlyArray<E>` name the mutable, immutable, and
read-only array types). `::` is part of an identifier when followed by an
identifier start (`Box::value`), and two `:` tokens after type arguments
(`Box<T>::value`).

### Canonical form

`kit compile --emit-kir` prints the canonical form: structs, then classes (in order), then
functions, two-space indentation, one `regs` line, `, ` separators, return type omitted for `void`, f64 printed in its
shortest round-trip form (always with a `.`, an exponent, `inf` or `nan`),
comments dropped, and one blank line between functions. Parsing text and
printing it again gives the canonical form, and parsing the canonical form
gives back an identical module. The tests check this round trip.

## In-memory encoding

```cpp
struct Instr {          // 16 bytes
  Op       op;          // uint8_t, base opcode from ops.def
  uint8_t  mod;         // TypeKind spelling of a parameterized opcode (0 otherwise)
  uint8_t  flags;       // kImmB: operand b is `imm`, not a register
  uint16_t dst;         // destination register, or kNoReg
  uint16_t a, b, c;     // operands (registers or block indices, by shape)
  int32_t  imm;         // inline 32-bit value, constant-pool index, or side-table index
};
```

| shape  | fields used |
|--------|-------------|
| Const  | `dst`, `imm` = value (`i32` sign-extended, `bool` 0/1, `null` = 0) or index into `Function::consts` (`const.i64`, `const.f64`) |
| Mov, Unary | `dst`, `a` |
| Binary | `dst`, `a`, and `b` or `imm` (when `flags & kImmB`: inline for `i32`/`u32`/`bool`, index into `Function::consts` for `i64`/`u64`/`f64`) |
| Store  | `a`, `b` or `imm` (when `flags & kImmB`: inline `i32` index, or index into `Function::consts` for `i64`/`u64`/`f64`), `c` |
| Call   | `dst` (kNoReg if the result is dropped), `imm` = index into `Function::calls` |
| Jmp    | `b` = target block index |
| Br     | `a` = condition, `b` = then block, `c` = else block |
| Ret    | `a` = value (`ret`), error (`ret.err`) or exception (`throw`), or kNoReg |
| Trap   | `imm` = index into `Function::strings` |
| ConstStr | `dst`, `imm` = index into `Function::strings` |
| New    | `dst`, `imm` = index into `Function::members` |
| FieldLoad | `dst`, `a` = object, `imm` = index into `Function::members` |
| FieldStore | `a` = object, `c` = value, `imm` = index into `Function::members` |
| Effect | `a` (print ops) |
| ClosureNew | `dst`, `imm` = index into `Function::calls` (`callee`, `type_args`, capture `args`) |
| ClosureCap | `dst`, `a` = `%env` (param 0), `imm` = capture index |
| ClosureCall | `dst` (or kNoReg), `a` = closure ref, `imm` = index into `Function::calls` (call `args`) |

- **Constants.** 32-bit and boolean constants/immediates (`i32`, `u32`,
  `bool`, `null`) sit directly in the 32-bit `imm` field. 64-bit literals
  (`const.i64`, `const.f64`, and `kImmB` on `i64`/`u64`/`f64` ops) are
  deduplicated in a per-function 64-bit constant pool, `Function::consts`,
  and referenced by their 32-bit index in `imm` (`Function::const_value`).
- **Calls** keep their variable-length data in a per-function side table,
  `std::vector<CallInfo> Function::calls`. Each entry holds the callee name,
  the resolved callee index into `Module::functions` (filled in by the parser
  or by `link_module` in [src/ir/link.cpp](../../src/ir/link.cpp)), the argument register list and the type arguments
  (`CallInfo::type_args`; for `call.iface` those of the named
  class or interface). New variable-length per-instruction data goes into
  side tables like these, so `Instr` stays fixed-size.
- **Class and field operands** (`new Foo`, `Foo.x`) live in a per-function
  side table `Function::members` like calls do: each `MemberRef` keeps the
  class and field names plus the resolved indices into `Module::classes` and
  `ClassInfo::fields` (resolved by the parser or `link_module`), and the
  class's type arguments (`MemberRef::type_args`).
- **String literals** are in `Function::strings` (deduplicated per function).
- **Branch targets** are block indices. Registers and block indices are
  16-bit, so a function can have at most 65535 of each.

```cpp
struct Function  { std::string name; Type ret; uint16_t num_params; BindingKind binding_kind;
                   std::vector<TypeParam> type_params; uint16_t num_this_tparams;
                   std::vector<Type> captures;
                   std::vector<RegInfo> regs; std::vector<Block> blocks;
                   std::vector<CallInfo> calls; std::vector<MemberRef> members;
                   std::vector<GlobalRef> globals; std::vector<Type> type_ops;
                   std::vector<std::string> strings; std::vector<int64_t> consts;
                   std::vector<SwitchInfo> switches; std::vector<ExceptionHandler> handlers;
                   std::vector<std::string> sources; };
struct Block     { std::string label; std::vector<Instr> instrs; std::vector<SourceMark> marks; };
struct ClassInfo { std::string name; std::vector<FieldInfo> fields; /* vdecls (interfaces),
                   iface_impls, type_params, ... (src/ir/ir.h) */ };
struct Module    { std::vector<GlobalInfo> globals; std::vector<ClassInfo> classes;
                   std::vector<Function> functions; };
```

## Verifier

The verifier is written in Kit ([compiler/verify](../../compiler/verify); entry point `verifyImage` in
[VerifyModule.kit](../../compiler/verify/VerifyModule.kit)) and checks the linked image. There is no native
verifier. It reports every problem it finds:

- duplicate class, field, function, register or label names; reserved class names
- `void` registers; types naming unknown classes
- class / field operands that are unresolved; field and array element types
  that do not match the opcode's storage suffix; exact ref types for objects,
  arrays, strings and ref values (see "Reference types")
- empty or unterminated blocks, and terminators in the middle of a block
- register indices that are out of range, and operand or destination types
  that do not match the opcode
- immediates that are not allowed, or out of range
- branch targets that are out of range
- a `br` condition that is not `bool`
- calls that are unresolved, or whose arity, argument types or result type
  do not match the callee
- a `ret` that does not match the function's return type
- error values: `ret.err` outside a fallible function or of anything but a non-null ref; a plain
  call of a fallible target or a `.try` call of another; `.try` calls without two distinct targets
  and a `ref` error register; fallible externs, entry, initializers and runtime-called methods;
  implementations whose fallibility differs from the slot's
- exceptions: `throw` of anything but a non-null ref; handlers of an extern function, with an empty
  or out-of-range block range, an entry or out-of-range handler block, an unknown, interface or
  generic class, or a register that cannot hold the class
- immortal classes: an interface, generic or boxed one, or one with an inline array; an `init`
  of the wrong shape; `new` of one; `const.obj` / `const.entries` of another class, or
  an instance index out of range
- nullability: `const.null` into a non-null register, and a nullable value
  where a non-null one is expected (see "Nullability")
- definite assignment: a byref register read before it is written
- constrained integers: exact width and signedness everywhere; no width as a
  number (except `mov` with its storage type), type argument, array element,
  boxed value, type-test target or extern type; no overlapping or viewed
  struct field holding one
- generics: type arguments (count, register types, bounds), type parameters
  out of scope, the `this` parameters of
  methods, `.t` vs concrete ops, operations a `T` does not support,
  invariant instantiated types, slot signatures under the
  interface's type arguments, generic externs and generic virtual methods
- `call.t` of anything but `Any::equals` / `Any::hashCode`, or with arguments
  that are not (the same) type parameter
- closures: valid `fn<(...) -> R>` parameter/return/capture types; `captures`
  not on externs or without `%env: ref` param 0; no direct `call` to capturing
  closures; matching captures on `closure.new`; valid `closure.cap` index on
  parameter 0; matching arity/argument/return types on `closure.call`
- runtime-internal opcodes

The verifier keeps what the runtime, the JIT and the GC depend on for memory safety: register kinds and
field / array store widths, reference typing, call arity and argument kinds, error edges, byref escape and
definite assignment, control flow, struct layout, and extern ABI rules. It does not check language
semantics. Those are the front end's job: that a `readonly` field is stored only while its object is
constructed (kitc rejects assignment to a `val`; see "Readonly fields"), that a non-null register is written
before it is read, what a `default` register flows into, that an immortal class's `init` is called only by
the runtime, and that a struct's `equals` / `hash` functions exist and have the right signature.

## Execution

`kit::Vm` (`src/vm/vm.h`) runs a module as machine code compiled by the baseline JIT
([jit.md](jit.md)); there is no interpreter. Execution state is explicit and lives in a Task
(`src/vm/task.h`):

- one fixed-capacity, never-moving region of 64-bit slots (reserved with `mmap`), where each
  activation owns a window `[base, base + regs.size())`
- a fixed-capacity array of `Frame {body, pc, regs}`

Each frame points at the `FnBody` it runs (one per function and instantiation, see "Generics")
and so at its `RefMap` (one bit per register, set for ref-typed registers under that
instantiation), which the GC uses to find and update the roots in every frame of every Task.
Each `Vm` owns a GC heap (`kit::Heap`) and the module's MethodTables. Recursion depth is capped
(`max_frames`) and overflowing it is a "stack overflow" error. Runtime errors include a
kit-level stack trace with [source positions](#source-positions). The VM assumes its input has been verified.

## Planned extensions (not implemented)

Design only: none of this is in [`src/ir/ops.def`](../../src/ir/ops.def) or `compiler/ir/`.
Status and order live in [roadmap.md](../roadmap.md).

### Prefix type syntax

Decided 2026-12-13. The current spelling (`ref<T>`, `#T`, `i32?`) stays until this lands.
Optional values and the `opt.*` ops already exist in the IR, and kitc lowers `.kit`'s `Int?`
to them. Only the text spelling is pending.

- Tags are prefixes: `ref T`, `struct S`, `byref E`, `opt T`. The same type syntax is used in
  signatures, registers, fields and nested type arguments. `<...>` is reserved for generic
  parameters and arguments: `ref Map<$K, $V>`.
- Type parameters are `$T`, at declaration and at use. `$` is still an identifier character in the
  C++ lexer (`src/ir/lexer.cpp`), and the lexical rules above describe it as the separator of
  overloaded names. Confirm that no name uses it any more before the switch.
- `ref T` is a non-null reference to a nominal type named `T`, never to a type parameter. A bare
  `ref` is the untyped non-null reference. Do not infer `ref` inside `<...>`. An unbound `$T` is an
  error, not a class name.
- `opt` applies to the complete type that follows. It may qualify a reference, a primitive, a struct
  or a type parameter, not `void` or a `byref`. Print it once, and never print `?` in prefix IR.
  `.kit` source keeps `T?`.
- `opt $T` with `$T = opt ref String` is `opt ref String`, not a second layer. Normalize before
  interning. `Type::nullable` extends to value types, and `$T` stands for the exact argument, which
  may already be nullable. `opt $T` alone does not prove a reference representation.
- Layout is chosen after substitution: `opt ref String` is one pointer (zero is absent), and optional
  primitives and structs carry a presence flag and an inline payload (see "Optional values").

```text
fun lookup<$K, $V>(%map: ref Map<$K, $V>, %key: $K): opt $V
fun read<$T: ref Any>(%box: ref Box<$T>): $T
fun apply<$T>(%f: opt ref fn($T) -> $T, %x: $T): $T

ref Array<opt ref String>       ; non-null array, nullable elements
opt ref Array<ref String>       ; nullable array, non-null elements
ref Map<ref String, opt struct Point>
byref struct Point
```

Work: the KIR parser, printer, verifier and kitc. Promote a bootstrap seed
(`make kitc-next && make kitc-promote`) before `compiler/` uses the new spelling.

### `indy`: call sites with bootstrap methods

Open: the text syntax is not designed. The intent:

- A call site is backed by a bootstrap method that returns a `CallSite`.
- **Constant bootstraps** (string concatenation for templates, pattern and `String` switches,
  structural `toString` and serializers) resolve at link time to direct targets, which T2 inlines
  through.
- **Mutable `CallSite`s** bind and relink a target inside the fixed module graph. A change
  invalidates dependent T2 code through the deopt machinery. They never load a module or add a
  subclass ([design.md](../design/design.md#reflection-and-loading)).
- Targets and `CallSite`s reuse the structured method references (modules.md, L1-L3).

### Checked arithmetic

Decided: the C# model. Arithmetic wraps by default, and `checked(expr)` / `checked { }` trap on
overflow. The default is the same in dev and build.

- Overflow-checking variants of `add`, `sub` and `mul`, and of narrowing conversions, are a
  modifier value in `Instr::mod` (the D6 orthogonal encoding), not new base opcodes. Text spelling
  is open.
- The trap should use the same exception as division by zero (see [errors.md](../design/errors.md)
  section 3). Proposed, not decided.

### Remaining struct and byref ops (P4)

Already in the IR: `struct`, `byref`, `ref.local`, `ref.field`, `ref.elem`, `ref.view`, `ref.load.*`,
`ref.store.*`, and byref parameters. Not yet:

- `ref.add %r, n`: byref arithmetic, `(base, offset + n)`. Open: element or byte scaling, and whether
  it checks the target range.
- `ref.from_addr`: a byref to native memory, with a null base and an absolute offset (the
  `NativePtr` interop case).
- `ref` / `inout` parameters at the language level, with the escape rules (`scoped`, no returning a
  byref to a local). See [structs.md](../design/structs.md).
- `readonly struct`, `ref struct`, and the tuple migration to `readonly struct`s.
- Inlining and SSA for functions that use structs; they are baseline-only today.

### Spans and string views (P5)

Pure stdlib with no `span.*` ops: `Span<T>`, `MutableSpan<T>` and `StringView`
([spans.md](../design/spans.md); naming is open there) are `ref struct` / `readonly struct` types over
`byref<T>` and `ref.add`.

Dropping the null check on non-null field loads does not need a general definite-initialization
proof: the planned verifier construction rule in [construction.md](../design/construction.md) gives the
same guarantee more cheaply.
