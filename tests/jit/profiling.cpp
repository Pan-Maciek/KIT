#include "jit/support.h"
#include "inline_dispatch_module.h"

// T1 code records receivers and branches (docs/internals/jit.md, "T1: profiling").
TEST(jit_profile) {
  Module m = load(kInlineDispatch);
  JitOptions o;
  o.tier_calls = 0;  // tier 1 from the second call on
  Vm vm(m, {}, o);
  CHECK(vm.profile_of("poly_virt") == nullptr);
  for (int i = 0; i < 3; ++i) CHECK_EQ(vm.call("poly_virt", {})->as_i32(), 1 + 10 + 100 + 1000);
  const Profile* p = vm.profile_of("poly_virt");
  REQUIRE(p != nullptr);
  // The array holds one object of each of four classes; two calls ran tier 1.
  const Function& fn = *vm.module().find("poly_virt");
  std::size_t site = fn.calls.size();
  for (std::size_t i = 0; i < fn.calls.size(); ++i)
    if (p->receivers[i].total() != 0) site = i;
  REQUIRE(site < fn.calls.size());
  const ReceiverProfile& r = p->receivers[site];
  CHECK_EQ(r.other, 0u);
  std::vector<std::string> classes;
  for (const auto& e : r.entries) {
    CHECK_EQ(e.count, 2u);
    classes.emplace_back(e.mt ? e.mt->name_view(vm.types().mt_base()) : "?");
  }
  std::sort(classes.begin(), classes.end());
  CHECK(classes == (std::vector<std::string>{"Base", "Sub1", "Sub2", "Sub3"}));
  // The loop's branch: taken for every element, not taken at the end.
  std::size_t loop = fn.blocks.size();
  for (std::size_t i = 0; i < fn.blocks.size(); ++i)
    if (fn.blocks[i].label == "loop") loop = i;
  REQUIRE(loop < fn.blocks.size());
  CHECK_EQ(p->branches[loop].total, 10u);
  CHECK_EQ(p->branches[loop].taken, 8u);

  // More classes than a site has entries: the rest is counted as `other`.
  Module many = load(R"(
interface Fn
  virtual f(): i32 = Fn.f
end
class A
  iface Fn
end
class B
  iface Fn
end
class C
  iface Fn
end
class D
  iface Fn
end
class E
  iface Fn
end
class F
  iface Fn
end

fun Fn.f(%this: ref<Fn>): i32
  regs %r: i32
entry:
  %r = const.i32 1
  ret %r
end

fun call_f(%a: ref<Fn>): i32
  regs %t: i32
entry:
  %t = call.iface Fn::f(%a)
  ret %t
end

fun each(): i32
  regs %a: ref<Fn>, %s: i32, %t: i32
entry:
  %s = const.i32 0
  %a = new A
  %t = call call_f(%a)
  %s = add.i32 %s, %t
  %a = new B
  %t = call call_f(%a)
  %s = add.i32 %s, %t
  %a = new C
  %t = call call_f(%a)
  %s = add.i32 %s, %t
  %a = new D
  %t = call call_f(%a)
  %s = add.i32 %s, %t
  %a = new E
  %t = call call_f(%a)
  %s = add.i32 %s, %t
  %a = new F
  %t = call call_f(%a)
  %s = add.i32 %s, %t
  ret %s
end
)");
  Vm vm2(many, {}, o);
  CHECK_EQ(vm2.call("each", {})->as_i32(), 6);
  const Profile* q = vm2.profile_of("call_f");
  REQUIRE(q != nullptr);
  // One site, six classes: the first call ran tier 0, then B..F; four fit.
  uint64_t total = 0, other = 0;
  for (const ReceiverProfile& rp : q->receivers) {
    total += rp.total();
    other += rp.other;
  }
  CHECK_EQ(total, 5u);
  CHECK_EQ(other, 1u);
}
