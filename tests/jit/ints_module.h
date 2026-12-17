#pragma once

#include "support/fixture.h"

inline kit::Module kInts() {
  using namespace kit;
  return kit::test::fixture([](Module& m) {
    m.classes.push_back(
        {.name = "Any",
         .fields = {},
         .is_interface = true,
         .vdecls = {{.name = "equals", .params = {Type::ref_class("Any")}, .ret = Type::bool_(), .impl = "Any.equals"},
                    {.name = "hashCode", .params = {}, .ret = Type::u64(), .impl = "Any.hashCode"}}});
    m.classes.push_back({.name = "All",
                         .fields = {{"a", Type::i8()},
                                    {"b", Type::u8()},
                                    {"c", Type::i16()},
                                    {"d", Type::u16()},
                                    {"e", Type::u32()},
                                    {"f", Type::u64()},
                                    {"g", Type::char_()}},
                         .iface_impls = {{.iface = "Any"}}});
    m.globals.push_back({"ga", Type::i8()});
    m.globals.push_back({"gb", Type::u8()});
    m.globals.push_back({"gc", Type::i16()});
    m.globals.push_back({"gd", Type::u16()});
    m.globals.push_back({"ge", Type::u32()});
    m.globals.push_back({"gf", Type::u64()});
    m.globals.push_back({"gg", Type::char_()});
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
      fn.name = "last";
      fn.ret = Type::param("T", 0);
      fn.num_params = 2;
      fn.type_params = {{.name = "T", .bound = Type::void_()}};
      fn.regs = {{"v", Type::param("T", 0)},
                 {"n", Type::i32()},
                 {"u64", Type::u64()},
                 {"s64", Type::i64()},
                 {"a", Type::ref_array(Type::param("T", 0))},
                 {"i", Type::i32()},
                 {"r", Type::param("T", 0)},
                 {"h", Type::i32()},
                 {"eq", Type::bool_()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::Param), .dst = 4, .a = 1},
                     {.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 1, .imm = 1},
                     {.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::Param), .a = 4, .b = 5, .c = 0},
                     {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::Param), .dst = 6, .a = 4, .b = 5},
                     {.op = Op::CallT, .dst = 2},
                     {.op = Op::U64ToI64, .dst = 3, .a = 2},
                     {.op = Op::I64ToI32, .dst = 7, .a = 3},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 7},
                     {.op = Op::CallT, .dst = 8, .imm = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 8},
                     {.op = Op::Ret, .a = 6}}}};
      fn.calls = {{.callee = "Any", .args = {6}, .method = "hashCode"},
                  {.callee = "Any", .args = {6, 0}, .method = "equals"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "ints";
      fn.num_params = 1;
      fn.regs = {{"x", Type::i32()},
                 {"o", Type::ref_class("All")},
                 {"a", Type::i8()},
                 {"b", Type::u8()},
                 {"c", Type::i16()},
                 {"d", Type::u16()},
                 {"e", Type::u32()},
                 {"f", Type::u64()},
                 {"g", Type::char_()},
                 {"w", Type::i64()},
                 {"i", Type::i32()},
                 {"aa", Type::ref_array(Type::i8())},
                 {"ab", Type::ref_array(Type::u8())},
                 {"ac", Type::ref_array(Type::i16())},
                 {"ad", Type::ref_array(Type::u16())},
                 {"ag", Type::ref_array(Type::char_())},
                 {"ae", Type::ref_array(Type::u32())},
                 {"af", Type::ref_array(Type::u64())}};
      fn.blocks = {
          {"entry",
           {{.op = Op::I32ToI8, .dst = 2, .a = 0},
            {.op = Op::I32ToU8, .dst = 3, .a = 0},
            {.op = Op::I32ToI16, .dst = 4, .a = 0},
            {.op = Op::I32ToU16, .dst = 5, .a = 0},
            {.op = Op::I32ToU32, .dst = 6, .a = 0},
            {.op = Op::I32ToChar, .dst = 8, .a = 0},
            {.op = Op::I32ToI64, .dst = 9, .a = 0},
            {.op = Op::I64ToU64, .dst = 7, .a = 9},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 2},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 3},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 4},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 5},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 8},
            {.op = Op::New, .dst = 1},
            {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I8), .a = 1, .c = 0, .imm = 1},
            {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::U8), .a = 1, .c = 0, .imm = 2},
            {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I16), .a = 1, .c = 0, .imm = 3},
            {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::U16), .a = 1, .c = 0, .imm = 4},
            {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 1, .c = 6, .imm = 5},
            {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I64), .a = 1, .c = 7, .imm = 6},
            {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 1, .c = 8, .imm = 7},
            {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I8), .dst = 2, .a = 1, .imm = 1},
            {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::U8), .dst = 3, .a = 1, .imm = 2},
            {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I16), .dst = 4, .a = 1, .imm = 3},
            {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::U16), .dst = 5, .a = 1, .imm = 4},
            {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 1, .imm = 5},
            {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I64), .dst = 7, .a = 1, .imm = 6},
            {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 8, .a = 1, .imm = 7},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 2},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 3},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 4},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 5},
            {.op = Op::U32ToI32, .dst = 10, .a = 6},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 10},
            {.op = Op::U64ToI64, .dst = 9, .a = 7},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I64), .a = 9},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 8},
            {.op = Op::GlobalStore, .mod = kit::test::mod(TypeKind::I8), .a = 0},
            {.op = Op::GlobalStore, .mod = kit::test::mod(TypeKind::U8), .a = 0, .imm = 1},
            {.op = Op::GlobalStore, .mod = kit::test::mod(TypeKind::I16), .a = 0, .imm = 2},
            {.op = Op::GlobalStore, .mod = kit::test::mod(TypeKind::U16), .a = 0, .imm = 3},
            {.op = Op::GlobalStore, .mod = kit::test::mod(TypeKind::I32), .a = 6, .imm = 4},
            {.op = Op::GlobalStore, .mod = kit::test::mod(TypeKind::I64), .a = 7, .imm = 5},
            {.op = Op::GlobalStore, .mod = kit::test::mod(TypeKind::I32), .a = 8, .imm = 6},
            {.op = Op::GlobalLoad, .mod = kit::test::mod(TypeKind::I8), .dst = 2},
            {.op = Op::GlobalLoad, .mod = kit::test::mod(TypeKind::U8), .dst = 3, .imm = 1},
            {.op = Op::GlobalLoad, .mod = kit::test::mod(TypeKind::I16), .dst = 4, .imm = 2},
            {.op = Op::GlobalLoad, .mod = kit::test::mod(TypeKind::U16), .dst = 5, .imm = 3},
            {.op = Op::GlobalLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .imm = 4},
            {.op = Op::GlobalLoad, .mod = kit::test::mod(TypeKind::I64), .dst = 7, .imm = 5},
            {.op = Op::GlobalLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 8, .imm = 6},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 2},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 3},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 4},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 5},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 8},
            {.op = Op::ConstI32, .dst = 10, .imm = 3},
            {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::I8), .dst = 11, .a = 10},
            {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::U8), .dst = 12, .a = 10},
            {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::I16), .dst = 13, .a = 10},
            {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::U16), .dst = 14, .a = 10},
            {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::I32), .dst = 16, .a = 10},
            {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::I64), .dst = 17, .a = 10},
            {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::I32), .dst = 15, .a = 10},
            {.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::I8), .flags = kImmB, .a = 11, .c = 0, .imm = 2},
            {.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::U8), .flags = kImmB, .a = 12, .c = 0, .imm = 2},
            {.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::I16), .flags = kImmB, .a = 13, .c = 0, .imm = 2},
            {.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::U16), .flags = kImmB, .a = 14, .c = 0, .imm = 2},
            {.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .a = 16, .c = 6, .imm = 2},
            {.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::I64), .flags = kImmB, .a = 17, .c = 7, .imm = 2},
            {.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .a = 15, .c = 8, .imm = 2},
            {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I8), .flags = kImmB, .dst = 2, .a = 11, .imm = 2},
            {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::U8), .flags = kImmB, .dst = 3, .a = 12, .imm = 2},
            {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I16), .flags = kImmB, .dst = 4, .a = 13, .imm = 2},
            {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::U16), .flags = kImmB, .dst = 5, .a = 14, .imm = 2},
            {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 6, .a = 16, .imm = 2},
            {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I64), .flags = kImmB, .dst = 7, .a = 17, .imm = 2},
            {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 8, .a = 15, .imm = 2},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 10, .a = 2, .b = 3},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 10, .a = 10, .b = 4},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 10, .a = 10, .b = 5},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 10},
            {.op = Op::ConstI32, .dst = 10, .imm = 9},
            {.op = Op::Call, .dst = 2},
            {.op = Op::Call, .dst = 3, .imm = 1},
            {.op = Op::Call, .dst = 4, .imm = 2},
            {.op = Op::Call, .dst = 5, .imm = 3},
            {.op = Op::Call, .dst = 6, .imm = 4},
            {.op = Op::Call, .dst = 7, .imm = 5},
            {.op = Op::Call, .dst = 8, .imm = 6},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 2},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 5},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 8},
            {.op = Op::Ret}}}};
      fn.calls = {{.callee = "last", .args = {2, 10}, .type_args = {Type::i8()}},
                  {.callee = "last", .args = {3, 10}, .type_args = {Type::u8()}},
                  {.callee = "last", .args = {4, 10}, .type_args = {Type::i16()}},
                  {.callee = "last", .args = {5, 10}, .type_args = {Type::u16()}},
                  {.callee = "last", .args = {6, 10}, .type_args = {Type::u32()}},
                  {.callee = "last", .args = {7, 10}, .type_args = {Type::u64()}},
                  {.callee = "last", .args = {8, 10}, .type_args = {Type::char_()}}};
      fn.members = {{.cls = "All", .field = ""},  {.cls = "All", .field = "a"}, {.cls = "All", .field = "b"},
                    {.cls = "All", .field = "c"}, {.cls = "All", .field = "d"}, {.cls = "All", .field = "e"},
                    {.cls = "All", .field = "f"}, {.cls = "All", .field = "g"}};
      fn.globals = {{.name = "ga"}, {.name = "gb"}, {.name = "gc"}, {.name = "gd"},
                    {.name = "ge"}, {.name = "gf"}, {.name = "gg"}};
    }
  });
}
