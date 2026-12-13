#pragma once

#include <string_view>

inline constexpr std::string_view kDeep = R"(
class Node
  field next: ref<Node?>
  field value: i32
end

; Builds a list of n nodes recursively; every frame holds refs across the
; recursive call (and allocates after it), so every collection must update
; slots in many compiled frames.
fun build(%n: i32): ref<Node?>
  regs %keep: ref<Node>, %rest: ref<Node?>, %node: ref<Node>, %c: bool, %m: i32, %v: i32
entry:
  %c = eq.i32 %n, 0
  br %c, empty, more
empty:
  %rest = const.null
  ret %rest
more:
  %keep = new Node
  field.store.i32 %keep, Node::value, %n
  %m = sub.i32 %n, 1
  %rest = call build(%m)
  %node = new Node
  %v = field.load.i32 %keep, Node::value
  field.store.i32 %node, Node::value, %v
  field.store.ref %node, Node::next, %rest
  ret %node
end

fun sum(%n: i32): i32
  regs %l: ref<Node?>, %s: i32, %v: i32, %c: bool, %z: ref<Node?>
entry:
  %z = const.null
  %l = call build(%n)
  %s = const.i32 0
  jmp loop
loop:
  %c = eq.ref %l, %z
  br %c, done, body
body:
  %v = field.load.i32 %l, Node::value
  %s = add.i32 %s, %v
  %l = field.load.ref %l, Node::next
  jmp loop
done:
  ret %s
end
)";
