#pragma once

// Hand-written generic IR (docs/internals/ir.md "Generics") shared by the generics
// tests: running, GC stress, tiering and precompilation.

#include "support/fixture.h"

namespace kit::test {

inline kit::Module kGenerics() {
  using namespace kit;
  return kit::test::fixture([](Module& m) {
    m.classes.push_back({.name = "Obj", .fields = {}, .is_interface = true});
    m.classes.push_back({.name = "Getter",
                         .fields = {},
                         .is_interface = true,
                         .vdecls = {{.name = "get", .params = {}, .ret = Type::param("T", 0), .impl = ""}},
                         .type_params = {{.name = "T", .bound = Type::void_()}}});
    m.classes.push_back({.name = "Box",
                         .fields = {{"value", Type::param("T", 0)}},
                         .iface_impls = {{.iface = "Obj"},
                                         {.iface = "Getter",
                                          .iface_args = {Type::param("T", 0)},
                                          .entries = {{.name = "get", .sig = "[]", .impl = "Box.get"}}}},
                         .type_params = {{.name = "T", .bound = Type::void_()}}});
    m.classes.push_back({.name = "IntBox",
                         .fields = {{"value", Type::i32()}, {"extra", Type::i32()}},
                         .iface_impls = {{.iface = "Obj"},
                                         {.iface = "Getter",
                                          .iface_args = {Type::i32()},
                                          .entries = {{.name = "get", .sig = "[]", .impl = "IntBox.get"}}}}});
    m.classes.push_back(
        {.name = "Pair",
         .fields = {{"value", Type::param("A", 0)}, {"second", Type::param("B", 1)}},
         .iface_impls = {{.iface = "Obj"},
                         {.iface = "Getter",
                          .iface_args = {Type::param("A", 0)},
                          .entries = {{.name = "get", .sig = "[]", .impl = "Pair.get"}}}},
         .type_params = {{.name = "A", .bound = Type::void_()}, {.name = "B", .bound = Type::void_()}}});
    m.classes.push_back({.name = "Vec",
                         .fields = {{"data", Type::ref_array(Type::param("T", 0))}, {"size", Type::i32()}},
                         .type_params = {{.name = "T", .bound = Type::void_()}}});
    m.classes.push_back(
        {.name = "Node", .fields = {{"next", Type::ref_class("Node").or_null()}, {"value", Type::i32()}}});
    m.classes.push_back({.name = "Opt",
                         .fields = {{"v", Type::param("T", 0).or_null()}},
                         .type_params = {{.name = "T", .bound = Type::void_()}}});
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Box.get";
      fn.ret = Type::param("T", 0);
      fn.num_params = 1;
      fn.type_params = {{.name = "T", .bound = Type::void_()}};
      fn.num_this_tparams = 1;
      fn.regs = {{"this", Type::ref_class("Box", std::vector<Type>{Type::param("T", 0)})}, {"v", Type::param("T", 0)}};
      fn.blocks = {
          {"entry",
           {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::Param), .dst = 1, .a = 0}, {.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "Box", .field = "value", .type_args = {Type::param("T", 0)}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Box.make";
      fn.ret = Type::ref_class("Box", std::vector<Type>{Type::param("T", 0)});
      fn.num_params = 1;
      fn.type_params = {{.name = "T", .bound = Type::void_()}};
      fn.regs = {{"v", Type::param("T", 0)}, {"b", Type::ref_class("Box", std::vector<Type>{Type::param("T", 0)})}};
      fn.blocks = {{"entry",
                    {{.op = Op::New, .dst = 1},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::Param), .a = 1, .c = 0, .imm = 1},
                     {.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "Box", .field = "", .type_args = {Type::param("T", 0)}},
                    {.cls = "Box", .field = "value", .type_args = {Type::param("T", 0)}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Pair.get";
      fn.ret = Type::param("A", 0);
      fn.num_params = 1;
      fn.type_params = {{.name = "A", .bound = Type::void_()}, {.name = "B", .bound = Type::void_()}};
      fn.num_this_tparams = 2;
      fn.regs = {{"this", Type::ref_class("Pair", std::vector<Type>{Type::param("A", 0), Type::param("B", 1)})},
                 {"v", Type::param("A", 0)}};
      fn.blocks = {
          {"entry",
           {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::Param), .dst = 1, .a = 0}, {.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "Pair", .field = "value", .type_args = {Type::param("A", 0), Type::param("B", 1)}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "IntBox.get";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"this", Type::ref_class("IntBox")}, {"v", Type::i32()}, {"e", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 0},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 0, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 1, .b = 2},
                     {.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "IntBox", .field = "value"}, {.cls = "IntBox", .field = "extra"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Vec.new";
      fn.ret = Type::ref_class("Vec", std::vector<Type>{Type::param("T", 0)});
      fn.type_params = {{.name = "T", .bound = Type::void_()}};
      fn.regs = {{"v", Type::ref_class("Vec", std::vector<Type>{Type::param("T", 0)})},
                 {"a", Type::ref_array(Type::param("T", 0))},
                 {"n", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::New, .dst = 0},
                     {.op = Op::ConstI32, .dst = 2, .imm = 2},
                     {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::Param), .dst = 1, .a = 2},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::Ref), .a = 0, .c = 1, .imm = 1},
                     {.op = Op::Ret, .a = 0}}}};
      fn.members = {{.cls = "Vec", .field = "", .type_args = {Type::param("T", 0)}},
                    {.cls = "Vec", .field = "data", .type_args = {Type::param("T", 0)}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Vec.push";
      fn.num_params = 2;
      fn.type_params = {{.name = "T", .bound = Type::void_()}};
      fn.num_this_tparams = 1;
      fn.regs = {{"this", Type::ref_class("Vec", std::vector<Type>{Type::param("T", 0)})},
                 {"x", Type::param("T", 0)},
                 {"a", Type::ref_array(Type::param("T", 0))},
                 {"b", Type::ref_array(Type::param("T", 0))},
                 {"n", Type::i32()},
                 {"cap", Type::i32()},
                 {"i", Type::i32()},
                 {"c", Type::bool_()},
                 {"e", Type::param("T", 0)}};
      fn.blocks = {{"entry",
                    {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::Ref), .dst = 2, .a = 0},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 0, .imm = 1},
                     {.op = Op::ArrayLen, .dst = 5, .a = 2},
                     {.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 4, .b = 5},
                     {.op = Op::Br, .a = 7, .b = 5, .c = 1}}},
                   {"grow",
                    {{.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 5, .imm = 2},
                     {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::Param), .dst = 3, .a = 5},
                     {.op = Op::ConstI32, .dst = 6},
                     {.op = Op::Jmp, .b = 2}}},
                   {"copy",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 6, .b = 4},
                     {.op = Op::Br, .a = 7, .b = 3, .c = 4}}},
                   {"copy_body",
                    {{.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::Param), .dst = 8, .a = 2, .b = 6},
                     {.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::Param), .a = 3, .b = 6, .c = 8},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 6, .a = 6, .imm = 1},
                     {.op = Op::Jmp, .b = 2}}},
                   {"copied",
                    {{.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::Ref), .a = 0, .c = 3},
                     {.op = Op::Mov, .dst = 2, .a = 3},
                     {.op = Op::Jmp, .b = 5}}},
                   {"store",
                    {{.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::Param), .a = 2, .b = 4, .c = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 4, .imm = 1},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 0, .c = 4, .imm = 1},
                     {.op = Op::Ret}}}};
      fn.members = {{.cls = "Vec", .field = "data", .type_args = {Type::param("T", 0)}},
                    {.cls = "Vec", .field = "size", .type_args = {Type::param("T", 0)}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Vec.get";
      fn.ret = Type::param("T", 0);
      fn.num_params = 2;
      fn.type_params = {{.name = "T", .bound = Type::void_()}};
      fn.num_this_tparams = 1;
      fn.regs = {{"this", Type::ref_class("Vec", std::vector<Type>{Type::param("T", 0)})},
                 {"i", Type::i32()},
                 {"a", Type::ref_array(Type::param("T", 0))},
                 {"e", Type::param("T", 0)}};
      fn.blocks = {{"entry",
                    {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::Ref), .dst = 2, .a = 0},
                     {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::Param), .dst = 3, .a = 2, .b = 1},
                     {.op = Op::Ret, .a = 3}}}};
      fn.members = {{.cls = "Vec", .field = "data", .type_args = {Type::param("T", 0)}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Vec.clear_at";
      fn.num_params = 2;
      fn.type_params = {{.name = "T", .bound = Type::void_()}};
      fn.num_this_tparams = 1;
      fn.regs = {{"this", Type::ref_class("Vec", std::vector<Type>{Type::param("T", 0)})},
                 {"i", Type::i32()},
                 {"a", Type::ref_array(Type::param("T", 0))},
                 {"d", Type::param("T", 0)}};
      fn.blocks = {{"entry",
                    {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::Ref), .dst = 2, .a = 0},
                     {.op = Op::Default, .dst = 3},
                     {.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::Param), .a = 2, .b = 1, .c = 3},
                     {.op = Op::Ret}}}};
      fn.members = {{.cls = "Vec", .field = "data", .type_args = {Type::param("T", 0)}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "fill";
      fn.num_params = 3;
      fn.type_params = {{.name = "T", .bound = Type::void_()}};
      fn.regs = {{"v", Type::ref_class("Vec", std::vector<Type>{Type::param("T", 0)})},
                 {"x", Type::param("T", 0)},
                 {"n", Type::i32()},
                 {"i", Type::i32()},
                 {"c", Type::bool_()}};
      fn.blocks = {{"entry", {{.op = Op::Jmp, .b = 1}}},
                   {"loop",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 3, .b = 2},
                     {.op = Op::Br, .a = 4, .b = 2, .c = 3}}},
                   {"body",
                    {{.op = Op::Call},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 3, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret}}}};
      fn.calls = {{.callee = "Vec.push", .args = {0, 1}, .type_args = {Type::param("T", 0)}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "id";
      fn.ret = Type::param("T", 0);
      fn.num_params = 1;
      fn.type_params = {{.name = "T", .bound = Type::void_()}};
      fn.regs = {{"x", Type::param("T", 0)}};
      fn.blocks = {{"entry", {{.op = Op::Ret, .a = 0}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "zero";
      fn.ret = Type::param("T", 0);
      fn.type_params = {{.name = "T", .bound = Type::void_()}};
      fn.regs = {{"d", Type::param("T", 0)}};
      fn.blocks = {{"entry", {{.op = Op::Default, .dst = 0}, {.op = Op::Ret, .a = 0}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "get_iface";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.type_params = {{.name = "G", .bound = Type::ref_class("Getter", std::vector<Type>{Type::i32()})}};
      fn.regs = {{"g", Type::param("G", 0)}, {"v", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::CallIface, .dst = 1}, {.op = Op::Ret, .a = 1}}}};
      fn.calls = {{.callee = "Getter", .args = {0}, .method = "get", .type_args = {Type::i32()}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "get_any";
      fn.ret = Type::param("T", 0);
      fn.num_params = 1;
      fn.type_params = {{.name = "T", .bound = Type::void_()}};
      fn.regs = {{"g", Type::ref_class("Getter", std::vector<Type>{Type::param("T", 0)})}, {"v", Type::param("T", 0)}};
      fn.blocks = {{"entry", {{.op = Op::CallIface, .dst = 1}, {.op = Op::Ret, .a = 1}}}};
      fn.calls = {{.callee = "Getter", .args = {0}, .method = "get", .type_args = {Type::param("T", 0)}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "is_box_of";
      fn.ret = Type::bool_();
      fn.num_params = 1;
      fn.type_params = {{.name = "T", .bound = Type::void_()}};
      fn.regs = {{"o", Type::ref_class("Obj").or_null()}, {"b", Type::bool_()}};
      fn.blocks = {{"entry", {{.op = Op::IsType, .dst = 1, .a = 0}, {.op = Op::Ret, .a = 1}}}};
      fn.type_ops = {Type::ref_class("Box", std::vector<Type>{Type::param("T", 0)})};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "unbox";
      fn.ret = Type::param("T", 0);
      fn.num_params = 1;
      fn.type_params = {{.name = "T", .bound = Type::void_()}};
      fn.regs = {{"o", Type::ref_class("Obj")},
                 {"b", Type::ref_class("Box", std::vector<Type>{Type::param("T", 0)})},
                 {"v", Type::param("T", 0)}};
      fn.blocks = {
          {"entry", {{.op = Op::Cast, .dst = 1, .a = 0}, {.op = Op::Call, .dst = 2}, {.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "Box.get", .args = {1}, .type_args = {Type::param("T", 0)}}};
      fn.type_ops = {Type::ref_class("Box", std::vector<Type>{Type::param("T", 0)})};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "opt_of";
      fn.ret = Type::ref_class("Opt", std::vector<Type>{Type::param("T", 0)});
      fn.num_params = 1;
      fn.type_params = {{.name = "T", .bound = Type::void_()}};
      fn.regs = {{"x", Type::param("T", 0).or_null()},
                 {"o", Type::ref_class("Opt", std::vector<Type>{Type::param("T", 0)})}};
      fn.blocks = {{"entry",
                    {{.op = Op::New, .dst = 1},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::Param), .a = 1, .c = 0, .imm = 1},
                     {.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "Opt", .field = "", .type_args = {Type::param("T", 0)}},
                    {.cls = "Opt", .field = "v", .type_args = {Type::param("T", 0)}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "sum_i32";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()}, {"v", Type::ref_class("Vec", std::vector<Type>{Type::i32()})},
                 {"i", Type::i32()}, {"c", Type::bool_()},
                 {"s", Type::i32()}, {"x", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::Call, .dst = 1}, {.op = Op::Jmp, .b = 1}}},
                   {"fill",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 2, .b = 0},
                     {.op = Op::Br, .a = 3, .b = 2, .c = 3}}},
                   {"fill_body",
                    {{.op = Op::Call, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"sum", {{.op = Op::ConstI32, .dst = 2}, {.op = Op::Jmp, .b = 4}}},
                   {"loop",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 2, .b = 0},
                     {.op = Op::Br, .a = 3, .b = 5, .c = 6}}},
                   {"body",
                    {{.op = Op::Call, .dst = 5, .imm = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 4, .b = 5},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::Jmp, .b = 4}}},
                   {"done", {{.op = Op::Ret, .a = 4}}}};
      fn.calls = {{.callee = "Vec.new", .args = {}, .type_args = {Type::i32()}},
                  {.callee = "Vec.push", .args = {1, 2}, .type_args = {Type::i32()}},
                  {.callee = "Vec.get", .args = {1, 2}, .type_args = {Type::i32()}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "sum_f64";
      fn.ret = Type::f64();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()}, {"v", Type::ref_class("Vec", std::vector<Type>{Type::f64()})},
                 {"i", Type::i32()}, {"c", Type::bool_()},
                 {"s", Type::f64()}, {"x", Type::f64()}};
      fn.blocks = {{"entry", {{.op = Op::Call, .dst = 1}, {.op = Op::Jmp, .b = 1}}},
                   {"fill",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 2, .b = 0},
                     {.op = Op::Br, .a = 3, .b = 2, .c = 3}}},
                   {"fill_body",
                    {{.op = Op::I32ToF64, .dst = 5, .a = 2},
                     {.op = Op::Mul, .mod = kit::test::mod(TypeKind::F64), .flags = kImmB, .dst = 5, .a = 5},
                     {.op = Op::Call, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"sum", {{.op = Op::ConstI32, .dst = 2}, {.op = Op::Jmp, .b = 4}}},
                   {"loop",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 2, .b = 0},
                     {.op = Op::Br, .a = 3, .b = 5, .c = 6}}},
                   {"body",
                    {{.op = Op::Call, .dst = 5, .imm = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::F64), .dst = 4, .a = 4, .b = 5},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::Jmp, .b = 4}}},
                   {"done", {{.op = Op::Ret, .a = 4}}}};
      fn.calls = {{.callee = "Vec.new", .args = {}, .type_args = {Type::f64()}},
                  {.callee = "Vec.push", .args = {1, 5}, .type_args = {Type::f64()}},
                  {.callee = "Vec.get", .args = {1, 2}, .type_args = {Type::f64()}}};
      fn.consts = {4602678819172646912};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "count_bools";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()}, {"v", Type::ref_class("Vec", std::vector<Type>{Type::bool_()})},
                 {"i", Type::i32()}, {"c", Type::bool_()},
                 {"s", Type::i32()}, {"b", Type::bool_()},
                 {"r", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::Call, .dst = 1}, {.op = Op::Jmp, .b = 1}}},
                   {"fill",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 2, .b = 0},
                     {.op = Op::Br, .a = 3, .b = 2, .c = 3}}},
                   {"fill_body",
                    {{.op = Op::Rem, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 6, .a = 2, .imm = 2},
                     {.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 6},
                     {.op = Op::Call, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"sum", {{.op = Op::ConstI32, .dst = 2}, {.op = Op::Jmp, .b = 4}}},
                   {"loop",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 2, .b = 0},
                     {.op = Op::Br, .a = 3, .b = 5, .c = 8}}},
                   {"body", {{.op = Op::Call, .dst = 5, .imm = 2}, {.op = Op::Br, .a = 5, .b = 6, .c = 7}}},
                   {"yes",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 4, .imm = 1},
                     {.op = Op::Jmp, .b = 7}}},
                   {"next",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::Jmp, .b = 4}}},
                   {"done", {{.op = Op::Ret, .a = 4}}}};
      fn.calls = {{.callee = "Vec.new", .args = {}, .type_args = {Type::bool_()}},
                  {.callee = "Vec.push", .args = {1, 5}, .type_args = {Type::bool_()}},
                  {.callee = "Vec.get", .args = {1, 2}, .type_args = {Type::bool_()}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "sum_nodes";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()},
                 {"v", Type::ref_class("Vec", std::vector<Type>{Type::ref_class("Node")})},
                 {"w", Type::ref_class("Vec", std::vector<Type>{Type::ref_string()})},
                 {"node", Type::ref_class("Node")},
                 {"i", Type::i32()},
                 {"c", Type::bool_()},
                 {"s", Type::i32()},
                 {"x", Type::i32()},
                 {"str", Type::ref_string()},
                 {"junk", Type::ref_array(Type::i64())},
                 {"k", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Call, .dst = 1},
                     {.op = Op::Call, .dst = 2, .imm = 1},
                     {.op = Op::ConstStr, .dst = 8},
                     {.op = Op::Jmp, .b = 1}}},
                   {"fill",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 4, .b = 0},
                     {.op = Op::Br, .a = 5, .b = 2, .c = 3}}},
                   {"fill_body",
                    {{.op = Op::New, .dst = 3},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 3, .c = 4, .imm = 1},
                     {.op = Op::Call, .imm = 2},
                     {.op = Op::Call, .imm = 3},
                     {.op = Op::ConstI32, .dst = 10, .imm = 5},
                     {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::I64), .dst = 9, .a = 10},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 4, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"sum", {{.op = Op::ConstI32, .dst = 4}, {.op = Op::Jmp, .b = 4}}},
                   {"loop",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 4, .b = 0},
                     {.op = Op::Br, .a = 5, .b = 5, .c = 6}}},
                   {"body",
                    {{.op = Op::Call, .dst = 3, .imm = 4},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 3, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 6, .b = 7},
                     {.op = Op::Call, .dst = 8, .imm = 5},
                     {.op = Op::StringLen, .dst = 7, .a = 8},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 6, .b = 7},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 4, .imm = 1},
                     {.op = Op::Jmp, .b = 4}}},
                   {"done", {{.op = Op::Ret, .a = 6}}}};
      fn.calls = {{.callee = "Vec.new", .args = {}, .type_args = {Type::ref_class("Node")}},
                  {.callee = "Vec.new", .args = {}, .type_args = {Type::ref_string()}},
                  {.callee = "Vec.push", .args = {1, 3}, .type_args = {Type::ref_class("Node")}},
                  {.callee = "Vec.push", .args = {2, 8}, .type_args = {Type::ref_string()}},
                  {.callee = "Vec.get", .args = {1, 4}, .type_args = {Type::ref_class("Node")}},
                  {.callee = "Vec.get", .args = {2, 4}, .type_args = {Type::ref_string()}}};
      fn.members = {{.cls = "Node", .field = ""}, {.cls = "Node", .field = "value"}};
      fn.strings = {"ab"};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "nested";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {
          {"n", Type::i32()},
          {"outer", Type::ref_class("Vec", std::vector<Type>{Type::ref_class("Vec", std::vector<Type>{Type::i32()})})},
          {"inner", Type::ref_class("Vec", std::vector<Type>{Type::i32()})},
          {"i", Type::i32()},
          {"j", Type::i32()},
          {"c", Type::bool_()},
          {"s", Type::i32()},
          {"x", Type::i32()},
          {"seven", Type::i32()},
          {"bb", Type::ref_class("Box", std::vector<Type>{Type::ref_class("Box", std::vector<Type>{Type::f64()})})},
          {"b", Type::ref_class("Box", std::vector<Type>{Type::f64()})},
          {"d", Type::f64()}};
      fn.blocks = {
          {"entry", {{.op = Op::Call, .dst = 1}, {.op = Op::ConstI32, .dst = 8, .imm = 7}, {.op = Op::Jmp, .b = 1}}},
          {"fill",
           {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 3, .b = 0},
            {.op = Op::Br, .a = 5, .b = 2, .c = 3}}},
          {"fill_body",
           {{.op = Op::Call, .dst = 2, .imm = 1},
            {.op = Op::Call, .imm = 2},
            {.op = Op::Call, .imm = 3},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 3, .imm = 1},
            {.op = Op::Jmp, .b = 1}}},
          {"sum", {{.op = Op::ConstI32, .dst = 3}, {.op = Op::Jmp, .b = 4}}},
          {"loop",
           {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 3, .b = 0},
            {.op = Op::Br, .a = 5, .b = 5, .c = 6}}},
          {"body",
           {{.op = Op::Call, .dst = 2, .imm = 4},
            {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 2},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 6, .b = 7},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 3, .imm = 1},
            {.op = Op::Jmp, .b = 4}}},
          {"boxes",
           {{.op = Op::ConstF64, .dst = 11},
            {.op = Op::Call, .dst = 10, .imm = 5},
            {.op = Op::Call, .dst = 9, .imm = 6},
            {.op = Op::Call, .dst = 10, .imm = 7},
            {.op = Op::Call, .dst = 11, .imm = 8},
            {.op = Op::F64ToI32, .dst = 7, .a = 11},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 6, .b = 7},
            {.op = Op::Ret, .a = 6}}}};
      fn.calls = {
          {.callee = "Vec.new", .args = {}, .type_args = {Type::ref_class("Vec", std::vector<Type>{Type::i32()})}},
          {.callee = "Vec.new", .args = {}, .type_args = {Type::i32()}},
          {.callee = "fill", .args = {2, 8, 3}, .type_args = {Type::i32()}},
          {.callee = "Vec.push", .args = {1, 2}, .type_args = {Type::ref_class("Vec", std::vector<Type>{Type::i32()})}},
          {.callee = "Vec.get", .args = {1, 3}, .type_args = {Type::ref_class("Vec", std::vector<Type>{Type::i32()})}},
          {.callee = "Box.make", .args = {11}, .type_args = {Type::f64()}},
          {.callee = "Box.make", .args = {10}, .type_args = {Type::ref_class("Box", std::vector<Type>{Type::f64()})}},
          {.callee = "Box.get", .args = {9}, .type_args = {Type::ref_class("Box", std::vector<Type>{Type::f64()})}},
          {.callee = "Box.get", .args = {10}, .type_args = {Type::f64()}}};
      fn.members = {{.cls = "Vec", .field = "size", .type_args = {Type::i32()}}};
      fn.consts = {4612811918334230528};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "dispatch";
      fn.ret = Type::i32();
      fn.regs = {{"b", Type::ref_class("Box", std::vector<Type>{Type::i32()})},
                 {"ib", Type::ref_class("IntBox")},
                 {"p", Type::ref_class("Pair", std::vector<Type>{Type::i32(), Type::f64()})},
                 {"gi", Type::ref_class("Getter", std::vector<Type>{Type::i32()})},
                 {"x", Type::i32()},
                 {"s", Type::i32()},
                 {"v", Type::i32()},
                 {"bf", Type::ref_class("Box", std::vector<Type>{Type::f64()})},
                 {"d", Type::f64()},
                 {"gf", Type::ref_class("Getter", std::vector<Type>{Type::f64()})}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 6, .imm = 10},
                     {.op = Op::Call, .dst = 0},
                     {.op = Op::New, .dst = 1},
                     {.op = Op::ConstI32, .dst = 6, .imm = 100},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 1, .c = 6, .imm = 1},
                     {.op = Op::ConstI32, .dst = 6, .imm = 1000},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 1, .c = 6, .imm = 2},
                     {.op = Op::New, .dst = 2, .imm = 3},
                     {.op = Op::ConstI32, .dst = 6, .imm = 10000},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 2, .c = 6, .imm = 4},
                     {.op = Op::Call, .dst = 4, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 5, .b = 4},
                     {.op = Op::Call, .dst = 4, .imm = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 5, .b = 4},
                     {.op = Op::Call, .dst = 4, .imm = 3},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 5, .b = 4},
                     {.op = Op::Mov, .dst = 3, .a = 1},
                     {.op = Op::CallIface, .dst = 4, .imm = 4},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 5, .b = 4},
                     {.op = Op::Mov, .dst = 3, .a = 2},
                     {.op = Op::CallIface, .dst = 4, .imm = 5},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 5, .b = 4},
                     {.op = Op::ConstF64, .dst = 8},
                     {.op = Op::Call, .dst = 7, .imm = 6},
                     {.op = Op::Mov, .dst = 9, .a = 7},
                     {.op = Op::Call, .dst = 8, .imm = 7},
                     {.op = Op::Mul, .mod = kit::test::mod(TypeKind::F64), .flags = kImmB, .dst = 8, .a = 8, .imm = 1},
                     {.op = Op::F64ToI32, .dst = 4, .a = 8},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 5, .b = 4},
                     {.op = Op::Ret, .a = 5}}}};
      fn.calls = {
          {.callee = "Box.make", .args = {6}, .type_args = {Type::i32()}},
          {.callee = "get_iface", .args = {0}, .type_args = {Type::ref_class("Box", std::vector<Type>{Type::i32()})}},
          {.callee = "get_iface", .args = {1}, .type_args = {Type::ref_class("IntBox")}},
          {.callee = "get_iface",
           .args = {2},
           .type_args = {Type::ref_class("Pair", std::vector<Type>{Type::i32(), Type::f64()})}},
          {.callee = "Getter", .args = {3}, .method = "get", .type_args = {Type::i32()}},
          {.callee = "Getter", .args = {3}, .method = "get", .type_args = {Type::i32()}},
          {.callee = "Box.make", .args = {8}, .type_args = {Type::f64()}},
          {.callee = "get_any", .args = {9}, .type_args = {Type::f64()}}};
      fn.members = {{.cls = "IntBox", .field = ""},
                    {.cls = "IntBox", .field = "value"},
                    {.cls = "IntBox", .field = "extra"},
                    {.cls = "Pair", .field = "", .type_args = {Type::i32(), Type::f64()}},
                    {.cls = "Pair", .field = "value", .type_args = {Type::i32(), Type::f64()}}};
      fn.consts = {4602678819172646912, 4611686018427387904};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "reified";
      fn.ret = Type::i32();
      fn.regs = {
          {"bi", Type::ref_class("Box", std::vector<Type>{Type::i32()})},
          {"bf", Type::ref_class("Box", std::vector<Type>{Type::f64()})},
          {"bs", Type::ref_class("Box", std::vector<Type>{Type::ref_string().or_null()})},
          {"bbi", Type::ref_class("Box", std::vector<Type>{Type::ref_class("Box", std::vector<Type>{Type::i32()})})},
          {"ib", Type::ref_class("IntBox")},
          {"v", Type::i32()},
          {"d", Type::f64()},
          {"str", Type::ref_string().or_null()},
          {"o", Type::ref_class("Obj").or_null()},
          {"t", Type::bool_()},
          {"r", Type::i32()},
          {"bit", Type::i32()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::ConstI32, .dst = 5, .imm = 3},
            {.op = Op::Call, .dst = 0},
            {.op = Op::ConstF64, .dst = 6},
            {.op = Op::Call, .dst = 1, .imm = 1},
            {.op = Op::ConstNull, .dst = 7},
            {.op = Op::Call, .dst = 2, .imm = 2},
            {.op = Op::Call, .dst = 3, .imm = 3},
            {.op = Op::New, .dst = 4},
            {.op = Op::ConstI32, .dst = 11, .imm = 1},
            {.op = Op::Mov, .dst = 8, .a = 0},
            {.op = Op::Call, .dst = 9, .imm = 4},
            {.op = Op::Br, .a = 9, .b = 1, .c = 2}}},
          {"t0",
           {{.op = Op::Or, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 10, .a = 10, .imm = 1},
            {.op = Op::Jmp, .b = 2}}},
          {"f0", {{.op = Op::Call, .dst = 9, .imm = 5}, {.op = Op::Br, .a = 9, .b = 3, .c = 4}}},
          {"t1",
           {{.op = Op::Or, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 10, .a = 10, .imm = 2},
            {.op = Op::Jmp, .b = 4}}},
          {"f1",
           {{.op = Op::Mov, .dst = 8, .a = 1},
            {.op = Op::Call, .dst = 9, .imm = 6},
            {.op = Op::Br, .a = 9, .b = 5, .c = 6}}},
          {"t2",
           {{.op = Op::Or, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 10, .a = 10, .imm = 4},
            {.op = Op::Jmp, .b = 6}}},
          {"f2",
           {{.op = Op::Mov, .dst = 8, .a = 3},
            {.op = Op::Call, .dst = 9, .imm = 7},
            {.op = Op::Br, .a = 9, .b = 7, .c = 8}}},
          {"t3",
           {{.op = Op::Or, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 10, .a = 10, .imm = 8},
            {.op = Op::Jmp, .b = 8}}},
          {"f3", {{.op = Op::Call, .dst = 9, .imm = 8}, {.op = Op::Br, .a = 9, .b = 9, .c = 10}}},
          {"t4",
           {{.op = Op::Or, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 10, .a = 10, .imm = 16},
            {.op = Op::Jmp, .b = 10}}},
          {"f4",
           {{.op = Op::Mov, .dst = 8, .a = 4},
            {.op = Op::Call, .dst = 9, .imm = 9},
            {.op = Op::Br, .a = 9, .b = 11, .c = 12}}},
          {"t5",
           {{.op = Op::Or, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 10, .a = 10, .imm = 32},
            {.op = Op::Jmp, .b = 12}}},
          {"f5",
           {{.op = Op::Mov, .dst = 8, .a = 2},
            {.op = Op::Call, .dst = 9, .imm = 10},
            {.op = Op::Br, .a = 9, .b = 13, .c = 14}}},
          {"t6",
           {{.op = Op::Or, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 10, .a = 10, .imm = 64},
            {.op = Op::Jmp, .b = 14}}},
          {"f6", {{.op = Op::IsType, .dst = 9, .a = 8}, {.op = Op::Br, .a = 9, .b = 15, .c = 16}}},
          {"t7",
           {{.op = Op::Or, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 10, .a = 10, .imm = 128},
            {.op = Op::Jmp, .b = 16}}},
          {"f7", {{.op = Op::Call, .dst = 9, .imm = 11}, {.op = Op::Br, .a = 9, .b = 17, .c = 18}}},
          {"t8",
           {{.op = Op::Or, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 10, .a = 10, .imm = 256},
            {.op = Op::Jmp, .b = 18}}},
          {"f8", {{.op = Op::IsType, .dst = 9, .a = 8, .imm = 1}, {.op = Op::Br, .a = 9, .b = 19, .c = 20}}},
          {"t9",
           {{.op = Op::Or, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 10, .a = 10, .imm = 512},
            {.op = Op::Jmp, .b = 20}}},
          {"f9",
           {{.op = Op::Mov, .dst = 8, .a = 0},
            {.op = Op::Call, .dst = 5, .imm = 12},
            {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 5, .imm = 1000},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 10, .a = 10, .b = 5},
            {.op = Op::Ret, .a = 10}}}};
      fn.calls = {
          {.callee = "Box.make", .args = {5}, .type_args = {Type::i32()}},
          {.callee = "Box.make", .args = {6}, .type_args = {Type::f64()}},
          {.callee = "Box.make", .args = {7}, .type_args = {Type::ref_string().or_null()}},
          {.callee = "Box.make", .args = {0}, .type_args = {Type::ref_class("Box", std::vector<Type>{Type::i32()})}},
          {.callee = "is_box_of", .args = {8}, .type_args = {Type::i32()}},
          {.callee = "is_box_of", .args = {8}, .type_args = {Type::f64()}},
          {.callee = "is_box_of", .args = {8}, .type_args = {Type::f64()}},
          {.callee = "is_box_of", .args = {8}, .type_args = {Type::ref_class("Box", std::vector<Type>{Type::i32()})}},
          {.callee = "is_box_of", .args = {8}, .type_args = {Type::ref_class("Box", std::vector<Type>{Type::f64()})}},
          {.callee = "is_box_of", .args = {8}, .type_args = {Type::i32()}},
          {.callee = "is_box_of", .args = {8}, .type_args = {Type::ref_string()}},
          {.callee = "is_box_of", .args = {8}, .type_args = {Type::ref_string().or_null()}},
          {.callee = "unbox", .args = {0}, .type_args = {Type::i32()}}};
      fn.members = {{.cls = "IntBox", .field = ""}};
      fn.type_ops = {Type::ref_class("Box", std::vector<Type>{Type::ref_string()}),
                     Type::ref_class("Box", std::vector<Type>{Type::ref_string().or_null()})};
      fn.consts = {4607182418800017408};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "bad_cast";
      fn.ret = Type::f64();
      fn.regs = {
          {"bi", Type::ref_class("Box", std::vector<Type>{Type::i32()})}, {"v", Type::i32()}, {"d", Type::f64()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 1, .imm = 3},
                     {.op = Op::Call, .dst = 0},
                     {.op = Op::Call, .dst = 2, .imm = 1},
                     {.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "Box.make", .args = {1}, .type_args = {Type::i32()}},
                  {.callee = "unbox", .args = {0}, .type_args = {Type::f64()}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "defaults";
      fn.ret = Type::i32();
      fn.regs = {{"i", Type::i32()},          {"d", Type::f64()},
                 {"b", Type::bool_()},        {"v", Type::ref_class("Vec", std::vector<Type>{Type::ref_string()})},
                 {"str", Type::ref_string()}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Call, .dst = 0},
                     {.op = Op::Call, .dst = 1, .imm = 1},
                     {.op = Op::Call, .dst = 2, .imm = 2},
                     {.op = Op::Call, .dst = 3, .imm = 3},
                     {.op = Op::ConstStr, .dst = 4},
                     {.op = Op::Call, .imm = 4},
                     {.op = Op::ConstI32, .dst = 0},
                     {.op = Op::Call, .imm = 5},
                     {.op = Op::Call, .dst = 5, .imm = 6},
                     {.op = Op::Ret, .a = 5}}}};
      fn.calls = {{.callee = "zero", .args = {}, .type_args = {Type::i32()}},
                  {.callee = "zero", .args = {}, .type_args = {Type::f64()}},
                  {.callee = "zero", .args = {}, .type_args = {Type::bool_()}},
                  {.callee = "Vec.new", .args = {}, .type_args = {Type::ref_string()}},
                  {.callee = "Vec.push", .args = {3, 4}, .type_args = {Type::ref_string()}},
                  {.callee = "Vec.clear_at", .args = {3, 0}, .type_args = {Type::ref_string()}},
                  {.callee = "id", .args = {0}, .type_args = {Type::i32()}}};
      fn.strings = {"x"};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "read_cleared";
      fn.ret = Type::i32();
      fn.regs = {{"v", Type::ref_class("Vec", std::vector<Type>{Type::ref_string()})},
                 {"str", Type::ref_string()},
                 {"i", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Call, .dst = 0},
                     {.op = Op::ConstStr, .dst = 1},
                     {.op = Op::Call, .imm = 1},
                     {.op = Op::ConstI32, .dst = 2},
                     {.op = Op::Call, .imm = 2},
                     {.op = Op::Call, .dst = 1, .imm = 3},
                     {.op = Op::StringLen, .dst = 2, .a = 1},
                     {.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "Vec.new", .args = {}, .type_args = {Type::ref_string()}},
                  {.callee = "Vec.push", .args = {0, 1}, .type_args = {Type::ref_string()}},
                  {.callee = "Vec.clear_at", .args = {0, 2}, .type_args = {Type::ref_string()}},
                  {.callee = "Vec.get", .args = {0, 2}, .type_args = {Type::ref_string()}}};
      fn.strings = {"x"};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "opt_ok";
      fn.ret = Type::i32();
      fn.regs = {{"o", Type::ref_class("Opt", std::vector<Type>{Type::ref_string()})},
                 {"s", Type::ref_string().or_null()},
                 {"t", Type::ref_string()},
                 {"n", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstStr, .dst = 2},
                     {.op = Op::Call, .dst = 0},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::Ref), .dst = 1, .a = 0},
                     {.op = Op::StringLen, .dst = 3, .a = 1},
                     {.op = Op::Ret, .a = 3}}}};
      fn.calls = {{.callee = "opt_of", .args = {2}, .type_args = {Type::ref_string()}}};
      fn.members = {{.cls = "Opt", .field = "v", .type_args = {Type::ref_string()}}};
      fn.strings = {"abc"};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "opt_prim";
      fn.ret = Type::i32();
      fn.regs = {{"o", Type::ref_class("Opt", std::vector<Type>{Type::i32()})},
                 {"v", Type::i32().or_null()},
                 {"n", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 2, .imm = 7},
                     {.op = Op::OptLift, .dst = 1, .a = 2},
                     {.op = Op::Call, .dst = 0},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::Param), .dst = 1, .a = 0},
                     {.op = Op::OptUnwrap, .dst = 2, .a = 1},
                     {.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "opt_of", .args = {1}, .type_args = {Type::i32()}}};
      fn.members = {{.cls = "Opt", .field = "v", .type_args = {Type::i32()}}};
    }
  });
}

// call.t (docs/internals/ir.md "Equality and hashing"): by value for primitive
// instantiations, the object's Any methods for references.
inline kit::Module kEqHash() {
  using namespace kit;
  return kit::test::fixture([](Module& m) {
    m.classes.push_back(
        {.name = "Any",
         .fields = {},
         .is_interface = true,
         .vdecls = {{.name = "equals", .params = {Type::ref_class("Any")}, .ret = Type::bool_(), .impl = "Any.equals"},
                    {.name = "hashCode", .params = {}, .ret = Type::u64(), .impl = "Any.hashCode"}}});
    m.classes.push_back({.name = "Key",
                         .fields = {{"id", Type::i32()}},
                         .iface_impls = {{.iface = "Any",
                                          .entries = {{.name = "equals", .sig = "[ref<Any>]", .impl = "Key.same"},
                                                      {.name = "hashCode", .sig = "[]", .impl = "Key.hash"}}}}});
    m.classes.push_back({.name = "Plain", .fields = {{"id", Type::i32()}}, .iface_impls = {{.iface = "Any"}}});
    m.classes.push_back(
        {.name = "Box",
         .fields = {{"v", Type::param("T", 0)}},
         .iface_impls = {{.iface = "Any", .entries = {{.name = "hashCode", .sig = "[]", .impl = "Box.h"}}}},
         .type_params = {{.name = "T", .bound = Type::void_()}}});
    m.classes.push_back(
        {.name = "Sub",
         .fields = {{"v", Type::i32()}},
         .iface_impls = {{.iface = "Any", .entries = {{.name = "hashCode", .sig = "[]", .impl = "Sub.h"}}}}});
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
      fn.consts = {9};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Key.make";
      fn.ret = Type::ref_class("Key");
      fn.num_params = 1;
      fn.regs = {{"id", Type::i32()}, {"k", Type::ref_class("Key")}};
      fn.blocks = {{"entry",
                    {{.op = Op::New, .dst = 1},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 1, .c = 0, .imm = 1},
                     {.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "Key", .field = ""}, {.cls = "Key", .field = "id"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Key.same";
      fn.ret = Type::bool_();
      fn.num_params = 2;
      fn.regs = {{"a", Type::ref_class("Key")}, {"b", Type::ref_class("Any")}, {"x", Type::i32()}, {"y", Type::i32()},
                 {"r", Type::bool_()},          {"k", Type::ref_class("Key")}};
      fn.blocks = {{"entry",
                    {{.op = Op::Cast, .dst = 5, .a = 1},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 0},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 5},
                     {.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 2, .b = 3},
                     {.op = Op::Ret, .a = 4}}}};
      fn.members = {{.cls = "Key", .field = "id"}};
      fn.type_ops = {Type::ref_class("Key")};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Key.hash";
      fn.ret = Type::u64();
      fn.num_params = 1;
      fn.regs = {{"k", Type::ref_class("Key")}, {"v32", Type::u32()}, {"u64", Type::u64()}, {"x", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 0},
                     {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 3, .imm = 31},
                     {.op = Op::I32ToU32, .dst = 1, .a = 3},
                     {.op = Op::U32ToU64, .dst = 2, .a = 1},
                     {.op = Op::Ret, .a = 2}}}};
      fn.members = {{.cls = "Key", .field = "id"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Box.h";
      fn.ret = Type::u64();
      fn.num_params = 1;
      fn.type_params = {{.name = "T", .bound = Type::void_()}};
      fn.num_this_tparams = 1;
      fn.regs = {{"b", Type::ref_class("Box", std::vector<Type>{Type::param("T", 0)})},
                 {"v32", Type::u32()},
                 {"u64", Type::u64()},
                 {"s64", Type::i64()},
                 {"v", Type::param("T", 0)},
                 {"h", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::Param), .dst = 4, .a = 0},
                     {.op = Op::CallT, .dst = 2},
                     {.op = Op::U64ToI64, .dst = 3, .a = 2},
                     {.op = Op::I64ToI32, .dst = 5, .a = 3},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 5, .imm = 1},
                     {.op = Op::I32ToU32, .dst = 1, .a = 5},
                     {.op = Op::U32ToU64, .dst = 2, .a = 1},
                     {.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "Any", .args = {4}, .method = "hashCode"}};
      fn.members = {{.cls = "Box", .field = "v", .type_args = {Type::param("T", 0)}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Sub.h";
      fn.ret = Type::u64();
      fn.num_params = 1;
      fn.regs = {{"b", Type::ref_class("Sub")}, {"v32", Type::u32()}, {"u64", Type::u64()},
                 {"s64", Type::i64()},          {"v", Type::i32()},   {"h", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 0},
                     {.op = Op::CallT, .dst = 2},
                     {.op = Op::U64ToI64, .dst = 3, .a = 2},
                     {.op = Op::I64ToI32, .dst = 5, .a = 3},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 5, .imm = 1},
                     {.op = Op::I32ToU32, .dst = 1, .a = 5},
                     {.op = Op::U32ToU64, .dst = 2, .a = 1},
                     {.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "Any", .args = {4}, .method = "hashCode"}};
      fn.members = {{.cls = "Sub", .field = "v"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "eq";
      fn.ret = Type::bool_();
      fn.num_params = 2;
      fn.type_params = {{.name = "T", .bound = Type::void_()}};
      fn.regs = {{"a", Type::param("T", 0)}, {"b", Type::param("T", 0)}, {"r", Type::bool_()}};
      fn.blocks = {{"entry", {{.op = Op::CallT, .dst = 2}, {.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "Any", .args = {0, 1}, .method = "equals"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "eq_null";
      fn.ret = Type::bool_();
      fn.num_params = 2;
      fn.type_params = {{.name = "T", .bound = Type::void_()}};
      fn.regs = {{"a", Type::param("T", 0).or_null()}, {"b", Type::param("T", 0)}, {"r", Type::bool_()}};
      fn.blocks = {{"entry", {{.op = Op::CallT, .dst = 2}, {.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "Any", .args = {0, 1}, .method = "equals"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "hash";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.type_params = {{.name = "T", .bound = Type::void_()}};
      fn.regs = {{"a", Type::param("T", 0)}, {"u64", Type::u64()}, {"s64", Type::i64()}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::CallT, .dst = 1},
                     {.op = Op::U64ToI64, .dst = 2, .a = 1},
                     {.op = Op::I64ToI32, .dst = 3, .a = 2},
                     {.op = Op::Ret, .a = 3}}}};
      fn.calls = {{.callee = "Any", .args = {0}, .method = "hashCode"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "hash_null";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.type_params = {{.name = "T", .bound = Type::void_()}};
      fn.regs = {{"a", Type::param("T", 0).or_null()}, {"u64", Type::u64()}, {"s64", Type::i64()}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::CallT, .dst = 1},
                     {.op = Op::U64ToI64, .dst = 2, .a = 1},
                     {.op = Op::I64ToI32, .dst = 3, .a = 2},
                     {.op = Op::Ret, .a = 3}}}};
      fn.calls = {{.callee = "Any", .args = {0}, .method = "hashCode"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "prims";
      fn.ret = Type::i32();
      fn.regs = {{"r", Type::i32()}, {"h", Type::i32()}, {"b", Type::bool_()}, {"x", Type::i32()},
                 {"l", Type::i64()}, {"d", Type::f64()}, {"t", Type::bool_()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::ConstI32, .dst = 3, .imm = 70000},
            {.op = Op::Call, .dst = 1},
            {.op = Op::Mov, .dst = 0, .a = 1},
            {.op = Op::ConstI64, .dst = 4},
            {.op = Op::Call, .dst = 1, .imm = 1},
            {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 100000},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 0, .a = 0, .b = 1},
            {.op = Op::ConstF64, .dst = 5, .imm = 1},
            {.op = Op::Call, .dst = 1, .imm = 2},
            {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 1000000},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 0, .a = 0, .b = 1},
            {.op = Op::ConstF64, .dst = 5, .imm = 2},
            {.op = Op::Call, .dst = 1, .imm = 3},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 0, .a = 0, .b = 1},
            {.op = Op::ConstBool, .dst = 6, .imm = 1},
            {.op = Op::Call, .dst = 1, .imm = 4},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 0, .a = 0, .b = 1},
            {.op = Op::ConstBool, .dst = 6},
            {.op = Op::Call, .dst = 1, .imm = 5},
            {.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 1230},
            {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 10000000},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 0, .a = 0, .b = 1},
            {.op = Op::Call, .dst = 2, .imm = 6},
            {.op = Op::Br, .a = 2, .b = 1, .c = 3}}},
          {"ok1",
           {{.op = Op::ConstF64, .dst = 5, .imm = 3},
            {.op = Op::Call, .dst = 2, .imm = 7},
            {.op = Op::Br, .a = 2, .b = 2, .c = 3}}},
          {"ok2",
           {{.op = Op::ConstBool, .dst = 6},
            {.op = Op::Call, .dst = 2, .imm = 8},
            {.op = Op::Br, .a = 2, .b = 4, .c = 3}}},
          {"bad", {{.op = Op::ConstI32, .dst = 0, .imm = -1}, {.op = Op::Ret, .a = 0}}},
          {"done", {{.op = Op::Ret, .a = 0}}}};
      fn.calls = {{.callee = "hash", .args = {3}, .type_args = {Type::i32()}},
                  {.callee = "hash", .args = {4}, .type_args = {Type::i64()}},
                  {.callee = "hash", .args = {5}, .type_args = {Type::f64()}},
                  {.callee = "hash", .args = {5}, .type_args = {Type::f64()}},
                  {.callee = "hash", .args = {6}, .type_args = {Type::bool_()}},
                  {.callee = "hash", .args = {6}, .type_args = {Type::bool_()}},
                  {.callee = "eq", .args = {3, 3}, .type_args = {Type::i32()}},
                  {.callee = "eq", .args = {5, 5}, .type_args = {Type::f64()}},
                  {.callee = "eq", .args = {6, 6}, .type_args = {Type::bool_()}}};
      fn.consts = {4294967298, 4613712638259704627, -4613937818241073152, 9221120237041090560};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "refs";
      fn.ret = Type::i32();
      fn.regs = {{"u64", Type::u64()},
                 {"s64", Type::i64()},
                 {"r", Type::i32()},
                 {"h", Type::i32()},
                 {"b", Type::bool_()},
                 {"k1", Type::ref_class("Key")},
                 {"k2", Type::ref_class("Key")},
                 {"k3", Type::ref_class("Key")},
                 {"kn", Type::ref_class("Key").or_null()},
                 {"p1", Type::ref_class("Plain")},
                 {"p2", Type::ref_class("Plain")},
                 {"bx", Type::ref_class("Box", std::vector<Type>{Type::i32()})},
                 {"sub", Type::ref_class("Sub")},
                 {"x", Type::i32()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::ConstI32, .dst = 13, .imm = 5},
            {.op = Op::Call, .dst = 5},
            {.op = Op::Call, .dst = 6, .imm = 1},
            {.op = Op::ConstI32, .dst = 13, .imm = 6},
            {.op = Op::Call, .dst = 7, .imm = 2},
            {.op = Op::Call, .dst = 4, .imm = 3},
            {.op = Op::Br, .a = 4, .b = 1, .c = 7}}},
          {"a", {{.op = Op::Call, .dst = 4, .imm = 4}, {.op = Op::Br, .a = 4, .b = 2, .c = 7}}},
          {"a2", {{.op = Op::Call, .dst = 4, .imm = 5}, {.op = Op::Br, .a = 4, .b = 7, .c = 3}}},
          {"b",
           {{.op = Op::ConstNull, .dst = 8},
            {.op = Op::Call, .dst = 4, .imm = 6},
            {.op = Op::Br, .a = 4, .b = 7, .c = 4}}},
          {"c",
           {{.op = Op::Call, .dst = 3, .imm = 7},
            {.op = Op::Mov, .dst = 2, .a = 3},
            {.op = Op::Call, .dst = 3, .imm = 8},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 3},
            {.op = Op::New, .dst = 9},
            {.op = Op::New, .dst = 10},
            {.op = Op::Call, .dst = 4, .imm = 9},
            {.op = Op::Br, .a = 4, .b = 7, .c = 5}}},
          {"d", {{.op = Op::Call, .dst = 4, .imm = 10}, {.op = Op::Br, .a = 4, .b = 6, .c = 7}}},
          {"e",
           {{.op = Op::Call, .dst = 3, .imm = 11},
            {.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 3, .imm = 9},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 3},
            {.op = Op::New, .dst = 11, .imm = 1},
            {.op = Op::ConstI32, .dst = 13, .imm = 7},
            {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 11, .c = 13, .imm = 2},
            {.op = Op::Call, .dst = 3, .imm = 12},
            {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 3, .imm = 1000},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 3},
            {.op = Op::New, .dst = 12, .imm = 3},
            {.op = Op::Call, .dst = 3, .imm = 13},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 3},
            {.op = Op::Ret, .a = 2}}},
          {"bad", {{.op = Op::ConstI32, .dst = 2, .imm = -1}, {.op = Op::Ret, .a = 2}}}};
      fn.calls = {
          {.callee = "Key.make", .args = {13}},
          {.callee = "Key.make", .args = {13}},
          {.callee = "Key.make", .args = {13}},
          {.callee = "eq", .args = {5, 6}, .type_args = {Type::ref_class("Key")}},
          {.callee = "eq", .args = {5, 6}, .type_args = {Type::ref_class("Any")}},
          {.callee = "eq", .args = {5, 7}, .type_args = {Type::ref_class("Key")}},
          {.callee = "eq_null", .args = {8, 5}, .type_args = {Type::ref_class("Key")}},
          {.callee = "hash", .args = {5}, .type_args = {Type::ref_class("Key")}},
          {.callee = "hash_null", .args = {8}, .type_args = {Type::ref_class("Key")}},
          {.callee = "eq", .args = {9, 10}, .type_args = {Type::ref_class("Plain")}},
          {.callee = "eq", .args = {9, 9}, .type_args = {Type::ref_class("Plain")}},
          {.callee = "hash", .args = {9}, .type_args = {Type::ref_class("Plain")}},
          {.callee = "hash", .args = {11}, .type_args = {Type::ref_class("Box", std::vector<Type>{Type::i32()})}},
          {.callee = "hash", .args = {12}, .type_args = {Type::ref_class("Sub")}}};
      fn.members = {{.cls = "Plain", .field = ""},
                    {.cls = "Box", .field = "", .type_args = {Type::i32()}},
                    {.cls = "Box", .field = "v", .type_args = {Type::i32()}},
                    {.cls = "Sub", .field = ""}};
    }
  });
}

}  // namespace kit::test
