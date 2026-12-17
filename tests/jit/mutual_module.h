#pragma once

#include "support/fixture.h"

inline kit::Module kMutual() {
  using namespace kit;
  return kit::test::fixture([](Module& m) {
    m.classes.push_back({.name = "Node", .fields = {{"value", Type::i32()}}});
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "a";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"n", Type::i32()},
                 {"fail", Type::bool_()},
                 {"c", Type::bool_()},
                 {"m", Type::i32()},
                 {"x", Type::ref_class("Node").or_null()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 0},
                     {.op = Op::Br, .a = 2, .b = 1, .c = 4}}},
                   {"bottom", {{.op = Op::Br, .a = 1, .b = 2, .c = 3}}},
                   {"crash",
                    {{.op = Op::ConstNull, .dst = 4},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 4},
                     {.op = Op::Ret, .a = 3}}},
                   {"zero", {{.op = Op::ConstI32, .dst = 3}, {.op = Op::Ret, .a = 3}}},
                   {"down",
                    {{.op = Op::Call, .dst = 3},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 0},
                     {.op = Op::Ret, .a = 3}}}};
      fn.calls = {{.callee = "b", .args = {0, 1}}};
      fn.members = {{.cls = "Node", .field = "value"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "b";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"n", Type::i32()}, {"fail", Type::bool_()}, {"m", Type::i32()}, {"keep", Type::ref_class("Node")}};
      fn.blocks = {{"entry",
                    {{.op = Op::New, .dst = 3},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 3, .c = 0, .imm = 1},
                     {.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 0, .imm = 1},
                     {.op = Op::Call, .dst = 2},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 0, .a = 3, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 0},
                     {.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "a", .args = {2, 1}}};
      fn.members = {{.cls = "Node", .field = ""}, {.cls = "Node", .field = "value"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "crash_b";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()}, {"m", Type::i32()}, {"t", Type::bool_()}};
      fn.blocks = {
          {"entry", {{.op = Op::ConstBool, .dst = 2, .imm = 1}, {.op = Op::Call, .dst = 1}, {.op = Op::Ret, .a = 1}}}};
      fn.calls = {{.callee = "b", .args = {0, 2}}};
    }
  });
}
