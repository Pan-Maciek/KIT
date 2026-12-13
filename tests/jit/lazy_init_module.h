#pragma once

#include <string_view>

inline constexpr std::string_view kLazyInit = R"(
global value: i32 init init_value
global unused: i32 init init_unused
global early: i32 init init_cycle

class Box
  field v: i32
end

fun init_value()
  regs %b: ref<Box>, %i: i32, %c: bool, %x: i32
entry:
  %i = const.i32 0
  jmp loop
loop:
  %b = new Box
  %i = add.i32 %i, 1
  %c = lt.i32 %i, 200
  br %c, loop, done
done:
  %x = const.i32 5
  global.store.i32 value, %x
  ret
end

fun init_unused()
  regs %x: i32
entry:
  %x = const.i32 1
  print.i32 %x
  global.store.i32 unused, %x
  ret
end

fun init_cycle()
  regs %x: i32
entry:
  %x = global.load.i32 early
  global.store.i32 early, %x
  ret
end

fun live_across(%n: i32): i32
  regs %b: ref<Box>, %k: i32, %v: i32, %r: i32
entry:
  %b = new Box
  field.store.i32 %b, Box::v, %n
  %k = add.i32 %n, 100
  %v = global.load.i32 value
  %r = field.load.i32 %b, Box::v
  %r = add.i32 %r, %k
  %r = add.i32 %r, %v
  ret %r
end

fun unused_load(): i32
  regs %x: i32, %r: i32
entry:
  %x = global.load.i32 unused
  %r = const.i32 2
  ret %r
end

fun cycle(): i32
  regs %x: i32
entry:
  %x = global.load.i32 early
  ret %x
end
)";
