# The kit language (front end v0)

kit source files (`.k`) use Kotlin syntax. Front end v0 supports the
**primitive subset**: top-level functions over `Int`, `Long`, `Double` and
`Boolean`, with Kotlin's control flow. Where this document says nothing,
kit behaves like Kotlin; the differences are listed in
[Differences from Kotlin](#differences-from-kotlin).

```kotlin
fun fib(n: Int): Int = if (n < 2) n else fib(n - 1) + fib(n - 2)

fun main(limit: Int): Int {
    var count = 0
    for (n in 2..limit) {
        var d = 2
        var prime = true
        while (d * d <= n) {
            if (n % d == 0) { prime = false; break }
            d++
        }
        if (prime) count++
    }
    return count
}
```

```sh
kit run examples/primes.k 10000              # calls main(10000), prints 1229
kit run examples/fib.k --entry fibLong 90    # any function can be the entry
kit check examples/*.k                       # compile and verify only
kit ir examples/gcd.k                        # print the lowered IR
```

There is no printing yet, so programs report results through the return
value of the entry function, which `kit run` prints.

## Supported subset

**Declarations.** Top-level `fun` declarations with typed parameters and an
optional return type (none means `Unit`). A body is either a block
`{ ... }` or an expression `= expr`. An expression body without a declared
return type gets the type of the expression (`fun sq(x: Int) = x * x`).
Functions can call each other in any order, including recursively. A
function whose return type is inferred cannot be called recursively (declare
the type), as in Kotlin.

**Types.**

| kit       | IR     | notes |
|-----------|--------|-------|
| `Int`     | `i32`  | |
| `Long`    | `i64`  | |
| `Double`  | `f64`  | |
| `Boolean` | `bool` | |
| `Unit`    | (none) | the "no value" type; a Unit function returns IR `void` |
| `Nothing` | (none) | type of `return`, `break`, `continue`; may be declared as a return type |

**Variables.** `val` (read-only) and `var`, with an optional type
annotation; otherwise the type is inferred from the initializer, which is
required. Locals are block-scoped and may shadow outer locals and
parameters. Parameters and `for` loop variables are read-only.

**Statements.** Assignment `x = e` and compound assignment `+= -= *= /= %=`;
`++`/`--` in prefix and postfix form (also inside expressions, with
Kotlin's value: postfix yields the old value); `while`, `do { } while ()` (the
condition sees the body's locals); `for (i in range)`; unlabeled `break` and
`continue`; `return`.

**Ranges.** `a..b`, `a until b`, `a..<b`, `a downTo b`, each optionally
followed by `step s`. The bounds are `Int` or `Long`. A range can appear only
as a `for` iterable or right of `in` / `!in` (in expressions and `when`
branches). `step` is not supported in `in` checks.

**Literals.** Decimal, hex (`0xFF`) and binary (`0b101`) integers, with
`_` separators (`1_000_000`) and the `L` suffix for `Long`; doubles (`1.5`,
`.5`, `1e9`, `2.5e-3`); `true`, `false`. An integer literal without `L` is an
`Int` if it fits and a `Long` otherwise, unless the expected type is `Long`
(`val x: Long = 1`, an argument for a `Long` parameter, ...).

**Operators**, from loosest to tightest:

| precedence | operators |
|-----------|-----------|
| disjunction | `\|\|` (short-circuit) |
| conjunction | `&&` (short-circuit) |
| equality | `==` `!=` |
| comparison | `<` `>` `<=` `>=` |
| named checks | `in` `!in` |
| infix calls | `shl` `shr` `ushr` `and` `or` `xor`, `until` `downTo` `step` |
| range | `..` `..<` |
| additive | `+` `-` |
| multiplicative | `*` `/` `%` |
| prefix | `-` `+` `!` `++` `--` |
| postfix | `++` `--` `.f()` `f()` |

Arithmetic and comparison need two operands of the same numeric type (see
below for literals). `==` and `!=` work on any two values of the same type.
Integer arithmetic wraps; `/` and `%` truncate, and dividing by zero is a
runtime error. `Double` follows IEEE 754 (`%` is `fmod`).

**Built-in member functions.**

| receiver | functions |
|----------|-----------|
| `Int`, `Long`, `Double` | `toInt()`, `toLong()`, `toDouble()` |
| `Int`, `Long` | `inv()`; infix `and or xor` (same type), `shl shr ushr` (shift count is `Int`) |
| `Boolean` | `not()`; infix `and or xor` (not short-circuiting) |

`Double` to integer conversions truncate toward zero and saturate, with NaN
becoming 0 (as on the JVM).

**`if` and `when`.** Both are statements and expressions. As an expression,
`if` needs an `else`, and `when` needs an `else` branch (or, with a
`Boolean` subject, both `true` and `false`). The value of a block branch is
its last expression. `when` takes an optional subject, which can also be
declared: `when (val y = f(x)) { ... }`. A branch can list several
conditions (`1, 2 -> ...`) and use `in`/`!in` range checks. Without a
subject, every condition is a `Boolean`.

**Lexical structure.** `//` and nested `/* */` comments. Statements end at
a newline or `;`.

## Differences from Kotlin

- **No implicit numeric widening, and no mixed-type operators.** Kotlin has
  overloads such as `Int + Long -> Long` and `Double * Int -> Double`; kit
  rejects any mix of types: `a + b` with `a: Int, b: Long` is an error, so
  use `a.toLong() + b`. To keep everyday code short, an integer **literal**
  takes the type of the other operand: `l + 1` with `l: Long`, `d * 2` with
  `d: Double`, `1..n` with `n: Long`, and `x == 0` with `x: Long` all work.
  (Kotlin rejects the last one.)
- A local variable must be initialized when it is declared.
- No overloading: function names must be unique.
- A non-positive `step` traps at runtime with "division by zero" (Kotlin
  throws `IllegalArgumentException`); kit has no exceptions yet.
- `while (true)` with no `break` counts as never completing, so a function
  body that ends in such a loop needs no `return`. A `do`-`while (true)` loop
  works the same way.
- Not supported yet, and reported as errors: strings and characters,
  classes and objects, nullable types and `null`, lambdas, generics, arrays,
  top-level properties, default and named arguments, labels, `is`/`as`,
  `try`/`throw`, local functions, and `===`. A bare `{ }` statement is a
  lambda in Kotlin, so it is rejected too.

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
file        := (funDecl | ';')*
funDecl     := 'fun' IDENT '(' [param (',' param)* [',']] ')' [':' type]
               (block | '=' expr)
param       := IDENT ':' type
type        := IDENT ['?']                    // '?' is parsed and rejected
block       := '{' (stmt (NL | ';'))* '}'
stmt        := ('val' | 'var') IDENT [':' type] '=' expr
             | 'while' '(' expr ')' (body | ';')
             | 'do' [body] 'while' '(' expr ')'
             | 'for' '(' IDENT [':' type] 'in' expr ')' (body | ';')
             | expr [assignOp expr]           // no newline before assignOp
assignOp    := '=' | '+=' | '-=' | '*=' | '/=' | '%='
body        := block | stmt                   // a body of if/when/loops
expr        := binary(0)                      // Pratt, precedence table above
prefix      := ('-' | '+' | '!' | '++' | '--') prefix | postfix
postfix     := primary ( '.' IDENT callArgs | callArgs | '++' | '--' )*
callArgs    := '(' [expr (',' expr)* [',']] ')'
primary     := INT | LONG | DOUBLE | 'true' | 'false' | IDENT | '(' expr ')'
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
`.`, `&&`, `||`, `else` (after an `if` branch), or `while` (after a `do`
body). An operator at the end of a line continues onto the next line.
Inside parentheses, line breaks never matter. Postfix `(`, `++` and `--`
must be on the same line as their operand. So

```kotlin
val x = 1
-2          // a separate statement, not `1 - 2`
val y = a &&
    b       // continues
val z = a
    && b    // also continues (Kotlin allows && and || to lead a line)
```

## Front-end structure

`src/front/`:

| file | contents |
|------|----------|
| `lexer.*` | tokens with source positions and a "newline before" flag |
| `ast.h` | AST: `Expr` and `Stmt` node hierarchies (tagged structs with `as<T>()`), `FunDecl`, `File` |
| `parser.*` | recursive descent for statements, Pratt parsing for binary operators |
| `types.*` | semantic types, interned in a `TypeContext` and compared by pointer |
| `sema.*` | name resolution and type checking; annotates the AST in place |
| `lower.*` | AST to IR through `FunctionBuilder` |
| `compile.*` | the pipeline: lex, parse, check, lower, and verify |
| `diag.*` | source positions and error collection |

Some choices were made with classes, generics and nullability in mind:

- `Type` is a class (`kind` plus parameters) owned by a `TypeContext`. It is
  not an enum. `IntRange`/`LongRange` (`range_of(elem)`) are the first
  parameterized types. A class type, `T?` and `List<T>` will be interned
  the same way.
- Type annotations in the AST (`TypeNode`) already have a `nullable` flag.
  The checker resolves them to `Type`s.
- Method-style calls (`x.toInt()`, `a shl b`) are a general
  `MemberCallExpr`. Today these calls resolve to a built-in; later the same
  node can resolve to a method symbol.
- Scopes are a stack of hash maps per function. Symbols (`VarSym`,
  `FunSym`) live in the `Program` arena, and the AST points at them.
- Checking a function body is re-entrant. Return-type inference checks
  callee bodies on demand and detects cycles. The same mechanism will serve
  property and member type inference.
- `Nothing` is a real type. `return`, `break` and `continue` are
  expressions of type `Nothing`, so `val x = if (c) 1 else return 0` type
  checks. The same rule finds functions that can fall off the end without
  returning.

## Lowering to IR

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
that set the result:

```kotlin
fun inBox(x: Int, y: Int): Boolean = x >= 0 && x < 10 || y == 5
```
```
fun inBox(%x: i32, %y: i32): bool
  regs %t.0: bool, %t.1: bool
entry:
  %t.1 = ge.i32 %x, 0
  br %t.1, and.4, or.3
and.4:
  %t.1 = lt.i32 %x, 10
  br %t.1, true.0, or.3
or.3:
  %t.1 = eq.i32 %y, 5
  br %t.1, true.0, false.1
true.0:
  %t.0 = const.bool true
  jmp bool.2
false.1:
  %t.0 = const.bool false
  jmp bool.2
bool.2:
  ret %t.0
end
```

**`if` / `when` as expressions** write the result register at the end of
each branch. When the result goes into a variable (`x = if (c) x + 1 else
0`), the branches write that variable directly. This is safe because each
evaluation path writes it only once, with its final instruction. A `when`
with a subject evaluates the subject once. Each condition then becomes an
`eq` test, or a pair of bound tests for `in`, and branches to the matching
body or to the next test:

```kotlin
fun grade(score: Int): Int = when (score) {
    100 -> 4
    in 90..99 -> 3
    else -> 0
}
```
```
fun grade(%score: i32): i32
  regs %t.0: i32, %t.1: bool, %t.2: bool
entry:
  %t.1 = eq.i32 %score, 100
  br %t.1, case.1, next.2
case.1:
  %t.0 = const.i32 4
  jmp endwhen.0
next.2:
  %t.2 = ge.i32 %score, 90
  br %t.2, inrange.5, next.4
inrange.5:
  %t.2 = le.i32 %score, 99
  br %t.2, case.3, next.4
case.3:
  %t.0 = const.i32 3
  jmp endwhen.0
next.4:
  %t.0 = const.i32 0
  jmp endwhen.0
endwhen.0:
  ret %t.0
end
```

**`for` loops** evaluate the bounds (and step) once, into the loop variable
and a hidden `last` register. The loop tests `i == last` *before* stepping,
so `for (i in 0..Int.MAX_VALUE)` cannot overflow. For `until` the loop
first checks `i < end` and then sets `last = end - 1`. With `step`, `last`
is rounded to the last element the loop actually reaches, as Kotlin's
`getProgressionLastElement` does. `continue` jumps to the `i == last` test.

```kotlin
fun sumTo(n: Int): Int {
    var total = 0
    for (i in 1..n) total += i
    return total
}
```
```
fun sumTo(%n: i32): i32
  regs %total: i32, %i: i32, %t.0: i32, %t.1: bool
entry:
  %total = const.i32 0
  %i = const.i32 1
  %t.0 = mov %n
  %t.1 = le.i32 %i, %t.0
  br %t.1, for.0, endfor.2
for.0:
  %total = add.i32 %total, %i
  jmp forcont.1
forcont.1:
  %t.1 = eq.i32 %i, %t.0
  br %t.1, endfor.2, forinc.3
forinc.3:
  %i = add.i32 %i, 1
  jmp for.0
endfor.2:
  ret %total
end
```

**`while`** has the layout `cond: br c, body, exit; body: ...; jmp cond`.
**`do`-`while`** puts the body first and the test after it. `continue`
jumps to the condition, and `break` jumps to the exit block.

**Unreachable code** after `return`, `break` or `continue` is lowered into a
fresh block that nothing jumps to, so every block still ends in a
terminator. Each block left without a terminator gets a dummy `ret`. The
checker guarantees such blocks are unreachable. Blocks are laid out in the
order code was emitted into them, so the IR reads top to bottom.

**Verification.** `compile()` always runs the IR verifier on its output. A
verifier error is reported as an internal compiler error. The tests assert
that this never happens, both for every successful compile and for every
rejected input, including a list of malformed programs.
