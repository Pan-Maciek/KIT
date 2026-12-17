#pragma once

#include "support/fixture.h"

inline kit::Module kLazyInit() {
  using namespace kit;
  return kit::test::fixture([](Module& m) {
    m.classes.push_back({.name = "Box", .fields = {{"v", Type::i32()}}});
    m.globals.push_back({.name = "value", .type = Type::i32(), .init = "init_value"});
    m.globals.push_back({.name = "unused", .type = Type::i32(), .init = "init_unused"});
    m.globals.push_back({.name = "early", .type = Type::i32(), .init = "init_cycle"});
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "init_value";
      fn.regs = {{"b", Type::ref_class("Box")}, {"i", Type::i32()}, {"c", Type::bool_()}, {"x", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 1}, {.op = Op::Jmp, .b = 1}}},
                   {"loop",
                    {{.op = Op::New, .dst = 0},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 1},
                     {.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 1, .imm = 200},
                     {.op = Op::Br, .a = 2, .b = 1, .c = 2}}},
                   {"done",
                    {{.op = Op::ConstI32, .dst = 3, .imm = 5},
                     {.op = Op::GlobalStore, .mod = kit::test::mod(TypeKind::I32), .a = 3},
                     {.op = Op::Ret}}}};
      fn.members = {{.cls = "Box", .field = ""}};
      fn.globals = {{.name = "value"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "init_unused";
      fn.regs = {{"x", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 0, .imm = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 0},
                     {.op = Op::GlobalStore, .mod = kit::test::mod(TypeKind::I32), .a = 0},
                     {.op = Op::Ret}}}};
      fn.globals = {{.name = "unused"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "init_cycle";
      fn.regs = {{"x", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::GlobalLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 0},
                     {.op = Op::GlobalStore, .mod = kit::test::mod(TypeKind::I32), .a = 0},
                     {.op = Op::Ret}}}};
      fn.globals = {{.name = "early"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "live_across";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()},
                 {"b", Type::ref_class("Box")},
                 {"k", Type::i32()},
                 {"v", Type::i32()},
                 {"r", Type::i32()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::New, .dst = 1},
            {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 1, .c = 0, .imm = 1},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 0, .imm = 100},
            {.op = Op::GlobalLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 3},
            {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 1, .imm = 1},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 4, .b = 2},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 4, .b = 3},
            {.op = Op::Ret, .a = 4}}}};
      fn.members = {{.cls = "Box", .field = ""}, {.cls = "Box", .field = "v"}};
      fn.globals = {{.name = "value"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "unused_load";
      fn.ret = Type::i32();
      fn.regs = {{"x", Type::i32()}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::GlobalLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 0},
                     {.op = Op::ConstI32, .dst = 1, .imm = 2},
                     {.op = Op::Ret, .a = 1}}}};
      fn.globals = {{.name = "unused"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "cycle";
      fn.ret = Type::i32();
      fn.regs = {{"x", Type::i32()}};
      fn.blocks = {
          {"entry", {{.op = Op::GlobalLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 0}, {.op = Op::Ret, .a = 0}}}};
      fn.globals = {{.name = "early"}};
    }
  });
}
