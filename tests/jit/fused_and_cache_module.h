#pragma once

#include <string_view>

inline constexpr std::string_view kFusedAndCache = R"(
class Pair
  field a: i32
  field b: ref<Pair?>
end

; Fused cmp+br where condition register is dead vs live-out.
fun cmp_branches(%x: i32, %y: i32, %d1: f64, %d2: f64): i32
  regs %c: bool, %r: i32, %l1: i64, %l2: i64, %p: ref<Pair?>, %q: ref<Pair?>
entry:
  %r = const.i32 0
  %c = lt.i32 %x, %y
  br %c, t_live, f_live
t_live:
  br %c, ok_live1, fail
f_live:
  br %c, fail, ok_live2
ok_live1:
  %r = add.i32 %r, 1
  jmp after1
ok_live2:
  %r = add.i32 %r, 2
  jmp after1
after1:
  %c = not %c
  br %c, inv_t, inv_f
inv_t:
  %r = add.i32 %r, 4
  jmp after2
inv_f:
  %r = add.i32 %r, 8
  jmp after2
after2:
  %l1 = i32.to.i64 %x
  %l2 = i32.to.i64 %y
  %c = ge.i64 %l1, %l2
  br %c, g_t, g_f
g_t:
  %r = add.i32 %r, 16
  jmp after3
g_f:
  %r = add.i32 %r, 32
  jmp after3
after3:
  %c = lt.f64 %d1, %d2
  br %c, f_lt, f_ge
f_lt:
  %r = add.i32 %r, 64
  jmp after4
f_ge:
  %c = ne.f64 %d1, %d2
  br %c, f_ne, f_eq
f_ne:
  %r = add.i32 %r, 128
  jmp after4
f_eq:
  %r = add.i32 %r, 256
  jmp after4
after4:
  %p = new Pair
  %q = mov %p
  %c = eq.ref %p, %q
  br %c, r_eq, fail
r_eq:
  %c = is.type %p, ref<Pair>
  br %c, is_ok, fail
is_ok:
  %r = add.i32 %r, 512
  ret %r
fail:
  %r = const.i32 -999
  ret %r
end

; >10 live variables forcing cache eviction + aliasing + i64->i32 truncation.
fun cache_stress(%x: i32, %y: i32): i32
  regs %v0: i32, %v1: i32, %v2: i32, %v3: i32, %v4: i32, %v5: i32, %v6: i32, %v7: i32, %v8: i32, %v9: i32, %v10: i32, %v11: i32, %l: i64, %b: bool, %p: ref<Pair?>, %q: ref<Pair?>, %arr: ref<Array<Pair?>>, %n: i32
entry:
  %v0 = add.i32 %x, 1
  %v1 = add.i32 %x, 2
  %v2 = add.i32 %x, 3
  %v3 = add.i32 %x, 4
  %v4 = add.i32 %x, 5
  %v5 = add.i32 %x, 6
  %v6 = add.i32 %x, 7
  %v7 = add.i32 %x, 8
  %v8 = add.i32 %x, 9
  %v9 = add.i32 %x, 10
  %v10 = add.i32 %x, 11
  %v11 = add.i32 %x, 12
  ; aliasing: dst == b != a, dst == a == b, shl with dst == b, mov chain
  %v1 = sub.i32 %v0, %v1
  %v2 = add.i32 %v2, %v2
  %v3 = shl.i32 %v4, %v3
  %v11 = mov %v10
  ; i64 -> i32 truncation: high bits must be cleared!
  %l = i32.to.i64 %y
  %l = or.i64 %l, 1099511627776
  %v4 = i64.to.i32 %l
  %b = eq.i32 %v4, %y
  br %b, ok, bad
ok:
  %p = new Pair
  %q = new Pair
  field.store.i32 %p, Pair::a, %v0
  field.store.ref %q, Pair::b, %p
  %q = field.load.ref %q, Pair::b
  %v5 = field.load.i32 %q, Pair::a
  %n = const.i32 2
  %arr = array.new.ref %n
  array.store.ref %arr, 0, %q
  %arr = mov %arr
  %v0 = add.i32 %v0, %v1
  %v0 = add.i32 %v0, %v2
  %v0 = add.i32 %v0, %v3
  %v0 = add.i32 %v0, %v4
  %v0 = add.i32 %v0, %v5
  %v0 = add.i32 %v0, %v6
  %v0 = add.i32 %v0, %v7
  %v0 = add.i32 %v0, %v8
  %v0 = add.i32 %v0, %v9
  %v0 = add.i32 %v0, %v10
  %v0 = add.i32 %v0, %v11
  ret %v0
bad:
  %v0 = const.i32 -1
  ret %v0
end

; Unassigned primitive and nullable ref locals must still start zeroed.
fun unassigned_zero(%flag: bool): i32
  regs %u_i32: i32, %u_i64: i64, %u_f64: f64, %u_b: bool, %u_r: ref<Pair?>, %r: i32, %z: ref<Pair?>, %eq: bool
entry:
  br %flag, init_them, read_them
init_them:
  %u_i32 = const.i32 10
  %u_i64 = const.i64 20
  %u_f64 = const.f64 1.5
  %u_b = const.bool true
  %u_r = new Pair
  jmp read_them
read_them:
  %r = i64.to.i32 %u_i64
  %r = add.i32 %r, %u_i32
  br %u_b, yes_b, no_b
yes_b:
  %r = add.i32 %r, 100
  jmp check_r
no_b:
  jmp check_r
check_r:
  %eq = eq.ref %u_r, %z
  br %eq, is_null, not_null
is_null:
  %r = add.i32 %r, 1000
  ret %r
not_null:
  %r = add.i32 %r, 2000
  ret %r
end

; Dirty cached array/index bounds fault.
fun dirty_bounds(%x: i32): i32
  regs %a: ref<Array<i32>>, %len: i32, %idx: i32, %v: i32
entry:
  %len = const.i32 3
  %a = array.new.i32 %len
  %idx = add.i32 %x, 4
  %v = array.load.i32 %a, %idx
  ret %v
end

; Leaf without safepoints/helpers/loops: tests leaf_no_frame fault & overflow traces.
fun leaf_fault(%p: ref<Pair?>, %k: i32): i32
  regs %c: bool, %v: i32
entry:
  %c = eq.i32 %k, 0
  br %c, do_null, do_div
do_null:
  %v = field.load.i32 %p, Pair::a
  ret %v
do_div:
  %v = div.i32 %k, 0
  ret %v
end

fun leaf_caller(%depth: i32, %k: i32): i32
  regs %c: bool, %n: i32, %r: i32, %p: ref<Pair?>
entry:
  %c = eq.i32 %depth, 0
  br %c, at_bottom, recurse
at_bottom:
  %r = call leaf_fault(%p, %k)
  ret %r
recurse:
  %n = sub.i32 %depth, 1
  %r = call leaf_caller(%n, %k)
  %r = add.i32 %r, 1
  ret %r
end
)";
