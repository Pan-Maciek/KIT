#pragma once

#include "support/fixture.h"

inline kit::Module kInline() {
  using namespace kit;
  return kit::test::fixture([](Module& m) {
    m.classes.push_back({.name = "Node", .fields = {{"v", Type::i32()}}});
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "inc";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"x", Type::i32()}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 0, .imm = 1},
                     {.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "pick";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"a", Type::i32()}, {"b", Type::i32()}, {"c", Type::bool_()}, {"r", Type::i32()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 0, .b = 1},
            {.op = Op::Br, .a = 2, .b = 1, .c = 2}}},
          {"lo",
           {{.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 0, .imm = 2},
            {.op = Op::Ret, .a = 3}}},
          {"hi",
           {{.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 0, .b = 1}, {.op = Op::Ret, .a = 3}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "box";
      fn.ret = Type::ref_class("Node");
      fn.num_params = 1;
      fn.regs = {{"v", Type::i32()}, {"n", Type::ref_class("Node")}};
      fn.blocks = {{"entry",
                    {{.op = Op::New, .dst = 1},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 1, .c = 0, .imm = 1},
                     {.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "Node", .field = ""}, {.cls = "Node", .field = "v"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "bump";
      fn.num_params = 1;
      fn.regs = {{"n", Type::ref_class("Node")}, {"t", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 0},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 3},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 0, .c = 1},
                     {.op = Op::Ret}}}};
      fn.members = {{.cls = "Node", .field = "v"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "div_by";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"a", Type::i32()}, {"d", Type::i32()}, {"r", Type::i32()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::Div, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 0, .b = 1}, {.op = Op::Ret, .a = 2}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "fresh";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"x", Type::i32()}, {"acc", Type::i32()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 1, .b = 0}, {.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "work";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"n", Type::i32()},
                 {"k", Type::i32()},
                 {"i", Type::i32()},
                 {"s", Type::i32()},
                 {"t", Type::i32()},
                 {"c", Type::bool_()},
                 {"b", Type::ref_class("Node")},
                 {"d", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 2}, {.op = Op::ConstI32, .dst = 3}, {.op = Op::Jmp, .b = 1}}},
                   {"loop",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 2, .b = 0},
                     {.op = Op::Br, .a = 5, .b = 2, .c = 3}}},
                   {"body",
                    {{.op = Op::Call, .dst = 4},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 4},
                     {.op = Op::Call, .dst = 4, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 4},
                     {.op = Op::Call, .dst = 4, .imm = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 4},
                     {.op = Op::Call, .dst = 6, .imm = 3},
                     {.op = Op::Call, .imm = 4},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 6},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 4},
                     {.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 1, .b = 2},
                     {.op = Op::Call, .dst = 4, .imm = 5},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 4},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 3}}}};
      fn.calls = {{.callee = "inc", .args = {2}},     {.callee = "fresh", .args = {2}},
                  {.callee = "pick", .args = {2, 1}}, {.callee = "box", .args = {3}},
                  {.callee = "bump", .args = {6}},    {.callee = "div_by", .args = {3, 7}}};
      fn.members = {{.cls = "Node", .field = "v"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "twice";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"n", Type::i32()}, {"k", Type::i32()}, {"a", Type::i32()}, {"b", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Call, .dst = 2},
                     {.op = Op::Call, .dst = 3, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 3},
                     {.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "work", .args = {0, 1}}, {.callee = "work", .args = {0, 1}}};
    }
  });
}
