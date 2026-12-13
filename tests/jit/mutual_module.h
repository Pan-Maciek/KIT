#pragma once

#include <string_view>

inline constexpr std::string_view kMutual = R"(
class Node
  field value: i32
end

; a and b call each other; b keeps a ref across the call.
fun a(%n: i32, %fail: bool): i32
  regs %c: bool, %m: i32, %x: ref<Node?>
entry:
  %c = eq.i32 %n, 0
  br %c, bottom, down
bottom:
  br %fail, crash, zero
crash:
  %x = const.null
  %m = field.load.i32 %x, Node::value
  ret %m
zero:
  %m = const.i32 0
  ret %m
down:
  %m = call b(%n, %fail)
  %m = add.i32 %m, %n
  ret %m
end

fun b(%n: i32, %fail: bool): i32
  regs %m: i32, %keep: ref<Node>
entry:
  %keep = new Node
  field.store.i32 %keep, Node::value, %n
  %m = sub.i32 %n, 1
  %m = call a(%m, %fail)
  %n = field.load.i32 %keep, Node::value
  %m = add.i32 %m, %n
  ret %m
end

fun crash_b(%n: i32): i32
  regs %m: i32, %t: bool
entry:
  %t = const.bool true
  %m = call b(%n, %t)
  ret %m
end
)";
