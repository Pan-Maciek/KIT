#pragma once

#include "support/fixture.h"

// Exceptions (docs/internals/ir.md, "Exceptions"): every way an exception can leave a frame, what a
// handler reads of its function, and what matches what.
inline kit::Module kExceptions() {
  using namespace kit;
  return kit::test::fixture([](Module& m) {
    m.structs.push_back({.name = "Pair",
                         .size = 16,
                         .align = 8,
                         .fields = {{"a", Type::i64()}, {.name = "b", .type = Type::i64(), .offset = 8}},
                         .equals_fn = {}, .hash_fn = {}});
    m.classes.push_back({.name = "Exception", .fields = {}, .is_interface = true});
    m.classes.push_back({.name = "BoomKind",
                         .fields = {},
                         .is_interface = true,
                         .super_interfaces = {"Exception"},
                         .super_interface_indices = {4294967295},
                         .super_interface_args = {{}}});
    m.classes.push_back({.name = "Boom",
                         .fields = {{"message", Type::ref_string()}, {"code", Type::i32()}},
                         .iface_impls = {{.iface = "Exception"}, {.iface = "BoomKind"}}});
    m.classes.push_back({.name = "Deep",
                         .fields = {{"message", Type::ref_string()}, {"code", Type::i32()}},
                         .iface_impls = {{.iface = "Exception"}, {.iface = "BoomKind"}}});
    m.classes.push_back({.name = "Other",
                         .fields = {{"message", Type::ref_string()}, {"code", Type::i32()}},
                         .iface_impls = {{.iface = "Exception"}}});
    m.classes.push_back({.name = "Node", .fields = {{"v", Type::i32()}}});
    m.classes.push_back({.name = "Go",
                         .fields = {},
                         .is_interface = true,
                         .vdecls = {{.name = "go", .params = {Type::i32()}, .ret = Type::i32(), .impl = ""}}});
    m.classes.push_back(
        {.name = "Thrower",
         .fields = {},
         .iface_impls = {{.iface = "Go", .entries = {{.name = "go", .sig = "[i32]", .impl = "Thrower.go"}}}}});
    m.classes.push_back(
        {.name = "Quiet",
         .fields = {},
         .iface_impls = {{.iface = "Go", .entries = {{.name = "go", .sig = "[i32]", .impl = "Quiet.go"}}}}});
    m.classes.push_back({.name = "Step",
                         .fields = {},
                         .is_interface = true,
                         .vdecls = {{.name = "step", .params = {Type::i32()}, .ret = Type::i32(), .impl = ""}}});
    m.classes.push_back(
        {.name = "Inc",
         .fields = {},
         .iface_impls = {{.iface = "Step", .entries = {{.name = "step", .sig = "[i32]", .impl = "Inc.step"}}}}});
    m.globals.push_back({.name = "lazy", .type = Type::i32(), .init = "init_lazy"});
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "make";
      fn.ret = Type::ref_class("Exception");
      fn.num_params = 2;
      fn.regs = {{"kind", Type::i32()},          {"code", Type::i32()},
                 {"z", Type::bool_()},           {"e", Type::ref_class("Exception")},
                 {"b", Type::ref_class("Boom")}, {"d", Type::ref_class("Deep")},
                 {"o", Type::ref_class("Other")}};
      fn.blocks = {{"entry",
                    {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 0, .imm = 1},
                     {.op = Op::Br, .a = 2, .b = 1, .c = 2}}},
                   {"boom",
                    {{.op = Op::New, .dst = 4},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 4, .c = 1, .imm = 1},
                     {.op = Op::Mov, .dst = 3, .a = 4},
                     {.op = Op::Ret, .a = 3}}},
                   {"not_boom",
                    {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 0, .imm = 2},
                     {.op = Op::Br, .a = 2, .b = 3, .c = 4}}},
                   {"deep",
                    {{.op = Op::New, .dst = 5, .imm = 2},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 5, .c = 1, .imm = 1},
                     {.op = Op::Mov, .dst = 3, .a = 5},
                     {.op = Op::Ret, .a = 3}}},
                   {"other",
                    {{.op = Op::New, .dst = 6, .imm = 3},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 6, .c = 1, .imm = 1},
                     {.op = Op::Mov, .dst = 3, .a = 6},
                     {.op = Op::Ret, .a = 3}}}};
      fn.members = {{.cls = "Boom", .field = ""},
                    {.cls = "Boom", .field = "code"},
                    {.cls = "Deep", .field = ""},
                    {.cls = "Other", .field = ""}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "raise";
      fn.num_params = 2;
      fn.regs = {
          {"kind", Type::i32()}, {"code", Type::i32()}, {"z", Type::bool_()}, {"e", Type::ref_class("Exception")}};
      fn.blocks = {{"entry",
                    {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 0},
                     {.op = Op::Br, .a = 2, .b = 2, .c = 1}}},
                   {"some", {{.op = Op::Call, .dst = 3}, {.op = Op::Throw, .a = 3}}},
                   {"none", {{.op = Op::Ret}}}};
      fn.calls = {{.callee = "make", .args = {0, 1}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "direct";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"x", Type::i32()},
                 {"r", Type::i32()},
                 {"z", Type::bool_()},
                 {"zero", Type::i32()},
                 {"one", Type::i32()},
                 {"c", Type::i32()},
                 {"e", Type::ref_class("Exception")},
                 {"ex", Type::ref_class("BoomKind")}};
      fn.blocks = {
          {"entry",
           {{.op = Op::ConstI32, .dst = 4, .imm = 1},
            {.op = Op::ConstI32, .dst = 1, .imm = 1},
            {.op = Op::ConstI32, .dst = 3},
            {.op = Op::Jmp, .b = 1}}},
          {"try",
           {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 3, .b = 0},
            {.op = Op::Br, .a = 2, .b = 2, .c = 4}}},
          {"yes",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 10},
            {.op = Op::Call, .dst = 6},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 100},
            {.op = Op::Throw, .a = 6}}},
          {"handler",
           {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 7},
            {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 5, .imm = 1000},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 1, .b = 5},
            {.op = Op::Ret, .a = 1}}},
          {"no", {{.op = Op::Ret, .a = 1}}}};
      fn.calls = {{.callee = "make", .args = {4, 0}}};
      fn.members = {{.cls = "Boom", .field = "code"}};
      fn.handlers = {{.start_block = 1, .end_block = 3, .catch_class = "BoomKind", .handler_block = 3, .ex_reg = 7}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "step";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"k", Type::i32()}, {"i", Type::i32()}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Call},
                     {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 1, .imm = 10},
                     {.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "raise", .args = {0, 1}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "locals";
      fn.ret = Type::i64();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()},
                 {"i", Type::i32()},
                 {"a", Type::i32()},
                 {"b", Type::i32()},
                 {"c", Type::i32()},
                 {"d", Type::i32()},
                 {"h", Type::i32()},
                 {"x", Type::i32()},
                 {"m", Type::i32()},
                 {"k", Type::i32()},
                 {"t", Type::i32()},
                 {"v", Type::i32()},
                 {"more", Type::bool_()},
                 {"z", Type::bool_()},
                 {"w", Type::i64()},
                 {"s", Type::i64()},
                 {"q", Type::i64()},
                 {"f", Type::f64()},
                 {"half", Type::f64()},
                 {"node", Type::ref_class("Node")},
                 {"ex", Type::ref_class("BoomKind")}};
      fn.blocks = {
          {"entry",
           {{.op = Op::ConstI32, .dst = 1},
            {.op = Op::ConstI32, .dst = 2},
            {.op = Op::ConstI32, .dst = 3},
            {.op = Op::ConstI32, .dst = 4},
            {.op = Op::ConstI32, .dst = 5},
            {.op = Op::ConstI32, .dst = 6},
            {.op = Op::ConstI32, .dst = 7},
            {.op = Op::ConstI64, .dst = 15},
            {.op = Op::ConstI64, .dst = 14},
            {.op = Op::ConstF64, .dst = 17},
            {.op = Op::ConstF64, .dst = 18, .imm = 1},
            {.op = Op::Jmp, .b = 1}}},
          {"head",
           {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 12, .a = 1, .b = 0},
            {.op = Op::Br, .a = 12, .b = 2, .c = 7}}},
          {"body",
           {{.op = Op::Rem, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 8, .a = 1, .imm = 3},
            {.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 13, .a = 8, .imm = 2},
            {.op = Op::ConstI32, .dst = 9},
            {.op = Op::Br, .a = 13, .b = 3, .c = 4}}},
          {"throwing", {{.op = Op::ConstI32, .dst = 9, .imm = 1}, {.op = Op::Jmp, .b = 4}}},
          {"try",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 3, .imm = 2},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 4, .imm = 3},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 5, .b = 1},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .flags = kImmB, .dst = 14, .a = 14, .imm = 2},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::F64), .dst = 17, .a = 17, .b = 18},
            {.op = Op::New, .dst = 19},
            {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 19, .c = 1, .imm = 1},
            {.op = Op::ConstI32, .dst = 7, .imm = 1},
            {.op = Op::ConstI32, .dst = 6, .imm = 7},
            {.op = Op::Call, .dst = 6},
            {.op = Op::ConstI32, .dst = 7, .imm = 2},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 100},
            {.op = Op::Jmp, .b = 6}}},
          {"caught",
           {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 10, .a = 20, .imm = 2},
            {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 11, .a = 19, .imm = 1},
            {.op = Op::I32ToI64, .dst = 16, .a = 2},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 15, .a = 15, .b = 16},
            {.op = Op::I32ToI64, .dst = 16, .a = 3},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 15, .a = 15, .b = 16},
            {.op = Op::I32ToI64, .dst = 16, .a = 4},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 15, .a = 15, .b = 16},
            {.op = Op::I32ToI64, .dst = 16, .a = 5},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 15, .a = 15, .b = 16},
            {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 7, .a = 7, .imm = 1000000},
            {.op = Op::I32ToI64, .dst = 16, .a = 7},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 15, .a = 15, .b = 16},
            {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 6, .a = 6, .imm = 100000},
            {.op = Op::I32ToI64, .dst = 16, .a = 6},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 15, .a = 15, .b = 16},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 15, .a = 15, .b = 14},
            {.op = Op::F64ToI64, .dst = 16, .a = 17},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 15, .a = 15, .b = 16},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 10, .a = 10, .b = 11},
            {.op = Op::I32ToI64, .dst = 16, .a = 10},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 15, .a = 15, .b = 16},
            {.op = Op::Jmp, .b = 6}}},
          {"next",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 1},
            {.op = Op::Jmp, .b = 1}}},
          {"done",
           {{.op = Op::I32ToI64, .dst = 16, .a = 2},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 15, .a = 15, .b = 16},
            {.op = Op::I32ToI64, .dst = 16, .a = 6},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 15, .a = 15, .b = 16},
            {.op = Op::I32ToI64, .dst = 16, .a = 7},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 15, .a = 15, .b = 16},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 15, .a = 15, .b = 14},
            {.op = Op::Ret, .a = 15}}}};
      fn.calls = {{.callee = "step", .args = {9, 1}}};
      fn.members = {{.cls = "Node", .field = ""}, {.cls = "Node", .field = "v"}, {.cls = "Boom", .field = "code"}};
      fn.consts = {0, 4602678819172646912, 5};
      fn.handlers = {{.start_block = 4, .end_block = 5, .catch_class = "BoomKind", .handler_block = 5, .ex_reg = 20}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "down";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"d", Type::i32()},   {"z", Type::bool_()}, {"next", Type::i32()},
                 {"r", Type::i32()},   {"v", Type::i32()},   {"node", Type::ref_class("Node")},
                 {"one", Type::i32()}, {"code", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 0},
                     {.op = Op::Br, .a = 1, .b = 1, .c = 2}}},
                   {"bottom",
                    {{.op = Op::ConstI32, .dst = 6, .imm = 1},
                     {.op = Op::ConstI32, .dst = 7, .imm = 42},
                     {.op = Op::Call},
                     {.op = Op::ConstI32, .dst = 3},
                     {.op = Op::Ret, .a = 3}}},
                   {"more",
                    {{.op = Op::New, .dst = 5},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 5, .c = 0, .imm = 1},
                     {.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 0, .imm = 1},
                     {.op = Op::Call, .dst = 3, .imm = 1},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 5, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 4},
                     {.op = Op::Ret, .a = 3}}}};
      fn.calls = {{.callee = "raise", .args = {6, 7}}, {.callee = "down", .args = {2}}};
      fn.members = {{.cls = "Node", .field = ""}, {.cls = "Node", .field = "v"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "catch_deep";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"d", Type::i32()}, {"r", Type::i32()}, {"c", Type::i32()}, {"ex", Type::ref_class("Exception")}};
      fn.blocks = {{"entry", {{.op = Op::Jmp, .b = 1}}},
                   {"try", {{.op = Op::Call, .dst = 1}, {.op = Op::Ret, .a = 1}}},
                   {"handler",
                    {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 3},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 2, .b = 0},
                     {.op = Op::Ret, .a = 1}}}};
      fn.calls = {{.callee = "down", .args = {0}}};
      fn.members = {{.cls = "Boom", .field = "code"}};
      fn.handlers = {{.start_block = 1, .end_block = 2, .catch_class = "Exception", .handler_block = 2, .ex_reg = 3}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "deep";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {
          {"n", Type::i32()}, {"i", Type::i32()}, {"s", Type::i32()}, {"q", Type::i32()}, {"more", Type::bool_()}};
      fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 1}, {.op = Op::ConstI32, .dst = 2}, {.op = Op::Jmp, .b = 1}}},
                   {"head",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 1, .b = 0},
                     {.op = Op::Br, .a = 4, .b = 2, .c = 3}}},
                   {"body",
                    {{.op = Op::Call, .dst = 3},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 3},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "catch_deep", .args = {1}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "maybe";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"x", Type::i32()}, {"m", Type::i32()}, {"z", Type::bool_()}, {"one", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Rem, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 0, .imm = 7},
                     {.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 1, .imm = 3},
                     {.op = Op::Br, .a = 2, .b = 1, .c = 2}}},
                   {"bad", {{.op = Op::ConstI32, .dst = 3, .imm = 1}, {.op = Op::Call}, {.op = Op::Jmp, .b = 2}}},
                   {"good", {{.op = Op::Ret, .a = 0}}}};
      fn.calls = {{.callee = "raise", .args = {3, 0}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Thrower.go";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"this", Type::ref_class("Thrower")}, {"x", Type::i32()}, {"r", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::Call, .dst = 2}, {.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "maybe", .args = {1}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Quiet.go";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"this", Type::ref_class("Quiet")}, {"x", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Inc.step";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"this", Type::ref_class("Inc")}, {"x", Type::i32()}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Call, .dst = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "maybe", .args = {1}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "closed";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.captures = {Type::i32()};
      fn.regs = {{"env", Type::ref()}, {"x", Type::i32()}, {"k", Type::i32()}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ClosureCap, .dst = 2, .a = 0},
                     {.op = Op::Call, .dst = 3},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 2},
                     {.op = Op::Ret, .a = 3}}}};
      fn.calls = {{.callee = "maybe", .args = {1}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "pass";
      fn.ret = Type::param("T", 0);
      fn.num_params = 2;
      fn.type_params = {{.name = "T", .bound = Type::void_()}};
      fn.regs = {{"v", Type::param("T", 0)}, {"x", Type::i32()}, {"r", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::Call, .dst = 2}, {.op = Op::Ret, .a = 0}}}};
      fn.calls = {{.callee = "maybe", .args = {1}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "falls";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.fallible = true;
      fn.regs = {{"x", Type::i32()}, {"r", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::Call, .dst = 1}, {.op = Op::Ret, .a = 1}}}};
      fn.calls = {{.callee = "maybe", .args = {0}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "kinds";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"n", Type::i32()},
                 {"change", Type::i32()},
                 {"i", Type::i32()},
                 {"s", Type::i32()},
                 {"q", Type::i32()},
                 {"m", Type::i32()},
                 {"c", Type::i32()},
                 {"more", Type::bool_()},
                 {"first", Type::bool_()},
                 {"o", Type::ref_class("Go")},
                 {"a", Type::ref_class("Thrower")},
                 {"quiet", Type::ref_class("Quiet")},
                 {"st", Type::ref_class("Step")},
                 {"inc", Type::ref_class("Inc")},
                 {"f", Type::ref_func(std::vector<Type>{Type::i32()}, Type::i32())},
                 {"node", Type::ref_class("Node")},
                 {"got", Type::ref_class("Node")},
                 {"err", Type::ref()},
                 {"ex", Type::ref_class("BoomKind")},
                 {"k", Type::i32()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::New, .dst = 10},
            {.op = Op::New, .dst = 11, .imm = 1},
            {.op = Op::New, .dst = 13, .imm = 2},
            {.op = Op::Mov, .dst = 12, .a = 13},
            {.op = Op::ConstI32, .dst = 19, .imm = 1000},
            {.op = Op::ClosureNew, .dst = 14},
            {.op = Op::New, .dst = 15, .imm = 3},
            {.op = Op::ConstI32, .dst = 19, .imm = 5},
            {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 15, .c = 19, .imm = 4},
            {.op = Op::ConstI32, .dst = 2},
            {.op = Op::ConstI32, .dst = 3},
            {.op = Op::Jmp, .b = 1}}},
          {"head",
           {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 2, .b = 0},
            {.op = Op::Br, .a = 7, .b = 2, .c = 15}}},
          {"body",
           {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 8, .a = 2, .b = 1},
            {.op = Op::Br, .a = 8, .b = 3, .c = 4}}},
          {"use_a", {{.op = Op::Mov, .dst = 9, .a = 10}, {.op = Op::Jmp, .b = 5}}},
          {"use_b", {{.op = Op::Mov, .dst = 9, .a = 11}, {.op = Op::Jmp, .b = 5}}},
          {"pick",
           {{.op = Op::Rem, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 2, .imm = 5},
            {.op = Op::Switch, .a = 5}}},
          {"w0",
           {{.op = Op::CallIface, .dst = 4, .imm = 1},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 4},
            {.op = Op::Jmp, .b = 14}}},
          {"w1",
           {{.op = Op::CallIface, .dst = 4, .imm = 2},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 4},
            {.op = Op::Jmp, .b = 14}}},
          {"w2",
           {{.op = Op::ClosureCall, .dst = 4, .a = 14, .imm = 3},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 4},
            {.op = Op::Jmp, .b = 14}}},
          {"w3",
           {{.op = Op::Call, .dst = 16, .imm = 4},
            {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 16, .imm = 4},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 4},
            {.op = Op::Jmp, .b = 14}}},
          {"w4", {{.op = Op::CallTry, .dst = 4, .imm = 5}}},
          {"w4ok",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 4}, {.op = Op::Jmp, .b = 14}}},
          {"w4err", {{.op = Op::Trap}}},
          {"caught",
           {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 18, .imm = 5},
            {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 6, .a = 6, .imm = 100},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 6},
            {.op = Op::Jmp, .b = 14}}},
          {"next",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
            {.op = Op::Jmp, .b = 1}}},
          {"done", {{.op = Op::Ret, .a = 3}}}};
      fn.calls = {{.callee = "closed", .args = {19}},
                  {.callee = "Go", .args = {9, 2}, .method = "go"},
                  {.callee = "Step", .args = {12, 2}, .method = "step"},
                  {.callee = "", .args = {2}},
                  {.callee = "pass", .args = {15, 2}, .type_args = {Type::ref_class("Node")}},
                  {.callee = "falls", .args = {2}, .err_reg = 17, .ok_block = 11, .err_block = 12}};
      fn.members = {{.cls = "Thrower", .field = ""}, {.cls = "Quiet", .field = ""}, {.cls = "Inc", .field = ""},
                    {.cls = "Node", .field = ""},    {.cls = "Node", .field = "v"}, {.cls = "Boom", .field = "code"}};
      fn.strings = {"not an error value"};
      fn.switches = {
          {.default_block = 10,
           .cases = {{.target = 6}, {.value = 1, .target = 7}, {.value = 2, .target = 8}, {.value = 3, .target = 9}}}};
      fn.handlers = {{.start_block = 6, .end_block = 13, .catch_class = "BoomKind", .handler_block = 13, .ex_reg = 18}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "nested";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"k", Type::i32()},
                 {"code", Type::i32()},
                 {"r", Type::i32()},
                 {"c", Type::i32()},
                 {"z", Type::bool_()},
                 {"b", Type::ref_class("BoomKind")},
                 {"any", Type::ref_class("Exception")}};
      fn.blocks = {
          {"entry", {{.op = Op::ConstI32, .dst = 2}, {.op = Op::Jmp, .b = 1}}},
          {"outer",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
            {.op = Op::Jmp, .b = 2}}},
          {"inner",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 2},
            {.op = Op::Call},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 4},
            {.op = Op::Ret, .a = 2}}},
          {"on_boom",
           {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 5},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 3},
            {.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 3, .imm = 7},
            {.op = Op::Br, .a = 4, .b = 4, .c = 5}}},
          {"again", {{.op = Op::Throw, .a = 5}}},
          {"done_boom",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1000},
            {.op = Op::Ret, .a = 2}}},
          {"on_again",
           {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 6},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 3},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 100000},
            {.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "raise", .args = {0, 1}}};
      fn.members = {{.cls = "Boom", .field = "code"}};
      fn.handlers = {{.start_block = 2, .end_block = 3, .catch_class = "BoomKind", .handler_block = 3, .ex_reg = 5},
                     {.start_block = 1, .end_block = 6, .catch_class = "BoomKind", .handler_block = 6, .ex_reg = 6}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "match";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"k", Type::i32()},
                 {"code", Type::i32()},
                 {"r", Type::i32()},
                 {"c", Type::i32()},
                 {"ex", Type::ref_class("Exception")}};
      fn.blocks = {
          {"entry", {{.op = Op::Jmp, .b = 1}}},
          {"try", {{.op = Op::Call, .dst = 2}, {.op = Op::Ret, .a = 2}}},
          {"handler",
           {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 4},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 3, .imm = 200000},
            {.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "nested", .args = {0, 1}}};
      fn.members = {{.cls = "Boom", .field = "code"}};
      fn.handlers = {{.start_block = 1, .end_block = 2, .catch_class = "Exception", .handler_block = 2, .ex_reg = 4}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "retry";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()},   {"tries", Type::i32()}, {"r", Type::i32()},
                 {"z", Type::bool_()}, {"one", Type::i32()},   {"ex", Type::ref_class("Exception")}};
      fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 1}, {.op = Op::Jmp, .b = 1}}},
                   {"try",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 1},
                     {.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 1, .b = 0},
                     {.op = Op::Br, .a = 3, .b = 2, .c = 3}}},
                   {"fail", {{.op = Op::ConstI32, .dst = 4, .imm = 1}, {.op = Op::Call}, {.op = Op::Trap}}},
                   {"ok",
                    {{.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 1, .imm = 10},
                     {.op = Op::Ret, .a = 2}}},
                   {"again", {{.op = Op::Jmp, .b = 1}}}};
      fn.calls = {{.callee = "raise", .args = {4, 1}}};
      fn.strings = {"not reached"};
      fn.handlers = {{.start_block = 1, .end_block = 3, .catch_class = "Exception", .handler_block = 4, .ex_reg = 5}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "spin";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()},   {"i", Type::i32()},
                 {"j", Type::i32()},   {"s", Type::i32()},
                 {"m", Type::i32()},   {"k", Type::i32()},
                 {"c", Type::i32()},   {"more", Type::bool_()},
                 {"z", Type::bool_()}, {"ex", Type::ref_class("Exception")}};
      fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 1}, {.op = Op::ConstI32, .dst = 3}, {.op = Op::Jmp, .b = 1}}},
                   {"head",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 1, .b = 0},
                     {.op = Op::Br, .a = 7, .b = 2, .c = 12}}},
                   {"inner_init", {{.op = Op::ConstI32, .dst = 2}, {.op = Op::Jmp, .b = 3}}},
                   {"inner",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 7, .a = 2, .imm = 8},
                     {.op = Op::Br, .a = 7, .b = 4, .c = 5}}},
                   {"inner_body",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::Jmp, .b = 3}}},
                   {"inner_done",
                    {{.op = Op::Rem, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 1, .imm = 4},
                     {.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 8, .a = 4, .imm = 3},
                     {.op = Op::ConstI32, .dst = 5},
                     {.op = Op::Br, .a = 8, .b = 6, .c = 7}}},
                   {"throwing", {{.op = Op::ConstI32, .dst = 5, .imm = 1}, {.op = Op::Jmp, .b = 7}}},
                   {"try", {{.op = Op::Call}, {.op = Op::Jmp, .b = 11}}},
                   {"caught",
                    {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 9},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 6},
                     {.op = Op::ConstI32, .dst = 2},
                     {.op = Op::Jmp, .b = 9}}},
                   {"caught_loop",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 7, .a = 2, .imm = 3},
                     {.op = Op::Br, .a = 7, .b = 10, .c = 11}}},
                   {"caught_body",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::Jmp, .b = 9}}},
                   {"next",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 3}}}};
      fn.calls = {{.callee = "raise", .args = {5, 1}}};
      fn.members = {{.cls = "Boom", .field = "code"}};
      fn.handlers = {{.start_block = 7, .end_block = 8, .catch_class = "Exception", .handler_block = 8, .ex_reg = 9}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "structs";
      fn.ret = Type::i64();
      fn.num_params = 1;
      fn.regs = {{"x", Type::i64()},
                 {"p", Type::struct_("Pair")},
                 {"r", Type::byref(Type::struct_("Pair"))},
                 {"f", Type::byref(Type::i64())},
                 {"y", Type::i64()},
                 {"s", Type::i64()},
                 {"c", Type::i32()},
                 {"ex", Type::ref_class("Exception")},
                 {"one", Type::i32()},
                 {"three", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::RefLocal, .dst = 2, .a = 1},
                     {.op = Op::RefField, .dst = 3, .a = 2},
                     {.op = Op::RefStore, .mod = kit::test::mod(TypeKind::I64), .a = 3, .c = 0},
                     {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I64), .flags = kImmB, .dst = 4, .a = 0},
                     {.op = Op::RefField, .dst = 3, .a = 2, .imm = 1},
                     {.op = Op::RefStore, .mod = kit::test::mod(TypeKind::I64), .a = 3, .c = 4},
                     {.op = Op::Jmp, .b = 1}}},
                   {"try",
                    {{.op = Op::ConstI32, .dst = 8, .imm = 1},
                     {.op = Op::ConstI32, .dst = 9, .imm = 3},
                     {.op = Op::Call},
                     {.op = Op::Trap}}},
                   {"handler",
                    {{.op = Op::RefLocal, .dst = 2, .a = 1},
                     {.op = Op::RefField, .dst = 3, .a = 2},
                     {.op = Op::RefLoad, .mod = kit::test::mod(TypeKind::I64), .dst = 5, .a = 3},
                     {.op = Op::RefField, .dst = 3, .a = 2, .imm = 1},
                     {.op = Op::RefLoad, .mod = kit::test::mod(TypeKind::I64), .dst = 4, .a = 3},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 5, .a = 5, .b = 4},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 7, .imm = 2},
                     {.op = Op::I32ToI64, .dst = 4, .a = 6},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 5, .a = 5, .b = 4},
                     {.op = Op::Ret, .a = 5}}}};
      fn.calls = {{.callee = "raise", .args = {8, 9}}};
      fn.members = {{.cls = "Pair", .field = "a"}, {.cls = "Pair", .field = "b"}, {.cls = "Boom", .field = "code"}};
      fn.strings = {"not reached"};
      fn.consts = {10};
      fn.handlers = {{.start_block = 1, .end_block = 2, .catch_class = "Exception", .handler_block = 2, .ex_reg = 7}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "guard";
      fn.ret = Type::param("T", 0);
      fn.num_params = 3;
      fn.type_params = {{.name = "T", .bound = Type::void_()}};
      fn.regs = {{"x", Type::param("T", 0)},
                 {"y", Type::param("T", 0)},
                 {"k", Type::i32()},
                 {"ex", Type::ref_class("Exception")},
                 {"kept", Type::param("T", 0)}};
      fn.blocks = {{"entry", {{.op = Op::Mov, .dst = 4, .a = 1}, {.op = Op::Jmp, .b = 1}}},
                   {"try", {{.op = Op::Call}, {.op = Op::Ret, .a = 0}}},
                   {"handler", {{.op = Op::Ret, .a = 4}}}};
      fn.calls = {{.callee = "raise", .args = {2, 2}}};
      fn.handlers = {{.start_block = 1, .end_block = 2, .catch_class = "Exception", .handler_block = 2, .ex_reg = 3}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "generics";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()},
                 {"i", Type::i32()},
                 {"s", Type::i32()},
                 {"k", Type::i32()},
                 {"v", Type::i32()},
                 {"more", Type::bool_()},
                 {"a", Type::ref_class("Node")},
                 {"b", Type::ref_class("Node")},
                 {"got", Type::ref_class("Node")},
                 {"e", Type::ref_class("Exception")},
                 {"e2", Type::ref_class("Exception")},
                 {"eg", Type::ref_class("Exception")},
                 {"p", Type::i32()},
                 {"q", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::New, .dst = 6},
                     {.op = Op::ConstI32, .dst = 12, .imm = 1},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 6, .c = 12, .imm = 1},
                     {.op = Op::New, .dst = 7},
                     {.op = Op::ConstI32, .dst = 12, .imm = 100},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 7, .c = 12, .imm = 1},
                     {.op = Op::ConstI32, .dst = 12, .imm = 1},
                     {.op = Op::ConstI32, .dst = 13, .imm = 7},
                     {.op = Op::Call, .dst = 9},
                     {.op = Op::ConstI32, .dst = 12, .imm = 3},
                     {.op = Op::ConstI32, .dst = 13, .imm = 11},
                     {.op = Op::Call, .dst = 10, .imm = 1},
                     {.op = Op::ConstI32, .dst = 1},
                     {.op = Op::ConstI32, .dst = 2},
                     {.op = Op::Jmp, .b = 1}}},
                   {"head",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 1, .b = 0},
                     {.op = Op::Br, .a = 5, .b = 2, .c = 3}}},
                   {"body",
                    {{.op = Op::Rem, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 1, .imm = 3},
                     {.op = Op::Call, .dst = 8, .imm = 2},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 8, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 4},
                     {.op = Op::Call, .dst = 11, .imm = 3},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 11, .imm = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 4},
                     {.op = Op::Call, .dst = 4, .imm = 4},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 4},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "make", .args = {12, 13}},
                  {.callee = "make", .args = {12, 13}},
                  {.callee = "guard", .args = {6, 7, 3}, .type_args = {Type::ref_class("Node")}},
                  {.callee = "guard", .args = {9, 10, 3}, .type_args = {Type::ref_class("Exception")}},
                  {.callee = "guard", .args = {1, 3, 3}, .type_args = {Type::i32()}}};
      fn.members = {{.cls = "Node", .field = ""}, {.cls = "Node", .field = "v"}, {.cls = "Boom", .field = "code"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "init_lazy";
      fn.regs = {{"one", Type::i32()}, {"five", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 0, .imm = 1},
                     {.op = Op::ConstI32, .dst = 1, .imm = 5},
                     {.op = Op::Call},
                     {.op = Op::GlobalStore, .mod = kit::test::mod(TypeKind::I32), .a = 0},
                     {.op = Op::Ret}}}};
      fn.calls = {{.callee = "raise", .args = {0, 1}}};
      fn.globals = {{.name = "lazy"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "from_init";
      fn.ret = Type::i32();
      fn.regs = {{"r", Type::i32()}, {"ex", Type::ref_class("Exception")}};
      fn.blocks = {
          {"entry", {{.op = Op::Jmp, .b = 1}}},
          {"try", {{.op = Op::GlobalLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 0}, {.op = Op::Ret, .a = 0}}},
          {"handler",
           {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 0, .a = 1}, {.op = Op::Ret, .a = 0}}}};
      fn.members = {{.cls = "Boom", .field = "code"}};
      fn.globals = {{.name = "lazy"}};
      fn.handlers = {{.start_block = 1, .end_block = 2, .catch_class = "Exception", .handler_block = 2, .ex_reg = 1}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "via";
      fn.num_params = 1;
      fn.regs = {{"e", Type::ref_class("Exception")}};
      fn.blocks = {
          {"entry", {{.op = Op::Jmp, .b = 1}}}, {"try", {{.op = Op::Throw, .a = 0}}}, {"handler", {{.op = Op::Ret}}}};
      fn.handlers = {{.start_block = 1, .end_block = 2, .catch_class = "Other", .handler_block = 2, .ex_reg = 0}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "uncaught";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {
          {"code", Type::i32()}, {"e", Type::ref_class("Exception")}, {"s", Type::ref_string()}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 3, .imm = 1},
                     {.op = Op::Call, .dst = 1},
                     {.op = Op::ConstStr, .dst = 2},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::Ref), .a = 1, .c = 2},
                     {.op = Op::Call, .imm = 1},
                     {.op = Op::ConstI32, .dst = 3},
                     {.op = Op::Ret, .a = 3}}}};
      fn.calls = {{.callee = "make", .args = {3, 0}}, {.callee = "via", .args = {1}}};
      fn.members = {{.cls = "Boom", .field = "message"}};
      fn.strings = {"kaboom"};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "uncaught_bare";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"code", Type::i32()}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 1, .imm = 3},
                     {.op = Op::Call},
                     {.op = Op::ConstI32, .dst = 1},
                     {.op = Op::Ret, .a = 1}}}};
      fn.calls = {{.callee = "raise", .args = {1, 0}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "throw_null";
      fn.ret = Type::i32();
      fn.regs = {{"e", Type::ref_class("Exception")}};
      fn.blocks = {{"entry", {{.op = Op::Throw, .a = 0}}}};
    }
  });
}
