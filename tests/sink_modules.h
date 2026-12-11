#pragma once

// IR modules shared by several test files (parser round trip, image round trip).

#include <string_view>

namespace kit::test {

// Exercises every operand shape, immediates of each type, sites, comments,
// forward references to labels and functions, and void functions.
inline constexpr std::string_view kKitchenSink = R"(
; leading comment
fun main(%x: i32, %y: f64): i64   ; trailing comment
  regs %a: i64, %b: bool
  regs %d: f64, %r: ref?, %n: i32, %arr: ref<Array<i32>?>
entry:
  %a = const.i64 -9223372036854775808
  %a = const.i64 9223372036854775807
  %d = const.f64 0.1
  %d = const.f64 -1e+300
  %d = const.f64 inf
  %d = const.f64 -inf
  %d = add.f64 %d, 2.5
  %d = mul.f64 %d, -0.0
  %b = const.bool true
  %b = xor.bool %b, false
  %r = const.null
  %b = eq.ref %r, %r
  %n = const.i32 -2147483648
  %n = shl.i32 %n, %x
  %d = neg.f64 %y
  %a = i32.to.i64 %x !site 7
  call helper(%x, %b) !site 42
  %a = call helper64()
  br %b, later, entry
later:
  %n = array.len %arr
  array.store.i32 %arr, -1, %n
  %n = array.load.i32 %arr, %n
  ret %a
end

fun helper(%p: i32, %q: bool)
entry:
  ret
end

fun helper64(): i64
  regs %v: i64
entry:
  %v = mov %v
  ret %v
end
)";

// Classes (declared before and after use), every heap opcode, nullable
// types, `nonnull` and allocation sites.
inline constexpr std::string_view kHeapSink = R"(
fun main(%n: i32): i32
  regs %node: ref<Node>, %other: ref<Node?>, %s: ref<String>, %ints: ref<Array<i32>>, %longs: ref<Array<i64>>
  regs %fs: ref<Array<f64>>, %bs: ref<Array<bool>>, %bytes: ref<Array<u8>>, %nodes: ref<Array<Node>>, %grid: ref<Array<Array<i32>>>
  regs %any: ref?, %anys: ref<Array<ref?>>, %strs: ref<Array<String>>, %i: i32, %l: i64, %f: f64, %b: bool
  regs %maybe: ref<Node?>, %holes: ref<Array<Node?>?>, %rows: ref<Array<Array<i32>?>>, %ns: ref<String?>
entry:
  %node = new Node !site 0
  %other = new Node !site 1
  field.store.ref %node, Node::next, %other
  %other = field.load.ref %node, Node::next
  field.store.i32 %node, Node::value, %n
  %i = field.load.i32 %node, Node::value
  field.store.i64 %node, Node::big, %l
  %l = field.load.i64 %node, Node::big
  field.store.f64 %node, Node::ratio, %f
  %f = field.load.f64 %node, Node::ratio
  field.store.bool %node, Node::flag, %b
  %b = field.load.bool %node, Node::flag
  field.store.u8 %node, Node::tag, %i
  %i = field.load.u8 %node, Node::tag
  field.store.ref %node, Node::anything, %any
  %any = field.load.ref %node, Node::anything
  %s = const.str "plain"
  %s = const.str "esc \"q\" \\ \t \n \x01 \x7f é ✓"
  %s = const.str ""
  %s = const.str "plain"
  %i = string.len %s
  %ints = array.new.i32 %n
  %longs = array.new.i64 %n
  %fs = array.new.f64 %n
  %bs = array.new.bool %n
  %bytes = array.new.u8 %n
  %nodes = array.new.ref %n
  %grid = array.new.ref %n
  %anys = array.new.ref %n
  %strs = array.new.ref %n
  %holes = array.new.ref %n !site 2
  %rows = array.new.ref %n
  %maybe = const.null
  %ns = const.null
  array.store.ref %holes, 0, %maybe
  %maybe = array.load.ref %holes, 0
  %node = nonnull %maybe
  array.store.ref %rows, 0, %ints
  %maybe = mov %node
  %i = string.len %ns
  %i = array.len %grid
  array.store.i32 %ints, 0, %i
  %i = array.load.i32 %ints, %i
  array.store.i64 %longs, %i, %l
  %l = array.load.i64 %longs, 1
  array.store.f64 %fs, 0, %f
  %f = array.load.f64 %fs, 0
  array.store.bool %bs, 0, %b
  %b = array.load.bool %bs, 0
  array.store.u8 %bytes, 0, %i
  %i = array.load.u8 %bytes, 0
  array.store.ref %nodes, 0, %node
  %node = array.load.ref %nodes, 0
  array.store.ref %grid, 0, %ints
  %ints = array.load.ref %grid, 0
  array.store.ref %anys, 0, %any
  array.store.ref %strs, 0, %s
  print.i32 %i
  print.i64 %l
  print.f64 %f
  print.bool %b
  print.str %s
  ret %i
end

class Node
  field next: ref<Node?>
  field value: i32
  field big: i64
  field ratio: f64
  field flag: bool
  field tag: u8
  field anything: ref?
end

class Empty
end
)";

}  // namespace kit::test
