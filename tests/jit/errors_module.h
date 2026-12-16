#pragma once

#include <string_view>

inline constexpr std::string_view kErrors = R"(
intrinsic exit
extern fun exitProcess(%code: i32)

class Node
  field next: ref<Node?>
  field value: i32
end

class Other
end

fun level3(%n: ref<Node?>, %k: i32): i32
  regs %v: i32, %c: bool, %o: ref<Other?>, %a: ref<Array<i32>>, %x: ref<Node?>
entry:
  %c = eq.i32 %k, 0
  br %c, null_field, k1
k1:
  %c = eq.i32 %k, 1
  br %c, bounds, k2
k2:
  %c = eq.i32 %k, 2
  br %c, cast, k3
k3:
  %c = eq.i32 %k, 3
  br %c, neg, k4
k4:
  %c = eq.i32 %k, 4
  br %c, nonnull, k5
k5:
  %c = eq.i32 %k, 5
  br %c, store, fine
null_field:
  %v = field.load.i32 %n, Node::value
  ret %v
bounds:
  %v = const.i32 3
  %a = array.new.i32 %v
  %v = const.i32 -1
  %v = array.load.i32 %a, %v
  ret %v
cast:
  %o = new Other
  %x = cast %o, ref<Node?>
  ret %k
neg:
  %v = const.i32 -5
  %a = array.new.i32 %v
  ret %k
nonnull:
  %x = nonnull %n
  ret %k
store:
  field.store.ref %n, Node::next, %n
  ret %k
fine:
  ret %k
end

fun level2(%k: i32): i32
  regs %n: ref<Node?>, %v: i32
entry:
  %n = const.null
  %v = call level3(%n, %k)
  ret %v
end

fun level1(%k: i32): i32
  regs %v: i32
entry:
  %v = call level2(%k)
  %v = add.i32 %v, 1
  ret %v
end

fun recurse(%n: i32): i32
  regs %m: i32
entry:
  %m = add.i32 %n, 1
  %m = call recurse(%m)
  ret %m
end

class Big
  field a: ref<Big?>
  field pad1: i64
  field pad2: i64
  field pad3: i64
end

fun hog(%n: i32): i32
  regs %b: ref<Big?>, %p: ref<Big?>, %i: i32, %c: bool
entry:
  %i = const.i32 0
  jmp loop
loop:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %p = mov %b
  %b = new Big
  field.store.ref %b, Big::a, %p
  %i = add.i32 %i, 1
  jmp loop
done:
  ret %i
end

; Process.exit from deep inside compiled code.
fun deep_exit(%n: i32): i32
  regs %c: bool, %m: i32
entry:
  print.i32 %n
  %c = eq.i32 %n, 0
  br %c, out, down
out:
  %m = const.i32 7
  call exitProcess(%m)
  print.i32 %m
  ret %n
down:
  %m = sub.i32 %n, 1
  %m = call deep_exit(%m)
  print.i32 %m
  ret %m
end
)";
