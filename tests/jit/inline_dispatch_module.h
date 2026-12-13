#pragma once

#include <string_view>

inline constexpr std::string_view kInlineDispatch = R"(
interface I1
  virtual m1(): i32
end

interface I2
  virtual m2(i32): i32
end

interface I3
  virtual m3(): i32
end

interface I4 extends I1
  virtual m4(): i32
end

interface IGet<#T>
  virtual get(): #T
end

class Other
end

class Base
  virtual f(): i32 = Base.f
end

class Sub1 extends Base
  override Base::f[] = Sub1.f
end

class Sub2 extends Base
  override Base::f[] = Sub2.f
end

class Sub3 extends Sub2
  override Base::f[] = Sub3.f
end

class Impl
  field v: i32
  iface I1
  implement I1::m1[] = Impl.m1
  iface I2
  implement I2::m2[i32] = Impl.m2
  iface I3
  implement I3::m3[] = Impl.m3
  iface I4
  implement I4::m4[] = Impl.m4
  iface IGet<i32>
  implement IGet<i32>::get[] = Impl.get
end

fun Base.f(%this: ref<Base>): i32
  regs %r: i32
entry:
  %r = const.i32 1
  ret %r
end

fun Sub1.f(%this: ref<Sub1>): i32
  regs %r: i32
entry:
  %r = const.i32 10
  ret %r
end

fun Sub2.f(%this: ref<Sub2>): i32
  regs %r: i32
entry:
  %r = const.i32 100
  ret %r
end

fun Sub3.f(%this: ref<Sub3>): i32
  regs %r: i32
entry:
  %r = const.i32 1000
  ret %r
end

fun Impl.m1(%this: ref<Impl>): i32
  regs %r: i32
entry:
  %r = field.load.i32 %this, Impl::v
  ret %r
end

fun Impl.m2(%this: ref<Impl>, %x: i32): i32
  regs %r: i32
entry:
  %r = field.load.i32 %this, Impl::v
  %r = add.i32 %r, %x
  ret %r
end

fun Impl.m3(%this: ref<Impl>): i32
  regs %r: i32
entry:
  %r = field.load.i32 %this, Impl::v
  %r = mul.i32 %r, 2
  ret %r
end

fun Impl.m4(%this: ref<Impl>): i32
  regs %r: i32
entry:
  %r = field.load.i32 %this, Impl::v
  %r = add.i32 %r, 50
  ret %r
end

fun Impl.get(%this: ref<Impl>): i32
  regs %r: i32
entry:
  %r = field.load.i32 %this, Impl::v
  %r = add.i32 %r, 7
  ret %r
end

fun poly_virt(): i32
  regs %arr: ref<Array<Base?>>, %s0: ref<Base>, %s1: ref<Sub1>, %s2: ref<Sub2>, %s3: ref<Sub3>, %cur: ref<Base?>, %n: i32, %i: i32, %sum: i32, %t: i32, %c: bool
entry:
  %n = const.i32 4
  %arr = array.new.ref %n
  %s0 = new Base
  %s1 = new Sub1
  %s2 = new Sub2
  %s3 = new Sub3
  array.store.ref %arr, 0, %s0
  array.store.ref %arr, 1, %s1
  array.store.ref %arr, 2, %s2
  array.store.ref %arr, 3, %s3
  %i = const.i32 0
  %sum = const.i32 0
  jmp loop
loop:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %cur = array.load.ref %arr, %i
  %cur = nonnull %cur
  %t = call.virt Base::f(%cur)
  %sum = add.i32 %sum, %t
  %i = add.i32 %i, 1
  jmp loop
done:
  ret %sum
end

fun poly_iface(%x: i32): i32
  regs %o: ref<Impl>, %i1: ref<I1>, %i2: ref<I2>, %i3: ref<I3>, %i4: ref<I4>, %ig: ref<IGet<i32>>, %s: i32, %t: i32
entry:
  %o = new Impl
  field.store.i32 %o, Impl::v, %x
  %i1 = mov %o
  %i2 = mov %o
  %i3 = mov %o
  %i4 = mov %o
  %ig = mov %o
  %s = call.iface I1::m1(%i1)
  %t = call.iface I2::m2(%i2, %x)
  %s = add.i32 %s, %t
  %t = call.iface I3::m3(%i3)
  %s = add.i32 %s, %t
  %t = call.iface I1::m1(%i4)
  %s = add.i32 %s, %t
  %t = call.iface I4::m4(%i4)
  %s = add.i32 %s, %t
  %t = call.iface IGet<i32>::get(%ig)
  %s = add.i32 %s, %t
  ret %s
end

fun type_checks(): i32
  regs %b: ref<Base?>, %s1: ref<Sub1?>, %s3: ref<Sub3?>, %im: ref<Impl?>, %ot: ref<Other?>, %z: ref<Base?>, %arr: ref<Array<i32>?>, %arrb: ref<Array<Base?>?>, %c: bool, %res: i32, %n: i32, %s2: ref<Sub2?>
entry:
  %res = const.i32 0
  %b = new Base
  %s1 = new Sub1
  %s3 = new Sub3
  %im = new Impl
  %ot = new Other
  %n = const.i32 2
  %arr = array.new.i32 %n
  %arrb = array.new.ref %n

  ; leaf checks
  %c = is.type %s1, ref<Sub1>
  br %c, ok1, skip1
ok1:
  %res = add.i32 %res, 1
  jmp skip1
skip1:
  %c = is.type %b, ref<Sub1>
  br %c, bad, ok2
ok2:
  %c = is.type %z, ref<Sub1>
  br %c, bad, ok3
ok3:
  ; non-leaf class checks
  %c = is.type %s3, ref<Base>
  br %c, ok4, skip4
ok4:
  %res = add.i32 %res, 2
  jmp skip4
skip4:
  %c = is.type %ot, ref<Base>
  br %c, bad, ok5
ok5:
  ; interface checks
  %c = is.type %im, ref<I4>
  br %c, ok6, skip6
ok6:
  %res = add.i32 %res, 4
  jmp skip6
skip6:
  %c = is.type %im, ref<I1>
  br %c, ok7, skip7
ok7:
  %res = add.i32 %res, 8
  jmp skip7
skip7:
  %c = is.type %ot, ref<I4>
  br %c, bad, ok8
ok8:
  ; array checks + non-fused is.type + casts
  %c = is.type %arr, ref<Array<i32>>
  br %c, ok9, skip9
ok9:
  %res = add.i32 %res, 16
  jmp skip9
skip9:
  %c = is.type %arr, ref<I1>
  br %c, bad, ok10
ok10:
  %c = is.type %arrb, ref<Array<Base?>>
  br %c, ok11, skip11
ok11:
  %res = add.i32 %res, 32
  jmp skip11
skip11:
  %s2 = cast %s3, ref<Sub2?>
  %b = cast %z, ref<Base?>
  %c = is.type %s2, ref<Sub2>
  br %c, ok12, skip12
ok12:
  %res = add.i32 %res, 64
  jmp skip12
skip12:
  ret %res
bad:
  %res = const.i32 -1
  ret %res
end

fun cast_dirty_fail(): ref<Sub1?>
  regs %o: ref<Other?>, %r: ref<Sub1?>
entry:
  %o = new Other
  %r = cast %o, ref<Sub1?>
  ret %r
end
)";
