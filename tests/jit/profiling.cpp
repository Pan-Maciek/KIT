#include "jit/support.h"
#include "inline_dispatch_module.h"

// T1 code records receivers and branches (docs/internals/jit.md, "T1: profiling").
TEST(jit_profile) {
  Module m = kInlineDispatch();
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
  Module many = kit::test::fixture([](Module& m) {
    m.classes.push_back({.name = "Fn",
                         .fields = {},
                         .is_interface = true,
                         .vdecls = {{.name = "f", .params = {}, .ret = Type::i32(), .impl = "Fn.f"}}});
    m.classes.push_back({.name = "A", .fields = {}, .iface_impls = {{.iface = "Fn"}}});
    m.classes.push_back({.name = "B", .fields = {}, .iface_impls = {{.iface = "Fn"}}});
    m.classes.push_back({.name = "C", .fields = {}, .iface_impls = {{.iface = "Fn"}}});
    m.classes.push_back({.name = "D", .fields = {}, .iface_impls = {{.iface = "Fn"}}});
    m.classes.push_back({.name = "E", .fields = {}, .iface_impls = {{.iface = "Fn"}}});
    m.classes.push_back({.name = "F", .fields = {}, .iface_impls = {{.iface = "Fn"}}});
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Fn.f";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"this", Type::ref_class("Fn")}, {"r", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 1, .imm = 1}, {.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "call_f";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"a", Type::ref_class("Fn")}, {"t", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::CallIface, .dst = 1}, {.op = Op::Ret, .a = 1}}}};
      fn.calls = {{.callee = "Fn", .args = {0}, .method = "f"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "each";
      fn.ret = Type::i32();
      fn.regs = {{"a", Type::ref_class("Fn")}, {"s", Type::i32()}, {"t", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 1},
                     {.op = Op::New, .dst = 0},
                     {.op = Op::Call, .dst = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 1, .b = 2},
                     {.op = Op::New, .dst = 0, .imm = 1},
                     {.op = Op::Call, .dst = 2, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 1, .b = 2},
                     {.op = Op::New, .dst = 0, .imm = 2},
                     {.op = Op::Call, .dst = 2, .imm = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 1, .b = 2},
                     {.op = Op::New, .dst = 0, .imm = 3},
                     {.op = Op::Call, .dst = 2, .imm = 3},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 1, .b = 2},
                     {.op = Op::New, .dst = 0, .imm = 4},
                     {.op = Op::Call, .dst = 2, .imm = 4},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 1, .b = 2},
                     {.op = Op::New, .dst = 0, .imm = 5},
                     {.op = Op::Call, .dst = 2, .imm = 5},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 1, .b = 2},
                     {.op = Op::Ret, .a = 1}}}};
      fn.calls = {{.callee = "call_f", .args = {0}}, {.callee = "call_f", .args = {0}},
                  {.callee = "call_f", .args = {0}}, {.callee = "call_f", .args = {0}},
                  {.callee = "call_f", .args = {0}}, {.callee = "call_f", .args = {0}}};
      fn.members = {{.cls = "A", .field = ""}, {.cls = "B", .field = ""}, {.cls = "C", .field = ""},
                    {.cls = "D", .field = ""}, {.cls = "E", .field = ""}, {.cls = "F", .field = ""}};
    }
  });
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
