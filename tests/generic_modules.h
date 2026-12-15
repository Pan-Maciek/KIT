#pragma once

// Hand-written generic IR (docs/internals/ir.md "Generics") shared by the generics
// tests: running, GC stress, parser and image round trips.

#include <string_view>

namespace kit::test {

inline constexpr std::string_view kGenerics = R"(
interface Obj
end

interface Getter<#T>
  virtual get(): #T
end

; A generic class with a #T field, and two interfaces, one of them generic.
class Box<#T>
  field value: #T
  iface Obj
  iface Getter<#T>
  implement Getter<#T>::get[] = Box.get
end

; A non-generic class that implements the same interfaces for one instantiation.
class IntBox
  field value: i32
  field extra: i32
  iface Obj
  iface Getter<i32>
  implement Getter<i32>::get[] = IntBox.get
end

; A generic class with its own getter, over the first of its type parameters.
class Pair<#A, #B>
  field value: #A
  field second: #B
  iface Obj
  iface Getter<#A>
  implement Getter<#A>::get[] = Pair.get
end

class Vec<#T>
  field data: ref<Array<#T>>
  field size: i32
end

class Node
  field next: ref<Node?>
  field value: i32
end

; T? of a primitive argument is an optional value, of a reference a nullable one.
class Opt<#T>
  field v: #T?
end

fun Box.get<this #T>(%this: ref<Box<#T>>): #T
  regs %v: #T
entry:
  %v = field.load.t %this, Box<#T>::value
  ret %v
end

fun Box.make<#T>(%v: #T): ref<Box<#T>>
  regs %b: ref<Box<#T>>
entry:
  %b = new Box<#T> !site 0
  field.store.t %b, Box<#T>::value, %v
  ret %b
end

fun Pair.get<this #A, this #B>(%this: ref<Pair<#A, #B>>): #A
  regs %v: #A
entry:
  %v = field.load.t %this, Pair<#A, #B>::value
  ret %v
end

fun IntBox.get(%this: ref<IntBox>): i32
  regs %v: i32, %e: i32
entry:
  %v = field.load.i32 %this, IntBox::value
  %e = field.load.i32 %this, IntBox::extra
  %v = add.i32 %v, %e
  ret %v
end

fun Vec.new<#T>(): ref<Vec<#T>>
  regs %v: ref<Vec<#T>>, %a: ref<Array<#T>>, %n: i32
entry:
  %v = new Vec<#T>
  %n = const.i32 2
  %a = array.new.t %n
  field.store.ref %v, Vec<#T>::data, %a
  ret %v
end

fun Vec.push<this #T>(%this: ref<Vec<#T>>, %x: #T)
  regs %a: ref<Array<#T>>, %b: ref<Array<#T>>, %n: i32, %cap: i32, %i: i32, %c: bool, %e: #T
entry:
  %a = field.load.ref %this, Vec<#T>::data
  %n = field.load.i32 %this, Vec<#T>::size
  %cap = array.len %a
  %c = lt.i32 %n, %cap
  br %c, store, grow
grow:
  %cap = mul.i32 %cap, 2
  %b = array.new.t %cap
  %i = const.i32 0
  jmp copy
copy:
  %c = lt.i32 %i, %n
  br %c, copy_body, copied
copy_body:
  %e = array.load.t %a, %i
  array.store.t %b, %i, %e
  %i = add.i32 %i, 1
  jmp copy
copied:
  field.store.ref %this, Vec<#T>::data, %b
  %a = mov %b
  jmp store
store:
  array.store.t %a, %n, %x
  %n = add.i32 %n, 1
  field.store.i32 %this, Vec<#T>::size, %n
  ret
end

fun Vec.get<this #T>(%this: ref<Vec<#T>>, %i: i32): #T
  regs %a: ref<Array<#T>>, %e: #T
entry:
  %a = field.load.ref %this, Vec<#T>::data
  %e = array.load.t %a, %i
  ret %e
end

; Clears slot i (drops the reference for the GC): `default` of #T.
fun Vec.clear_at<this #T>(%this: ref<Vec<#T>>, %i: i32)
  regs %a: ref<Array<#T>>, %d: #T
entry:
  %a = field.load.ref %this, Vec<#T>::data
  %d = default
  array.store.t %a, %i, %d
  ret
end

; A generic function calling generic code with its own #T.
fun fill<#T>(%v: ref<Vec<#T>>, %x: #T, %n: i32)
  regs %i: i32, %c: bool
entry:
  jmp loop
loop:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  call Vec.push<#T>(%v, %x) !site 0
  %i = add.i32 %i, 1
  jmp loop
done:
  ret
end

fun id<#T>(%x: #T): #T
entry:
  ret %x
end

fun zero<#T>(): #T
  regs %d: #T
entry:
  %d = default
  ret %d
end

; A bounded call: an interface bound.
fun get_iface<#G: ref<Getter<i32>>>(%g: #G): i32
  regs %v: i32
entry:
  %v = call.iface Getter<i32>::get(%g)
  ret %v
end

fun get_any<#T>(%g: ref<Getter<#T>>): #T
  regs %v: #T
entry:
  %v = call.iface Getter<#T>::get(%g)
  ret %v
end

; Reified type tests against instantiations that mention #T.
fun is_box_of<#T>(%o: ref<Obj?>): bool
  regs %b: bool
entry:
  %b = is.type %o, ref<Box<#T>>
  ret %b
end

fun unbox<#T>(%o: ref<Obj>): #T
  regs %b: ref<Box<#T>>, %v: #T
entry:
  %b = cast %o, ref<Box<#T>>
  %v = call Box.get<#T>(%b)
  ret %v
end

fun opt_of<#T>(%x: #T?): ref<Opt<#T>>
  regs %o: ref<Opt<#T>>
entry:
  %o = new Opt<#T>
  field.store.t %o, Opt<#T>::v, %x
  ret %o
end

fun sum_i32(%n: i32): i32
  regs %v: ref<Vec<i32>>, %i: i32, %c: bool, %s: i32, %x: i32
entry:
  %v = call Vec.new<i32>()
  jmp fill
fill:
  %c = lt.i32 %i, %n
  br %c, fill_body, sum
fill_body:
  call Vec.push<i32>(%v, %i)
  %i = add.i32 %i, 1
  jmp fill
sum:
  %i = const.i32 0
  jmp loop
loop:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %x = call Vec.get<i32>(%v, %i)
  %s = add.i32 %s, %x
  %i = add.i32 %i, 1
  jmp loop
done:
  ret %s
end

fun sum_f64(%n: i32): f64
  regs %v: ref<Vec<f64>>, %i: i32, %c: bool, %s: f64, %x: f64
entry:
  %v = call Vec.new<f64>()
  jmp fill
fill:
  %c = lt.i32 %i, %n
  br %c, fill_body, sum
fill_body:
  %x = i32.to.f64 %i
  %x = mul.f64 %x, 0.5
  call Vec.push<f64>(%v, %x)
  %i = add.i32 %i, 1
  jmp fill
sum:
  %i = const.i32 0
  jmp loop
loop:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %x = call Vec.get<f64>(%v, %i)
  %s = add.f64 %s, %x
  %i = add.i32 %i, 1
  jmp loop
done:
  ret %s
end

; Pushes n alternating bools, returns how many are true.
fun count_bools(%n: i32): i32
  regs %v: ref<Vec<bool>>, %i: i32, %c: bool, %s: i32, %b: bool, %r: i32
entry:
  %v = call Vec.new<bool>()
  jmp fill
fill:
  %c = lt.i32 %i, %n
  br %c, fill_body, sum
fill_body:
  %r = rem.i32 %i, 2
  %b = eq.i32 %r, 0
  call Vec.push<bool>(%v, %b)
  %i = add.i32 %i, 1
  jmp fill
sum:
  %i = const.i32 0
  jmp loop
loop:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %b = call Vec.get<bool>(%v, %i)
  br %b, yes, next
yes:
  %s = add.i32 %s, 1
  jmp next
next:
  %i = add.i32 %i, 1
  jmp loop
done:
  ret %s
end

; Vec<Node> and Vec<String> (ref instantiations), with garbage in between.
fun sum_nodes(%n: i32): i32
  regs %v: ref<Vec<Node>>, %w: ref<Vec<String>>, %node: ref<Node>, %i: i32, %c: bool, %s: i32, %x: i32
  regs %str: ref<String>, %junk: ref<Array<i64>>, %k: i32
entry:
  %v = call Vec.new<Node>()
  %w = call Vec.new<String>()
  %str = const.str "ab"
  jmp fill
fill:
  %c = lt.i32 %i, %n
  br %c, fill_body, sum
fill_body:
  %node = new Node
  field.store.i32 %node, Node::value, %i
  call Vec.push<Node>(%v, %node)
  call Vec.push<String>(%w, %str)
  %k = const.i32 5
  %junk = array.new.i64 %k
  %i = add.i32 %i, 1
  jmp fill
sum:
  %i = const.i32 0
  jmp loop
loop:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %node = call Vec.get<Node>(%v, %i)
  %x = field.load.i32 %node, Node::value
  %s = add.i32 %s, %x
  %str = call Vec.get<String>(%w, %i)
  %x = string.len %str
  %s = add.i32 %s, %x
  %i = add.i32 %i, 1
  jmp loop
done:
  ret %s
end

; Nested instantiations: Vec<Vec<i32>> and Box<Box<f64>>; fill<T> with T = i32.
fun nested(%n: i32): i32
  regs %outer: ref<Vec<Vec<i32>>>, %inner: ref<Vec<i32>>, %i: i32, %j: i32, %c: bool, %s: i32, %x: i32, %seven: i32
  regs %bb: ref<Box<Box<f64>>>, %b: ref<Box<f64>>, %d: f64
entry:
  %outer = call Vec.new<Vec<i32>>()
  %seven = const.i32 7
  jmp fill
fill:
  %c = lt.i32 %i, %n
  br %c, fill_body, sum
fill_body:
  %inner = call Vec.new<i32>()
  call fill<i32>(%inner, %seven, %i)
  call Vec.push<Vec<i32>>(%outer, %inner)
  %i = add.i32 %i, 1
  jmp fill
sum:
  %i = const.i32 0
  jmp loop
loop:
  %c = lt.i32 %i, %n
  br %c, body, boxes
body:
  %inner = call Vec.get<Vec<i32>>(%outer, %i)
  %x = field.load.i32 %inner, Vec<i32>::size
  %s = add.i32 %s, %x
  %i = add.i32 %i, 1
  jmp loop
boxes:
  %d = const.f64 2.5
  %b = call Box.make<f64>(%d)
  %bb = call Box.make<Box<f64>>(%b)
  %b = call Box.get<Box<f64>>(%bb)
  %d = call Box.get<f64>(%b)
  %x = f64.to.i32 %d
  %s = add.i32 %s, %x
  ret %s
end

; Interface dispatch on generic receivers, bounded calls.
fun dispatch(): i32
  regs %b: ref<Box<i32>>, %ib: ref<IntBox>, %p: ref<Pair<i32, f64>>, %gi: ref<Getter<i32>>
  regs %x: i32, %s: i32, %v: i32, %bf: ref<Box<f64>>, %d: f64, %gf: ref<Getter<f64>>
entry:
  %v = const.i32 10
  %b = call Box.make<i32>(%v)
  %ib = new IntBox
  %v = const.i32 100
  field.store.i32 %ib, IntBox::value, %v
  %v = const.i32 1000
  field.store.i32 %ib, IntBox::extra, %v
  %p = new Pair<i32, f64>
  %v = const.i32 10000
  field.store.i32 %p, Pair<i32, f64>::value, %v
  %x = call get_iface<Box<i32>>(%b)
  %s = add.i32 %s, %x
  %x = call get_iface<IntBox>(%ib)
  %s = add.i32 %s, %x
  %x = call get_iface<Pair<i32, f64>>(%p)
  %s = add.i32 %s, %x
  %gi = mov %ib
  %x = call.iface Getter<i32>::get(%gi)
  %s = add.i32 %s, %x
  %gi = mov %p
  %x = call.iface Getter<i32>::get(%gi)
  %s = add.i32 %s, %x
  %d = const.f64 0.5
  %bf = call Box.make<f64>(%d)
  %gf = mov %bf
  %d = call get_any<f64>(%gf)
  %d = mul.f64 %d, 2.0
  %x = f64.to.i32 %d
  %s = add.i32 %s, %x
  ret %s
end

; Reified is.type / cast: bit i of the result is the i-th test.
fun reified(): i32
  regs %bi: ref<Box<i32>>, %bf: ref<Box<f64>>, %bs: ref<Box<String?>>, %bbi: ref<Box<Box<i32>>>, %ib: ref<IntBox>
  regs %v: i32, %d: f64, %str: ref<String?>, %o: ref<Obj?>, %t: bool, %r: i32, %bit: i32
entry:
  %v = const.i32 3
  %bi = call Box.make<i32>(%v)
  %d = const.f64 1.0
  %bf = call Box.make<f64>(%d)
  %str = const.null
  %bs = call Box.make<String?>(%str)
  %bbi = call Box.make<Box<i32>>(%bi)
  %ib = new IntBox
  %bit = const.i32 1
  %o = mov %bi
  %t = call is_box_of<i32>(%o)
  br %t, t0, f0
t0:
  %r = or.i32 %r, 1
  jmp f0
f0:
  %t = call is_box_of<f64>(%o)
  br %t, t1, f1
t1:
  %r = or.i32 %r, 2
  jmp f1
f1:
  %o = mov %bf
  %t = call is_box_of<f64>(%o)
  br %t, t2, f2
t2:
  %r = or.i32 %r, 4
  jmp f2
f2:
  %o = mov %bbi
  %t = call is_box_of<Box<i32>>(%o)
  br %t, t3, f3
t3:
  %r = or.i32 %r, 8
  jmp f3
f3:
  %t = call is_box_of<Box<f64>>(%o)
  br %t, t4, f4
t4:
  %r = or.i32 %r, 16
  jmp f4
f4:
  %o = mov %ib
  %t = call is_box_of<i32>(%o)
  br %t, t5, f5
t5:
  %r = or.i32 %r, 32
  jmp f5
f5:
  %o = mov %bs
  %t = call is_box_of<String>(%o)
  br %t, t6, f6
t6:
  %r = or.i32 %r, 64
  jmp f6
f6:
  %t = is.type %o, ref<Box<String>>
  br %t, t7, f7
t7:
  %r = or.i32 %r, 128
  jmp f7
f7:
  %t = call is_box_of<String?>(%o)
  br %t, t8, f8
t8:
  %r = or.i32 %r, 256
  jmp f8
f8:
  %t = is.type %o, ref<Box<String?>>
  br %t, t9, f9
t9:
  %r = or.i32 %r, 512
  jmp f9
f9:
  %o = mov %bi
  %v = call unbox<i32>(%bi)
  %v = mul.i32 %v, 1000
  %r = add.i32 %r, %v
  ret %r
end

fun bad_cast(): f64
  regs %bi: ref<Box<i32>>, %v: i32, %d: f64
entry:
  %v = const.i32 3
  %bi = call Box.make<i32>(%v)
  %d = call unbox<f64>(%bi)
  ret %d
end

fun defaults(): i32
  regs %i: i32, %d: f64, %b: bool, %v: ref<Vec<String>>, %str: ref<String>, %r: i32
entry:
  %i = call zero<i32>()
  %d = call zero<f64>()
  %b = call zero<bool>()
  %v = call Vec.new<String>()
  %str = const.str "x"
  call Vec.push<String>(%v, %str)
  %i = const.i32 0
  call Vec.clear_at<String>(%v, %i)
  %r = call id<i32>(%i)
  ret %r
end

; Reading a cleared slot as a non-null String fails.
fun read_cleared(): i32
  regs %v: ref<Vec<String>>, %str: ref<String>, %i: i32
entry:
  %v = call Vec.new<String>()
  %str = const.str "x"
  call Vec.push<String>(%v, %str)
  %i = const.i32 0
  call Vec.clear_at<String>(%v, %i)
  %str = call Vec.get<String>(%v, %i)
  %i = string.len %str
  ret %i
end

fun opt_ok(): i32
  regs %o: ref<Opt<String>>, %s: ref<String?>, %t: ref<String>, %n: i32
entry:
  %t = const.str "abc"
  %o = call opt_of<String>(%t)
  %s = field.load.ref %o, Opt<String>::v
  %n = string.len %s
  ret %n
end

fun opt_prim(): i32
  regs %o: ref<Opt<i32>>, %v: i32?, %n: i32
entry:
  %n = const.i32 7
  %v = opt.lift %n
  %o = call opt_of<i32>(%v)
  %v = field.load.t %o, Opt<i32>::v
  %n = opt.unwrap %v
  ret %n
end
)";

// call.t (docs/internals/ir.md "Equality and hashing"): by value for primitive
// instantiations, the object's Any methods for references.
inline constexpr std::string_view kEqHash = R"(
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
  %c = const.i64 9
  %r = i64.to.u64 %c
  ret %r
end

class Key
  field id: i32
  iface Any
  implement Any::equals[ref<Any>] = Key.same
  implement Any::hashCode[] = Key.hash
end

class Plain
  field id: i32
  iface Any
end

; A generic class whose hashCode is itself generic code using call.t.
class Box<#T>
  field v: #T
  iface Any
  implement Any::hashCode[] = Box.h
end

; The same hash for one instantiation, with its own function.
class Sub
  field v: i32
  iface Any
  implement Any::hashCode[] = Sub.h
end

fun Key.make(%id: i32): ref<Key>
  regs %k: ref<Key>
entry:
  %k = new Key
  field.store.i32 %k, Key::id, %id
  ret %k
end

fun Key.same(%a: ref<Key>, %b: ref<Any>): bool
  regs %x: i32, %y: i32, %r: bool, %k: ref<Key>
entry:
  %k = cast %b, ref<Key>
  %x = field.load.i32 %a, Key::id
  %y = field.load.i32 %k, Key::id
  %r = eq.i32 %x, %y
  ret %r
end

fun Key.hash(%k: ref<Key>): u64
  regs %v32: u32, %u64: u64
  regs %x: i32
entry:
  %x = field.load.i32 %k, Key::id
  %x = mul.i32 %x, 31
  %v32 = i32.to.u32 %x
  %u64 = u32.to.u64 %v32
  ret %u64
end

fun Box.h<this #T>(%b: ref<Box<#T>>): u64
  regs %v32: u32
  regs %u64: u64, %s64: i64
  regs %v: #T, %h: i32
entry:
  %v = field.load.t %b, Box<#T>::v
  %u64 = call.t Any::hashCode(%v)
  %s64 = u64.to.i64 %u64
  %h = i64.to.i32 %s64
  %h = add.i32 %h, 1
  %v32 = i32.to.u32 %h
  %u64 = u32.to.u64 %v32
  ret %u64
end

fun Sub.h(%b: ref<Sub>): u64
  regs %v32: u32
  regs %u64: u64, %s64: i64
  regs %v: i32, %h: i32
entry:
  %v = field.load.i32 %b, Sub::v
  %u64 = call.t Any::hashCode(%v)
  %s64 = u64.to.i64 %u64
  %h = i64.to.i32 %s64
  %h = add.i32 %h, 1
  %v32 = i32.to.u32 %h
  %u64 = u32.to.u64 %v32
  ret %u64
end

fun eq<#T>(%a: #T, %b: #T): bool
  regs %r: bool
entry:
  %r = call.t Any::equals(%a, %b)
  ret %r
end

fun eq_null<#T>(%a: #T?, %b: #T): bool
  regs %r: bool
entry:
  %r = call.t Any::equals(%a, %b)
  ret %r
end

fun hash<#T>(%a: #T): i32
  regs %u64: u64, %s64: i64
  regs %r: i32
entry:
  %u64 = call.t Any::hashCode(%a)
  %s64 = u64.to.i64 %u64
  %r = i64.to.i32 %s64
  ret %r
end

fun hash_null<#T>(%a: #T?): i32
  regs %u64: u64, %s64: i64
  regs %r: i32
entry:
  %u64 = call.t Any::hashCode(%a)
  %s64 = u64.to.i64 %u64
  %r = i64.to.i32 %s64
  ret %r
end

fun prims(): i32
  regs %r: i32, %h: i32, %b: bool, %x: i32, %l: i64, %d: f64, %t: bool
entry:
  %x = const.i32 70000
  %h = call hash<i32>(%x)
  %r = mov %h                          ; 70000 ^ 1 = 70001
  %l = const.i64 4294967298
  %h = call hash<i64>(%l)              ; 2 ^ 1 = 3
  %h = mul.i32 %h, 100000
  %r = add.i32 %r, %h
  %d = const.f64 2.9
  %h = call hash<f64>(%d)              ; trunc: 2
  %h = mul.i32 %h, 1000000
  %r = add.i32 %r, %h
  %d = const.f64 -1.5
  %h = call hash<f64>(%d)              ; -1 folds to 0
  %r = add.i32 %r, %h
  %t = const.bool true
  %h = call hash<bool>(%t)             ; 1231
  %r = add.i32 %r, %h
  %t = const.bool false
  %h = call hash<bool>(%t)             ; 1237
  %h = sub.i32 %h, 1230
  %h = mul.i32 %h, 10000000
  %r = add.i32 %r, %h
  %b = call eq<i32>(%x, %x)
  br %b, ok1, bad
ok1:
  %d = const.f64 nan
  %b = call eq<f64>(%d, %d)            ; through call.t, nan equals nan
  br %b, ok2, bad
ok2:
  %t = const.bool false
  %b = call eq<bool>(%t, %t)
  br %b, done, bad
bad:
  %r = const.i32 -1
  ret %r
done:
  ret %r
end

fun refs(): i32
  regs %u64: u64, %s64: i64
  regs %r: i32, %h: i32, %b: bool, %k1: ref<Key>, %k2: ref<Key>, %k3: ref<Key>, %kn: ref<Key?>
  regs %p1: ref<Plain>, %p2: ref<Plain>, %bx: ref<Box<i32>>, %sub: ref<Sub>, %x: i32
entry:
  %x = const.i32 5
  %k1 = call Key.make(%x)
  %k2 = call Key.make(%x)
  %x = const.i32 6
  %k3 = call Key.make(%x)
  %b = call eq<Key>(%k1, %k2)          ; hook: equal ids
  br %b, a, bad
a:
  %b = call eq<Any>(%k1, %k2)          ; the object's equals, whatever T is
  br %b, a2, bad
a2:
  %b = call eq<Key>(%k1, %k3)
  br %b, bad, b
b:
  %kn = const.null
  %b = call eq_null<Key>(%kn, %k1)     ; null vs non-null: false without calling the hook
  br %b, bad, c
c:
  %h = call hash<Key>(%k1)             ; 155
  %r = mov %h
  %h = call hash_null<Key>(%kn)        ; 0
  %r = add.i32 %r, %h
  %p1 = new Plain
  %p2 = new Plain
  %b = call eq<Plain>(%p1, %p2)        ; identity
  br %b, bad, d
d:
  %b = call eq<Plain>(%p1, %p1)
  br %b, e, bad
e:
  %h = call hash<Plain>(%p1)           ; Any.hashCode, the trait's default
  %h = sub.i32 %h, 9
  %r = add.i32 %r, %h
  %bx = new Box<i32>
  %x = const.i32 7
  field.store.i32 %bx, Box<i32>::v, %x
  %h = call hash<Box<i32>>(%bx)        ; Box.h<i32>: hash.i32 7 + 1 = 8
  %h = mul.i32 %h, 1000
  %r = add.i32 %r, %h
  %sub = new Sub
  %h = call hash<Sub>(%sub)            ; hash of 0, plus 1
  %r = add.i32 %r, %h
  ret %r
bad:
  %r = const.i32 -1
  ret %r
end
)";

}  // namespace kit::test
