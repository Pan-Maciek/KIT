#pragma once

#include <string_view>

// Error values (docs/internals/ir.md, "Error values"): every way of calling a fallible target, and
// what each kind of result leaves behind on the error edge. The entry points are not fallible.
inline constexpr std::string_view kFallible = R"(
struct Pair size 24 align 8
  field a: i64 at 0
  field b: i64 at 8
  field c: i64 at 16
end

class Err
  field code: i32
end

class Node
  field v: i32
end

interface Operator
  virtual op(i32): !i32
end

class Base
  iface Operator
  implement Operator::op[i32] = Base.op
end

class Neg
  iface Operator
  implement Operator::op[i32] = Neg.op
end

interface Step
  virtual step(i32): !i32
end

class Inc
  iface Step
  implement Step::step[i32] = Inc.step
end

class Dec
  iface Step
  implement Step::step[i32] = Dec.step
end

fun error(%code: i32): ref<Err>
  regs %e: ref<Err>
entry:
  %e = new Err
  field.store.i32 %e, Err::code, %code
  ret %e
end

fun code_of(%e: ref): i32
  regs %x: ref<Err>, %c: i32
entry:
  %x = cast %e, ref<Err>
  %c = field.load.i32 %x, Err::code
  ret %c
end

; --- scalars, propagated through two levels ---

fun div(%a: i32, %b: i32): !i32
  regs %z: bool, %q: i32, %c: i32, %e: ref<Err>
entry:
  %z = eq.i32 %b, 0
  br %z, bad, good
good:
  %q = div.i32 %a, %b
  ret %q
bad:
  %c = const.i32 1
  %e = call error(%c)
  ret.err %e
end

fun mid(%a: i32, %b: i32): !i32
  regs %q: i32, %e: ref, %junk: ref<Err>
entry:
  %q = call.try div(%a, %b) -> ok, err(%e) -> bad
ok:
  %q = add.i32 %q, 1
  ret %q
bad:
  %junk = new Err
  ret.err %e
end

; On the error edge the result register keeps what it held.
fun scalar(%a: i32, %b: i32): i32
  regs %r: i32, %c: i32, %e: ref
entry:
  %r = const.i32 7
  %r = call.try mid(%a, %b) -> ok, err(%e) -> bad
ok:
  ret %r
bad:
  %c = call code_of(%e)
  %c = mul.i32 %c, 100
  %r = add.i32 %r, %c
  ret %r
end

fun loop(%n: i32): i32
  regs %i: i32, %s: i32, %one: i32, %three: i32, %ten: i32, %m: i32, %a: i32, %q: i32, %c: i32, %more: bool
  regs %e: ref
entry:
  %i = const.i32 0
  %s = const.i32 0
  %one = const.i32 1
  %three = const.i32 3
  %ten = const.i32 10
  jmp head
head:
  %more = lt.i32 %i, %n
  br %more, body, done
body:
  %m = rem.i32 %i, %three
  %a = mul.i32 %i, %ten
  %q = call.try mid(%a, %m) -> ok, err(%e) -> bad
ok:
  %s = add.i32 %s, %q
  jmp next
bad:
  %c = call code_of(%e)
  %s = sub.i32 %s, %c
  jmp next
next:
  %i = add.i32 %i, %one
  jmp head
done:
  ret %s
end

; --- references ---

fun find(%i: i32): !ref<Node>
  regs %four: i32, %m: i32, %three: i32, %z: bool, %n: ref<Node>, %e: ref<Err>
entry:
  %four = const.i32 4
  %m = rem.i32 %i, %four
  %three = const.i32 3
  %z = eq.i32 %m, %three
  br %z, missing, found
found:
  %n = new Node
  field.store.i32 %n, Node::v, %i
  ret %n
missing:
  %e = call error(%i)
  ret.err %e
end

fun refs(%n: i32): i32
  regs %i: i32, %s: i32, %v: i32, %c: i32, %more: bool, %node: ref<Node>, %junk: ref<Node>, %e: ref
entry:
  %i = const.i32 0
  %s = const.i32 0
  %node = new Node
  jmp head
head:
  %more = lt.i32 %i, %n
  br %more, body, done
body:
  %node = call.try find(%i) -> ok, err(%e) -> bad
ok:
  %junk = new Node
  %v = field.load.i32 %node, Node::v
  %s = add.i32 %s, %v
  jmp next
bad:
  %junk = new Node
  %c = call code_of(%e)
  %v = field.load.i32 %node, Node::v
  %c = add.i32 %c, %v
  %s = sub.i32 %s, %c
  jmp next
next:
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
end

; One register takes the result and the error.
fun pick(%x: ref): !ref
  regs %n: ref<Node>, %v: i32, %z: bool, %e: ref<Err>
entry:
  %n = cast %x, ref<Node>
  %v = field.load.i32 %n, Node::v
  %z = lt.i32 %v, 5
  br %z, more, stop
more:
  %v = add.i32 %v, 1
  %n = new Node
  field.store.i32 %n, Node::v, %v
  ret %n
stop:
  %e = call error(%v)
  ret.err %e
end

fun same_register(): i32
  regs %x: ref, %n: ref<Node>, %c: i32
entry:
  %n = new Node
  %x = mov %n
  jmp head
head:
  %x = call.try pick(%x) -> head_again, err(%x) -> bad
head_again:
  jmp head
bad:
  %c = call code_of(%x)
  ret %c
end

; --- no result ---

fun check(%i: i32): !void
  regs %five: i32, %m: i32, %z: bool, %e: ref<Err>
entry:
  %five = const.i32 5
  %m = rem.i32 %i, %five
  %z = eq.i32 %m, 2
  br %z, bad, good
good:
  ret
bad:
  %e = call error(%i)
  ret.err %e
end

fun voids(%n: i32): i32
  regs %i: i32, %s: i32, %c: i32, %more: bool, %e: ref
entry:
  %i = const.i32 0
  %s = const.i32 0
  jmp head
head:
  %more = lt.i32 %i, %n
  br %more, body, done
body:
  call.try check(%i) -> ok, err(%e) -> bad
ok:
  %s = add.i32 %s, 1
  jmp next
bad:
  %c = call code_of(%e)
  %s = add.i32 %s, %c
  jmp next
next:
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
end

; --- structs: the result is copied from the callee's frame, after the error test ---

fun make_pair(%i: i64): !struct<Pair>
  regs %p: struct<Pair>, %r: byref<struct<Pair>>, %f: byref<i64>, %x: i64, %six: i64, %m: i64, %z: bool
  regs %c: i32, %e: ref<Err>
entry:
  %six = const.i64 6
  %m = rem.i64 %i, %six
  %z = eq.i64 %m, 4
  br %z, bad, good
good:
  %r = ref.local %p
  %f = ref.field %r, Pair::a
  ref.store.i64 %f, %i
  %x = mul.i64 %i, 10
  %f = ref.field %r, Pair::b
  ref.store.i64 %f, %x
  %x = mul.i64 %i, 100
  %f = ref.field %r, Pair::c
  ref.store.i64 %f, %x
  ret %p
bad:
  %c = const.i32 3
  %e = call error(%c)
  ret.err %e
end

fun structs(%n: i64): i64
  regs %i: i64, %s: i64, %c: i32, %w: i64, %x: i64, %more: bool, %e: ref
  regs %p: struct<Pair>, %r: byref<struct<Pair>>, %f: byref<i64>
entry:
  %i = const.i64 0
  %s = const.i64 0
  %p = default
  jmp head
head:
  %more = lt.i64 %i, %n
  br %more, body, done
body:
  %p = call.try make_pair(%i) -> ok, err(%e) -> bad
ok:
  jmp read
bad:
  %c = call code_of(%e)
  %w = i32.to.i64 %c
  %s = sub.i64 %s, %w
  jmp read
read:
  %r = ref.local %p
  %f = ref.field %r, Pair::a
  %x = ref.load.i64 %f
  %s = add.i64 %s, %x
  %f = ref.field %r, Pair::b
  %x = ref.load.i64 %f
  %s = add.i64 %s, %x
  %f = ref.field %r, Pair::c
  %x = ref.load.i64 %f
  %s = add.i64 %s, %x
  %i = add.i64 %i, 1
  jmp head
done:
  ret %s
end

; --- virtual, interface and closure calls ---

fun Base.op(%this: ref<Base>, %x: i32): !i32
  regs %m: i32, %seven: i32, %z: bool, %e: ref<Err>
entry:
  %seven = const.i32 7
  %m = rem.i32 %x, %seven
  %z = eq.i32 %m, 6
  br %z, bad, good
good:
  ret %x
bad:
  %e = call error(%m)
  ret.err %e
end

fun Neg.op(%this: ref<Neg>, %x: i32): !i32
  regs %r: i32, %zero: i32
entry:
  %zero = const.i32 0
  %r = sub.i32 %zero, %x
  ret %r
end

; The receiver is a Base up to `change`, then a Neg: a bet on it fails.
fun virt(%n: i32, %change: i32): i32
  regs %i: i32, %s: i32, %q: i32, %c: i32, %more: bool, %first: bool, %e: ref
  regs %o: ref<Operator>, %a: ref<Base>, %neg: ref<Neg>
entry:
  %a = new Base
  %neg = new Neg
  %i = const.i32 0
  %s = const.i32 0
  jmp head
head:
  %more = lt.i32 %i, %n
  br %more, body, done
body:
  %first = lt.i32 %i, %change
  br %first, use_a, use_b
use_a:
  %o = mov %a
  jmp call
use_b:
  %o = mov %neg
  jmp call
call:
  %q = call.iface.try Operator::op(%o, %i) -> ok, err(%e) -> bad
ok:
  %s = add.i32 %s, %q
  jmp next
bad:
  %c = call code_of(%e)
  %s = add.i32 %s, %c
  jmp next
next:
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
end

fun Inc.step(%this: ref<Inc>, %x: i32): !i32
  regs %r: i32, %z: bool, %e: ref<Err>
entry:
  %z = eq.i32 %x, 20
  br %z, bad, good
good:
  %r = add.i32 %x, 1
  ret %r
bad:
  %e = call error(%x)
  ret.err %e
end

fun Dec.step(%this: ref<Dec>, %x: i32): !i32
  regs %r: i32
entry:
  %r = sub.i32 %x, 1
  ret %r
end

fun ifaces(%n: i32, %change: i32): i32
  regs %i: i32, %s: i32, %q: i32, %c: i32, %more: bool, %first: bool, %e: ref
  regs %o: ref<Step>, %inc: ref<Inc>, %dec: ref<Dec>
entry:
  %inc = new Inc
  %dec = new Dec
  %i = const.i32 0
  %s = const.i32 0
  jmp head
head:
  %more = lt.i32 %i, %n
  br %more, body, done
body:
  %first = lt.i32 %i, %change
  br %first, use_a, use_b
use_a:
  %o = mov %inc
  jmp call
use_b:
  %o = mov %dec
  jmp call
call:
  %q = call.iface.try Step::step(%o, %i) -> ok, err(%e) -> bad
ok:
  %s = add.i32 %s, %q
  jmp next
bad:
  %c = call code_of(%e)
  %s = add.i32 %s, %c
  jmp next
next:
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
end

fun body(%env: ref, %x: i32): !i32 captures i32
  regs %k: i32, %z: bool, %e: ref<Err>
entry:
  %k = closure.cap %env, 0
  %z = eq.i32 %x, %k
  br %z, bad, good
good:
  ret %x
bad:
  %e = call error(%k)
  ret.err %e
end

fun closures(%n: i32, %k: i32): i32
  regs %i: i32, %s: i32, %q: i32, %c: i32, %more: bool, %e: ref, %f: ref<fn<(i32) -> !i32>>
entry:
  %f = closure.new body(%k)
  %i = const.i32 0
  %s = const.i32 0
  jmp head
head:
  %more = lt.i32 %i, %n
  br %more, loop_body, done
loop_body:
  %q = closure.call.try %f(%i) -> ok, err(%e) -> bad
ok:
  %s = add.i32 %s, %q
  jmp next
bad:
  %c = call code_of(%e)
  %c = mul.i32 %c, 1000
  %s = add.i32 %s, %c
  jmp next
next:
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
end

; --- a trap raised under a fallible call: the trace goes through the calling block ---

fun raw_div(%a: i32, %b: i32): !i32
  regs %q: i32
entry:
  %q = div.i32 %a, %b
  ret %q
end

fun trap_through(%n: i32): i32
  regs %i: i32, %d: i32, %s: i32, %q: i32, %more: bool, %e: ref, %hundred: i32
entry:
  %i = const.i32 0
  %s = const.i32 0
  %hundred = const.i32 100
  jmp head
head:
  %more = lt.i32 %i, %n
  br %more, body, done
body:
  %d = sub.i32 %n, %i
  %d = sub.i32 %d, 1
  %q = call.try raw_div(%hundred, %d) -> ok, err(%e) -> bad
ok:
  %s = add.i32 %s, %q
  %i = add.i32 %i, 1
  jmp head
bad:
  ret %i
done:
  ret %s
end

; --- an error through many frames ---

fun down(%d: i32): !i32
  regs %z: bool, %next: i32, %r: i32, %c: i32, %e: ref, %made: ref<Err>, %junk: ref<Node>
entry:
  %z = eq.i32 %d, 0
  br %z, bottom, more
bottom:
  %c = const.i32 42
  %made = call error(%c)
  ret.err %made
more:
  %next = sub.i32 %d, 1
  %r = call.try down(%next) -> ok, err(%e) -> bad
ok:
  ret %r
bad:
  %junk = new Node
  ret.err %e
end

fun deep(%d: i32): i32
  regs %r: i32, %e: ref
entry:
  %r = call.try down(%d) -> ok, err(%e) -> bad
ok:
  ret %r
bad:
  %r = call code_of(%e)
  ret %r
end
)";
