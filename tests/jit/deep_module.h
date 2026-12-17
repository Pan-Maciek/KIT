#pragma once

#include "support/fixture.h"

inline kit::Module kDeep() {
  using namespace kit;
  return kit::test::fixture([](Module& m) {
    m.classes.push_back(
        {.name = "Node", .fields = {{"next", Type::ref_class("Node").or_null()}, {"value", Type::i32()}}});
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "build";
      fn.ret = Type::ref_class("Node").or_null();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()},
                 {"keep", Type::ref_class("Node")},
                 {"rest", Type::ref_class("Node").or_null()},
                 {"node", Type::ref_class("Node")},
                 {"c", Type::bool_()},
                 {"m", Type::i32()},
                 {"v", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 0},
                     {.op = Op::Br, .a = 4, .b = 1, .c = 2}}},
                   {"empty", {{.op = Op::ConstNull, .dst = 2}, {.op = Op::Ret, .a = 2}}},
                   {"more",
                    {{.op = Op::New, .dst = 1},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 1, .c = 0, .imm = 1},
                     {.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 0, .imm = 1},
                     {.op = Op::Call, .dst = 2},
                     {.op = Op::New, .dst = 3},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 1, .imm = 1},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 3, .c = 6, .imm = 1},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::Ref), .a = 3, .c = 2, .imm = 2},
                     {.op = Op::Ret, .a = 3}}}};
      fn.calls = {{.callee = "build", .args = {5}}};
      fn.members = {{.cls = "Node", .field = ""}, {.cls = "Node", .field = "value"}, {.cls = "Node", .field = "next"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "sum";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()},   {"l", Type::ref_class("Node").or_null()}, {"s", Type::i32()}, {"v", Type::i32()},
                 {"c", Type::bool_()}, {"z", Type::ref_class("Node").or_null()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstNull, .dst = 5},
                     {.op = Op::Call, .dst = 1},
                     {.op = Op::ConstI32, .dst = 2},
                     {.op = Op::Jmp, .b = 1}}},
                   {"loop",
                    {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::Ref), .dst = 4, .a = 1, .b = 5},
                     {.op = Op::Br, .a = 4, .b = 3, .c = 2}}},
                   {"body",
                    {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 3},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::Ref), .dst = 1, .a = 1, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "build", .args = {0}}};
      fn.members = {{.cls = "Node", .field = "value"}, {.cls = "Node", .field = "next"}};
    }
  });
}
