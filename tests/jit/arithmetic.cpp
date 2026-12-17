#include "jit/support.h"

namespace {

const auto kArith = [] {
  return kit::test::fixture([](Module& m) {
    m.classes.push_back({.name = "U",
                         .fields = {{"b", Type::u8()},
                                    {"f", Type::bool_()},
                                    {"i", Type::i32()},
                                    {"l", Type::i64()},
                                    {"d", Type::f64()},
                                    {"s", Type::ref_string().or_null()}}});
    m.globals.push_back({"gb", Type::u8()});
    m.globals.push_back({"gz", Type::bool_()});
    m.globals.push_back({"gi", Type::i32()});
    m.globals.push_back({"gl", Type::i64()});
    m.globals.push_back({"gf", Type::f64()});
    m.globals.push_back({"gs", Type::ref_string().or_null()});
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "i32_ops";
      fn.num_params = 2;
      fn.regs = {{"x", Type::i32()},   {"y", Type::i32()}, {"u64", Type::u64()},
                 {"s64", Type::i64()}, {"r", Type::i32()}, {"b", Type::bool_()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 0, .b = 1},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 4},
            {.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 0, .b = 1},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 4},
            {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 0, .b = 1},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 4},
            {.op = Op::And, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 0, .b = 1},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 4},
            {.op = Op::Or, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 0, .b = 1},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 4},
            {.op = Op::Xor, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 0, .b = 1},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 4},
            {.op = Op::Shl, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 0, .b = 1},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 4},
            {.op = Op::Shr, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 0, .b = 1},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 4},
            {.op = Op::Ushr, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 0, .b = 1},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 4},
            {.op = Op::Neg, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 0},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 4},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 0, .imm = 2147483647},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 4},
            {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 0, .imm = -3},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 4},
            {.op = Op::Shl, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 0, .imm = 33},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 4},
            {.op = Op::Shr, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 0, .imm = 33},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 4},
            {.op = Op::Ushr, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 0, .imm = -1},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 4},
            {.op = Op::Div, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 0, .imm = -1},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 4},
            {.op = Op::Rem, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 0, .imm = -1},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 4},
            {.op = Op::Div, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 0, .imm = 7},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 4},
            {.op = Op::Rem, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 0, .imm = -7},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 4},
            {.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 0, .b = 1},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 5},
            {.op = Op::Le, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 0, .b = 1},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 5},
            {.op = Op::Gt, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 0, .b = 1},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 5},
            {.op = Op::Ge, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 0, .b = 1},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 5},
            {.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 0, .b = 1},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 5},
            {.op = Op::Ne, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 0, .imm = -2147483648},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 5},
            {.op = Op::Hash, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 0},
            {.op = Op::U64ToI64, .dst = 3, .a = 2},
            {.op = Op::I64ToI32, .dst = 4, .a = 3},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 4},
            {.op = Op::Ret}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "i32_div";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"x", Type::i32()}, {"y", Type::i32()}, {"q", Type::i32()}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Div, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 0, .b = 1},
                     {.op = Op::Rem, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 3},
                     {.op = Op::Ret, .a = 2}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "i64_ops";
      fn.num_params = 2;
      fn.regs = {{"x", Type::i64()}, {"y", Type::i64()},   {"u64", Type::u64()}, {"s64", Type::i64()},
                 {"r", Type::i64()}, {"b", Type::bool_()}, {"h", Type::i32()},   {"i", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 4, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I64), .a = 4},
                     {.op = Op::Sub, .mod = kit::test::mod(TypeKind::I64), .dst = 4, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I64), .a = 4},
                     {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I64), .dst = 4, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I64), .a = 4},
                     {.op = Op::And, .mod = kit::test::mod(TypeKind::I64), .dst = 4, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I64), .a = 4},
                     {.op = Op::Or, .mod = kit::test::mod(TypeKind::I64), .dst = 4, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I64), .a = 4},
                     {.op = Op::Xor, .mod = kit::test::mod(TypeKind::I64), .dst = 4, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I64), .a = 4},
                     {.op = Op::Shl, .mod = kit::test::mod(TypeKind::I64), .dst = 4, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I64), .a = 4},
                     {.op = Op::Shr, .mod = kit::test::mod(TypeKind::I64), .dst = 4, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I64), .a = 4},
                     {.op = Op::Ushr, .mod = kit::test::mod(TypeKind::I64), .dst = 4, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I64), .a = 4},
                     {.op = Op::Neg, .mod = kit::test::mod(TypeKind::I64), .dst = 4, .a = 0},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I64), .a = 4},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .flags = kImmB, .dst = 4, .a = 0},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I64), .a = 4},
                     {.op = Op::Xor, .mod = kit::test::mod(TypeKind::I64), .flags = kImmB, .dst = 4, .a = 0, .imm = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I64), .a = 4},
                     {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I64), .flags = kImmB, .dst = 4, .a = 0, .imm = 2},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I64), .a = 4},
                     {.op = Op::Shl, .mod = kit::test::mod(TypeKind::I64), .flags = kImmB, .dst = 4, .a = 0, .imm = 3},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I64), .a = 4},
                     {.op = Op::Ushr, .mod = kit::test::mod(TypeKind::I64), .flags = kImmB, .dst = 4, .a = 0, .imm = 4},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I64), .a = 4},
                     {.op = Op::Div, .mod = kit::test::mod(TypeKind::I64), .flags = kImmB, .dst = 4, .a = 0, .imm = 5},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I64), .a = 4},
                     {.op = Op::Rem, .mod = kit::test::mod(TypeKind::I64), .flags = kImmB, .dst = 4, .a = 0, .imm = 5},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I64), .a = 4},
                     {.op = Op::Div, .mod = kit::test::mod(TypeKind::I64), .flags = kImmB, .dst = 4, .a = 0},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I64), .a = 4},
                     {.op = Op::Lt, .mod = kit::test::mod(TypeKind::I64), .dst = 5, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 5},
                     {.op = Op::Ge, .mod = kit::test::mod(TypeKind::I64), .flags = kImmB, .dst = 5, .a = 0},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 5},
                     {.op = Op::Ne, .mod = kit::test::mod(TypeKind::I64), .dst = 5, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 5},
                     {.op = Op::Hash, .mod = kit::test::mod(TypeKind::I64), .dst = 2, .a = 0},
                     {.op = Op::U64ToI64, .dst = 3, .a = 2},
                     {.op = Op::I64ToI32, .dst = 6, .a = 3},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 6},
                     {.op = Op::I64ToI32, .dst = 7, .a = 0},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 7},
                     {.op = Op::I32ToI64, .dst = 4, .a = 7},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I64), .a = 4},
                     {.op = Op::Ret}}}};
      fn.consts = {81985529216486895, -81985529216486895, 1000003, 65, 127, -1};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "i64_div";
      fn.ret = Type::i64();
      fn.num_params = 2;
      fn.regs = {{"x", Type::i64()}, {"y", Type::i64()}, {"q", Type::i64()}, {"r", Type::i64()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Div, .mod = kit::test::mod(TypeKind::I64), .dst = 2, .a = 0, .b = 1},
                     {.op = Op::Rem, .mod = kit::test::mod(TypeKind::I64), .dst = 3, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I64), .a = 3},
                     {.op = Op::Ret, .a = 2}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "f64_ops";
      fn.num_params = 2;
      fn.regs = {{"x", Type::f64()},   {"y", Type::f64()}, {"u64", Type::u64()},
                 {"s64", Type::i64()}, {"r", Type::f64()}, {"b", Type::bool_()},
                 {"i", Type::i32()},   {"l", Type::i64()}, {"h", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::F64), .dst = 4, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::F64), .a = 4},
                     {.op = Op::Sub, .mod = kit::test::mod(TypeKind::F64), .dst = 4, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::F64), .a = 4},
                     {.op = Op::Mul, .mod = kit::test::mod(TypeKind::F64), .dst = 4, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::F64), .a = 4},
                     {.op = Op::Div, .mod = kit::test::mod(TypeKind::F64), .dst = 4, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::F64), .a = 4},
                     {.op = Op::Rem, .mod = kit::test::mod(TypeKind::F64), .dst = 4, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::F64), .a = 4},
                     {.op = Op::Neg, .mod = kit::test::mod(TypeKind::F64), .dst = 4, .a = 0},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::F64), .a = 4},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::F64), .flags = kImmB, .dst = 4, .a = 0},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::F64), .a = 4},
                     {.op = Op::Rem, .mod = kit::test::mod(TypeKind::F64), .flags = kImmB, .dst = 4, .a = 0, .imm = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::F64), .a = 4},
                     {.op = Op::Eq, .mod = kit::test::mod(TypeKind::F64), .dst = 5, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 5},
                     {.op = Op::Ne, .mod = kit::test::mod(TypeKind::F64), .dst = 5, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 5},
                     {.op = Op::Lt, .mod = kit::test::mod(TypeKind::F64), .dst = 5, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 5},
                     {.op = Op::Le, .mod = kit::test::mod(TypeKind::F64), .dst = 5, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 5},
                     {.op = Op::Gt, .mod = kit::test::mod(TypeKind::F64), .dst = 5, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 5},
                     {.op = Op::Ge, .mod = kit::test::mod(TypeKind::F64), .dst = 5, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 5},
                     {.op = Op::Lt, .mod = kit::test::mod(TypeKind::F64), .flags = kImmB, .dst = 5, .a = 0, .imm = 2},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 5},
                     {.op = Op::Ne, .mod = kit::test::mod(TypeKind::F64), .flags = kImmB, .dst = 5, .a = 0, .imm = 2},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 5},
                     {.op = Op::Eq, .mod = kit::test::mod(TypeKind::F64), .dst = 5, .a = 0, .b = 0},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 5},
                     {.op = Op::F64ToI32, .dst = 6, .a = 0},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 6},
                     {.op = Op::F64ToI32, .dst = 6, .a = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 6},
                     {.op = Op::F64ToI64, .dst = 7, .a = 0},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I64), .a = 7},
                     {.op = Op::F64ToI64, .dst = 7, .a = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I64), .a = 7},
                     {.op = Op::Hash, .mod = kit::test::mod(TypeKind::F64), .dst = 2, .a = 0},
                     {.op = Op::U64ToI64, .dst = 3, .a = 2},
                     {.op = Op::I64ToI32, .dst = 8, .a = 3},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 8},
                     {.op = Op::I32ToF64, .dst = 4, .a = 6},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::F64), .a = 4},
                     {.op = Op::I64ToF64, .dst = 4, .a = 7},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::F64), .a = 4},
                     {.op = Op::Ret}}}};
      fn.consts = {4609434218613702656, -4610560118520545280, 9221120237041090560};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "bool_ops";
      fn.num_params = 2;
      fn.regs = {{"x", Type::bool_()}, {"y", Type::bool_()}, {"u64", Type::u64()},
                 {"s64", Type::i64()}, {"r", Type::bool_()}, {"h", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Not, .dst = 4, .a = 0},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 4},
                     {.op = Op::And, .mod = kit::test::mod(TypeKind::Bool), .dst = 4, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 4},
                     {.op = Op::Or, .mod = kit::test::mod(TypeKind::Bool), .dst = 4, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 4},
                     {.op = Op::Xor, .mod = kit::test::mod(TypeKind::Bool), .dst = 4, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 4},
                     {.op = Op::Xor, .mod = kit::test::mod(TypeKind::Bool), .flags = kImmB, .dst = 4, .a = 0, .imm = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 4},
                     {.op = Op::Eq, .mod = kit::test::mod(TypeKind::Bool), .dst = 4, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 4},
                     {.op = Op::Ne, .mod = kit::test::mod(TypeKind::Bool), .dst = 4, .a = 0, .b = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 4},
                     {.op = Op::Hash, .mod = kit::test::mod(TypeKind::Bool), .dst = 2, .a = 0},
                     {.op = Op::U64ToI64, .dst = 3, .a = 2},
                     {.op = Op::I64ToI32, .dst = 5, .a = 3},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 5},
                     {.op = Op::Br, .a = 0, .b = 1, .c = 2}}},
                   {"yes", {{.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 0}, {.op = Op::Ret}}},
                   {"no", {{.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 1}, {.op = Op::Ret}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "storage";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"x", Type::i32()},
                 {"u", Type::ref_class("U")},
                 {"a", Type::ref_array(Type::u8())},
                 {"r", Type::i32()},
                 {"n", Type::i32()},
                 {"t", Type::bool_()},
                 {"l", Type::i64()},
                 {"d", Type::f64()},
                 {"s", Type::ref_string().or_null()},
                 {"sum", Type::i32()},
                 {"fa", Type::ref_array(Type::f64())},
                 {"la", Type::ref_array(Type::i64())},
                 {"ba", Type::ref_array(Type::bool_())},
                 {"ia", Type::ref_array(Type::i32())},
                 {"sa", Type::ref_array(Type::ref_string().or_null())}};
      fn.blocks = {
          {"entry",
           {{.op = Op::New, .dst = 1},
            {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::U8), .a = 1, .c = 0, .imm = 1},
            {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::U8), .dst = 3, .a = 1, .imm = 1},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 3},
            {.op = Op::ConstI32, .dst = 4, .imm = 4},
            {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::U8), .dst = 2, .a = 4},
            {.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::U8), .flags = kImmB, .a = 2, .c = 0, .imm = 1},
            {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::U8), .flags = kImmB, .dst = 3, .a = 2, .imm = 1},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 3},
            {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::U8), .flags = kImmB, .dst = 3, .a = 2},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 3},
            {.op = Op::GlobalStore, .mod = kit::test::mod(TypeKind::U8), .a = 0},
            {.op = Op::GlobalLoad, .mod = kit::test::mod(TypeKind::U8), .dst = 3},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 3},
            {.op = Op::Gt, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 0, .imm = 100},
            {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::Bool), .a = 1, .c = 5, .imm = 2},
            {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::Bool), .dst = 5, .a = 1, .imm = 2},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 5},
            {.op = Op::GlobalStore, .mod = kit::test::mod(TypeKind::Bool), .a = 5, .imm = 1},
            {.op = Op::GlobalLoad, .mod = kit::test::mod(TypeKind::Bool), .dst = 5, .imm = 1},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 5},
            {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::Bool), .dst = 12, .a = 4},
            {.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::Bool), .a = 12, .b = 4, .c = 5},
            {.op = Op::Ret, .a = 3}}}};
      fn.members = {{.cls = "U", .field = ""}, {.cls = "U", .field = "b"}, {.cls = "U", .field = "f"}};
      fn.globals = {{.name = "gb"}, {.name = "gz"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "storage2";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"x", Type::i32()},
                 {"u", Type::ref_class("U")},
                 {"r", Type::i32()},
                 {"n", Type::i32()},
                 {"l", Type::i64()},
                 {"d", Type::f64()},
                 {"s", Type::ref_string().or_null()},
                 {"fa", Type::ref_array(Type::f64())},
                 {"la", Type::ref_array(Type::i64())},
                 {"ia", Type::ref_array(Type::i32())},
                 {"sa", Type::ref_array(Type::ref_string().or_null())},
                 {"i", Type::i32()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::New, .dst = 1},
            {.op = Op::I32ToI64, .dst = 4, .a = 0},
            {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I64), .flags = kImmB, .dst = 4, .a = 4},
            {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I64), .a = 1, .c = 4, .imm = 1},
            {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I64), .dst = 4, .a = 1, .imm = 1},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I64), .a = 4},
            {.op = Op::I64ToF64, .dst = 5, .a = 4},
            {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::F64), .a = 1, .c = 5, .imm = 2},
            {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::F64), .dst = 5, .a = 1, .imm = 2},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::F64), .a = 5},
            {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 1, .c = 0, .imm = 3},
            {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 1, .imm = 3},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 2},
            {.op = Op::ConstStr, .dst = 6},
            {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::Ref), .a = 1, .c = 6, .imm = 4},
            {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::Ref), .dst = 6, .a = 1, .imm = 4},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::Ref), .a = 6},
            {.op = Op::StringLen, .dst = 2, .a = 6},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 2},
            {.op = Op::GlobalStore, .mod = kit::test::mod(TypeKind::I32), .a = 0},
            {.op = Op::GlobalStore, .mod = kit::test::mod(TypeKind::I64), .a = 4, .imm = 1},
            {.op = Op::GlobalStore, .mod = kit::test::mod(TypeKind::F64), .a = 5, .imm = 2},
            {.op = Op::GlobalStore, .mod = kit::test::mod(TypeKind::Ref), .a = 6, .imm = 3},
            {.op = Op::GlobalLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 2},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 2},
            {.op = Op::GlobalLoad, .mod = kit::test::mod(TypeKind::I64), .dst = 4, .imm = 1},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I64), .a = 4},
            {.op = Op::GlobalLoad, .mod = kit::test::mod(TypeKind::F64), .dst = 5, .imm = 2},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::F64), .a = 5},
            {.op = Op::GlobalLoad, .mod = kit::test::mod(TypeKind::Ref), .dst = 6, .imm = 3},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::Ref), .a = 6},
            {.op = Op::ConstI32, .dst = 3, .imm = 3},
            {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::F64), .dst = 7, .a = 3},
            {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::I64), .dst = 8, .a = 3},
            {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::I32), .dst = 9, .a = 3},
            {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::Ref), .dst = 10, .a = 3},
            {.op = Op::ConstI32, .dst = 11, .imm = 2},
            {.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::F64), .a = 7, .b = 11, .c = 5},
            {.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::I64), .a = 8, .b = 11, .c = 4},
            {.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::I32), .a = 9, .b = 11, .c = 0},
            {.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::Ref), .a = 10, .b = 11, .c = 6},
            {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::F64), .dst = 5, .a = 7, .b = 11},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::F64), .a = 5},
            {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I64), .flags = kImmB, .dst = 4, .a = 8, .imm = 2},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I64), .a = 4},
            {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 9, .b = 11},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 2},
            {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::Ref), .dst = 6, .a = 10, .b = 11},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::Ref), .a = 6},
            {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::Ref), .flags = kImmB, .dst = 6, .a = 10},
            {.op = Op::Print, .mod = kit::test::mod(TypeKind::Ref), .a = 6},
            {.op = Op::ArrayLen, .dst = 2, .a = 10},
            {.op = Op::Ret, .a = 2}}}};
      fn.members = {{.cls = "U", .field = ""},
                    {.cls = "U", .field = "l"},
                    {.cls = "U", .field = "d"},
                    {.cls = "U", .field = "i"},
                    {.cls = "U", .field = "s"}};
      fn.globals = {{.name = "gi"}, {.name = "gl"}, {.name = "gf"}, {.name = "gs"}};
      fn.strings = {"héllo"};
      fn.consts = {3000000000};
    }
  });
};

}  // namespace

TEST(jit_i32) {
  Module m = kArith();
  constexpr int32_t kMin = std::numeric_limits<int32_t>::min(), kMax = std::numeric_limits<int32_t>::max();
  for (auto [x, y] : std::vector<std::pair<int32_t, int32_t>>{
           {kMax, 1}, {kMin, -1}, {-7, 2}, {7, -2}, {1, 33}, {-1, 63}, {-1, -1}, {5, 0}, {kMin, kMin}, {12345, 31}}) {
    same(m, "i32_ops", {Value::of_i32(x), Value::of_i32(y)});
    same(m, "i32_div", {Value::of_i32(x), Value::of_i32(y)});
  }
  Outcome o = same(m, "i32_div", {Value::of_i32(kMin), Value::of_i32(-1)});
  CHECK_EQ(o.value.as_i32(), kMin);
  CHECK_EQ(o.out, "0\n");
  o = same(m, "i32_div", {Value::of_i32(1), Value::of_i32(0)});
  CHECK_EQ(o.error, "division by zero\n  at i32_div (block 'entry')");
  o = same(m, "i32_ops", {Value::of_i32(1), Value::of_i32(33)});
  CHECK(o.out.starts_with("34\n-32\n33\n1\n33\n32\n2\n0\n0\n-1\n-2147483648\n-3\n2\n0\n0\n-1\n0\n0\n1\n"));
}

// Division, remainder and multiplication by constants are strength-reduced (shifts, magic numbers, lea).
// Every function is generated, run on edge values and random ones and compared with C++ arithmetic.
TEST(jit_const_arith) {
  const std::vector<int64_t> divs = {2,
                                     3,
                                     4,
                                     5,
                                     6,
                                     7,
                                     8,
                                     9,
                                     10,
                                     11,
                                     12,
                                     16,
                                     25,
                                     100,
                                     125,
                                     641,
                                     1000,
                                     1024,
                                     65535,
                                     65536,
                                     -2,
                                     -3,
                                     -4,
                                     -5,
                                     -7,
                                     -8,
                                     -10,
                                     -1024,
                                     -1000000,
                                     1000000007,
                                     (int64_t{1} << 30),
                                     -(int64_t{1} << 30),
                                     2147483647,
                                     -2147483647,
                                     1,
                                     -1};
  const std::vector<int64_t> divs64 = {(int64_t{1} << 31),
                                       (int64_t{1} << 40),
                                       -(int64_t{1} << 40),
                                       3000000000,
                                       -3000000000,
                                       (int64_t{1} << 62),
                                       -(int64_t{1} << 62),
                                       1000000000000,
                                       6700417,
                                       9223372036854775807,
                                       -9223372036854775807,
                                       641,
                                       7};
  const std::vector<int64_t> divsu32 = {2147483648, 2147483649, 3000000000, 4000000000, 4294967295,
                                        4294967294, 641,        7,          3};
  const std::vector<int64_t> muls = {0, 1, 2, 3, 4, 5, 8, 9, 16, 7, 10, -1, -2, -3, 1 << 30, 100000, 2147483647};
  const std::vector<int64_t> mul64 = {int64_t{1} << 40, int64_t{1} << 62, 3, 5, 9, 81985529216486895, -5};
  Module m;
  struct Case {
    std::string name;
    char kind;
    int64_t c;
    bool wide;
    bool uns;
  };
  std::vector<Case> cases;
  auto add_fn = [&](const std::string& name, const std::string& ty, const std::string& op, int64_t c, bool uns,
                    bool wide) {
    const Type st = wide ? Type::i64() : Type::i32();
    const Type t = uns ? (wide ? Type::u64() : Type::u32()) : st;
    auto& fn = m.functions.emplace_back();
    fn.name = name;
    fn.ret = st;
    fn.num_params = 1;
    fn.regs = {{"x", st}, {"u", t}, {"r", t}, {"o", st}};
    auto& code = fn.blocks.emplace_back("entry", std::vector<Instr>{}).instrs;
    code.push_back({.op = uns ? (wide ? Op::I64ToU64 : Op::I32ToU32) : Op::Mov, .dst = 1, .a = 0});
    auto decoded = op_from_name(op + "." + ty);
    REQUIRE(decoded.has_value());
    code.push_back({.op = decoded->op,
                    .mod = kit::test::mod(t.kind),
                    .flags = kImmB,
                    .dst = 2,
                    .a = 1,
                    .imm = wide ? fn.add_const(c) : static_cast<int32_t>(c)});
    if (uns) code.push_back({.op = wide ? Op::U64ToI64 : Op::U32ToI32, .dst = 3, .a = 2});
    code.push_back({.op = Op::Ret, .a = static_cast<Reg>(uns ? 3 : 2)});
  };
  int n = 0;
  auto gen = [&](const std::vector<int64_t>& ds, bool wide, bool uns) {
    for (int64_t c : ds)
      for (const char* op : {"div", "rem"}) {
        std::string name = std::format("f{}", n++);
        add_fn(name, wide ? (uns ? "u64" : "i64") : (uns ? "u32" : "i32"), op, c, uns, wide);
        cases.push_back({name, op[0], c, wide, uns});
      }
  };
  gen(divs, false, false);
  gen(divs, true, false);
  gen(divs64, true, false);
  gen(divs, false, true);  // negative divisors as unsigned: large values (-1 = 0xffffffff)
  gen(divsu32, false, true);
  gen(divs, true, true);
  gen({4611686018427387904, 3, 7, 10, 641, 1000000007, 1, -1, -3, std::numeric_limits<int64_t>::min()}, true, true);
  for (int64_t c : muls) {
    for (bool wide : {false, true}) {
      std::string name = std::format("f{}", n++);
      add_fn(name, wide ? "i64" : "i32", "mul", c, false, wide);
      cases.push_back({name, 'm', c, wide, false});
      name = std::format("f{}", n++);
      add_fn(name, wide ? "i64" : "i32", "add", c, false, wide);
      cases.push_back({name, 'a', c, wide, false});
      name = std::format("f{}", n++);
      add_fn(name, wide ? "i64" : "i32", "sub", c, false, wide);
      cases.push_back({name, 's', c, wide, false});
    }
  }
  for (int64_t c : mul64) {
    std::string name = std::format("f{}", n++);
    add_fn(name, "i64", "mul", c, false, true);
    cases.push_back({name, 'm', c, true, false});
    name = std::format("f{}", n++);
    add_fn(name, "i64", "add", c, false, true);
    cases.push_back({name, 'a', c, true, false});
  }
  REQUIRE(link_module(m).has_value());
  Vm vm(m, {}, JitOptions{});
  std::vector<int64_t> xs = {0,
                             1,
                             -1,
                             2,
                             -2,
                             3,
                             7,
                             -7,
                             100,
                             -100,
                             1000,
                             65535,
                             65536,
                             2147483647,
                             -2147483647,
                             -2147483647 - 1,
                             2147483648LL,
                             4294967295LL,
                             4294967296LL,
                             1234567890123LL,
                             std::numeric_limits<int64_t>::max(),
                             std::numeric_limits<int64_t>::min(),
                             std::numeric_limits<int64_t>::min() + 1};
  uint64_t seed = 88172645463325252ull;
  for (int i = 0; i < 40; ++i) {
    seed ^= seed << 13, seed ^= seed >> 7, seed ^= seed << 17;
    xs.push_back(static_cast<int64_t>(seed >> (i % 40)));
    xs.push_back(-static_cast<int64_t>(seed >> (i % 50)));
  }
  int bad = 0;
  for (const Case& cs : cases) {
    for (int64_t x : xs) {
      auto r = vm.call(std::string_view(cs.name),
                       std::vector<Value>{cs.wide ? Value::of_i64(x) : Value::of_i32(static_cast<int32_t>(x))});
      REQUIRE(r.has_value());
      const int64_t got = cs.wide ? r->as_i64() : r->as_i32();
      int64_t want;
      if (cs.wide) {
        const uint64_t ux = static_cast<uint64_t>(x), uc = static_cast<uint64_t>(cs.c);
        switch (cs.kind) {
          case 'm':
            want = static_cast<int64_t>(ux * uc);
            break;
          case 'a':
            want = static_cast<int64_t>(ux + uc);
            break;
          case 's':
            want = static_cast<int64_t>(ux - uc);
            break;
          case 'd':
            want = cs.uns ? static_cast<int64_t>(ux / uc) : (cs.c == -1 ? static_cast<int64_t>(0 - ux) : x / cs.c);
            break;
          default:
            want = cs.uns ? static_cast<int64_t>(ux % uc) : (cs.c == -1 ? 0 : x % cs.c);
        }
      } else {
        const auto x32 = static_cast<int32_t>(x);
        const auto ux = static_cast<uint32_t>(x32), uc = static_cast<uint32_t>(cs.c);
        const auto sc = static_cast<int32_t>(uc);
        switch (cs.kind) {
          case 'm':
            want = static_cast<int32_t>(ux * uc);
            break;
          case 'a':
            want = static_cast<int32_t>(ux + uc);
            break;
          case 's':
            want = static_cast<int32_t>(ux - uc);
            break;
          case 'd':
            want = cs.uns ? static_cast<int32_t>(ux / uc) : (sc == -1 ? static_cast<int32_t>(0 - ux) : x32 / sc);
            break;
          default:
            want = cs.uns ? static_cast<int32_t>(ux % uc) : (sc == -1 ? 0 : x32 % sc);
        }
      }
      if (got != want && bad++ < 20)
        std::println(stderr, "  {} {} {} {}{}: x={} got {} want {}", cs.wide ? "i64" : "i32", cs.uns ? "u" : "s",
                     cs.kind, cs.c, "", x, got, want);
    }
  }
  CHECK_EQ(bad, 0);
}

TEST(jit_i64) {
  Module m = kArith();
  constexpr int64_t kMin = std::numeric_limits<int64_t>::min(), kMax = std::numeric_limits<int64_t>::max();
  for (auto [x, y] : std::vector<std::pair<int64_t, int64_t>>{{kMax, 1},
                                                              {kMin, -1},
                                                              {-7, 2},
                                                              {1, 65},
                                                              {-1, 127},
                                                              {5, 0},
                                                              {81985529216486895, 81985529216486895},
                                                              {int64_t{1} << 40, -3}}) {
    same(m, "i64_ops", {Value::of_i64(x), Value::of_i64(y)});
    same(m, "i64_div", {Value::of_i64(x), Value::of_i64(y)});
  }
  CHECK_EQ(same(m, "i64_div", {Value::of_i64(kMin), Value::of_i64(-1)}).value.as_i64(), kMin);
}

TEST(jit_f64) {
  Module m = kArith();
  constexpr double kNan = std::numeric_limits<double>::quiet_NaN(), kInf = std::numeric_limits<double>::infinity();
  for (auto [x, y] : std::vector<std::pair<double, double>>{{1.5, 2.25},
                                                            {kNan, 1},
                                                            {1, kNan},
                                                            {1e10, -1e10},
                                                            {-0.0, 0.0},
                                                            {2147483647.9, -2147483648.9},
                                                            {2147483648.0, -2147483649.0},
                                                            {kInf, -kInf},
                                                            {9.3e18, -9.3e18},
                                                            {-7.5, 7.5}}) {
    same(m, "f64_ops", {Value::of_f64(x), Value::of_f64(y)});
  }
  Outcome o = same(m, "f64_ops", {Value::of_f64(kNan), Value::of_f64(1e10)});
  // f64.to.i32 / f64.to.i64 of NaN are 0 and saturate.
  CHECK(o.out.find("\n0\n2147483647\n0\n10000000000\n") != std::string::npos);
}

TEST(jit_bool_and_storage) {
  Module m = kArith();
  for (bool x : {false, true})
    for (bool y : {false, true}) same(m, "bool_ops", {Value::of_bool(x), Value::of_bool(y)});
  Outcome o = same(m, "storage", {Value::of_i32(300)});
  CHECK_EQ(o.out, "44\n44\n0\n44\ntrue\ntrue\n");
  CHECK_EQ(o.error, "array index 4 out of bounds for length 4\n  at storage (block 'entry')");
  o = same(m, "storage", {Value::of_i32(-1)});
  CHECK(o.out.starts_with("255\n255\n0\n255\nfalse\n"));
  o = same(m, "storage2", {Value::of_i32(-7)});
  CHECK(o.ok);
  CHECK_EQ(o.value.as_i32(), 3);
  CHECK(o.out.starts_with("-21000000000\n-2.1e+10\n-7\nhéllo\n6\n"));
  CHECK(o.out.ends_with("héllo\nnull\n"));
  same(m, "storage2", {Value::of_i32(9)}, Cfg{.heap = HeapOptions{.initial_size = 4096, .stress = true}});
}
