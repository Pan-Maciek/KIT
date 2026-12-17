#pragma once

#include "support/fixture.h"

inline kit::Module kLoops() {
  using namespace kit;
  return kit::test::fixture([](Module& m) {
    m.classes.push_back(
        {.name = "Any",
         .fields = {},
         .is_interface = true,
         .vdecls = {{.name = "equals", .params = {Type::ref_class("Any")}, .ret = Type::bool_(), .impl = "Any.equals"},
                    {.name = "hashCode", .params = {}, .ret = Type::u64(), .impl = "Any.hashCode"}}});
    m.classes.push_back({.name = "Node", .fields = {{"next", Type::ref_class("Node").or_null()}, {"v", Type::i32()}}});
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Any.equals";
      fn.ret = Type::bool_();
      fn.num_params = 2;
      fn.regs = {{"a", Type::ref_class("Any")}, {"b", Type::ref_class("Any")}, {"r", Type::bool_()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::Ref), .dst = 2, .a = 0, .b = 1}, {.op = Op::Ret, .a = 2}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Any.hashCode";
      fn.ret = Type::u64();
      fn.num_params = 1;
      fn.regs = {{"a", Type::ref_class("Any")}, {"c", Type::i64()}, {"r", Type::u64()}};
      fn.blocks = {
          {"entry", {{.op = Op::ConstI64, .dst = 1}, {.op = Op::I64ToU64, .dst = 2, .a = 1}, {.op = Op::Ret, .a = 2}}}};
      fn.consts = {0};
    }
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
      fn.name = "hot_loop";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()}, {"i", Type::i32()}, {"s", Type::i32()}, {"c", Type::bool_()}};
      fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 1}, {.op = Op::ConstI32, .dst = 2}, {.op = Op::Jmp, .b = 1}}},
                   {"loop",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 1, .b = 0},
                     {.op = Op::Br, .a = 3, .b = 2, .c = 3}}},
                   {"body",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 2}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "call_hot_loop";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Call, .dst = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 7},
                     {.op = Op::Ret, .a = 1}}}};
      fn.calls = {{.callee = "hot_loop", .args = {0}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "leaf_warm";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"x", Type::i32()}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 0, .imm = 3},
                     {.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "loop_calls";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"n", Type::i32()},
                 {"mode", Type::i32()},
                 {"i", Type::i32()},
                 {"s", Type::i32()},
                 {"t", Type::i32()},
                 {"c", Type::bool_()},
                 {"z", Type::ref_class("Node").or_null()}};
      fn.blocks = {
          {"entry", {{.op = Op::ConstI32, .dst = 2}, {.op = Op::ConstI32, .dst = 3}, {.op = Op::Jmp, .b = 1}}},
          {"loop",
           {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 2, .b = 0},
            {.op = Op::Br, .a = 5, .b = 2, .c = 9}}},
          {"body",
           {{.op = Op::Call, .dst = 4},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 4},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
            {.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 2, .imm = 60},
            {.op = Op::Br, .a = 5, .b = 3, .c = 1}}},
          {"trigger",
           {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 1, .imm = 1},
            {.op = Op::Br, .a = 5, .b = 6, .c = 4}}},
          {"check2",
           {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 1, .imm = 2},
            {.op = Op::Br, .a = 5, .b = 7, .c = 5}}},
          {"check3",
           {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 1, .imm = 3},
            {.op = Op::Br, .a = 5, .b = 8, .c = 1}}},
          {"fault_self",
           {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 6}, {.op = Op::Ret, .a = 4}}},
          {"fault_div",
           {{.op = Op::Div, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 3},
            {.op = Op::Ret, .a = 4}}},
          {"do_exit", {{.op = Op::ConstI32, .dst = 4, .imm = 42}, {.op = Op::Call, .imm = 1}, {.op = Op::Ret, .a = 3}}},
          {"done", {{.op = Op::Ret, .a = 3}}}};
      fn.calls = {{.callee = "leaf_warm", .args = {2}}, {.callee = "exitProcess", .args = {4}}};
      fn.members = {{.cls = "Node", .field = "v"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "outer_loop";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"n", Type::i32()}, {"mode", Type::i32()}, {"c", Type::bool_()}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 0},
                     {.op = Op::Br, .a = 2, .b = 1, .c = 2}}},
                   {"fast", {{.op = Op::ConstI32, .dst = 3}, {.op = Op::Ret, .a = 3}}},
                   {"go",
                    {{.op = Op::Call, .dst = 3},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 3, .imm = 11},
                     {.op = Op::Ret, .a = 3}}}};
      fn.calls = {{.callee = "loop_calls", .args = {0, 1}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "alloc_loop";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()},
                 {"head", Type::ref_class("Node").or_null()},
                 {"cur", Type::ref_class("Node")},
                 {"i", Type::i32()},
                 {"s", Type::i32()},
                 {"v", Type::i32()},
                 {"c", Type::bool_()},
                 {"z", Type::ref_class("Node").or_null()}};
      fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 3}, {.op = Op::Jmp, .b = 1}}},
                   {"build",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 3, .b = 0},
                     {.op = Op::Br, .a = 6, .b = 2, .c = 3}}},
                   {"build_body",
                    {{.op = Op::New, .dst = 2},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 2, .c = 3, .imm = 1},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::Ref), .a = 2, .c = 1, .imm = 2},
                     {.op = Op::Mov, .dst = 1, .a = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 3, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"sum_init", {{.op = Op::ConstI32, .dst = 4}, {.op = Op::Jmp, .b = 4}}},
                   {"sum_loop",
                    {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::Ref), .dst = 6, .a = 1, .b = 7},
                     {.op = Op::Br, .a = 6, .b = 6, .c = 5}}},
                   {"sum_body",
                    {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 1, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 4, .b = 5},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::Ref), .dst = 1, .a = 1, .imm = 2},
                     {.op = Op::Jmp, .b = 4}}},
                   {"done", {{.op = Op::Ret, .a = 4}}}};
      fn.members = {{.cls = "Node", .field = ""}, {.cls = "Node", .field = "v"}, {.cls = "Node", .field = "next"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "gen_loop";
      fn.ret = Type::i32();
      fn.num_params = 3;
      fn.type_params = {{.name = "T", .bound = Type::void_()}};
      fn.regs = {{"n", Type::i32()},   {"a", Type::param("T", 0)}, {"b", Type::param("T", 0)}, {"i", Type::i32()},
                 {"acc", Type::i32()}, {"c", Type::bool_()},       {"eq", Type::bool_()}};
      fn.blocks = {
          {"entry", {{.op = Op::ConstI32, .dst = 3}, {.op = Op::ConstI32, .dst = 4}, {.op = Op::Jmp, .b = 1}}},
          {"loop",
           {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 3, .b = 0},
            {.op = Op::Br, .a = 5, .b = 2, .c = 5}}},
          {"body", {{.op = Op::CallT, .dst = 6}, {.op = Op::Br, .a = 6, .b = 3, .c = 4}}},
          {"hit",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 4, .b = 3}, {.op = Op::Jmp, .b = 4}}},
          {"next",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 3, .imm = 1},
            {.op = Op::Jmp, .b = 1}}},
          {"done", {{.op = Op::Ret, .a = 4}}}};
      fn.calls = {{.callee = "Any", .args = {1, 2}, .method = "equals"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "call_gen_loop";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()}, {"x", Type::i32()}, {"y", Type::i32()}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 1, .imm = 5},
                     {.op = Op::ConstI32, .dst = 2, .imm = 5},
                     {.op = Op::Call, .dst = 3},
                     {.op = Op::Ret, .a = 3}}}};
      fn.calls = {{.callee = "gen_loop", .args = {0, 1, 2}, .type_args = {Type::i32()}}};
    }
  });
}
