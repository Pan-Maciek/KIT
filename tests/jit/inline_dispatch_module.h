#pragma once

#include "support/fixture.h"

inline kit::Module kInlineDispatch() {
  using namespace kit;
  return kit::test::fixture([](Module& m) {
    m.classes.push_back({.name = "I1",
                         .fields = {},
                         .is_interface = true,
                         .vdecls = {{.name = "m1", .params = {}, .ret = Type::i32(), .impl = ""}}});
    m.classes.push_back({.name = "I2",
                         .fields = {},
                         .is_interface = true,
                         .vdecls = {{.name = "m2", .params = {Type::i32()}, .ret = Type::i32(), .impl = ""}}});
    m.classes.push_back({.name = "I3",
                         .fields = {},
                         .is_interface = true,
                         .vdecls = {{.name = "m3", .params = {}, .ret = Type::i32(), .impl = ""}}});
    m.classes.push_back({.name = "I4",
                         .fields = {},
                         .is_interface = true,
                         .super_interfaces = {"I1"},
                         .super_interface_indices = {4294967295},
                         .super_interface_args = {{}},
                         .vdecls = {{.name = "m4", .params = {}, .ret = Type::i32(), .impl = ""}}});
    m.classes.push_back({.name = "IGet",
                         .fields = {},
                         .is_interface = true,
                         .vdecls = {{.name = "get", .params = {}, .ret = Type::param("T", 0), .impl = ""}},
                         .type_params = {{.name = "T", .bound = Type::void_()}}});
    m.classes.push_back({.name = "Other", .fields = {}});
    m.classes.push_back({.name = "F",
                         .fields = {},
                         .is_interface = true,
                         .vdecls = {{.name = "f", .params = {}, .ret = Type::i32(), .impl = ""}}});
    m.classes.push_back({.name = "Base",
                         .fields = {},
                         .iface_impls = {{.iface = "F", .entries = {{.name = "f", .sig = "[]", .impl = "Base.f"}}}}});
    m.classes.push_back({.name = "Sub1",
                         .fields = {},
                         .iface_impls = {{.iface = "F", .entries = {{.name = "f", .sig = "[]", .impl = "Sub1.f"}}}}});
    m.classes.push_back({.name = "Sub2",
                         .fields = {},
                         .iface_impls = {{.iface = "F", .entries = {{.name = "f", .sig = "[]", .impl = "Sub2.f"}}}}});
    m.classes.push_back({.name = "Sub3",
                         .fields = {},
                         .iface_impls = {{.iface = "F", .entries = {{.name = "f", .sig = "[]", .impl = "Sub3.f"}}}}});
    m.classes.push_back(
        {.name = "Impl",
         .fields = {{"v", Type::i32()}},
         .iface_impls = {{.iface = "I1", .entries = {{.name = "m1", .sig = "[]", .impl = "Impl.m1"}}},
                         {.iface = "I2", .entries = {{.name = "m2", .sig = "[i32]", .impl = "Impl.m2"}}},
                         {.iface = "I3", .entries = {{.name = "m3", .sig = "[]", .impl = "Impl.m3"}}},
                         {.iface = "I4", .entries = {{.name = "m4", .sig = "[]", .impl = "Impl.m4"}}},
                         {.iface = "IGet",
                          .iface_args = {Type::i32()},
                          .entries = {{.name = "get", .sig = "[]", .impl = "Impl.get"}}}}});
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Base.f";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"this", Type::ref_class("Base")}, {"r", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 1, .imm = 1}, {.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Sub1.f";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"this", Type::ref_class("Sub1")}, {"r", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 1, .imm = 10}, {.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Sub2.f";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"this", Type::ref_class("Sub2")}, {"r", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 1, .imm = 100}, {.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Sub3.f";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"this", Type::ref_class("Sub3")}, {"r", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 1, .imm = 1000}, {.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Impl.m1";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"this", Type::ref_class("Impl")}, {"r", Type::i32()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 0}, {.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "Impl", .field = "v"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Impl.m2";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"this", Type::ref_class("Impl")}, {"x", Type::i32()}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 0},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 1},
                     {.op = Op::Ret, .a = 2}}}};
      fn.members = {{.cls = "Impl", .field = "v"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Impl.m3";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"this", Type::ref_class("Impl")}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 0},
                     {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 2},
                     {.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "Impl", .field = "v"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Impl.m4";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"this", Type::ref_class("Impl")}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 0},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 50},
                     {.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "Impl", .field = "v"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Impl.get";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"this", Type::ref_class("Impl")}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 0},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 7},
                     {.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "Impl", .field = "v"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "poly_virt";
      fn.ret = Type::i32();
      fn.regs = {{"arr", Type::ref_array(Type::ref_class("F").or_null())},
                 {"s0", Type::ref_class("Base")},
                 {"s1", Type::ref_class("Sub1")},
                 {"s2", Type::ref_class("Sub2")},
                 {"s3", Type::ref_class("Sub3")},
                 {"cur", Type::ref_class("F").or_null()},
                 {"n", Type::i32()},
                 {"i", Type::i32()},
                 {"sum", Type::i32()},
                 {"t", Type::i32()},
                 {"c", Type::bool_()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::ConstI32, .dst = 6, .imm = 4},
            {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::Ref), .dst = 0, .a = 6},
            {.op = Op::New, .dst = 1},
            {.op = Op::New, .dst = 2, .imm = 1},
            {.op = Op::New, .dst = 3, .imm = 2},
            {.op = Op::New, .dst = 4, .imm = 3},
            {.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::Ref), .flags = kImmB, .a = 0, .c = 1},
            {.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::Ref), .flags = kImmB, .a = 0, .c = 2, .imm = 1},
            {.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::Ref), .flags = kImmB, .a = 0, .c = 3, .imm = 2},
            {.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::Ref), .flags = kImmB, .a = 0, .c = 4, .imm = 3},
            {.op = Op::ConstI32, .dst = 7},
            {.op = Op::ConstI32, .dst = 8},
            {.op = Op::Jmp, .b = 1}}},
          {"loop",
           {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 10, .a = 7, .b = 6},
            {.op = Op::Br, .a = 10, .b = 2, .c = 3}}},
          {"body",
           {{.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::Ref), .dst = 5, .a = 0, .b = 7},
            {.op = Op::NonNull, .dst = 5, .a = 5},
            {.op = Op::CallIface, .dst = 9},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 8, .a = 8, .b = 9},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 7, .a = 7, .imm = 1},
            {.op = Op::Jmp, .b = 1}}},
          {"done", {{.op = Op::Ret, .a = 8}}}};
      fn.calls = {{.callee = "F", .args = {5}, .method = "f"}};
      fn.members = {{.cls = "Base", .field = ""},
                    {.cls = "Sub1", .field = ""},
                    {.cls = "Sub2", .field = ""},
                    {.cls = "Sub3", .field = ""}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "poly_iface";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"x", Type::i32()},
                 {"o", Type::ref_class("Impl")},
                 {"i1", Type::ref_class("I1")},
                 {"i2", Type::ref_class("I2")},
                 {"i3", Type::ref_class("I3")},
                 {"i4", Type::ref_class("I4")},
                 {"ig", Type::ref_class("IGet", std::vector<Type>{Type::i32()})},
                 {"s", Type::i32()},
                 {"t", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::New, .dst = 1},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 1, .c = 0, .imm = 1},
                     {.op = Op::Mov, .dst = 2, .a = 1},
                     {.op = Op::Mov, .dst = 3, .a = 1},
                     {.op = Op::Mov, .dst = 4, .a = 1},
                     {.op = Op::Mov, .dst = 5, .a = 1},
                     {.op = Op::Mov, .dst = 6, .a = 1},
                     {.op = Op::CallIface, .dst = 7},
                     {.op = Op::CallIface, .dst = 8, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 7, .b = 8},
                     {.op = Op::CallIface, .dst = 8, .imm = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 7, .b = 8},
                     {.op = Op::CallIface, .dst = 8, .imm = 3},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 7, .b = 8},
                     {.op = Op::CallIface, .dst = 8, .imm = 4},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 7, .b = 8},
                     {.op = Op::CallIface, .dst = 8, .imm = 5},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 7, .b = 8},
                     {.op = Op::Ret, .a = 7}}}};
      fn.calls = {{.callee = "I1", .args = {2}, .method = "m1"},
                  {.callee = "I2", .args = {3, 0}, .method = "m2"},
                  {.callee = "I3", .args = {4}, .method = "m3"},
                  {.callee = "I1", .args = {5}, .method = "m1"},
                  {.callee = "I4", .args = {5}, .method = "m4"},
                  {.callee = "IGet", .args = {6}, .method = "get", .type_args = {Type::i32()}}};
      fn.members = {{.cls = "Impl", .field = ""}, {.cls = "Impl", .field = "v"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "type_checks";
      fn.ret = Type::i32();
      fn.regs = {{"b", Type::ref_class("Base").or_null()},
                 {"s1", Type::ref_class("Sub1").or_null()},
                 {"s3", Type::ref_class("Sub3").or_null()},
                 {"im", Type::ref_class("Impl").or_null()},
                 {"ot", Type::ref_class("Other").or_null()},
                 {"z", Type::ref_class("Base").or_null()},
                 {"arr", Type::ref_array(Type::i32()).or_null()},
                 {"arrb", Type::ref_array(Type::ref_class("Base").or_null()).or_null()},
                 {"c", Type::bool_()},
                 {"res", Type::i32()},
                 {"n", Type::i32()},
                 {"s2", Type::ref_class("F").or_null()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::ConstI32, .dst = 9},
            {.op = Op::New, .dst = 0},
            {.op = Op::New, .dst = 1, .imm = 1},
            {.op = Op::New, .dst = 2, .imm = 2},
            {.op = Op::New, .dst = 3, .imm = 3},
            {.op = Op::New, .dst = 4, .imm = 4},
            {.op = Op::ConstI32, .dst = 10, .imm = 2},
            {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 10},
            {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::Ref), .dst = 7, .a = 10},
            {.op = Op::IsType, .dst = 8, .a = 1},
            {.op = Op::Br, .a = 8, .b = 1, .c = 2}}},
          {"ok1",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 9, .a = 9, .imm = 1},
            {.op = Op::Jmp, .b = 2}}},
          {"skip1", {{.op = Op::IsType, .dst = 8, .a = 0}, {.op = Op::Br, .a = 8, .b = 20, .c = 3}}},
          {"ok2", {{.op = Op::IsType, .dst = 8, .a = 5}, {.op = Op::Br, .a = 8, .b = 20, .c = 4}}},
          {"ok3", {{.op = Op::IsType, .dst = 8, .a = 2, .imm = 1}, {.op = Op::Br, .a = 8, .b = 5, .c = 6}}},
          {"ok4",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 9, .a = 9, .imm = 2},
            {.op = Op::Jmp, .b = 6}}},
          {"skip4", {{.op = Op::IsType, .dst = 8, .a = 4, .imm = 1}, {.op = Op::Br, .a = 8, .b = 20, .c = 7}}},
          {"ok5", {{.op = Op::IsType, .dst = 8, .a = 3, .imm = 2}, {.op = Op::Br, .a = 8, .b = 8, .c = 9}}},
          {"ok6",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 9, .a = 9, .imm = 4},
            {.op = Op::Jmp, .b = 9}}},
          {"skip6", {{.op = Op::IsType, .dst = 8, .a = 3, .imm = 3}, {.op = Op::Br, .a = 8, .b = 10, .c = 11}}},
          {"ok7",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 9, .a = 9, .imm = 8},
            {.op = Op::Jmp, .b = 11}}},
          {"skip7", {{.op = Op::IsType, .dst = 8, .a = 4, .imm = 2}, {.op = Op::Br, .a = 8, .b = 20, .c = 12}}},
          {"ok8", {{.op = Op::IsType, .dst = 8, .a = 6, .imm = 4}, {.op = Op::Br, .a = 8, .b = 13, .c = 14}}},
          {"ok9",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 9, .a = 9, .imm = 16},
            {.op = Op::Jmp, .b = 14}}},
          {"skip9", {{.op = Op::IsType, .dst = 8, .a = 6, .imm = 3}, {.op = Op::Br, .a = 8, .b = 20, .c = 15}}},
          {"ok10", {{.op = Op::IsType, .dst = 8, .a = 7, .imm = 5}, {.op = Op::Br, .a = 8, .b = 16, .c = 17}}},
          {"ok11",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 9, .a = 9, .imm = 32},
            {.op = Op::Jmp, .b = 17}}},
          {"skip11",
           {{.op = Op::Cast, .dst = 11, .a = 2, .imm = 6},
            {.op = Op::Cast, .dst = 0, .a = 5, .imm = 7},
            {.op = Op::IsType, .dst = 8, .a = 11, .imm = 8},
            {.op = Op::Br, .a = 8, .b = 18, .c = 19}}},
          {"ok12",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 9, .a = 9, .imm = 64},
            {.op = Op::Jmp, .b = 19}}},
          {"skip12", {{.op = Op::Ret, .a = 9}}},
          {"bad", {{.op = Op::ConstI32, .dst = 9, .imm = -1}, {.op = Op::Ret, .a = 9}}}};
      fn.members = {{.cls = "Base", .field = ""},
                    {.cls = "Sub1", .field = ""},
                    {.cls = "Sub3", .field = ""},
                    {.cls = "Impl", .field = ""},
                    {.cls = "Other", .field = ""}};
      fn.type_ops = {Type::ref_class("Sub1"),        Type::ref_class("F"),
                     Type::ref_class("I4"),          Type::ref_class("I1"),
                     Type::ref_array(Type::i32()),   Type::ref_array(Type::ref_class("Base").or_null()),
                     Type::ref_class("F").or_null(), Type::ref_class("Base").or_null(),
                     Type::ref_class("Sub3")};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "cast_dirty_fail";
      fn.ret = Type::ref_class("Sub1").or_null();
      fn.regs = {{"o", Type::ref_class("Other").or_null()}, {"r", Type::ref_class("Sub1").or_null()}};
      fn.blocks = {{"entry", {{.op = Op::New, .dst = 0}, {.op = Op::Cast, .dst = 1, .a = 0}, {.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "Other", .field = ""}};
      fn.type_ops = {Type::ref_class("Sub1").or_null()};
    }
  });
}
