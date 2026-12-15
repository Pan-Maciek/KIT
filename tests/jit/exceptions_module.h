#pragma once

#include <string_view>

// Exceptions (docs/internals/ir.md, "Exceptions"): every way an exception can leave a frame, what a
// handler reads of its function, and what matches what.
inline constexpr std::string_view kExceptions = R"(
struct Pair size 16 align 8
  field a: i64 at 0
  field b: i64 at 8
end

; The exceptions are traits, the thrown objects classes. Boom and Deep are both a `BoomKind`, which is what the
; handlers that catch a Boom catch. The classes lay out `message` and `code` alike (as the implementors of a trait with
; stored fields do), so a handler or a maker reads them through any one of them: `Boom::code`.
interface Exception
end

interface BoomKind extends Exception
end

class Boom
  field message: ref<String>
  field code: i32
  iface Exception
  iface BoomKind
end

class Deep
  field message: ref<String>
  field code: i32
  iface Exception
  iface BoomKind
end

class Other
  field message: ref<String>
  field code: i32
  iface Exception
end

class Node
  field v: i32
end

interface Go
  virtual go(i32): i32
end

class Thrower
  iface Go
  implement Go::go[i32] = Thrower.go
end

class Quiet
  iface Go
  implement Go::go[i32] = Quiet.go
end

interface Step
  virtual step(i32): i32
end

class Inc
  iface Step
  implement Step::step[i32] = Inc.step
end

global lazy: i32 init init_lazy

; --- making and throwing ---

; 1: Boom, 2: Deep, anything else: Other.
fun make(%kind: i32, %code: i32): ref<Exception>
  regs %z: bool, %e: ref<Exception>, %b: ref<Boom>, %d: ref<Deep>, %o: ref<Other>
entry:
  %z = eq.i32 %kind, 1
  br %z, boom, not_boom
boom:
  %b = new Boom
  field.store.i32 %b, Boom::code, %code
  %e = mov %b
  ret %e
not_boom:
  %z = eq.i32 %kind, 2
  br %z, deep, other
deep:
  %d = new Deep
  field.store.i32 %d, Boom::code, %code
  %e = mov %d
  ret %e
other:
  %o = new Other
  field.store.i32 %o, Boom::code, %code
  %e = mov %o
  ret %e
end

; Throws unless %kind is 0.
fun raise(%kind: i32, %code: i32)
  regs %z: bool, %e: ref<Exception>
entry:
  %z = eq.i32 %kind, 0
  br %z, none, some
some:
  %e = call make(%kind, %code)
  throw %e
none:
  ret
end

; --- in the throwing function ---

fun direct(%x: i32): i32
  regs %r: i32, %z: bool, %zero: i32, %one: i32, %c: i32, %e: ref<Exception>, %ex: ref<BoomKind>
entry:
  %one = const.i32 1
  %r = const.i32 1
  %zero = const.i32 0
  jmp try
try:
  %z = lt.i32 %zero, %x
  br %z, yes, no
yes:
  %r = add.i32 %r, 10
  %e = call make(%one, %x)
  %r = add.i32 %r, 100
  throw %e
handler:
  %c = field.load.i32 %ex, Boom::code
  %c = mul.i32 %c, 1000
  %r = add.i32 %r, %c
  ret %r
no:
  ret %r
  catch BoomKind [try, yes] -> handler(%ex)
end

; --- what a handler reads: values written, rewritten and not yet rewritten around a throwing call ---

fun step(%k: i32, %i: i32): i32
  regs %r: i32
entry:
  call raise(%k, %i)
  %r = mul.i32 %i, 10
  ret %r
end

fun locals(%n: i32): i64
  regs %i: i32, %a: i32, %b: i32, %c: i32, %d: i32, %h: i32, %x: i32, %m: i32, %k: i32, %t: i32, %v: i32
  regs %more: bool, %z: bool, %w: i64, %s: i64, %q: i64, %f: f64, %half: f64, %node: ref<Node>, %ex: ref<BoomKind>
entry:
  %i = const.i32 0
  %a = const.i32 0
  %b = const.i32 0
  %c = const.i32 0
  %d = const.i32 0
  %h = const.i32 0
  %x = const.i32 0
  %s = const.i64 0
  %w = const.i64 0
  %f = const.f64 0.0
  %half = const.f64 0.5
  jmp head
head:
  %more = lt.i32 %i, %n
  br %more, body, done
body:
  %m = rem.i32 %i, 3
  %z = eq.i32 %m, 2
  %k = const.i32 0
  br %z, throwing, try
throwing:
  %k = const.i32 1
  jmp try
try:
  %a = add.i32 %a, 1
  %b = add.i32 %b, 2
  %c = add.i32 %c, 3
  %d = add.i32 %d, %i
  %w = add.i64 %w, 5
  %f = add.f64 %f, %half
  %node = new Node
  field.store.i32 %node, Node::v, %i
  %x = const.i32 1
  %h = const.i32 7
  %h = call step(%k, %i)
  %x = const.i32 2
  %a = add.i32 %a, 100
  jmp next
caught:
  %t = field.load.i32 %ex, Boom::code
  %v = field.load.i32 %node, Node::v
  %q = i32.to.i64 %a
  %s = add.i64 %s, %q
  %q = i32.to.i64 %b
  %s = add.i64 %s, %q
  %q = i32.to.i64 %c
  %s = add.i64 %s, %q
  %q = i32.to.i64 %d
  %s = add.i64 %s, %q
  %x = mul.i32 %x, 1000000
  %q = i32.to.i64 %x
  %s = add.i64 %s, %q
  %h = mul.i32 %h, 100000
  %q = i32.to.i64 %h
  %s = add.i64 %s, %q
  %s = add.i64 %s, %w
  %q = f64.to.i64 %f
  %s = add.i64 %s, %q
  %t = add.i32 %t, %v
  %q = i32.to.i64 %t
  %s = add.i64 %s, %q
  jmp next
next:
  %i = add.i32 %i, 1
  jmp head
done:
  %q = i32.to.i64 %a
  %s = add.i64 %s, %q
  %q = i32.to.i64 %h
  %s = add.i64 %s, %q
  %q = i32.to.i64 %x
  %s = add.i64 %s, %q
  %s = add.i64 %s, %w
  ret %s
  catch BoomKind [try, try] -> caught(%ex)
end

; --- through many frames ---

fun down(%d: i32): i32
  regs %z: bool, %next: i32, %r: i32, %v: i32, %node: ref<Node>, %one: i32, %code: i32
entry:
  %z = eq.i32 %d, 0
  br %z, bottom, more
bottom:
  %one = const.i32 1
  %code = const.i32 42
  call raise(%one, %code)
  %r = const.i32 0
  ret %r
more:
  %node = new Node
  field.store.i32 %node, Node::v, %d
  %next = sub.i32 %d, 1
  %r = call down(%next)
  %v = field.load.i32 %node, Node::v
  %r = add.i32 %r, %v
  ret %r
end

fun catch_deep(%d: i32): i32
  regs %r: i32, %c: i32, %ex: ref<Exception>
entry:
  jmp try
try:
  %r = call down(%d)
  ret %r
handler:
  %c = field.load.i32 %ex, Boom::code
  %r = add.i32 %c, %d
  ret %r
  catch Exception [try, try] -> handler(%ex)
end

fun deep(%n: i32): i32
  regs %i: i32, %s: i32, %q: i32, %more: bool
entry:
  %i = const.i32 0
  %s = const.i32 0
  jmp head
head:
  %more = lt.i32 %i, %n
  br %more, body, done
body:
  %q = call catch_deep(%i)
  %s = add.i32 %s, %q
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
end

; --- through every kind of call: virtual, interface, closure, generic and fallible ---

fun maybe(%x: i32): i32
  regs %m: i32, %z: bool, %one: i32
entry:
  %m = rem.i32 %x, 7
  %z = eq.i32 %m, 3
  br %z, bad, good
bad:
  %one = const.i32 1
  call raise(%one, %x)
  jmp good
good:
  ret %x
end

fun Thrower.go(%this: ref<Thrower>, %x: i32): i32
  regs %r: i32
entry:
  %r = call maybe(%x)
  ret %r
end

fun Quiet.go(%this: ref<Quiet>, %x: i32): i32
entry:
  ret %x
end

fun Inc.step(%this: ref<Inc>, %x: i32): i32
  regs %r: i32
entry:
  %r = call maybe(%x)
  %r = add.i32 %r, 1
  ret %r
end

fun closed(%env: ref, %x: i32): i32 captures i32
  regs %k: i32, %r: i32
entry:
  %k = closure.cap %env, 0
  %r = call maybe(%x)
  %r = add.i32 %r, %k
  ret %r
end

fun pass<#T>(%v: #T, %x: i32): #T
  regs %r: i32
entry:
  %r = call maybe(%x)
  ret %v
end

fun falls(%x: i32): !i32
  regs %r: i32
entry:
  %r = call maybe(%x)
  ret %r
end

fun kinds(%n: i32, %change: i32): i32
  regs %i: i32, %s: i32, %q: i32, %m: i32, %c: i32, %more: bool, %first: bool
  regs %o: ref<Go>, %a: ref<Thrower>, %quiet: ref<Quiet>, %st: ref<Step>, %inc: ref<Inc>
  regs %f: ref<fn<(i32) -> i32>>, %node: ref<Node>, %got: ref<Node>, %err: ref, %ex: ref<BoomKind>, %k: i32
entry:
  %a = new Thrower
  %quiet = new Quiet
  %inc = new Inc
  %st = mov %inc
  %k = const.i32 1000
  %f = closure.new closed(%k)
  %node = new Node
  %k = const.i32 5
  field.store.i32 %node, Node::v, %k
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
  jmp pick
use_b:
  %o = mov %quiet
  jmp pick
pick:
  %m = rem.i32 %i, 5
  switch %m, w4, [0 -> w0, 1 -> w1, 2 -> w2, 3 -> w3]
w0:
  %q = call.iface Go::go(%o, %i)
  %s = add.i32 %s, %q
  jmp next
w1:
  %q = call.iface Step::step(%st, %i)
  %s = add.i32 %s, %q
  jmp next
w2:
  %q = closure.call %f(%i)
  %s = add.i32 %s, %q
  jmp next
w3:
  %got = call pass<Node>(%node, %i)
  %q = field.load.i32 %got, Node::v
  %s = add.i32 %s, %q
  jmp next
w4:
  %q = call.try falls(%i) -> w4ok, err(%err) -> w4err
w4ok:
  %s = add.i32 %s, %q
  jmp next
w4err:
  trap "not an error value"
caught:
  %c = field.load.i32 %ex, Boom::code
  %c = mul.i32 %c, 100
  %s = add.i32 %s, %c
  jmp next
next:
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
  catch BoomKind [w0, w4err] -> caught(%ex)
end

; --- matching: innermost first, subclasses, and a handler that throws again ---

fun nested(%k: i32, %code: i32): i32
  regs %r: i32, %c: i32, %z: bool, %b: ref<BoomKind>, %any: ref<Exception>
entry:
  %r = const.i32 0
  jmp outer
outer:
  %r = add.i32 %r, 1
  jmp inner
inner:
  %r = add.i32 %r, 2
  call raise(%k, %code)
  %r = add.i32 %r, 4
  ret %r
on_boom:
  %c = field.load.i32 %b, Boom::code
  %r = add.i32 %r, %c
  %z = eq.i32 %c, 7
  br %z, again, done_boom
again:
  throw %b
done_boom:
  %r = add.i32 %r, 1000
  ret %r
on_again:
  %c = field.load.i32 %any, Boom::code
  %r = add.i32 %r, %c
  %r = add.i32 %r, 100000
  ret %r
  catch BoomKind [inner, inner] -> on_boom(%b)
  catch BoomKind [outer, done_boom] -> on_again(%any)
end

; What `nested` does not take (an Other) passes through it.
fun match(%k: i32, %code: i32): i32
  regs %r: i32, %c: i32, %ex: ref<Exception>
entry:
  jmp try
try:
  %r = call nested(%k, %code)
  ret %r
handler:
  %c = field.load.i32 %ex, Boom::code
  %r = add.i32 %c, 200000
  ret %r
  catch Exception [try, try] -> handler(%ex)
end

; --- a loop made by a handler: retry until it works ---

fun retry(%n: i32): i32
  regs %tries: i32, %r: i32, %z: bool, %one: i32, %ex: ref<Exception>
entry:
  %tries = const.i32 0
  jmp try
try:
  %tries = add.i32 %tries, 1
  %z = lt.i32 %tries, %n
  br %z, fail, ok
fail:
  %one = const.i32 1
  call raise(%one, %tries)
  trap "not reached"
ok:
  %r = mul.i32 %tries, 10
  ret %r
again:
  jmp try
  catch Exception [try, fail] -> again(%ex)
end

; --- a tight loop (pinned registers) beside a handler ---

fun spin(%n: i32): i32
  regs %i: i32, %j: i32, %s: i32, %m: i32, %k: i32, %c: i32, %more: bool, %z: bool, %ex: ref<Exception>
entry:
  %i = const.i32 0
  %s = const.i32 0
  jmp head
head:
  %more = lt.i32 %i, %n
  br %more, inner_init, done
inner_init:
  %j = const.i32 0
  jmp inner
inner:
  %more = lt.i32 %j, 8
  br %more, inner_body, inner_done
inner_body:
  %s = add.i32 %s, %j
  %j = add.i32 %j, 1
  jmp inner
inner_done:
  %m = rem.i32 %i, 4
  %z = eq.i32 %m, 3
  %k = const.i32 0
  br %z, throwing, try
throwing:
  %k = const.i32 1
  jmp try
try:
  call raise(%k, %i)
  jmp next
caught:
  %c = field.load.i32 %ex, Boom::code
  %s = add.i32 %s, %c
  %j = const.i32 0
  jmp caught_loop
caught_loop:
  %more = lt.i32 %j, 3
  br %more, caught_body, next
caught_body:
  %s = add.i32 %s, %j
  %j = add.i32 %j, 1
  jmp caught_loop
next:
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
  catch Exception [try, try] -> caught(%ex)
end

; --- a struct the handler reads ---

fun structs(%x: i64): i64
  regs %p: struct<Pair>, %r: byref<struct<Pair>>, %f: byref<i64>, %y: i64, %s: i64, %c: i32, %ex: ref<Exception>
  regs %one: i32, %three: i32
entry:
  %r = ref.local %p
  %f = ref.field %r, Pair::a
  ref.store.i64 %f, %x
  %y = mul.i64 %x, 10
  %f = ref.field %r, Pair::b
  ref.store.i64 %f, %y
  jmp try
try:
  %one = const.i32 1
  %three = const.i32 3
  call raise(%one, %three)
  trap "not reached"
handler:
  %r = ref.local %p
  %f = ref.field %r, Pair::a
  %s = ref.load.i64 %f
  %f = ref.field %r, Pair::b
  %y = ref.load.i64 %f
  %s = add.i64 %s, %y
  %c = field.load.i32 %ex, Boom::code
  %y = i32.to.i64 %c
  %s = add.i64 %s, %y
  ret %s
  catch Exception [try, try] -> handler(%ex)
end

; --- generic code with a handler, shared between instantiations ---

fun guard<#T>(%x: #T, %y: #T, %k: i32): #T
  regs %ex: ref<Exception>, %kept: #T
entry:
  %kept = mov %y
  jmp try
try:
  call raise(%k, %k)
  ret %x
handler:
  ret %kept
  catch Exception [try, try] -> handler(%ex)
end

fun generics(%n: i32): i32
  regs %i: i32, %s: i32, %k: i32, %v: i32, %more: bool
  regs %a: ref<Node>, %b: ref<Node>, %got: ref<Node>, %e: ref<Exception>, %e2: ref<Exception>, %eg: ref<Exception>
  regs %p: i32, %q: i32
entry:
  %a = new Node
  %p = const.i32 1
  field.store.i32 %a, Node::v, %p
  %b = new Node
  %p = const.i32 100
  field.store.i32 %b, Node::v, %p
  %p = const.i32 1
  %q = const.i32 7
  %e = call make(%p, %q)
  %p = const.i32 3
  %q = const.i32 11
  %e2 = call make(%p, %q)
  %i = const.i32 0
  %s = const.i32 0
  jmp head
head:
  %more = lt.i32 %i, %n
  br %more, body, done
body:
  %k = rem.i32 %i, 3
  %got = call guard<Node>(%a, %b, %k)
  %v = field.load.i32 %got, Node::v
  %s = add.i32 %s, %v
  %eg = call guard<Exception>(%e, %e2, %k)
  %v = field.load.i32 %eg, Boom::code
  %s = add.i32 %s, %v
  %v = call guard<i32>(%i, %k, %k)
  %s = add.i32 %s, %v
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
end

; --- out of a global's initializer ---

fun init_lazy()
  regs %one: i32, %five: i32
entry:
  %one = const.i32 1
  %five = const.i32 5
  call raise(%one, %five)
  global.store.i32 lazy, %one
  ret
end

fun from_init(): i32
  regs %r: i32, %ex: ref<Exception>
entry:
  jmp try
try:
  %r = global.load.i32 lazy
  ret %r
handler:
  %r = field.load.i32 %ex, Boom::code
  ret %r
  catch Exception [try, try] -> handler(%ex)
end

; --- not caught ---

fun via(%e: ref<Exception>)
entry:
  jmp try
try:
  throw %e
handler:
  ret
  catch Other [try, try] -> handler(%e)
end

fun uncaught(%code: i32): i32
  regs %e: ref<Exception>, %s: ref<String>, %r: i32
entry:
  %r = const.i32 1
  %e = call make(%r, %code)
  %s = const.str "kaboom"
  field.store.ref %e, Boom::message, %s
  call via(%e)
  %r = const.i32 0
  ret %r
end

fun uncaught_bare(%code: i32): i32
  regs %r: i32
entry:
  %r = const.i32 3
  call raise(%r, %code)
  %r = const.i32 0
  ret %r
end

fun throw_null(): i32
  regs %e: ref<Exception>
entry:
  throw %e
end
)";
