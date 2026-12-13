#pragma once

#include <string_view>

inline constexpr std::string_view kInline = R"(
class Node
  field v: i32
end

fun inc(%x: i32): i32
  regs %r: i32
entry:
  %r = add.i32 %x, 1
  ret %r
end

fun pick(%a: i32, %b: i32): i32
  regs %c: bool, %r: i32
entry:
  %c = lt.i32 %a, %b
  br %c, lo, hi
lo:
  %r = mul.i32 %a, 2
  ret %r
hi:
  %r = sub.i32 %a, %b
  ret %r
end

fun box(%v: i32): ref<Node>
  regs %n: ref<Node>
entry:
  %n = new Node
  field.store.i32 %n, Node::v, %v
  ret %n
end

fun bump(%n: ref<Node>)
  regs %t: i32
entry:
  %t = field.load.i32 %n, Node::v
  %t = add.i32 %t, 3
  field.store.i32 %n, Node::v, %t
  ret
end

fun div_by(%a: i32, %d: i32): i32
  regs %r: i32
entry:
  %r = div.i32 %a, %d
  ret %r
end

; Reads %acc before writing it: a new activation starts it at zero, so an inlined copy must too.
fun fresh(%x: i32): i32
  regs %acc: i32
entry:
  %acc = add.i32 %acc, %x
  ret %acc
end

; Faults in `div_by` (inlined) when %i reaches %k.
fun work(%n: i32, %k: i32): i32
  regs %i: i32, %s: i32, %t: i32, %c: bool, %b: ref<Node>, %d: i32
entry:
  %i = const.i32 0
  %s = const.i32 0
  jmp loop
loop:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %t = call inc(%i)
  %s = add.i32 %s, %t
  %t = call fresh(%i)
  %s = add.i32 %s, %t
  %t = call pick(%i, %k)
  %s = add.i32 %s, %t
  %b = call box(%s)
  call bump(%b)
  %t = field.load.i32 %b, Node::v
  %s = add.i32 %s, %t
  %d = sub.i32 %k, %i
  %t = call div_by(%s, %d)
  %s = add.i32 %s, %t
  %i = add.i32 %i, 1
  jmp loop
done:
  ret %s
end

fun twice(%n: i32, %k: i32): i32
  regs %a: i32, %b: i32
entry:
  %a = call work(%n, %k)
  %b = call work(%n, %k)
  %a = add.i32 %a, %b
  ret %a
end
)";
