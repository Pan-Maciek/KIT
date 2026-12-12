# Function overloading

Several functions, or several methods of a class, may share a name if their parameter lists
differ.

Decided by the user (2026-12-11): kit has overloading; overloads must have something in common,
including their return types, and the compiler **infers** that; the choice of overload is
**static**. The precise rules below were chosen by Claude and may change.

## What can be overloaded

- Top-level functions, generic or not. All overloads of a name are in one module and package.
- Methods, including `open`, `abstract`, `override` and interface methods. A class's overloads of
  a name include the inherited ones.
- Not constructors, built-ins or `main`.

Two declarations conflict if their parameter types are the same. Return types, parameter names,
type parameter names and bounds do not tell them apart. `f(String)` and `f(String?)` differ.

## Choosing one

The choice uses the **static** types of the arguments and is made where the call is type-checked.
In generic code, `abs(u)` with `u: U` picks the generic `abs(T)` even if `U` is `Int` at run
time. (Picking per instantiation would be a separate, explicit feature.)

1. Keep the declarations that are visible and take this many arguments (and type arguments, if
   written). If one is left, the call is checked against it as if there were no overloading.
2. Otherwise check the arguments. A parameter type that all candidates agree on is the expected
   type of its argument; if they differ there is none, so an integer literal is an `Int`. A
   lambda is checked after the choice and only its parameter count narrows it.
3. Keep the candidates that accept the argument types.
4. Take the most specific one: `A` is more specific than `B` if `B` accepts `A`'s parameter
   types and not the reverse. So `f(Int)` beats `f(T)`, and `f(String)` beats `f(String?)`.
   No single most specific candidate is an ambiguity error.

If type arguments make two of a class's methods equal (`f(T)` and `f(Int)` on `B<Int>`), calls
are ambiguous. The expected type of the call never takes part. A local function value, then a method of the
enclosing class, hides top-level functions of the same name, as without overloading.

## Return types

The overloads of a name must return the same type, or the same **shape** of one parameter:

1. If all return types are the same, nothing more is needed.
2. Otherwise, for one parameter position, take each overload's return type and its supertypes
   (not `Any`) and write that parameter's type as `_`. Some shape must appear for every
   overload.

| Overloads | Shape |
|---|---|
| `append(Int): StringBuilder`, `append(String): StringBuilder` | `StringBuilder` |
| `abs(Int): Int`, `abs(Long): Long`, `abs(T): T` | `_` |
| `assertThat(Int): IntAssert`, `assertThat(T): ValueAssert<T>`, both implementing `Assert<…>` | `Assert<_>` |
| `parse(String): Int`, `parse(Array<Byte>): String` | none: an error |

## Symbol names today

**Planned replacement:** [P3.5 structured linking](modules.md#structured-linking).
Canonical KIR names the selected declaration with a parameter signature, e.g.
`call.virt [io]Writer::append[ref<String>](%writer, %text)`. Adding an overload
must not rename an existing declaration or change an already compiled call. The
source rules above still govern fresh compilations.

A function that is not overloaded keeps its name. An overloaded one is named after its parameter
types, `name$T1$T2`, for example `[app]abs$Int` or `Box::put$String$n`:

- a type is its name, followed by `$n` if nullable; for a class in a non-empty package, the package
  precedes the simple name (`pkg.Name`), and for a class in a named module (other than root-package
  `std` or implicit `app` types) the escaped module name precedes it with `..`
  (`mod_dname..pkg.Name`, escaping `_` → `__`, `-` → `_d`, `.` → `_p`);
- type arguments are wrapped as `$of$A$B$end` (`ArrayList$of$Int$end`, `Array$of$…`,
  `Fn$of$params…$ret$end`);
- a function's own type parameter is `T0`, `T1`, …; its class's is `C0`, ….

An override takes the name of the method it overrides, so a subclass adding an overload does not
rename the inherited slot. `@Native` functions keep their native name. `kit run --entry` needs
the full symbol of an overloaded function.

Adding a first overload renames the existing function, so code compiled against the old name
(a `.klib` dependent of a rebuilt dependency) must be recompiled.

## Limits for now

- Indexing, `for` and other conventions (`get`, `set`, `size`) take the first declared method
  with the right parameter count.
- A module cannot add overloads to a name from another one, so user code cannot extend std's
  `stringOf` for its own types.
