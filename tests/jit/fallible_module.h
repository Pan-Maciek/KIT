#pragma once

#include "support/fixture.h"

// Error values (docs/internals/ir.md, "Error values"): every way of calling a fallible target, and
// what each kind of result leaves behind on the error edge. The entry points are not fallible.
inline kit::Module kFallible() {
  using namespace kit;
  return kit::test::fixture([](Module& m) {
    m.structs.push_back({.name = "Pair",
                         .size = 24,
                         .align = 8,
                         .fields = {{"a", Type::i64()},
                                    {.name = "b", .type = Type::i64(), .offset = 8},
                                    {.name = "c", .type = Type::i64(), .offset = 16}},
                         .equals_fn = {}, .hash_fn = {}});
    m.classes.push_back({.name = "Err", .fields = {{"code", Type::i32()}}});
    m.classes.push_back({.name = "Node", .fields = {{"v", Type::i32()}}});
    m.classes.push_back(
        {.name = "Operator",
         .fields = {},
         .is_interface = true,
         .vdecls = {{.name = "op", .params = {Type::i32()}, .ret = Type::i32(), .impl = "", .fallible = true}}});
    m.classes.push_back(
        {.name = "Base",
         .fields = {},
         .iface_impls = {{.iface = "Operator", .entries = {{.name = "op", .sig = "[i32]", .impl = "Base.op"}}}}});
    m.classes.push_back(
        {.name = "Neg",
         .fields = {},
         .iface_impls = {{.iface = "Operator", .entries = {{.name = "op", .sig = "[i32]", .impl = "Neg.op"}}}}});
    m.classes.push_back(
        {.name = "Step",
         .fields = {},
         .is_interface = true,
         .vdecls = {{.name = "step", .params = {Type::i32()}, .ret = Type::i32(), .impl = "", .fallible = true}}});
    m.classes.push_back(
        {.name = "Inc",
         .fields = {},
         .iface_impls = {{.iface = "Step", .entries = {{.name = "step", .sig = "[i32]", .impl = "Inc.step"}}}}});
    m.classes.push_back(
        {.name = "Dec",
         .fields = {},
         .iface_impls = {{.iface = "Step", .entries = {{.name = "step", .sig = "[i32]", .impl = "Dec.step"}}}}});
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "error";
      fn.ret = Type::ref_class("Err");
      fn.num_params = 1;
      fn.regs = {{"code", Type::i32()}, {"e", Type::ref_class("Err")}};
      fn.blocks = {{"entry",
                    {{.op = Op::New, .dst = 1},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 1, .c = 0, .imm = 1},
                     {.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "Err", .field = ""}, {.cls = "Err", .field = "code"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "code_of";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"e", Type::ref()}, {"x", Type::ref_class("Err")}, {"c", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Cast, .dst = 1, .a = 0},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 1},
                     {.op = Op::Ret, .a = 2}}}};
      fn.members = {{.cls = "Err", .field = "code"}};
      fn.type_ops = {Type::ref_class("Err")};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "div";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.fallible = true;
      fn.regs = {{"a", Type::i32()}, {"b", Type::i32()}, {"z", Type::bool_()},
                 {"q", Type::i32()}, {"c", Type::i32()}, {"e", Type::ref_class("Err")}};
      fn.blocks = {
          {"entry",
           {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 1},
            {.op = Op::Br, .a = 2, .b = 2, .c = 1}}},
          {"good",
           {{.op = Op::Div, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 0, .b = 1}, {.op = Op::Ret, .a = 3}}},
          {"bad", {{.op = Op::ConstI32, .dst = 4, .imm = 1}, {.op = Op::Call, .dst = 5}, {.op = Op::RetErr, .a = 5}}}};
      fn.calls = {{.callee = "error", .args = {4}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "mid";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.fallible = true;
      fn.regs = {{"a", Type::i32()},
                 {"b", Type::i32()},
                 {"q", Type::i32()},
                 {"e", Type::ref()},
                 {"junk", Type::ref_class("Err")}};
      fn.blocks = {{"entry", {{.op = Op::CallTry, .dst = 2}}},
                   {"ok",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::Ret, .a = 2}}},
                   {"bad", {{.op = Op::New, .dst = 4}, {.op = Op::RetErr, .a = 3}}}};
      fn.calls = {{.callee = "div", .args = {0, 1}, .err_reg = 3, .ok_block = 1, .err_block = 2}};
      fn.members = {{.cls = "Err", .field = ""}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "scalar";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"a", Type::i32()}, {"b", Type::i32()}, {"r", Type::i32()}, {"c", Type::i32()}, {"e", Type::ref()}};
      fn.blocks = {
          {"entry", {{.op = Op::ConstI32, .dst = 2, .imm = 7}, {.op = Op::CallTry, .dst = 2}}},
          {"ok", {{.op = Op::Ret, .a = 2}}},
          {"bad",
           {{.op = Op::Call, .dst = 3, .imm = 1},
            {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 3, .imm = 100},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 3},
            {.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "mid", .args = {0, 1}, .err_reg = 4, .ok_block = 1, .err_block = 2},
                  {.callee = "code_of", .args = {4}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "loop";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()},     {"i", Type::i32()},   {"s", Type::i32()},      {"one", Type::i32()},
                 {"three", Type::i32()}, {"ten", Type::i32()}, {"m", Type::i32()},      {"a", Type::i32()},
                 {"q", Type::i32()},     {"c", Type::i32()},   {"more", Type::bool_()}, {"e", Type::ref()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::ConstI32, .dst = 1},
            {.op = Op::ConstI32, .dst = 2},
            {.op = Op::ConstI32, .dst = 3, .imm = 1},
            {.op = Op::ConstI32, .dst = 4, .imm = 3},
            {.op = Op::ConstI32, .dst = 5, .imm = 10},
            {.op = Op::Jmp, .b = 1}}},
          {"head",
           {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 10, .a = 1, .b = 0},
            {.op = Op::Br, .a = 10, .b = 2, .c = 6}}},
          {"body",
           {{.op = Op::Rem, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 1, .b = 4},
            {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 1, .b = 5},
            {.op = Op::CallTry, .dst = 8}}},
          {"ok",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 8}, {.op = Op::Jmp, .b = 5}}},
          {"bad",
           {{.op = Op::Call, .dst = 9, .imm = 1},
            {.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 9},
            {.op = Op::Jmp, .b = 5}}},
          {"next",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 1, .b = 3}, {.op = Op::Jmp, .b = 1}}},
          {"done", {{.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "mid", .args = {7, 6}, .err_reg = 11, .ok_block = 3, .err_block = 4},
                  {.callee = "code_of", .args = {11}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "find";
      fn.ret = Type::ref_class("Node");
      fn.num_params = 1;
      fn.fallible = true;
      fn.regs = {{"i", Type::i32()},           {"four", Type::i32()}, {"m", Type::i32()},
                 {"three", Type::i32()},       {"z", Type::bool_()},  {"n", Type::ref_class("Node")},
                 {"e", Type::ref_class("Err")}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 1, .imm = 4},
                     {.op = Op::Rem, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 0, .b = 1},
                     {.op = Op::ConstI32, .dst = 3, .imm = 3},
                     {.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 2, .b = 3},
                     {.op = Op::Br, .a = 4, .b = 2, .c = 1}}},
                   {"found",
                    {{.op = Op::New, .dst = 5},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 5, .c = 0, .imm = 1},
                     {.op = Op::Ret, .a = 5}}},
                   {"missing", {{.op = Op::Call, .dst = 6}, {.op = Op::RetErr, .a = 6}}}};
      fn.calls = {{.callee = "error", .args = {0}}};
      fn.members = {{.cls = "Node", .field = ""}, {.cls = "Node", .field = "v"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "refs";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()},
                 {"i", Type::i32()},
                 {"s", Type::i32()},
                 {"v", Type::i32()},
                 {"c", Type::i32()},
                 {"more", Type::bool_()},
                 {"node", Type::ref_class("Node")},
                 {"junk", Type::ref_class("Node")},
                 {"e", Type::ref()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 1},
                     {.op = Op::ConstI32, .dst = 2},
                     {.op = Op::New, .dst = 6},
                     {.op = Op::Jmp, .b = 1}}},
                   {"head",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 1, .b = 0},
                     {.op = Op::Br, .a = 5, .b = 2, .c = 6}}},
                   {"body", {{.op = Op::CallTry, .dst = 6}}},
                   {"ok",
                    {{.op = Op::New, .dst = 7},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 6, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 3},
                     {.op = Op::Jmp, .b = 5}}},
                   {"bad",
                    {{.op = Op::New, .dst = 7},
                     {.op = Op::Call, .dst = 4, .imm = 1},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 6, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 4, .b = 3},
                     {.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 4},
                     {.op = Op::Jmp, .b = 5}}},
                   {"next",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "find", .args = {1}, .err_reg = 8, .ok_block = 3, .err_block = 4},
                  {.callee = "code_of", .args = {8}}};
      fn.members = {{.cls = "Node", .field = ""}, {.cls = "Node", .field = "v"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "pick";
      fn.ret = Type::ref();
      fn.num_params = 1;
      fn.fallible = true;
      fn.regs = {{"x", Type::ref()},
                 {"n", Type::ref_class("Node")},
                 {"v", Type::i32()},
                 {"z", Type::bool_()},
                 {"e", Type::ref_class("Err")}};
      fn.blocks = {{"entry",
                    {{.op = Op::Cast, .dst = 1, .a = 0},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 1},
                     {.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 2, .imm = 5},
                     {.op = Op::Br, .a = 3, .b = 1, .c = 2}}},
                   {"more",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::New, .dst = 1, .imm = 1},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 1, .c = 2},
                     {.op = Op::Ret, .a = 1}}},
                   {"stop", {{.op = Op::Call, .dst = 4}, {.op = Op::RetErr, .a = 4}}}};
      fn.calls = {{.callee = "error", .args = {2}}};
      fn.members = {{.cls = "Node", .field = "v"}, {.cls = "Node", .field = ""}};
      fn.type_ops = {Type::ref_class("Node")};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "same_register";
      fn.ret = Type::i32();
      fn.regs = {{"x", Type::ref()}, {"n", Type::ref_class("Node")}, {"c", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::New, .dst = 1}, {.op = Op::Mov, .dst = 0, .a = 1}, {.op = Op::Jmp, .b = 1}}},
                   {"head", {{.op = Op::CallTry, .dst = 0}}},
                   {"head_again", {{.op = Op::Jmp, .b = 1}}},
                   {"bad", {{.op = Op::Call, .dst = 2, .imm = 1}, {.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "pick", .args = {0}, .err_reg = 0, .ok_block = 2, .err_block = 3},
                  {.callee = "code_of", .args = {0}}};
      fn.members = {{.cls = "Node", .field = ""}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "check";
      fn.num_params = 1;
      fn.fallible = true;
      fn.regs = {{"i", Type::i32()},
                 {"five", Type::i32()},
                 {"m", Type::i32()},
                 {"z", Type::bool_()},
                 {"e", Type::ref_class("Err")}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 1, .imm = 5},
                     {.op = Op::Rem, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 0, .b = 1},
                     {.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 2, .imm = 2},
                     {.op = Op::Br, .a = 3, .b = 2, .c = 1}}},
                   {"good", {{.op = Op::Ret}}},
                   {"bad", {{.op = Op::Call, .dst = 4}, {.op = Op::RetErr, .a = 4}}}};
      fn.calls = {{.callee = "error", .args = {0}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "voids";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()}, {"i", Type::i32()},      {"s", Type::i32()},
                 {"c", Type::i32()}, {"more", Type::bool_()}, {"e", Type::ref()}};
      fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 1}, {.op = Op::ConstI32, .dst = 2}, {.op = Op::Jmp, .b = 1}}},
                   {"head",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 1, .b = 0},
                     {.op = Op::Br, .a = 4, .b = 2, .c = 6}}},
                   {"body", {{.op = Op::CallTry}}},
                   {"ok",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::Jmp, .b = 5}}},
                   {"bad",
                    {{.op = Op::Call, .dst = 3, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 3},
                     {.op = Op::Jmp, .b = 5}}},
                   {"next",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "check", .args = {1}, .err_reg = 5, .ok_block = 3, .err_block = 4},
                  {.callee = "code_of", .args = {5}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "make_pair";
      fn.ret = Type::struct_("Pair");
      fn.num_params = 1;
      fn.fallible = true;
      fn.regs = {{"i", Type::i64()},
                 {"p", Type::struct_("Pair")},
                 {"r", Type::byref(Type::struct_("Pair"))},
                 {"f", Type::byref(Type::i64())},
                 {"x", Type::i64()},
                 {"six", Type::i64()},
                 {"m", Type::i64()},
                 {"z", Type::bool_()},
                 {"c", Type::i32()},
                 {"e", Type::ref_class("Err")}};
      fn.blocks = {
          {"entry",
           {{.op = Op::ConstI64, .dst = 5},
            {.op = Op::Rem, .mod = kit::test::mod(TypeKind::I64), .dst = 6, .a = 0, .b = 5},
            {.op = Op::Eq, .mod = kit::test::mod(TypeKind::I64), .flags = kImmB, .dst = 7, .a = 6, .imm = 1},
            {.op = Op::Br, .a = 7, .b = 2, .c = 1}}},
          {"good",
           {{.op = Op::RefLocal, .dst = 2, .a = 1},
            {.op = Op::RefField, .dst = 3, .a = 2},
            {.op = Op::RefStore, .mod = kit::test::mod(TypeKind::I64), .a = 3, .c = 0},
            {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I64), .flags = kImmB, .dst = 4, .a = 0, .imm = 2},
            {.op = Op::RefField, .dst = 3, .a = 2, .imm = 1},
            {.op = Op::RefStore, .mod = kit::test::mod(TypeKind::I64), .a = 3, .c = 4},
            {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I64), .flags = kImmB, .dst = 4, .a = 0, .imm = 3},
            {.op = Op::RefField, .dst = 3, .a = 2, .imm = 2},
            {.op = Op::RefStore, .mod = kit::test::mod(TypeKind::I64), .a = 3, .c = 4},
            {.op = Op::Ret, .a = 1}}},
          {"bad", {{.op = Op::ConstI32, .dst = 8, .imm = 3}, {.op = Op::Call, .dst = 9}, {.op = Op::RetErr, .a = 9}}}};
      fn.calls = {{.callee = "error", .args = {8}}};
      fn.members = {{.cls = "Pair", .field = "a"}, {.cls = "Pair", .field = "b"}, {.cls = "Pair", .field = "c"}};
      fn.consts = {6, 4, 10, 100};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "structs";
      fn.ret = Type::i64();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i64()},
                 {"i", Type::i64()},
                 {"s", Type::i64()},
                 {"c", Type::i32()},
                 {"w", Type::i64()},
                 {"x", Type::i64()},
                 {"more", Type::bool_()},
                 {"e", Type::ref()},
                 {"p", Type::struct_("Pair")},
                 {"r", Type::byref(Type::struct_("Pair"))},
                 {"f", Type::byref(Type::i64())}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI64, .dst = 1},
                     {.op = Op::ConstI64, .dst = 2},
                     {.op = Op::Default, .dst = 8},
                     {.op = Op::Jmp, .b = 1}}},
                   {"head",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I64), .dst = 6, .a = 1, .b = 0},
                     {.op = Op::Br, .a = 6, .b = 2, .c = 6}}},
                   {"body", {{.op = Op::CallTry, .dst = 8}}},
                   {"ok", {{.op = Op::Jmp, .b = 5}}},
                   {"bad",
                    {{.op = Op::Call, .dst = 3, .imm = 1},
                     {.op = Op::I32ToI64, .dst = 4, .a = 3},
                     {.op = Op::Sub, .mod = kit::test::mod(TypeKind::I64), .dst = 2, .a = 2, .b = 4},
                     {.op = Op::Jmp, .b = 5}}},
                   {"read",
                    {{.op = Op::RefLocal, .dst = 9, .a = 8},
                     {.op = Op::RefField, .dst = 10, .a = 9},
                     {.op = Op::RefLoad, .mod = kit::test::mod(TypeKind::I64), .dst = 5, .a = 10},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 2, .a = 2, .b = 5},
                     {.op = Op::RefField, .dst = 10, .a = 9, .imm = 1},
                     {.op = Op::RefLoad, .mod = kit::test::mod(TypeKind::I64), .dst = 5, .a = 10},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 2, .a = 2, .b = 5},
                     {.op = Op::RefField, .dst = 10, .a = 9, .imm = 2},
                     {.op = Op::RefLoad, .mod = kit::test::mod(TypeKind::I64), .dst = 5, .a = 10},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 2, .a = 2, .b = 5},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .flags = kImmB, .dst = 1, .a = 1, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "make_pair", .args = {1}, .err_reg = 7, .ok_block = 3, .err_block = 4},
                  {.callee = "code_of", .args = {7}}};
      fn.members = {{.cls = "Pair", .field = "a"}, {.cls = "Pair", .field = "b"}, {.cls = "Pair", .field = "c"}};
      fn.consts = {0, 1};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Base.op";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.fallible = true;
      fn.regs = {{"this", Type::ref_class("Base")},
                 {"x", Type::i32()},
                 {"m", Type::i32()},
                 {"seven", Type::i32()},
                 {"z", Type::bool_()},
                 {"e", Type::ref_class("Err")}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 3, .imm = 7},
                     {.op = Op::Rem, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 1, .b = 3},
                     {.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 2, .imm = 6},
                     {.op = Op::Br, .a = 4, .b = 2, .c = 1}}},
                   {"good", {{.op = Op::Ret, .a = 1}}},
                   {"bad", {{.op = Op::Call, .dst = 5}, {.op = Op::RetErr, .a = 5}}}};
      fn.calls = {{.callee = "error", .args = {2}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Neg.op";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.fallible = true;
      fn.regs = {{"this", Type::ref_class("Neg")}, {"x", Type::i32()}, {"r", Type::i32()}, {"zero", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 3},
                     {.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 3, .b = 1},
                     {.op = Op::Ret, .a = 2}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "virt";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"n", Type::i32()},
                 {"change", Type::i32()},
                 {"i", Type::i32()},
                 {"s", Type::i32()},
                 {"q", Type::i32()},
                 {"c", Type::i32()},
                 {"more", Type::bool_()},
                 {"first", Type::bool_()},
                 {"e", Type::ref()},
                 {"o", Type::ref_class("Operator")},
                 {"a", Type::ref_class("Base")},
                 {"neg", Type::ref_class("Neg")}};
      fn.blocks = {
          {"entry",
           {{.op = Op::New, .dst = 10},
            {.op = Op::New, .dst = 11, .imm = 1},
            {.op = Op::ConstI32, .dst = 2},
            {.op = Op::ConstI32, .dst = 3},
            {.op = Op::Jmp, .b = 1}}},
          {"head",
           {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 2, .b = 0},
            {.op = Op::Br, .a = 6, .b = 2, .c = 9}}},
          {"body",
           {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 2, .b = 1},
            {.op = Op::Br, .a = 7, .b = 3, .c = 4}}},
          {"use_a", {{.op = Op::Mov, .dst = 9, .a = 10}, {.op = Op::Jmp, .b = 5}}},
          {"use_b", {{.op = Op::Mov, .dst = 9, .a = 11}, {.op = Op::Jmp, .b = 5}}},
          {"call", {{.op = Op::CallIfaceTry, .dst = 4}}},
          {"ok",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 4}, {.op = Op::Jmp, .b = 8}}},
          {"bad",
           {{.op = Op::Call, .dst = 5, .imm = 1},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 5},
            {.op = Op::Jmp, .b = 8}}},
          {"next",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
            {.op = Op::Jmp, .b = 1}}},
          {"done", {{.op = Op::Ret, .a = 3}}}};
      fn.calls = {{.callee = "Operator", .args = {9, 2}, .method = "op", .err_reg = 8, .ok_block = 6, .err_block = 7},
                  {.callee = "code_of", .args = {8}}};
      fn.members = {{.cls = "Base", .field = ""}, {.cls = "Neg", .field = ""}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Inc.step";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.fallible = true;
      fn.regs = {{"this", Type::ref_class("Inc")},
                 {"x", Type::i32()},
                 {"r", Type::i32()},
                 {"z", Type::bool_()},
                 {"e", Type::ref_class("Err")}};
      fn.blocks = {{"entry",
                    {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 1, .imm = 20},
                     {.op = Op::Br, .a = 3, .b = 2, .c = 1}}},
                   {"good",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 1, .imm = 1},
                     {.op = Op::Ret, .a = 2}}},
                   {"bad", {{.op = Op::Call, .dst = 4}, {.op = Op::RetErr, .a = 4}}}};
      fn.calls = {{.callee = "error", .args = {1}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Dec.step";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.fallible = true;
      fn.regs = {{"this", Type::ref_class("Dec")}, {"x", Type::i32()}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 1, .imm = 1},
                     {.op = Op::Ret, .a = 2}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "ifaces";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"n", Type::i32()},
                 {"change", Type::i32()},
                 {"i", Type::i32()},
                 {"s", Type::i32()},
                 {"q", Type::i32()},
                 {"c", Type::i32()},
                 {"more", Type::bool_()},
                 {"first", Type::bool_()},
                 {"e", Type::ref()},
                 {"o", Type::ref_class("Step")},
                 {"inc", Type::ref_class("Inc")},
                 {"dec", Type::ref_class("Dec")}};
      fn.blocks = {
          {"entry",
           {{.op = Op::New, .dst = 10},
            {.op = Op::New, .dst = 11, .imm = 1},
            {.op = Op::ConstI32, .dst = 2},
            {.op = Op::ConstI32, .dst = 3},
            {.op = Op::Jmp, .b = 1}}},
          {"head",
           {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 2, .b = 0},
            {.op = Op::Br, .a = 6, .b = 2, .c = 9}}},
          {"body",
           {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 2, .b = 1},
            {.op = Op::Br, .a = 7, .b = 3, .c = 4}}},
          {"use_a", {{.op = Op::Mov, .dst = 9, .a = 10}, {.op = Op::Jmp, .b = 5}}},
          {"use_b", {{.op = Op::Mov, .dst = 9, .a = 11}, {.op = Op::Jmp, .b = 5}}},
          {"call", {{.op = Op::CallIfaceTry, .dst = 4}}},
          {"ok",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 4}, {.op = Op::Jmp, .b = 8}}},
          {"bad",
           {{.op = Op::Call, .dst = 5, .imm = 1},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 5},
            {.op = Op::Jmp, .b = 8}}},
          {"next",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
            {.op = Op::Jmp, .b = 1}}},
          {"done", {{.op = Op::Ret, .a = 3}}}};
      fn.calls = {{.callee = "Step", .args = {9, 2}, .method = "step", .err_reg = 8, .ok_block = 6, .err_block = 7},
                  {.callee = "code_of", .args = {8}}};
      fn.members = {{.cls = "Inc", .field = ""}, {.cls = "Dec", .field = ""}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "body";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.fallible = true;
      fn.captures = {Type::i32()};
      fn.regs = {{"env", Type::ref()},
                 {"x", Type::i32()},
                 {"k", Type::i32()},
                 {"z", Type::bool_()},
                 {"e", Type::ref_class("Err")}};
      fn.blocks = {{"entry",
                    {{.op = Op::ClosureCap, .dst = 2, .a = 0},
                     {.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 1, .b = 2},
                     {.op = Op::Br, .a = 3, .b = 2, .c = 1}}},
                   {"good", {{.op = Op::Ret, .a = 1}}},
                   {"bad", {{.op = Op::Call, .dst = 4}, {.op = Op::RetErr, .a = 4}}}};
      fn.calls = {{.callee = "error", .args = {2}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "closures";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"n", Type::i32()},
                 {"k", Type::i32()},
                 {"i", Type::i32()},
                 {"s", Type::i32()},
                 {"q", Type::i32()},
                 {"c", Type::i32()},
                 {"more", Type::bool_()},
                 {"e", Type::ref()},
                 {"f", Type::ref_func(std::vector<Type>{Type::i32()}, Type::i32(), true)}};
      fn.blocks = {
          {"entry",
           {{.op = Op::ClosureNew, .dst = 8},
            {.op = Op::ConstI32, .dst = 2},
            {.op = Op::ConstI32, .dst = 3},
            {.op = Op::Jmp, .b = 1}}},
          {"head",
           {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 2, .b = 0},
            {.op = Op::Br, .a = 6, .b = 2, .c = 6}}},
          {"loop_body", {{.op = Op::ClosureCallTry, .dst = 4, .a = 8, .imm = 1}}},
          {"ok",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 4}, {.op = Op::Jmp, .b = 5}}},
          {"bad",
           {{.op = Op::Call, .dst = 5, .imm = 2},
            {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 5, .imm = 1000},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 5},
            {.op = Op::Jmp, .b = 5}}},
          {"next",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
            {.op = Op::Jmp, .b = 1}}},
          {"done", {{.op = Op::Ret, .a = 3}}}};
      fn.calls = {{.callee = "body", .args = {1}},
                  {.callee = "", .args = {2}, .err_reg = 7, .ok_block = 3, .err_block = 4},
                  {.callee = "code_of", .args = {7}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "raw_div";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.fallible = true;
      fn.regs = {{"a", Type::i32()}, {"b", Type::i32()}, {"q", Type::i32()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::Div, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 0, .b = 1}, {.op = Op::Ret, .a = 2}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "trap_through";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()}, {"i", Type::i32()},      {"d", Type::i32()}, {"s", Type::i32()},
                 {"q", Type::i32()}, {"more", Type::bool_()}, {"e", Type::ref()}, {"hundred", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 1},
                     {.op = Op::ConstI32, .dst = 3},
                     {.op = Op::ConstI32, .dst = 7, .imm = 100},
                     {.op = Op::Jmp, .b = 1}}},
                   {"head",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 1, .b = 0},
                     {.op = Op::Br, .a = 5, .b = 2, .c = 5}}},
                   {"body",
                    {{.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 0, .b = 1},
                     {.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::CallTry, .dst = 4}}},
                   {"ok",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 4},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"bad", {{.op = Op::Ret, .a = 1}}},
                   {"done", {{.op = Op::Ret, .a = 3}}}};
      fn.calls = {{.callee = "raw_div", .args = {7, 2}, .err_reg = 6, .ok_block = 3, .err_block = 4}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "down";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.fallible = true;
      fn.regs = {{"d", Type::i32()},
                 {"z", Type::bool_()},
                 {"next", Type::i32()},
                 {"r", Type::i32()},
                 {"c", Type::i32()},
                 {"e", Type::ref()},
                 {"made", Type::ref_class("Err")},
                 {"junk", Type::ref_class("Node")}};
      fn.blocks = {
          {"entry",
           {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 0},
            {.op = Op::Br, .a = 1, .b = 1, .c = 2}}},
          {"bottom",
           {{.op = Op::ConstI32, .dst = 4, .imm = 42}, {.op = Op::Call, .dst = 6}, {.op = Op::RetErr, .a = 6}}},
          {"more",
           {{.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 0, .imm = 1},
            {.op = Op::CallTry, .dst = 3, .imm = 1}}},
          {"ok", {{.op = Op::Ret, .a = 3}}},
          {"bad", {{.op = Op::New, .dst = 7}, {.op = Op::RetErr, .a = 5}}}};
      fn.calls = {{.callee = "error", .args = {4}},
                  {.callee = "down", .args = {2}, .err_reg = 5, .ok_block = 3, .err_block = 4}};
      fn.members = {{.cls = "Node", .field = ""}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "deep";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"d", Type::i32()}, {"r", Type::i32()}, {"e", Type::ref()}};
      fn.blocks = {{"entry", {{.op = Op::CallTry, .dst = 1}}},
                   {"ok", {{.op = Op::Ret, .a = 1}}},
                   {"bad", {{.op = Op::Call, .dst = 1, .imm = 1}, {.op = Op::Ret, .a = 1}}}};
      fn.calls = {{.callee = "down", .args = {0}, .err_reg = 2, .ok_block = 1, .err_block = 2},
                  {.callee = "code_of", .args = {2}}};
    }
  });
}
