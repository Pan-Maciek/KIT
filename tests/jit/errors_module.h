#pragma once

#include "support/fixture.h"

inline kit::Module kErrors() {
  using namespace kit;
  return kit::test::fixture([](Module& m) {
    m.classes.push_back(
        {.name = "Node", .fields = {{"next", Type::ref_class("Node").or_null()}, {"value", Type::i32()}}});
    m.classes.push_back({.name = "Other", .fields = {}});
    m.classes.push_back({.name = "Big",
                         .fields = {{"a", Type::ref_class("Big").or_null()},
                                    {"pad1", Type::i64()},
                                    {"pad2", Type::i64()},
                                    {"pad3", Type::i64()}}});
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "exitProcess";
      fn.num_params = 1;
      fn.binding_kind = BindingKind::Intrinsic;
      fn.regs = {{"code", Type::i32()}};
      fn.binding_name = "exit";
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "level3";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"n", Type::ref_class("Node").or_null()},
                 {"k", Type::i32()},
                 {"v", Type::i32()},
                 {"c", Type::bool_()},
                 {"o", Type::ref_class("Other").or_null()},
                 {"a", Type::ref_array(Type::i32())},
                 {"x", Type::ref_class("Node").or_null()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 1},
            {.op = Op::Br, .a = 3, .b = 6, .c = 1}}},
          {"k1",
           {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 1, .imm = 1},
            {.op = Op::Br, .a = 3, .b = 7, .c = 2}}},
          {"k2",
           {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 1, .imm = 2},
            {.op = Op::Br, .a = 3, .b = 8, .c = 3}}},
          {"k3",
           {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 1, .imm = 3},
            {.op = Op::Br, .a = 3, .b = 9, .c = 4}}},
          {"k4",
           {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 1, .imm = 4},
            {.op = Op::Br, .a = 3, .b = 10, .c = 5}}},
          {"k5",
           {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 1, .imm = 5},
            {.op = Op::Br, .a = 3, .b = 11, .c = 12}}},
          {"null_field",
           {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 0}, {.op = Op::Ret, .a = 2}}},
          {"bounds",
           {{.op = Op::ConstI32, .dst = 2, .imm = 3},
            {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 2},
            {.op = Op::ConstI32, .dst = 2, .imm = -1},
            {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 5, .b = 2},
            {.op = Op::Ret, .a = 2}}},
          {"cast", {{.op = Op::New, .dst = 4, .imm = 1}, {.op = Op::Cast, .dst = 6, .a = 4}, {.op = Op::Ret, .a = 1}}},
          {"neg",
           {{.op = Op::ConstI32, .dst = 2, .imm = -5},
            {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 2},
            {.op = Op::Ret, .a = 1}}},
          {"nonnull", {{.op = Op::NonNull, .dst = 6, .a = 0}, {.op = Op::Ret, .a = 1}}},
          {"store",
           {{.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::Ref), .a = 0, .c = 0, .imm = 2},
            {.op = Op::Ret, .a = 1}}},
          {"fine", {{.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "Node", .field = "value"}, {.cls = "Other", .field = ""}, {.cls = "Node", .field = "next"}};
      fn.type_ops = {Type::ref_class("Node").or_null()};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "level2";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"k", Type::i32()}, {"n", Type::ref_class("Node").or_null()}, {"v", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::ConstNull, .dst = 1}, {.op = Op::Call, .dst = 2}, {.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "level3", .args = {1, 0}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "level1";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"k", Type::i32()}, {"v", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Call, .dst = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 1},
                     {.op = Op::Ret, .a = 1}}}};
      fn.calls = {{.callee = "level2", .args = {0}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "recurse";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()}, {"m", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 0, .imm = 1},
                     {.op = Op::Call, .dst = 1},
                     {.op = Op::Ret, .a = 1}}}};
      fn.calls = {{.callee = "recurse", .args = {1}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "hog";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()},
                 {"b", Type::ref_class("Big").or_null()},
                 {"p", Type::ref_class("Big").or_null()},
                 {"i", Type::i32()},
                 {"c", Type::bool_()}};
      fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 3}, {.op = Op::Jmp, .b = 1}}},
                   {"loop",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 3, .b = 0},
                     {.op = Op::Br, .a = 4, .b = 2, .c = 3}}},
                   {"body",
                    {{.op = Op::Mov, .dst = 2, .a = 1},
                     {.op = Op::New, .dst = 1},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::Ref), .a = 1, .c = 2, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 3, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 3}}}};
      fn.members = {{.cls = "Big", .field = ""}, {.cls = "Big", .field = "a"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "deep_exit";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()}, {"c", Type::bool_()}, {"m", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 0},
                     {.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 0},
                     {.op = Op::Br, .a = 1, .b = 1, .c = 2}}},
                   {"out",
                    {{.op = Op::ConstI32, .dst = 2, .imm = 7},
                     {.op = Op::Call},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 2},
                     {.op = Op::Ret, .a = 0}}},
                   {"down",
                    {{.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 0, .imm = 1},
                     {.op = Op::Call, .dst = 2, .imm = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 2},
                     {.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "exitProcess", .args = {2}}, {.callee = "deep_exit", .args = {2}}};
    }
  });
}
