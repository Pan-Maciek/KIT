#pragma once

#include <string_view>

inline constexpr std::string_view kLoops = R"(
interface Any
  virtual equals(ref<Any>): bool = Any.equals
  virtual hashCode(): u64 = Any.hashCode
end

fun Any.equals(%a: ref<Any>, %b: ref<Any>): bool
  regs %r: bool
entry:
  %r = eq.ref %a, %b
  ret %r
end

fun Any.hashCode(%a: ref<Any>): u64
  regs %c: i64, %r: u64
entry:
  %c = const.i64 0
  %r = i64.to.u64 %c
  ret %r
end

intrinsic exit
extern fun exitProcess(%code: i32)

class Node
  field next: ref<Node?>
  field v: i32
end

fun hot_loop(%n: i32): i32
  regs %i: i32, %s: i32, %c: bool
entry:
  %i = const.i32 0
  %s = const.i32 0
  jmp loop
loop:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %s = add.i32 %s, %i
  %i = add.i32 %i, 1
  jmp loop
done:
  ret %s
end

fun call_hot_loop(%n: i32): i32
  regs %r: i32
entry:
  %r = call hot_loop(%n)
  %r = add.i32 %r, 7
  ret %r
end

fun leaf_warm(%x: i32): i32
  regs %r: i32
entry:
  %r = mul.i32 %x, 3
  ret %r
end

; mode: 0 = normal, 1 = fault in self, 2 = fault in leaf, 3 = exit
fun loop_calls(%n: i32, %mode: i32): i32
  regs %i: i32, %s: i32, %t: i32, %c: bool, %z: ref<Node?>
entry:
  %i = const.i32 0
  %s = const.i32 0
  jmp loop
loop:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %t = call leaf_warm(%i)
  %s = add.i32 %s, %t
  %i = add.i32 %i, 1
  %c = eq.i32 %i, 60
  br %c, trigger, loop
trigger:
  %c = eq.i32 %mode, 1
  br %c, fault_self, check2
check2:
  %c = eq.i32 %mode, 2
  br %c, fault_div, check3
check3:
  %c = eq.i32 %mode, 3
  br %c, do_exit, loop
fault_self:
  %t = field.load.i32 %z, Node::v
  ret %t
fault_div:
  %t = div.i32 %s, 0
  ret %t
do_exit:
  %t = const.i32 42
  call exitProcess(%t)
  ret %s
done:
  ret %s
end

fun outer_loop(%n: i32, %mode: i32): i32
  regs %c: bool, %r: i32
entry:
  %c = eq.i32 %n, 0
  br %c, fast, go
fast:
  %r = const.i32 0
  ret %r
go:
  %r = call loop_calls(%n, %mode)
  %r = add.i32 %r, 11
  ret %r
end

fun alloc_loop(%n: i32): i32
  regs %head: ref<Node?>, %cur: ref<Node>, %i: i32, %s: i32, %v: i32, %c: bool, %z: ref<Node?>
entry:
  %i = const.i32 0
  jmp build
build:
  %c = lt.i32 %i, %n
  br %c, build_body, sum_init
build_body:
  %cur = new Node
  field.store.i32 %cur, Node::v, %i
  field.store.ref %cur, Node::next, %head
  %head = mov %cur
  %i = add.i32 %i, 1
  jmp build
sum_init:
  %s = const.i32 0
  jmp sum_loop
sum_loop:
  %c = eq.ref %head, %z
  br %c, done, sum_body
sum_body:
  %v = field.load.i32 %head, Node::v
  %s = add.i32 %s, %v
  %head = field.load.ref %head, Node::next
  jmp sum_loop
done:
  ret %s
end

fun gen_loop<#T>(%n: i32, %a: #T, %b: #T): i32
  regs %i: i32, %acc: i32, %c: bool, %eq: bool
entry:
  %i = const.i32 0
  %acc = const.i32 0
  jmp loop
loop:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %eq = call.t Any::equals(%a, %b)
  br %eq, hit, next
hit:
  %acc = add.i32 %acc, %i
  jmp next
next:
  %i = add.i32 %i, 1
  jmp loop
done:
  ret %acc
end

fun call_gen_loop(%n: i32): i32
  regs %x: i32, %y: i32, %r: i32
entry:
  %x = const.i32 5
  %y = const.i32 5
  %r = call gen_loop<i32>(%n, %x, %y)
  ret %r
end
)";
