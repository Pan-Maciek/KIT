// Delegation (docs/design/traits-and-composition.md §3, stage 2B): `class C : T by field` forwards a trait to a `val`
// field of the class, and `val x by Delegate(...)` / `var x by Delegate(...)` reads and writes a delegate that is stored in
// a hidden field of the object (inline, for a `struct`).
#include "compiler/support.h"

namespace {

constexpr std::string_view kLazy = R"kit(
struct Lazy<T>(private var init: () -> T, private var value: T?, private var computed: Boolean) {
    fun getValue(): T {
        if (!computed) {
            value = init()
            computed = true
        }
        return value!!
    }
}
fun <T> lazy(init: () -> T): Lazy<T> = Lazy<T>(init, null, false)

struct Clamped(var v: Int, val lo: Int, val hi: Int) {
    fun getValue(): Int = v
    fun setValue(n: Int) {
        v = if (n < lo) lo else if (n > hi) hi else n
    }
}

class Signal<T>(var v: T) {
    fun getValue(): T = v
    fun setValue(n: T) { v = n }
}
)kit";

}  // namespace

// --- Trait delegation ---

TEST(front_delegation_ir_has_no_new_state) {
  // The wrapper stores its field and nothing of the trait's.
  Module m = compile_ok(R"kit(
    trait Closeable {
        private var closed: Boolean = false
        fun close() { closed = true }
    }
    class Impl : Closeable
    class Wrap(val inner: Closeable) : Closeable by inner
    fun main() {}
  )kit");
  const ClassInfo* w = m.find_class("Wrap");
  const ClassInfo* i = m.find_class("Impl");
  REQUIRE(w != nullptr);
  REQUIRE(i != nullptr);
  CHECK_EQ(w->fields.size(), 1u);
  CHECK_EQ(i->fields.size(), 1u);
  CHECK(w->fields[0].name == "inner");
}

TEST(front_delegation_trait_errors) {
  auto err = [](std::string_view body) { return compile_err(body); };
  constexpr std::string_view kT = "trait T { fun f(): Int }\nclass R : T { override fun f(): Int = 1 }\n";
  auto with = [&](std::string_view rest) { return std::string(kT) + std::string(rest) + "\nfun main(): Int = 0\n"; };
  CHECK(contains(err(with("class C(val a: Int) : T by nope")), "'nope' is not a property of 'C'"));
  CHECK(contains(err(with("class C(a: R) : T by a")), "'a' is not a property of 'C'"));
  CHECK(contains(err(with("class C(var inner: R) : T by inner")), "'inner' is a 'var'"));
  CHECK(contains(err(with("class O\nclass C(val inner: O) : T by inner")), "'inner' has type O, which is not a 'T'"));
  CHECK(contains(err(with("class C(val inner: R?) : T by inner")), "delegated to a non-null value"));
  CHECK(contains(err(with("class C(val x: Int) : T by x")), "'x' has type Int, which is not a 'T'"));
  CHECK(contains(err(with("class C : T by inner { val inner = R() }")), "'inner' needs a declared type"));
  CHECK(contains(err(with("class C : T by inner { val inner: R get() = R() }")), "'inner' is not a stored property"));
  CHECK(contains(err(with("class B\nclass C(val b: B) : B by b")), "cannot inherit from class 'B'; classes are final, use a 'trait'"));
  CHECK(contains(err(with("class C(val inner: R) : T(1) by inner")), "cannot both take arguments and be delegated"));
  CHECK(contains(err(with("trait U : T by x")), "trait 'U' cannot delegate 'T'"));
  CHECK(contains(err(with("struct S(val inner: R) : T by inner")), "a struct cannot implement a trait"));
  // Without a delegate for `f`, an unrelated trait with the same member needs an override.
  CHECK(contains(err("trait A { fun f(): Int }\ntrait B { fun f(): Int }\n"
                     "class RA : A { override fun f(): Int = 1 }\nclass RB : B { override fun f(): Int = 2 }\n"
                     "class C(val a: A, val b: B) : A by a, B by b\nfun main(): Int = 0\n"),
                 "inherits 'f' from more than one delegated trait ('A' and 'B'); override it"));
  CHECK(contains(err("trait A { fun f(): Int }\ntrait B { fun f(): Int = 2 }\n"
                     "class RA : A { override fun f(): Int = 1 }\n"
                     "class C(val a: A) : A by a, B\nfun main(): Int = 0\n"),
                 "inherits 'f' from delegated trait 'A' and from trait 'B'; override it"));
  // The same `Closeable.close` reached through two delegates.
  CHECK(contains(err("trait Cl { fun close() }\ntrait Rd : Cl\ntrait Wr : Cl\n"
                     "class S : Rd, Wr { override fun close() {} }\n"
                     "class C(val r: Rd, val w: Wr) : Rd by r, Wr by w\nfun main(): Int = 0\n"),
                 "inherits 'close' of trait 'Cl' from more than one delegate ('r', 'w'); override it"));
  CHECK(contains(err(with("class Z\nclass C(val inner: R) : T by inner, Z by inner")),
                 "cannot inherit from class 'Z'; classes are final, use a 'trait'"));
  CHECK(contains(err("trait G { fun <U> map(u: U): U }\nclass R : G { override fun <U> map(u: U): U = u }\n"
                     "class C(val inner: R) : G by inner\nfun main(): Int = 0\n"),
                 "cannot delegate 'map' of 'G' yet (it is generic)"));
}

// --- Property delegation ---

TEST(front_delegation_property_struct_delegate_is_stored_inline_and_mutated_in_place) {
  std::string src = std::string(kLazy) + R"kit(
    struct Ticker(var n: Int) {
        fun getValue(): Int {
            n = n + 1
            return n
        }
    }
    class Clock {
        val a by Ticker(0)
        val b by Ticker(100)
    }
    fun main(): Int {
        val c = Clock()
        var sum = 0
        sum += c.a   // 1
        sum += c.a   // 2
        sum += c.b   // 101
        sum += c.a   // 3
        return sum
    }
  )kit";
  CHECK_EQ(run_int(src), 107);
  Module m = compile_ok(src);
  const ClassInfo* clock = m.find_class("Clock");
  REQUIRE(clock != nullptr);
  CHECK_EQ(clock->fields.size(), 2u);
  for (const FieldInfo& f : clock->fields) CHECK(f.type.is_struct());
}

TEST(front_delegation_property_errors) {
  auto err = [](std::string_view body) { return compile_err(body); };
  std::string lib = std::string(kLazy);
  auto with = [&](std::string_view body) { return lib + std::string(body) + "\nfun main(): Int = 0\n"; };
  CHECK(contains(err(with("class C { val a: String by Clamped(1, 0, 2) }")), "type mismatch: expected String, found Int"));
  CHECK(contains(err(with("class C { val a by Ticker(1) }\nstruct Ticker(val n: Int)")), "unresolved reference 'getValue'"));
  CHECK(contains(err(with("class C { var a: Int by lazy { 1 } }")), "unresolved reference 'setValue'"));
  CHECK(contains(err(with("class C { val a: Int = 1 by lazy { 1 } }")), "'by' follows a property's name and type"));
  CHECK(contains(err(with("class C { lateinit var a: String by lazy { \"\" } }")), "a 'lateinit' property cannot be delegated"));
  CHECK(contains(err(with("class C { val a: Int by lazy { 1 }\n get() = 2 }")), "cannot have 'get()' or 'set(...)'"));
  CHECK(contains(err(with("trait T { val a: Int by lazy { 1 } }")), "a trait property cannot be delegated"));
  CHECK(contains(err(with("struct S(val q: Int) { val a: Int by lazy { 1 } }")), "a struct cannot have a delegated property"));
  CHECK(contains(err(with("class C { val a: Int by lazy { 1 } }\nfun f(c: C) { c.a = 3 }")), "'a' is a val and cannot be reassigned"));
}
