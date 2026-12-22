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
        var closed: Boolean
        fun close() { closed = true }
    }
    class Impl : Closeable { var closed: Boolean = false }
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
