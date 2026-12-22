# Function overloading

Several functions, or several methods of a class, may share a name if their parameter lists
differ.

Overloads must share a return type or a return shape (below). The choice of overload is **static**:
it is made from the static types of the arguments where the call is checked.

## What can be overloaded

- Top-level functions, generic or not. All overloads of a name are in one module and package.
- Methods of a class, struct, trait or object, including overrides of trait methods.
- Constructor functions (`constructor fun`) of the same name, chosen as below. A primary constructor
  cannot be overloaded: a class has at most one, and a class with constructor functions has none.
- Not built-ins or `main`.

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
are ambiguous. The expected type of the call never takes part. A local variable of function type, then a method of the
enclosing class, hides top-level functions of the same name, as without overloading.

## Context parameters

Declarations may differ only in their `context(...)`
([reference.md](reference.md#context-parameters)): `context(log: Log) fun f()` and `fun f()` are two
overloads, as are `context(log: Log) fun f()` and `fun f(log: Log)`. After step 1 above, candidates
with a context type that nothing provides are left out, unless that leaves none. In step 4, between
candidates that are equally specific in their ordinary parameters, the one with more context
parameters wins.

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
| `parse(String): Int`, `parse(Array<Int8>): String` | none: an error |

## Declaration references in KIR

[Structured linking L1](../design/modules.md#structured-linking) gives every overload its
source name and identifies a reference by its **open parameter signature**. Declarations
therefore keep ordinary names and parameter lists; there are no `$`-mangled overload names.
For example:

```text
fun abs(%n: i32): i32
fun abs(%n: i64): i64
fun Box::convert<this #T, #U>(%this: ref<Box<#T>>, %x: #U): ref<String>

%n = call abs[i32](%n)
%r = call Box::convert<String, i32>[ref<Box<#0>>, #1](%box, %value)
%s = call.iface Writer::append[ref<String>](%writer, %text)
```

Direct function signatures include the receiver (and hidden constructor parameters);
trait method declarations (the IR `interface`s that lower traits) exclude it. Type parameters are written by
the declaration's own name as `#T`; the linker maps each name to its position, with the
declaring class's parameters first and the method's after them.
Nested type arguments and nullability are preserved, and binding happens before call-site
substitution. `Char` lowers to the distinct IR type `char` (widened to `i32` for arithmetic),
so `f(Int)` and `f(Char)` remain different declarations.

Adding an overload does not rename an existing declaration or change an already compiled
reference. For direct calls, a `.klib` consumer can be relinked against the new library without
being recompiled as long as the selected declaration's contract remains compatible; virtual
calls name declarations and the linker numbers the slots (L3), so the same holds for them. Recompiling source may select
a different overload according to the rules above. `kit run --entry` needs the full
`name[signature]` reference of an overloaded function.

A `@Native` function has an ordinary Kit name; its native symbol is a separate binding
([ir.md](../internals/ir.md) "Modules and metadata").

## Limits for now

- Operators resolve overloads like written-out calls ([reference.md §2](reference.md#operators)).
  `for` takes the first `size` and `get` with the right parameter count.
- A module cannot add overloads to a name from another one, so user code cannot extend std's
  `stringOf` for its own types.
