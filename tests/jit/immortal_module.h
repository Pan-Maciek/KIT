#pragma once

#include <string_view>

// Immortal classes (docs/design/objects.md §4-§5): every way compiled code reaches an instance or the entries.
inline constexpr std::string_view kImmortal = R"(
global inits: i32
global attempts: i32
global escaped: ref<Failing?>

interface Shape
  virtual area(): i32
end

interface Get<#T>
  virtual get(): #T
end

class Box
  field v: i32
  iface Shape
  implement Shape::area[] = Box.area
end

class Ex
  field code: i32
end

class Zero immortal 1
  iface Shape
  implement Shape::area[] = Zero.area
  iface Get<i32>
  implement Get<i32>::get[] = Zero.get
end

; ref-free, no initializer: zeroed, ready, mutable
class Plain immortal 2
  field n: i32
end

; ref-bearing, no initializer
class Holder immortal 1
  field box: ref<Box?>
end

class Config immortal 1 init Config::__init
  field retries: i32 readonly
  field box: ref<Box?>
  field hits: i32
  iface Shape
  implement Shape::area[] = Config.area
end

class Op immortal 3 init Op::__init
  field ordinal: i32 readonly
  field box: ref<Box?>
  iface Shape
  implement Shape::area[] = Op.area
end

class A immortal 1 init A::__init
  field n: i32
end

class B immortal 1 init B::__init
  field n: i32
end

class Failing immortal 1 init Failing::__init
  field n: i32
end

class Thrown immortal 1 init Thrown::__init
  field n: i32
end

class Caught immortal 1 init Caught::__init
  field n: i32
end

class Chain immortal 2 init Chain::__init
  field n: i32
end

fun Box.area(%this: ref<Box>): i32
  regs %r: i32
entry:
  %r = field.load.i32 %this, Box::v
  ret %r
end

fun Zero.area(%this: ref<Zero>): i32
  regs %r: i32
entry:
  %r = const.i32 7
  ret %r
end

fun Zero.get(%this: ref<Zero>): i32
  regs %r: i32
entry:
  %r = const.i32 9
  ret %r
end

fun Config.area(%this: ref<Config>): i32
  regs %r: i32
entry:
  %r = field.load.i32 %this, Config::retries
  ret %r
end

fun Op.area(%this: ref<Op>): i32
  regs %r: i32, %k: i32
entry:
  %r = field.load.i32 %this, Op::ordinal
  %k = const.i32 100
  %r = add.i32 %r, %k
  ret %r
end

fun Config::__init(%this: ref<Config>)
  regs %b: ref<Box>, %i: i32, %one: i32, %n: i32, %c: bool, %g: i32
entry:
  %g = global.load.i32 inits
  %one = const.i32 1
  %g = add.i32 %g, %one
  global.store.i32 inits, %g
  %n = const.i32 3
  field.store.i32 %this, Config::retries, %n
  %i = const.i32 0
  jmp loop
loop:
  %b = new Box
  field.store.i32 %b, Box::v, %i
  field.store.ref %this, Config::box, %b
  %i = add.i32 %i, %one
  %n = const.i32 50
  %c = lt.i32 %i, %n
  br %c, loop, done
done:
  ret
end

fun Op::__init(%es: ref<ImmutableArray<Op>>)
  regs %o: ref<Op>, %b: ref<Box>, %i: i32, %len: i32, %one: i32, %c: bool, %g: i32
entry:
  %g = global.load.i32 inits
  %one = const.i32 1
  %g = add.i32 %g, %one
  global.store.i32 inits, %g
  %i = const.i32 0
  %len = array.len %es
  jmp loop
loop:
  %o = array.load.ref %es, %i
  field.store.i32 %o, Op::ordinal, %i
  %b = new Box
  field.store.i32 %b, Box::v, %i
  field.store.ref %o, Op::box, %b
  %i = add.i32 %i, %one
  %c = lt.i32 %i, %len
  br %c, loop, done
done:
  ret
end

fun A::__init(%this: ref<A>)
  regs %b: ref<B>
entry:
  %b = const.obj B
  ret
end

fun B::__init(%this: ref<B>)
  regs %a: ref<A>
entry:
  %a = const.obj A
  ret
end

fun Chain::__init(%es: ref<ImmutableArray<Chain>>)
  regs %o: ref<Chain>
entry:
  %o = const.obj Chain, 1
  ret
end

; Fails on its first two runs.
fun Failing::__init(%this: ref<Failing>)
  regs %g: i32, %two: i32, %one: i32, %c: bool
entry:
  global.store.ref escaped, %this
  %g = global.load.i32 attempts
  %one = const.i32 1
  %g = add.i32 %g, %one
  global.store.i32 attempts, %g
  %two = const.i32 2
  %c = le.i32 %g, %two
  br %c, fail, ok
fail:
  trap "not yet"
ok:
  field.store.i32 %this, Failing::n, %g
  ret
end

; The same, with an exception.
fun Thrown::__init(%this: ref<Thrown>)
  regs %g: i32, %two: i32, %one: i32, %c: bool, %e: ref<Ex>
entry:
  %g = global.load.i32 attempts
  %one = const.i32 1
  %g = add.i32 %g, %one
  global.store.i32 attempts, %g
  %two = const.i32 2
  %c = le.i32 %g, %two
  br %c, fail, ok
fail:
  %e = new Ex
  field.store.i32 %e, Ex::code, %g
  throw %e
ok:
  field.store.i32 %this, Thrown::n, %g
  ret
end

; Stateless: identity, type tests and calls, with the static type the class or the interface.
fun stateless(%k: i32): i32
  regs %z: ref<Zero>, %z2: ref<Zero>, %s: ref<Shape>, %n: ref<Shape?>, %o: ref<Shape>, %b: ref<Box>, %c: bool, %r: i32, %x: i32, %ten: i32, %i: i32, %one: i32, %cz: ref<Zero>
entry:
  %ten = const.i32 10
  %one = const.i32 1
  %r = const.i32 0
  %i = const.i32 0
  jmp loop
loop:
  %z = const.obj Zero
  %z2 = const.obj Zero, 0
  %c = eq.ref %z, %z2
  br %c, l1, bad
l1:
  %s = mov %z
  %c = is.type %s, ref<Zero>
  br %c, l2, bad
l2:
  %n = const.null
  %c = is.type %n, ref<Zero?>
  br %c, bad, l3
l3:
  %b = new Box
  %o = mov %b
  %c = is.type %o, ref<Zero>
  br %c, bad, l4
l4:
  %cz = cast %s, ref<Zero>
  %c = ne.ref %cz, %z
  br %c, bad, l5
l5:
  %x = call.iface Shape::area(%z)
  %r = mul.i32 %r, %ten
  %r = add.i32 %r, %x
  %x = call.iface Shape::area(%s)
  %r = add.i32 %r, %x
  %x = call.iface Get<i32>::get(%z)
  %r = add.i32 %r, %x
  %c = is.type %s, ref<Shape>
  br %c, l6, bad
l6:
  %i = add.i32 %i, %one
  %c = lt.i32 %i, %k
  br %c, loop, done
done:
  ret %r
bad:
  trap "identity"
end

fun bad_cast(): i32
  regs %b: ref<Box>, %s: ref<Shape>, %z: ref<Zero>, %r: i32
entry:
  %b = new Box
  %s = mov %b
  %z = cast %s, ref<Zero>
  %r = const.i32 0
  ret %r
end

fun null_cast(): i32
  regs %s: ref<Shape?>, %z: ref<Zero?>, %n: ref<Zero?>, %c: bool, %r: i32
entry:
  %s = const.null
  %z = cast %s, ref<Zero>
  %n = const.null
  %c = eq.ref %z, %n
  br %c, yes, no
yes:
  %r = const.i32 1
  ret %r
no:
  %r = const.i32 0
  ret %r
end

fun plain(%k: i32): i32
  regs %a: ref<Plain>, %b: ref<Plain>, %x: i32, %y: i32
entry:
  %a = const.obj Plain, 0
  %b = const.obj Plain, 1
  %x = field.load.i32 %a, Plain::n
  %x = add.i32 %x, %k
  field.store.i32 %a, Plain::n, %x
  %y = field.load.i32 %b, Plain::n
  %x = add.i32 %x, %y
  ret %x
end

; Inlined into `lazy`: the caller then has the `const.obj` of its callee.
fun peek(): i32
  regs %c: ref<Config>, %r: i32
entry:
  %c = const.obj Config
  %r = field.load.i32 %c, Config::retries
  ret %r
end

; A dead `const.obj` still initializes.
fun unused(): i32
  regs %c: ref<Config>, %r: i32
entry:
  %c = const.obj Config
  %r = global.load.i32 inits
  ret %r
end

fun lazy(%k: i32): i32
  regs %c: ref<Config>, %s: ref<Shape>, %b: ref<Box?>, %bn: ref<Box>, %x: i32, %r: i32, %i: i32, %one: i32, %t: bool
entry:
  %r = const.i32 0
  %i = const.i32 0
  %one = const.i32 1
  jmp loop
loop:
  %x = call peek()
  %r = add.i32 %r, %x
  %c = const.obj Config
  %s = mov %c
  %x = call.iface Shape::area(%s)
  %r = add.i32 %r, %x
  %b = field.load.ref %c, Config::box
  %bn = nonnull %b
  %x = field.load.i32 %bn, Box::v
  %r = add.i32 %r, %x
  %t = is.type %s, ref<Config>
  br %t, next, bad
next:
  %i = add.i32 %i, %one
  %t = lt.i32 %i, %k
  br %t, loop, done
done:
  %x = global.load.i32 inits
  %r = add.i32 %r, %x
  ret %r
bad:
  trap "identity"
end

fun entries(%k: i32): i32
  regs %es: ref<ImmutableArray<Op>>, %o: ref<Op>, %one_op: ref<Op>, %s: ref<Shape>, %b: ref<Box?>, %bn: ref<Box>, %x: i32, %r: i32, %i: i32, %j: i32, %len: i32, %one: i32, %t: bool
entry:
  %r = const.i32 0
  %i = const.i32 0
  %one = const.i32 1
  jmp outer
outer:
  %es = const.entries Op
  %len = array.len %es
  %j = const.i32 0
  jmp inner
inner:
  %o = array.load.ref %es, %j
  %x = field.load.i32 %o, Op::ordinal
  %r = add.i32 %r, %x
  %s = mov %o
  %x = call.iface Shape::area(%s)
  %r = add.i32 %r, %x
  %one_op = const.obj Op, 1
  %t = eq.ref %o, %one_op
  br %t, second, tail
second:
  %x = call.iface Shape::area(%one_op)
  %r = add.i32 %r, %x
  jmp tail
tail:
  %b = field.load.ref %o, Op::box
  %bn = nonnull %b
  %x = field.load.i32 %bn, Box::v
  %r = add.i32 %r, %x
  %j = add.i32 %j, %one
  %t = lt.i32 %j, %len
  br %t, inner, next
next:
  %i = add.i32 %i, %one
  %t = lt.i32 %i, %k
  br %t, outer, done
done:
  ret %r
end

; Young objects referenced only from immortal instances, over many collections.
fun churn(%k: i32): i32
  regs %c: ref<Config>, %h: ref<Holder>, %a: ref<Op>, %b: ref<Box>, %g: ref<Box>, %q: ref<Box?>, %x: i32, %r: i32, %i: i32, %one: i32, %t: bool, %ten: i32
entry:
  %r = const.i32 0
  %i = const.i32 0
  %one = const.i32 1
  %ten = const.i32 1000
  jmp loop
loop:
  %c = const.obj Config
  %h = const.obj Holder
  %a = const.obj Op, 2
  %b = new Box
  field.store.i32 %b, Box::v, %i
  field.store.ref %c, Config::box, %b
  %b = new Box
  %x = add.i32 %i, %ten
  field.store.i32 %b, Box::v, %x
  field.store.ref %h, Holder::box, %b
  %b = new Box
  %x = add.i32 %x, %ten
  field.store.i32 %b, Box::v, %x
  field.store.ref %a, Op::box, %b
  %g = new Box
  %g = new Box
  %q = field.load.ref %c, Config::box
  %g = nonnull %q
  %x = field.load.i32 %g, Box::v
  %r = add.i32 %r, %x
  %q = field.load.ref %h, Holder::box
  %g = nonnull %q
  %x = field.load.i32 %g, Box::v
  %r = add.i32 %r, %x
  %q = field.load.ref %a, Op::box
  %g = nonnull %q
  %x = field.load.i32 %g, Box::v
  %r = add.i32 %r, %x
  %i = add.i32 %i, %one
  %t = lt.i32 %i, %k
  br %t, loop, done
done:
  ret %r
end

fun cycle(): i32
  regs %a: ref<A>, %r: i32
entry:
  %a = const.obj A
  %r = const.i32 0
  ret %r
end

fun self_cycle(): i32
  regs %c: ref<Chain>, %r: i32
entry:
  %c = const.obj Chain, 0
  %r = const.i32 0
  ret %r
end

fun failing(): i32
  regs %f: ref<Failing>, %r: i32
entry:
  %f = const.obj Failing
  %r = field.load.i32 %f, Failing::n
  ret %r
end

fun thrown(): i32
  regs %f: ref<Thrown>, %r: i32
entry:
  %f = const.obj Thrown
  %r = field.load.i32 %f, Thrown::n
  ret %r
end

; Catches the two failures in this activation and reaches the class on the third attempt.
fun retry(): i32
  regs %f: ref<Thrown>, %e: ref<Ex>, %r: i32, %x: i32, %ten: i32
entry:
  %r = const.i32 0
  %ten = const.i32 10
  jmp try
try:
  %f = const.obj Thrown
  jmp done
handler:
  %x = field.load.i32 %e, Ex::code
  %r = mul.i32 %r, %ten
  %r = add.i32 %r, %x
  jmp try
done:
  %x = field.load.i32 %f, Thrown::n
  %r = mul.i32 %r, %ten
  %r = add.i32 %r, %x
  ret %r
  catch Ex [try, handler] -> handler(%e)
end

; An exception the initializer catches itself does not abandon it.
fun Caught::__init(%this: ref<Caught>)
  regs %e: ref<Ex>, %x: i32
entry:
  jmp try
try:
  %e = new Ex
  %x = const.i32 41
  field.store.i32 %e, Ex::code, %x
  throw %e
handler:
  %x = field.load.i32 %e, Ex::code
  field.store.i32 %this, Caught::n, %x
  ret
  catch Ex [try, handler] -> handler(%e)
end

fun caught(): i32
  regs %c: ref<Caught>, %r: i32
entry:
  %c = const.obj Caught
  %r = field.load.i32 %c, Caught::n
  ret %r
end

; What tier 2/3 SSA knows of `const.obj` / `const.entries`.
fun folds(): bool
  regs %a: ref<Zero>, %b: ref<Zero>, %p: ref<Plain>, %q: ref<Plain>, %s: ref<Shape>, %n: ref<Shape?>, %es: ref<ImmutableArray<Op>>, %fs: ref<ImmutableArray<Op>>, %c: ref<Config>, %t: bool, %u: bool
entry:
  %a = const.obj Zero
  %b = const.obj Zero
  %p = const.obj Plain, 0
  %q = const.obj Plain, 1
  %es = const.entries Op
  %fs = const.entries Op
  %c = const.obj Config
  %s = mov %a
  %n = const.null
  %t = eq.ref %a, %b
  %u = ne.ref %p, %q
  %t = and.bool %t, %u
  %u = eq.ref %es, %fs
  %t = and.bool %t, %u
  %u = ne.ref %s, %n
  %t = and.bool %t, %u
  ret %t
end

; A generic body reaches immortals through its pool.
fun generic<#T>(%x: #T): i32
  regs %z: ref<Zero>, %c: ref<Config>, %es: ref<ImmutableArray<Op>>, %s: ref<Shape>, %t: bool, %r: i32, %y: i32
entry:
  %z = const.obj Zero
  %c = const.obj Config
  %es = const.entries Op
  %r = call.iface Shape::area(%z)
  %y = call.iface Shape::area(%c)
  %r = add.i32 %r, %y
  %y = array.len %es
  %r = add.i32 %r, %y
  %s = mov %z
  %t = is.type %s, ref<Zero>
  br %t, yes, done
yes:
  %y = const.i32 1000
  %r = add.i32 %r, %y
  jmp done
done:
  ret %r
end

fun generics(%k: i32): i32
  regs %r: i32, %x: i32, %i: i32, %one: i32, %t: bool, %b: ref<Box>
entry:
  %r = const.i32 0
  %i = const.i32 0
  %one = const.i32 1
  %b = new Box
  jmp loop
loop:
  %x = call generic<i32>(%i)
  %r = add.i32 %r, %x
  %x = call generic<Box>(%b)
  %r = add.i32 %r, %x
  %i = add.i32 %i, %one
  %t = lt.i32 %i, %k
  br %t, loop, done
done:
  ret %r
end
)";
