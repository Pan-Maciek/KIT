#pragma once

#include "support/fixture.h"

inline kit::Module kFusedAndCache() {
  using namespace kit;
  return kit::test::fixture([](Module& m) {
    m.classes.push_back({.name = "Pair", .fields = {{"a", Type::i32()}, {"b", Type::ref_class("Pair").or_null()}}});
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "cmp_branches";
      fn.ret = Type::i32();
      fn.num_params = 4;
      fn.regs = {{"x", Type::i32()},
                 {"y", Type::i32()},
                 {"d1", Type::f64()},
                 {"d2", Type::f64()},
                 {"c", Type::bool_()},
                 {"r", Type::i32()},
                 {"l1", Type::i64()},
                 {"l2", Type::i64()},
                 {"p", Type::ref_class("Pair").or_null()},
                 {"q", Type::ref_class("Pair").or_null()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::ConstI32, .dst = 5},
            {.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 0, .b = 1},
            {.op = Op::Br, .a = 4, .b = 1, .c = 2}}},
          {"t_live", {{.op = Op::Br, .a = 4, .b = 3, .c = 19}}},
          {"f_live", {{.op = Op::Br, .a = 4, .b = 19, .c = 4}}},
          {"ok_live1",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 5, .imm = 1},
            {.op = Op::Jmp, .b = 5}}},
          {"ok_live2",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 5, .imm = 2},
            {.op = Op::Jmp, .b = 5}}},
          {"after1", {{.op = Op::Not, .dst = 4, .a = 4}, {.op = Op::Br, .a = 4, .b = 6, .c = 7}}},
          {"inv_t",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 5, .imm = 4},
            {.op = Op::Jmp, .b = 8}}},
          {"inv_f",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 5, .imm = 8},
            {.op = Op::Jmp, .b = 8}}},
          {"after2",
           {{.op = Op::I32ToI64, .dst = 6, .a = 0},
            {.op = Op::I32ToI64, .dst = 7, .a = 1},
            {.op = Op::Ge, .mod = kit::test::mod(TypeKind::I64), .dst = 4, .a = 6, .b = 7},
            {.op = Op::Br, .a = 4, .b = 9, .c = 10}}},
          {"g_t",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 5, .imm = 16},
            {.op = Op::Jmp, .b = 11}}},
          {"g_f",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 5, .imm = 32},
            {.op = Op::Jmp, .b = 11}}},
          {"after3",
           {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::F64), .dst = 4, .a = 2, .b = 3},
            {.op = Op::Br, .a = 4, .b = 12, .c = 13}}},
          {"f_lt",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 5, .imm = 64},
            {.op = Op::Jmp, .b = 16}}},
          {"f_ge",
           {{.op = Op::Ne, .mod = kit::test::mod(TypeKind::F64), .dst = 4, .a = 2, .b = 3},
            {.op = Op::Br, .a = 4, .b = 14, .c = 15}}},
          {"f_ne",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 5, .imm = 128},
            {.op = Op::Jmp, .b = 16}}},
          {"f_eq",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 5, .imm = 256},
            {.op = Op::Jmp, .b = 16}}},
          {"after4",
           {{.op = Op::New, .dst = 8},
            {.op = Op::Mov, .dst = 9, .a = 8},
            {.op = Op::Eq, .mod = kit::test::mod(TypeKind::Ref), .dst = 4, .a = 8, .b = 9},
            {.op = Op::Br, .a = 4, .b = 17, .c = 19}}},
          {"r_eq", {{.op = Op::IsType, .dst = 4, .a = 8}, {.op = Op::Br, .a = 4, .b = 18, .c = 19}}},
          {"is_ok",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 5, .imm = 512},
            {.op = Op::Ret, .a = 5}}},
          {"fail", {{.op = Op::ConstI32, .dst = 5, .imm = -999}, {.op = Op::Ret, .a = 5}}}};
      fn.members = {{.cls = "Pair", .field = ""}};
      fn.type_ops = {Type::ref_class("Pair")};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "cache_stress";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"x", Type::i32()},
                 {"y", Type::i32()},
                 {"v0", Type::i32()},
                 {"v1", Type::i32()},
                 {"v2", Type::i32()},
                 {"v3", Type::i32()},
                 {"v4", Type::i32()},
                 {"v5", Type::i32()},
                 {"v6", Type::i32()},
                 {"v7", Type::i32()},
                 {"v8", Type::i32()},
                 {"v9", Type::i32()},
                 {"v10", Type::i32()},
                 {"v11", Type::i32()},
                 {"l", Type::i64()},
                 {"b", Type::bool_()},
                 {"p", Type::ref_class("Pair").or_null()},
                 {"q", Type::ref_class("Pair").or_null()},
                 {"arr", Type::ref_array(Type::ref_class("Pair").or_null())},
                 {"n", Type::i32()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 0, .imm = 1},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 0, .imm = 2},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 0, .imm = 3},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 0, .imm = 4},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 6, .a = 0, .imm = 5},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 7, .a = 0, .imm = 6},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 8, .a = 0, .imm = 7},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 9, .a = 0, .imm = 8},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 10, .a = 0, .imm = 9},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 11, .a = 0, .imm = 10},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 12, .a = 0, .imm = 11},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 13, .a = 0, .imm = 12},
            {.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 2, .b = 3},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 4, .b = 4},
            {.op = Op::Shl, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 6, .b = 5},
            {.op = Op::Mov, .dst = 13, .a = 12},
            {.op = Op::I32ToI64, .dst = 14, .a = 1},
            {.op = Op::Or, .mod = kit::test::mod(TypeKind::I64), .flags = kImmB, .dst = 14, .a = 14},
            {.op = Op::I64ToI32, .dst = 6, .a = 14},
            {.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .dst = 15, .a = 6, .b = 1},
            {.op = Op::Br, .a = 15, .b = 1, .c = 2}}},
          {"ok",
           {{.op = Op::New, .dst = 16},
            {.op = Op::New, .dst = 17},
            {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 16, .c = 2, .imm = 1},
            {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::Ref), .a = 17, .c = 16, .imm = 2},
            {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::Ref), .dst = 17, .a = 17, .imm = 2},
            {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 17, .imm = 1},
            {.op = Op::ConstI32, .dst = 19, .imm = 2},
            {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::Ref), .dst = 18, .a = 19},
            {.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::Ref), .flags = kImmB, .a = 18, .c = 17},
            {.op = Op::Mov, .dst = 18, .a = 18},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 3},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 4},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 5},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 6},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 7},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 8},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 9},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 10},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 11},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 12},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 13},
            {.op = Op::Ret, .a = 2}}},
          {"bad", {{.op = Op::ConstI32, .dst = 2, .imm = -1}, {.op = Op::Ret, .a = 2}}}};
      fn.members = {{.cls = "Pair", .field = ""}, {.cls = "Pair", .field = "a"}, {.cls = "Pair", .field = "b"}};
      fn.consts = {1099511627776};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "unassigned_zero";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"flag", Type::bool_()}, {"u_i32", Type::i32()},
                 {"u_i64", Type::i64()},  {"u_f64", Type::f64()},
                 {"u_b", Type::bool_()},  {"u_r", Type::ref_class("Pair").or_null()},
                 {"r", Type::i32()},      {"z", Type::ref_class("Pair").or_null()},
                 {"eq", Type::bool_()}};
      fn.blocks = {
          {"entry", {{.op = Op::Br, .a = 0, .b = 1, .c = 2}}},
          {"init_them",
           {{.op = Op::ConstI32, .dst = 1, .imm = 10},
            {.op = Op::ConstI64, .dst = 2},
            {.op = Op::ConstF64, .dst = 3, .imm = 1},
            {.op = Op::ConstBool, .dst = 4, .imm = 1},
            {.op = Op::New, .dst = 5},
            {.op = Op::Jmp, .b = 2}}},
          {"read_them",
           {{.op = Op::I64ToI32, .dst = 6, .a = 2},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 6, .b = 1},
            {.op = Op::Br, .a = 4, .b = 3, .c = 4}}},
          {"yes_b",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 6, .a = 6, .imm = 100},
            {.op = Op::Jmp, .b = 5}}},
          {"no_b", {{.op = Op::Jmp, .b = 5}}},
          {"check_r",
           {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::Ref), .dst = 8, .a = 5, .b = 7},
            {.op = Op::Br, .a = 8, .b = 6, .c = 7}}},
          {"is_null",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 6, .a = 6, .imm = 1000},
            {.op = Op::Ret, .a = 6}}},
          {"not_null",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 6, .a = 6, .imm = 2000},
            {.op = Op::Ret, .a = 6}}}};
      fn.members = {{.cls = "Pair", .field = ""}};
      fn.consts = {20, 4609434218613702656};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "dirty_bounds";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"x", Type::i32()},
                 {"a", Type::ref_array(Type::i32())},
                 {"len", Type::i32()},
                 {"idx", Type::i32()},
                 {"v", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 2, .imm = 3},
                     {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 0, .imm = 4},
                     {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 1, .b = 3},
                     {.op = Op::Ret, .a = 4}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "leaf_fault";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {
          {"p", Type::ref_class("Pair").or_null()}, {"k", Type::i32()}, {"c", Type::bool_()}, {"v", Type::i32()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 1},
            {.op = Op::Br, .a = 2, .b = 1, .c = 2}}},
          {"do_null",
           {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 0}, {.op = Op::Ret, .a = 3}}},
          {"do_div",
           {{.op = Op::Div, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 1},
            {.op = Op::Ret, .a = 3}}}};
      fn.members = {{.cls = "Pair", .field = "a"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "leaf_caller";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"depth", Type::i32()}, {"k", Type::i32()}, {"c", Type::bool_()},
                 {"n", Type::i32()},     {"r", Type::i32()}, {"p", Type::ref_class("Pair").or_null()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 0},
                     {.op = Op::Br, .a = 2, .b = 1, .c = 2}}},
                   {"at_bottom", {{.op = Op::Call, .dst = 4}, {.op = Op::Ret, .a = 4}}},
                   {"recurse",
                    {{.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 0, .imm = 1},
                     {.op = Op::Call, .dst = 4, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 4, .imm = 1},
                     {.op = Op::Ret, .a = 4}}}};
      fn.calls = {{.callee = "leaf_fault", .args = {5, 1}}, {.callee = "leaf_caller", .args = {3, 1}}};
    }
  });
}
