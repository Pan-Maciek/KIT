#pragma once

#include <string_view>

inline constexpr std::string_view kInts = R"(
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

class All
  iface Any
  field a: i8
  field b: u8
  field c: i16
  field d: u16
  field e: u32
  field f: u64
  field g: char
end

global ga: i8
global gb: u8
global gc: i16
global gd: u16
global ge: u32
global gf: u64
global gg: char

fun last<#T>(%v: #T, %n: i32): #T
  regs %u64: u64, %s64: i64
  regs %a: ref<Array<#T>>, %i: i32, %r: #T, %h: i32, %eq: bool
entry:
  %a = array.new.t %n
  %i = sub.i32 %n, 1
  array.store.t %a, %i, %v
  %r = array.load.t %a, %i
  %u64 = call.t Any::hashCode(%r)
  %s64 = u64.to.i64 %u64
  %h = i64.to.i32 %s64
  print.i32 %h
  %eq = call.t Any::equals(%r, %v)
  print.bool %eq
  ret %r
end

fun ints(%x: i32)
  regs %o: ref<All>, %a: i8, %b: u8, %c: i16, %d: u16, %e: u32, %f: u64, %g: char, %w: i64
  regs %i: i32, %aa: ref<Array<i8>>, %ab: ref<Array<u8>>, %ac: ref<Array<i16>>, %ad: ref<Array<u16>>, %ag: ref<Array<char>>
  regs %ae: ref<Array<u32>>, %af: ref<Array<u64>>
entry:
  %a = i32.to.i8 %x
  %b = i32.to.u8 %x
  %c = i32.to.i16 %x
  %d = i32.to.u16 %x
  %e = i32.to.u32 %x
  %g = i32.to.char %x
  %w = i32.to.i64 %x
  %f = i64.to.u64 %w
  print.i32 %a
  print.i32 %b
  print.i32 %c
  print.i32 %d
  print.i32 %g
  %o = new All
  field.store.i8 %o, All::a, %x
  field.store.u8 %o, All::b, %x
  field.store.i16 %o, All::c, %x
  field.store.u16 %o, All::d, %x
  field.store.i32 %o, All::e, %e
  field.store.i64 %o, All::f, %f
  field.store.i32 %o, All::g, %g
  %a = field.load.i8 %o, All::a
  %b = field.load.u8 %o, All::b
  %c = field.load.i16 %o, All::c
  %d = field.load.u16 %o, All::d
  %e = field.load.i32 %o, All::e
  %f = field.load.i64 %o, All::f
  %g = field.load.i32 %o, All::g
  print.i32 %a
  print.i32 %b
  print.i32 %c
  print.i32 %d
  %i = u32.to.i32 %e
  print.i32 %i
  %w = u64.to.i64 %f
  print.i64 %w
  print.i32 %g
  global.store.i8 ga, %x
  global.store.u8 gb, %x
  global.store.i16 gc, %x
  global.store.u16 gd, %x
  global.store.i32 ge, %e
  global.store.i64 gf, %f
  global.store.i32 gg, %g
  %a = global.load.i8 ga
  %b = global.load.u8 gb
  %c = global.load.i16 gc
  %d = global.load.u16 gd
  %e = global.load.i32 ge
  %f = global.load.i64 gf
  %g = global.load.i32 gg
  print.i32 %a
  print.i32 %b
  print.i32 %c
  print.i32 %d
  print.i32 %g
  %i = const.i32 3
  %aa = array.new.i8 %i
  %ab = array.new.u8 %i
  %ac = array.new.i16 %i
  %ad = array.new.u16 %i
  %ae = array.new.i32 %i
  %af = array.new.i64 %i
  %ag = array.new.i32 %i
  array.store.i8 %aa, 2, %x
  array.store.u8 %ab, 2, %x
  array.store.i16 %ac, 2, %x
  array.store.u16 %ad, 2, %x
  array.store.i32 %ae, 2, %e
  array.store.i64 %af, 2, %f
  array.store.i32 %ag, 2, %g
  %a = array.load.i8 %aa, 2
  %b = array.load.u8 %ab, 2
  %c = array.load.i16 %ac, 2
  %d = array.load.u16 %ad, 2
  %e = array.load.i32 %ae, 2
  %f = array.load.i64 %af, 2
  %g = array.load.i32 %ag, 2
  %i = add.i32 %a, %b
  %i = add.i32 %i, %c
  %i = add.i32 %i, %d
  print.i32 %i
  %i = const.i32 9
  %a = call last<i8>(%a, %i)
  %b = call last<u8>(%b, %i)
  %c = call last<i16>(%c, %i)
  %d = call last<u16>(%d, %i)
  %e = call last<u32>(%e, %i)
  %f = call last<u64>(%f, %i)
  %g = call last<char>(%g, %i)
  print.i32 %a
  print.i32 %d
  print.i32 %g
  ret
end
)";
