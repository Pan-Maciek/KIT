// Regressions for JIT analyses, tiering and view mappings.

#include "jit/support.h"
#include "ir/successors.h"
#include "jit/share/analysis.h"

// A branch bet whose cold edge enters a block with SSA phis deoptimizes into
// the edge-copy block SSA inserted, not directly into the phi block.
TEST(jit_deopt_branch_cold_edge_phis) {
  Module m = fixture([](Module& m) {
    auto& id = m.functions.emplace_back();
    id.name = "id";
    id.ret = Type::i32();
    id.num_params = 1;
    id.regs = {{"v", Type::i32()}};
    id.blocks = {{"entry", {{.op = Op::Ret, .a = 0}}}};
    auto& fn = m.functions.emplace_back();
    fn.name = "choose";
    fn.ret = Type::i32();
    fn.num_params = 2;
    fn.regs = {{"take", Type::bool_()}, {"x", Type::i32()}, {"r", Type::i32()}, {"out", Type::i32()},
               {"res", Type::i32()}};
    fn.calls = {{.callee = "id", .args = {3}}};
    fn.blocks = {
        {"entry",
         {{.op = Op::Mov, .dst = 2, .a = 1}, {.op = Op::Br, .a = 0, .b = 1, .c = 2}}},
        {"hot",
         {{.op = Op::Add, .mod = test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 1, .imm = 1},
          {.op = Op::Jmp, .b = 2}}},
        {"join",
         {{.op = Op::Add, .mod = test::mod(TypeKind::I32), .dst = 3, .a = 2, .b = 1},
          {.op = Op::Call, .dst = 4},
          {.op = Op::Ret, .a = 4}}}};
  });
  JitOptions o;
  o.tier_calls = 0;
  o.t1_calls = 3;
  o.t1_loops = 1;
  o.bet_samples = 2;
  o.inlining = false;
  o.sharing = false;
  Vm vm(m, {}, o);
  auto choose = [&](bool take, int x) {
    auto r = vm.call("choose", std::vector{Value::of_bool(take), Value::of_i32(x)});
    REQUIRE(r.has_value());
    return r->as_i32();
  };
  for (int i = 0; i < 20; ++i) CHECK_EQ(choose(true, 7), 15);
  CHECK_EQ(vm.jit().stats().t2_compiled, 1u);
  CHECK_EQ(vm.jit().stats().deopts, 0u);
  // The failed branch bet resumes on the cold edge: r must be x (7), not a
  // stale value from the hot path, so r + x is 14.
  CHECK_EQ(choose(false, 7), 14);
  CHECK_EQ(vm.jit().stats().deopts, 1u);
  CHECK_EQ(choose(true, 7), 15);
}

// Backward jumps created by inlining/SSA edge blocks are not loops unless the
// target can reach its source.
TEST(jit_loop_headers_real_graph) {
  Module m = fixture([](Module& m) {
    auto& fn = m.functions.emplace_back();
    fn.name = "acyclic";
    fn.ret = Type::i32();
    fn.num_params = 1;
    fn.regs = {{"x", Type::i32()}, {"y", Type::i32()}};
    fn.blocks = {
        {"entry", {{.op = Op::Br, .a = 0, .b = 1, .c = 2}}},
        {"side", {{.op = Op::ConstI32, .dst = 1, .imm = 1}, {.op = Op::Ret, .a = 1}}},
        {"tail", {{.op = Op::Jmp, .b = 1}}}};
  });
  const Function& acyclic = *m.find("acyclic");
  CHECK(!has_cycle(acyclic));
  CHECK(!has_back_edge(acyclic));
  const auto headers = loop_headers(acyclic);
  for (uint8_t h : headers) CHECK_EQ(h, 0u);

  Module l = fixture([](Module& m) {
    auto& fn = m.functions.emplace_back();
    fn.name = "loop";
    fn.ret = Type::i32();
    fn.num_params = 1;
    fn.regs = {{"n", Type::i32()}, {"i", Type::i32()}, {"c", Type::bool_()}};
    fn.blocks = {
        {"entry", {{.op = Op::ConstI32, .dst = 1}, {.op = Op::Jmp, .b = 1}}},
        {"head",
         {{.op = Op::Lt, .mod = test::mod(TypeKind::I32), .dst = 2, .a = 1, .b = 0},
          {.op = Op::Br, .a = 2, .b = 2, .c = 3}}},
        {"body",
         {{.op = Op::Add, .mod = test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 1},
          {.op = Op::Jmp, .b = 1}}},
        {"done", {{.op = Op::Ret, .a = 1}}}};
  });
  const Function& loop = *l.find("loop");
  CHECK(has_cycle(loop));
  const auto loop_h = loop_headers(loop);
  CHECK_EQ(loop_h[0], 0u);
  CHECK_EQ(loop_h[1], 1u);
  CHECK_EQ(loop_h[2], 0u);
  CHECK_EQ(loop_h[3], 0u);
}

namespace {

FnBody body_for_test(const Function& fn) {
  static const std::vector<StringObject*> no_strings;
  FnBody b;
  b.fn = &fn;
  b.fn_index = 0;
  b.id = 0;
  for (const Block& blk : fn.blocks) b.block_start.push_back(blk.instrs.data());
  b.ref_map.words.assign((fn.regs.size() + 63) / 64, 0);
  b.frame_slots = static_cast<uint32_t>(fn.regs.size());
  b.member_offset.assign(fn.members.size(), 0);
  b.member_mt.assign(fn.members.size(), nullptr);
  b.global_index.assign(fn.globals.size(), 0);
  b.call_iface_mt.assign(fn.calls.size(), nullptr);
  b.call_gvm.assign(fn.calls.size(), kNoGvm);
  b.call_target.assign(fn.calls.size(), nullptr);
  b.type_op_mt.assign(fn.type_ops.size(), nullptr);
  b.handler_mt.assign(fn.handlers.size(), nullptr);
  b.closure_sites.resize(fn.calls.size());
  b.reg_mt.assign(fn.regs.size(), nullptr);
  b.reg_types.reserve(fn.regs.size());
  for (const RegInfo& r : fn.regs) b.reg_types.push_back(r.type);
  b.strings = &no_strings;
  return b;
}

}  // namespace

// Copy propagation can make two live-in origin registers name one SSA value;
// OSR still maps that value once instead of dropping the header.
TEST(jit_ssa_osr_map_dedupes_copies) {
  Module m = fixture([](Module& m) {
    auto& fn = m.functions.emplace_back();
    fn.name = "copied_loop";
    fn.ret = Type::i32();
    fn.num_params = 2;
    fn.regs = {{"x", Type::i32()}, {"n", Type::i32()}, {"i", Type::i32()}, {"s", Type::i32()},
               {"copy", Type::i32()}, {"c", Type::bool_()}};
    fn.blocks = {
        {"entry",
         {{.op = Op::ConstI32, .dst = 2},
          {.op = Op::ConstI32, .dst = 3},
          {.op = Op::Mov, .dst = 4, .a = 0},
          {.op = Op::Jmp, .b = 1}}},
        {"head",
         {{.op = Op::Lt, .mod = test::mod(TypeKind::I32), .dst = 5, .a = 2, .b = 1},
          {.op = Op::Br, .a = 5, .b = 2, .c = 3}}},
        {"body",
         {{.op = Op::Add, .mod = test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 0},
          {.op = Op::Add, .mod = test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 4},
          {.op = Op::Add, .mod = test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
          {.op = Op::Jmp, .b = 1}}},
        {"done", {{.op = Op::Ret, .a = 3}}}};
  });
  const Function& fn = *m.find("copied_loop");
  FnBody b = body_for_test(fn);
  auto inlined = ssa_view(b);
  REQUIRE(inlined.has_value());
  const FnBody& view = *inlined->view;
  REQUIRE(view.osr_map.contains(1));
  std::vector<uint16_t> targets;
  for (auto [to, from_reg] : view.osr_map.at(1)) {
    (void)from_reg;
    targets.push_back(to);
  }
  CHECK(!targets.empty());
  std::sort(targets.begin(), targets.end());
  CHECK(std::adjacent_find(targets.begin(), targets.end()) == targets.end());
}

// Precompiled code sections reject truncated blocks and bodies disagreeing on
// the pool slots of a block they share.
TEST(jit_precompiled_validation) {
  CodeSection good;
  CodeBlock block;
  block.code.assign(8, 0x90);
  good.blocks.push_back(std::move(block));
  CompiledBody body;
  body.fn_index = 0;
  body.block = 0;
  good.bodies.push_back(std::move(body));
  const std::vector<uint8_t> bytes = write_code(good);
  auto parsed = read_code(bytes);
  REQUIRE(parsed.has_value());
  CHECK_EQ(parsed->blocks.size(), 1u);

  CodeSection short_code;
  CodeBlock tiny;
  tiny.code.assign(1, 0xCC);
  short_code.blocks.push_back(std::move(tiny));
  CompiledBody tiny_body;
  tiny_body.fn_index = 0;
  tiny_body.block = 0;
  short_code.bodies.push_back(std::move(tiny_body));
  CHECK(!read_code(write_code(short_code)).has_value());

  CodeSection disagree;
  CodeBlock shared;
  shared.code.assign(8, 0x90);
  disagree.blocks.push_back(std::move(shared));
  CompiledBody b0;
  b0.fn_index = 0;
  b0.block = 0;
  CompiledBody b1;
  b1.fn_index = 1;
  b1.block = 0;
  b1.slots.push_back({RelocKind::String, 0, 0});
  disagree.bodies.push_back(std::move(b0));
  disagree.bodies.push_back(std::move(b1));
  CHECK(!read_code(write_code(disagree)).has_value());
}


// A lazy global whose initializer fails unwinds its started flag, so a later
// access runs the initializer again instead of reporting a fake cycle.
TEST(jit_lazy_global_init_retry) {
  Module m = fixture([](Module& m) {
    m.globals.push_back({.name = "g", .type = Type::i32(), .init = "init_g"});
    m.globals.push_back({.name = "attempts", .type = Type::i32()});
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "init_g";
      fn.regs = {{"x", Type::i32()}, {"two", Type::i32()}, {"c", Type::bool_()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::GlobalLoad, .mod = test::mod(TypeKind::I32), .dst = 0},
            {.op = Op::Add, .mod = test::mod(TypeKind::I32), .flags = kImmB, .dst = 0, .a = 0, .imm = 1},
            {.op = Op::GlobalStore, .mod = test::mod(TypeKind::I32), .a = 0},
            {.op = Op::ConstI32, .dst = 1, .imm = 2},
            {.op = Op::Le, .mod = test::mod(TypeKind::I32), .dst = 2, .a = 0, .b = 1},
            {.op = Op::Br, .a = 2, .b = 1, .c = 2}}},
          {"fail", {{.op = Op::Trap}}},
          {"ok", {{.op = Op::GlobalStore, .mod = test::mod(TypeKind::I32), .a = 0, .imm = 1}, {.op = Op::Ret}}}};
      fn.globals = {{.name = "attempts"}, {.name = "g"}};
      fn.strings = {"fail"};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "read_g";
      fn.ret = Type::i32();
      fn.regs = {{"x", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::GlobalLoad, .mod = test::mod(TypeKind::I32), .dst = 0}, {.op = Op::Ret, .a = 0}}}};
      fn.globals = {{.name = "g"}};
    }
  });
  Vm vm(m);
  CHECK(!vm.call("read_g", {}).has_value());
  CHECK(!vm.call("read_g", {}).has_value());
  auto r = vm.call("read_g", {});
  REQUIRE(r.has_value());
  CHECK_EQ(r->as_i32(), 3);
}


// A fault recorded by one native must not be attached to an early validation
// error of the next native call.
TEST(jit_native_fault_not_stale) {
  Module m = fixture([](Module& m) {
    m.classes.push_back({.name = "[std]IndexOutOfBoundsException", .fields = {}});
    for (const char* name : {"native.a", "native.b"}) {
      auto& fn = m.functions.emplace_back();
      fn.name = name;
      fn.ret = Type::i32();
      fn.binding_kind = BindingKind::Native;
    }
    auto& fn = m.functions.emplace_back();
    fn.name = "try_b";
    fn.ret = Type::i32();
    fn.regs = {{"r", Type::i32()}, {"ex", Type::ref_class("[std]IndexOutOfBoundsException")}};
    fn.blocks = {
        {"entry", {{.op = Op::Jmp, .b = 1}}},
        {"try", {{.op = Op::Call, .dst = 0}, {.op = Op::Ret, .a = 0}}},
        {"handler", {{.op = Op::ConstI32, .dst = 0, .imm = 99}, {.op = Op::Ret, .a = 0}}}};
    fn.calls = {{.callee = "native.b", .args = {}}};
    fn.handlers = {{.start_block = 1,
                    .end_block = 2,
                    .catch_class = "[std]IndexOutOfBoundsException",
                    .handler_block = 2,
                    .ex_reg = 1}};
  });
  Vm vm(m);
  vm.register_native("native.a", NativeEntry{{}, Type::i32(),
                                              [](NativeContext& ctx,
                                                 std::span<const Value>) -> std::expected<Value, std::string> {
                                                ctx.fault = NativeFault::OutOfBounds;
                                                return std::unexpected(std::string("fault a"));
                                              }});
  auto first = vm.call("native.a", {});
  REQUIRE(!first.has_value());
  auto second = vm.call("try_b", {});
  CHECK(!second.has_value());  // an ordinary unresolved-native error, not a caught IndexOutOfBoundsException
}
