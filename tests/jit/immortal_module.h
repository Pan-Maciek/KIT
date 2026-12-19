#pragma once

#include "support/fixture.h"

// Immortal classes (docs/internals/ir.md, Immortal classes; docs/design/objects.md): every way compiled code reaches an instance or the entries.
inline kit::Module kImmortal() {
  using namespace kit;
  return kit::test::fixture([](Module& m) {
    m.classes.push_back({.name = "Shape",
                         .fields = {},
                         .is_interface = true,
                         .vdecls = {{.name = "area", .params = {}, .ret = Type::i32(), .impl = ""}}});
    m.classes.push_back({.name = "Get",
                         .fields = {},
                         .is_interface = true,
                         .vdecls = {{.name = "get", .params = {}, .ret = Type::param("T", 0), .impl = ""}},
                         .type_params = {{.name = "T", .bound = Type::void_()}}});
    m.classes.push_back(
        {.name = "Box",
         .fields = {{"v", Type::i32()}},
         .iface_impls = {{.iface = "Shape", .entries = {{.name = "area", .sig = "[]", .impl = "Box.area"}}}}});
    m.classes.push_back({.name = "Ex", .fields = {{"code", Type::i32()}}});
    m.classes.push_back(
        {.name = "Zero",
         .fields = {},
         .iface_impls = {{.iface = "Shape", .entries = {{.name = "area", .sig = "[]", .impl = "Zero.area"}}},
                         {.iface = "Get",
                          .iface_args = {Type::i32()},
                          .entries = {{.name = "get", .sig = "[]", .impl = "Zero.get"}}}},
         .immortal_count = 1});
    m.classes.push_back({.name = "Plain", .fields = {{"n", Type::i32()}}, .immortal_count = 2});
    m.classes.push_back({.name = "Holder", .fields = {{"box", Type::ref_class("Box").or_null()}}, .immortal_count = 1});
    m.classes.push_back(
        {.name = "Config",
         .fields = {{.name = "retries", .type = Type::i32(), .readonly = true},
                    {"box", Type::ref_class("Box").or_null()},
                    {"hits", Type::i32()}},
         .iface_impls = {{.iface = "Shape", .entries = {{.name = "area", .sig = "[]", .impl = "Config.area"}}}},
         .immortal_count = 1,
         .immortal_init = "Config::__init"});
    m.classes.push_back(
        {.name = "Op",
         .fields = {{.name = "ordinal", .type = Type::i32(), .readonly = true},
                    {"box", Type::ref_class("Box").or_null()}},
         .iface_impls = {{.iface = "Shape", .entries = {{.name = "area", .sig = "[]", .impl = "Op.area"}}}},
         .immortal_count = 3,
         .immortal_init = "Op::__init"});
    m.classes.push_back(
        {.name = "A", .fields = {{"n", Type::i32()}}, .immortal_count = 1, .immortal_init = "A::__init"});
    m.classes.push_back(
        {.name = "B", .fields = {{"n", Type::i32()}}, .immortal_count = 1, .immortal_init = "B::__init"});
    m.classes.push_back(
        {.name = "Failing", .fields = {{"n", Type::i32()}}, .immortal_count = 1, .immortal_init = "Failing::__init"});
    m.classes.push_back(
        {.name = "Thrown", .fields = {{"n", Type::i32()}}, .immortal_count = 1, .immortal_init = "Thrown::__init"});
    m.classes.push_back(
        {.name = "Caught", .fields = {{"n", Type::i32()}}, .immortal_count = 1, .immortal_init = "Caught::__init"});
    m.classes.push_back(
        {.name = "Chain", .fields = {{"n", Type::i32()}}, .immortal_count = 2, .immortal_init = "Chain::__init"});
    m.globals.push_back({"inits", Type::i32()});
    m.globals.push_back({"attempts", Type::i32()});
    m.globals.push_back({"escaped", Type::ref_class("Failing").or_null()});
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Box.area";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"this", Type::ref_class("Box")}, {"r", Type::i32()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 0}, {.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "Box", .field = "v"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Zero.area";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"this", Type::ref_class("Zero")}, {"r", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 1, .imm = 7}, {.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Zero.get";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"this", Type::ref_class("Zero")}, {"r", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 1, .imm = 9}, {.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Config.area";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"this", Type::ref_class("Config")}, {"r", Type::i32()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 0}, {.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "Config", .field = "retries"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Op.area";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"this", Type::ref_class("Op")}, {"r", Type::i32()}, {"k", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 0},
                     {.op = Op::ConstI32, .dst = 2, .imm = 100},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 1, .b = 2},
                     {.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "Op", .field = "ordinal"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Config::__init";
      fn.num_params = 1;
      fn.regs = {{"this", Type::ref_class("Config")},
                 {"b", Type::ref_class("Box")},
                 {"i", Type::i32()},
                 {"one", Type::i32()},
                 {"n", Type::i32()},
                 {"c", Type::bool_()},
                 {"g", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::GlobalLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 6},
                     {.op = Op::ConstI32, .dst = 3, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 6, .b = 3},
                     {.op = Op::GlobalStore, .mod = kit::test::mod(TypeKind::I32), .a = 6},
                     {.op = Op::ConstI32, .dst = 4, .imm = 3},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 0, .c = 4},
                     {.op = Op::ConstI32, .dst = 2},
                     {.op = Op::Jmp, .b = 1}}},
                   {"loop",
                    {{.op = Op::New, .dst = 1, .imm = 1},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 1, .c = 2, .imm = 2},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::Ref), .a = 0, .c = 1, .imm = 3},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 3},
                     {.op = Op::ConstI32, .dst = 4, .imm = 50},
                     {.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 2, .b = 4},
                     {.op = Op::Br, .a = 5, .b = 1, .c = 2}}},
                   {"done", {{.op = Op::Ret}}}};
      fn.members = {{.cls = "Config", .field = "retries"},
                    {.cls = "Box", .field = ""},
                    {.cls = "Box", .field = "v"},
                    {.cls = "Config", .field = "box"}};
      fn.globals = {{.name = "inits"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Op::__init";
      fn.num_params = 1;
      fn.regs = {{"es", Type::ref_array(Type::ref_class("Op"), ArrayKind::Immutable)},
                 {"o", Type::ref_class("Op")},
                 {"b", Type::ref_class("Box")},
                 {"i", Type::i32()},
                 {"len", Type::i32()},
                 {"one", Type::i32()},
                 {"c", Type::bool_()},
                 {"g", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::GlobalLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 7},
                     {.op = Op::ConstI32, .dst = 5, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 7, .b = 5},
                     {.op = Op::GlobalStore, .mod = kit::test::mod(TypeKind::I32), .a = 7},
                     {.op = Op::ConstI32, .dst = 3},
                     {.op = Op::ArrayLen, .dst = 4, .a = 0},
                     {.op = Op::Jmp, .b = 1}}},
                   {"loop",
                    {{.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::Ref), .dst = 1, .a = 0, .b = 3},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 1, .c = 3},
                     {.op = Op::New, .dst = 2, .imm = 1},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 2, .c = 3, .imm = 2},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::Ref), .a = 1, .c = 2, .imm = 3},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 5},
                     {.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 3, .b = 4},
                     {.op = Op::Br, .a = 6, .b = 1, .c = 2}}},
                   {"done", {{.op = Op::Ret}}}};
      fn.members = {{.cls = "Op", .field = "ordinal"},
                    {.cls = "Box", .field = ""},
                    {.cls = "Box", .field = "v"},
                    {.cls = "Op", .field = "box"}};
      fn.globals = {{.name = "inits"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "A::__init";
      fn.num_params = 1;
      fn.regs = {{"this", Type::ref_class("A")}, {"b", Type::ref_class("B")}};
      fn.blocks = {{"entry", {{.op = Op::ConstObj, .dst = 1, .a = 0}, {.op = Op::Ret}}}};
      fn.members = {{.cls = "B", .field = ""}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "B::__init";
      fn.num_params = 1;
      fn.regs = {{"this", Type::ref_class("B")}, {"a", Type::ref_class("A")}};
      fn.blocks = {{"entry", {{.op = Op::ConstObj, .dst = 1, .a = 0}, {.op = Op::Ret}}}};
      fn.members = {{.cls = "A", .field = ""}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Chain::__init";
      fn.num_params = 1;
      fn.regs = {{"es", Type::ref_array(Type::ref_class("Chain"), ArrayKind::Immutable)},
                 {"o", Type::ref_class("Chain")}};
      fn.blocks = {{"entry", {{.op = Op::ConstObj, .dst = 1, .a = 1}, {.op = Op::Ret}}}};
      fn.members = {{.cls = "Chain", .field = ""}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Failing::__init";
      fn.num_params = 1;
      fn.regs = {{"this", Type::ref_class("Failing")},
                 {"g", Type::i32()},
                 {"two", Type::i32()},
                 {"one", Type::i32()},
                 {"c", Type::bool_()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::GlobalStore, .mod = kit::test::mod(TypeKind::Ref), .a = 0},
            {.op = Op::GlobalLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .imm = 1},
            {.op = Op::ConstI32, .dst = 3, .imm = 1},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 1, .b = 3},
            {.op = Op::GlobalStore, .mod = kit::test::mod(TypeKind::I32), .a = 1, .imm = 1},
            {.op = Op::ConstI32, .dst = 2, .imm = 2},
            {.op = Op::Le, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 1, .b = 2},
            {.op = Op::Br, .a = 4, .b = 1, .c = 2}}},
          {"fail", {{.op = Op::Trap}}},
          {"ok", {{.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 0, .c = 1}, {.op = Op::Ret}}}};
      fn.members = {{.cls = "Failing", .field = "n"}};
      fn.globals = {{.name = "escaped"}, {.name = "attempts"}};
      fn.strings = {"not yet"};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Thrown::__init";
      fn.num_params = 1;
      fn.regs = {{"this", Type::ref_class("Thrown")},
                 {"g", Type::i32()},
                 {"two", Type::i32()},
                 {"one", Type::i32()},
                 {"c", Type::bool_()},
                 {"e", Type::ref_class("Ex")}};
      fn.blocks = {
          {"entry",
           {{.op = Op::GlobalLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 1},
            {.op = Op::ConstI32, .dst = 3, .imm = 1},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 1, .b = 3},
            {.op = Op::GlobalStore, .mod = kit::test::mod(TypeKind::I32), .a = 1},
            {.op = Op::ConstI32, .dst = 2, .imm = 2},
            {.op = Op::Le, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 1, .b = 2},
            {.op = Op::Br, .a = 4, .b = 1, .c = 2}}},
          {"fail",
           {{.op = Op::New, .dst = 5},
            {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 5, .c = 1, .imm = 1},
            {.op = Op::Throw, .a = 5}}},
          {"ok",
           {{.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 0, .c = 1, .imm = 2}, {.op = Op::Ret}}}};
      fn.members = {{.cls = "Ex", .field = ""}, {.cls = "Ex", .field = "code"}, {.cls = "Thrown", .field = "n"}};
      fn.globals = {{.name = "attempts"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "stateless";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"k", Type::i32()},
                 {"z", Type::ref_class("Zero")},
                 {"z2", Type::ref_class("Zero")},
                 {"s", Type::ref_class("Shape")},
                 {"n", Type::ref_class("Shape").or_null()},
                 {"o", Type::ref_class("Shape")},
                 {"b", Type::ref_class("Box")},
                 {"c", Type::bool_()},
                 {"r", Type::i32()},
                 {"x", Type::i32()},
                 {"ten", Type::i32()},
                 {"i", Type::i32()},
                 {"one", Type::i32()},
                 {"cz", Type::ref_class("Zero")}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 10, .imm = 10},
                     {.op = Op::ConstI32, .dst = 12, .imm = 1},
                     {.op = Op::ConstI32, .dst = 8},
                     {.op = Op::ConstI32, .dst = 11},
                     {.op = Op::Jmp, .b = 1}}},
                   {"loop",
                    {{.op = Op::ConstObj, .dst = 1, .a = 0},
                     {.op = Op::ConstObj, .dst = 2, .a = 0},
                     {.op = Op::Eq, .mod = kit::test::mod(TypeKind::Ref), .dst = 7, .a = 1, .b = 2},
                     {.op = Op::Br, .a = 7, .b = 2, .c = 9}}},
                   {"l1",
                    {{.op = Op::Mov, .dst = 3, .a = 1},
                     {.op = Op::IsType, .dst = 7, .a = 3},
                     {.op = Op::Br, .a = 7, .b = 3, .c = 9}}},
                   {"l2",
                    {{.op = Op::ConstNull, .dst = 4},
                     {.op = Op::IsType, .dst = 7, .a = 4, .imm = 1},
                     {.op = Op::Br, .a = 7, .b = 9, .c = 4}}},
                   {"l3",
                    {{.op = Op::New, .dst = 6, .imm = 1},
                     {.op = Op::Mov, .dst = 5, .a = 6},
                     {.op = Op::IsType, .dst = 7, .a = 5},
                     {.op = Op::Br, .a = 7, .b = 9, .c = 5}}},
                   {"l4",
                    {{.op = Op::Cast, .dst = 13, .a = 3},
                     {.op = Op::Ne, .mod = kit::test::mod(TypeKind::Ref), .dst = 7, .a = 13, .b = 1},
                     {.op = Op::Br, .a = 7, .b = 9, .c = 6}}},
                   {"l5",
                    {{.op = Op::CallIface, .dst = 9},
                     {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .dst = 8, .a = 8, .b = 10},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 8, .a = 8, .b = 9},
                     {.op = Op::CallIface, .dst = 9, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 8, .a = 8, .b = 9},
                     {.op = Op::CallIface, .dst = 9, .imm = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 8, .a = 8, .b = 9},
                     {.op = Op::IsType, .dst = 7, .a = 3, .imm = 2},
                     {.op = Op::Br, .a = 7, .b = 7, .c = 9}}},
                   {"l6",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 11, .a = 11, .b = 12},
                     {.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 11, .b = 0},
                     {.op = Op::Br, .a = 7, .b = 1, .c = 8}}},
                   {"done", {{.op = Op::Ret, .a = 8}}},
                   {"bad", {{.op = Op::Trap}}}};
      fn.calls = {{.callee = "Shape", .args = {1}, .method = "area"},
                  {.callee = "Shape", .args = {3}, .method = "area"},
                  {.callee = "Get", .args = {1}, .method = "get", .type_args = {Type::i32()}}};
      fn.members = {{.cls = "Zero", .field = ""}, {.cls = "Box", .field = ""}};
      fn.type_ops = {Type::ref_class("Zero"), Type::ref_class("Zero").or_null(), Type::ref_class("Shape")};
      fn.strings = {"identity"};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "bad_cast";
      fn.ret = Type::i32();
      fn.regs = {{"b", Type::ref_class("Box")},
                 {"s", Type::ref_class("Shape")},
                 {"z", Type::ref_class("Zero")},
                 {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::New, .dst = 0},
                     {.op = Op::Mov, .dst = 1, .a = 0},
                     {.op = Op::Cast, .dst = 2, .a = 1},
                     {.op = Op::ConstI32, .dst = 3},
                     {.op = Op::Ret, .a = 3}}}};
      fn.members = {{.cls = "Box", .field = ""}};
      fn.type_ops = {Type::ref_class("Zero")};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "null_cast";
      fn.ret = Type::i32();
      fn.regs = {{"s", Type::ref_class("Shape").or_null()},
                 {"z", Type::ref_class("Zero").or_null()},
                 {"n", Type::ref_class("Zero").or_null()},
                 {"c", Type::bool_()},
                 {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstNull, .dst = 0},
                     {.op = Op::Cast, .dst = 1, .a = 0},
                     {.op = Op::ConstNull, .dst = 2},
                     {.op = Op::Eq, .mod = kit::test::mod(TypeKind::Ref), .dst = 3, .a = 1, .b = 2},
                     {.op = Op::Br, .a = 3, .b = 1, .c = 2}}},
                   {"yes", {{.op = Op::ConstI32, .dst = 4, .imm = 1}, {.op = Op::Ret, .a = 4}}},
                   {"no", {{.op = Op::ConstI32, .dst = 4}, {.op = Op::Ret, .a = 4}}}};
      fn.type_ops = {Type::ref_class("Zero")};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "plain";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"k", Type::i32()},
                 {"a", Type::ref_class("Plain")},
                 {"b", Type::ref_class("Plain")},
                 {"x", Type::i32()},
                 {"y", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstObj, .dst = 1, .a = 0},
                     {.op = Op::ConstObj, .dst = 2, .a = 1},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 1, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 0},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 1, .c = 3, .imm = 1},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 2, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 4},
                     {.op = Op::Ret, .a = 3}}}};
      fn.members = {{.cls = "Plain", .field = ""}, {.cls = "Plain", .field = "n"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "peek";
      fn.ret = Type::i32();
      fn.regs = {{"c", Type::ref_class("Config")}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstObj, .dst = 0, .a = 0},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 0, .imm = 1},
                     {.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "Config", .field = ""}, {.cls = "Config", .field = "retries"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "unused";
      fn.ret = Type::i32();
      fn.regs = {{"c", Type::ref_class("Config")}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstObj, .dst = 0, .a = 0},
                     {.op = Op::GlobalLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 1},
                     {.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "Config", .field = ""}};
      fn.globals = {{.name = "inits"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "lazy";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"k", Type::i32()},
                 {"c", Type::ref_class("Config")},
                 {"s", Type::ref_class("Shape")},
                 {"b", Type::ref_class("Box").or_null()},
                 {"bn", Type::ref_class("Box")},
                 {"x", Type::i32()},
                 {"r", Type::i32()},
                 {"i", Type::i32()},
                 {"one", Type::i32()},
                 {"t", Type::bool_()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 6},
                     {.op = Op::ConstI32, .dst = 7},
                     {.op = Op::ConstI32, .dst = 8, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"loop",
                    {{.op = Op::Call, .dst = 5},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 6, .b = 5},
                     {.op = Op::ConstObj, .dst = 1, .a = 0},
                     {.op = Op::Mov, .dst = 2, .a = 1},
                     {.op = Op::CallIface, .dst = 5, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 6, .b = 5},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::Ref), .dst = 3, .a = 1, .imm = 1},
                     {.op = Op::NonNull, .dst = 4, .a = 3},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 4, .imm = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 6, .b = 5},
                     {.op = Op::IsType, .dst = 9, .a = 2},
                     {.op = Op::Br, .a = 9, .b = 2, .c = 4}}},
                   {"next",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 7, .b = 8},
                     {.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 9, .a = 7, .b = 0},
                     {.op = Op::Br, .a = 9, .b = 1, .c = 3}}},
                   {"done",
                    {{.op = Op::GlobalLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 5},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 6, .b = 5},
                     {.op = Op::Ret, .a = 6}}},
                   {"bad", {{.op = Op::Trap}}}};
      fn.calls = {{.callee = "peek", .args = {}}, {.callee = "Shape", .args = {2}, .method = "area"}};
      fn.members = {{.cls = "Config", .field = ""}, {.cls = "Config", .field = "box"}, {.cls = "Box", .field = "v"}};
      fn.globals = {{.name = "inits"}};
      fn.type_ops = {Type::ref_class("Config")};
      fn.strings = {"identity"};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "entries";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"k", Type::i32()},
                 {"es", Type::ref_array(Type::ref_class("Op"), ArrayKind::Immutable)},
                 {"o", Type::ref_class("Op")},
                 {"one_op", Type::ref_class("Op")},
                 {"s", Type::ref_class("Shape")},
                 {"b", Type::ref_class("Box").or_null()},
                 {"bn", Type::ref_class("Box")},
                 {"x", Type::i32()},
                 {"r", Type::i32()},
                 {"i", Type::i32()},
                 {"j", Type::i32()},
                 {"len", Type::i32()},
                 {"one", Type::i32()},
                 {"t", Type::bool_()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 8},
                     {.op = Op::ConstI32, .dst = 9},
                     {.op = Op::ConstI32, .dst = 12, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"outer",
                    {{.op = Op::ConstEntries, .dst = 1},
                     {.op = Op::ArrayLen, .dst = 11, .a = 1},
                     {.op = Op::ConstI32, .dst = 10},
                     {.op = Op::Jmp, .b = 2}}},
                   {"inner",
                    {{.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::Ref), .dst = 2, .a = 1, .b = 10},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 2, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 8, .a = 8, .b = 7},
                     {.op = Op::Mov, .dst = 4, .a = 2},
                     {.op = Op::CallIface, .dst = 7},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 8, .a = 8, .b = 7},
                     {.op = Op::ConstObj, .dst = 3, .a = 1},
                     {.op = Op::Eq, .mod = kit::test::mod(TypeKind::Ref), .dst = 13, .a = 2, .b = 3},
                     {.op = Op::Br, .a = 13, .b = 3, .c = 4}}},
                   {"second",
                    {{.op = Op::CallIface, .dst = 7, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 8, .a = 8, .b = 7},
                     {.op = Op::Jmp, .b = 4}}},
                   {"tail",
                    {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::Ref), .dst = 5, .a = 2, .imm = 2},
                     {.op = Op::NonNull, .dst = 6, .a = 5},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 6, .imm = 3},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 8, .a = 8, .b = 7},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 10, .a = 10, .b = 12},
                     {.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 13, .a = 10, .b = 11},
                     {.op = Op::Br, .a = 13, .b = 2, .c = 5}}},
                   {"next",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 9, .a = 9, .b = 12},
                     {.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 13, .a = 9, .b = 0},
                     {.op = Op::Br, .a = 13, .b = 1, .c = 6}}},
                   {"done", {{.op = Op::Ret, .a = 8}}}};
      fn.calls = {{.callee = "Shape", .args = {4}, .method = "area"},
                  {.callee = "Shape", .args = {3}, .method = "area"}};
      fn.members = {{.cls = "Op", .field = ""},
                    {.cls = "Op", .field = "ordinal"},
                    {.cls = "Op", .field = "box"},
                    {.cls = "Box", .field = "v"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "churn";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"k", Type::i32()},
                 {"c", Type::ref_class("Config")},
                 {"h", Type::ref_class("Holder")},
                 {"a", Type::ref_class("Op")},
                 {"b", Type::ref_class("Box")},
                 {"g", Type::ref_class("Box")},
                 {"q", Type::ref_class("Box").or_null()},
                 {"x", Type::i32()},
                 {"r", Type::i32()},
                 {"i", Type::i32()},
                 {"one", Type::i32()},
                 {"t", Type::bool_()},
                 {"ten", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 8},
                     {.op = Op::ConstI32, .dst = 9},
                     {.op = Op::ConstI32, .dst = 10, .imm = 1},
                     {.op = Op::ConstI32, .dst = 12, .imm = 1000},
                     {.op = Op::Jmp, .b = 1}}},
                   {"loop",
                    {{.op = Op::ConstObj, .dst = 1, .a = 0},
                     {.op = Op::ConstObj, .dst = 2, .a = 0, .imm = 1},
                     {.op = Op::ConstObj, .dst = 3, .a = 2, .imm = 2},
                     {.op = Op::New, .dst = 4, .imm = 3},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 4, .c = 9, .imm = 4},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::Ref), .a = 1, .c = 4, .imm = 5},
                     {.op = Op::New, .dst = 4, .imm = 3},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 9, .b = 12},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 4, .c = 7, .imm = 4},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::Ref), .a = 2, .c = 4, .imm = 6},
                     {.op = Op::New, .dst = 4, .imm = 3},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 7, .b = 12},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 4, .c = 7, .imm = 4},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::Ref), .a = 3, .c = 4, .imm = 7},
                     {.op = Op::New, .dst = 5, .imm = 3},
                     {.op = Op::New, .dst = 5, .imm = 3},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::Ref), .dst = 6, .a = 1, .imm = 5},
                     {.op = Op::NonNull, .dst = 5, .a = 6},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 5, .imm = 4},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 8, .a = 8, .b = 7},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::Ref), .dst = 6, .a = 2, .imm = 6},
                     {.op = Op::NonNull, .dst = 5, .a = 6},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 5, .imm = 4},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 8, .a = 8, .b = 7},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::Ref), .dst = 6, .a = 3, .imm = 7},
                     {.op = Op::NonNull, .dst = 5, .a = 6},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 5, .imm = 4},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 8, .a = 8, .b = 7},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 9, .a = 9, .b = 10},
                     {.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 11, .a = 9, .b = 0},
                     {.op = Op::Br, .a = 11, .b = 1, .c = 2}}},
                   {"done", {{.op = Op::Ret, .a = 8}}}};
      fn.members = {{.cls = "Config", .field = ""},    {.cls = "Holder", .field = ""},
                    {.cls = "Op", .field = ""},        {.cls = "Box", .field = ""},
                    {.cls = "Box", .field = "v"},      {.cls = "Config", .field = "box"},
                    {.cls = "Holder", .field = "box"}, {.cls = "Op", .field = "box"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "cycle";
      fn.ret = Type::i32();
      fn.regs = {{"a", Type::ref_class("A")}, {"r", Type::i32()}};
      fn.blocks = {
          {"entry", {{.op = Op::ConstObj, .dst = 0, .a = 0}, {.op = Op::ConstI32, .dst = 1}, {.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "A", .field = ""}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "self_cycle";
      fn.ret = Type::i32();
      fn.regs = {{"c", Type::ref_class("Chain")}, {"r", Type::i32()}};
      fn.blocks = {
          {"entry", {{.op = Op::ConstObj, .dst = 0, .a = 0}, {.op = Op::ConstI32, .dst = 1}, {.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "Chain", .field = ""}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "failing";
      fn.ret = Type::i32();
      fn.regs = {{"f", Type::ref_class("Failing")}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstObj, .dst = 0, .a = 0},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 0, .imm = 1},
                     {.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "Failing", .field = ""}, {.cls = "Failing", .field = "n"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "thrown";
      fn.ret = Type::i32();
      fn.regs = {{"f", Type::ref_class("Thrown")}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstObj, .dst = 0, .a = 0},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 0, .imm = 1},
                     {.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "Thrown", .field = ""}, {.cls = "Thrown", .field = "n"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "retry";
      fn.ret = Type::i32();
      fn.regs = {{"f", Type::ref_class("Thrown")},
                 {"e", Type::ref_class("Ex")},
                 {"r", Type::i32()},
                 {"x", Type::i32()},
                 {"ten", Type::i32()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::ConstI32, .dst = 2}, {.op = Op::ConstI32, .dst = 4, .imm = 10}, {.op = Op::Jmp, .b = 1}}},
          {"try", {{.op = Op::ConstObj, .dst = 0, .a = 0}, {.op = Op::Jmp, .b = 3}}},
          {"handler",
           {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 1, .imm = 1},
            {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 4},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 3},
            {.op = Op::Jmp, .b = 1}}},
          {"done",
           {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 0, .imm = 2},
            {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 4},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 3},
            {.op = Op::Ret, .a = 2}}}};
      fn.members = {{.cls = "Thrown", .field = ""}, {.cls = "Ex", .field = "code"}, {.cls = "Thrown", .field = "n"}};
      fn.handlers = {{.start_block = 1, .end_block = 3, .catch_class = "Ex", .handler_block = 2, .ex_reg = 1}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Caught::__init";
      fn.num_params = 1;
      fn.regs = {{"this", Type::ref_class("Caught")}, {"e", Type::ref_class("Ex")}, {"x", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::Jmp, .b = 1}}},
                   {"try",
                    {{.op = Op::New, .dst = 1},
                     {.op = Op::ConstI32, .dst = 2, .imm = 41},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 1, .c = 2, .imm = 1},
                     {.op = Op::Throw, .a = 1}}},
                   {"handler",
                    {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 1, .imm = 1},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 0, .c = 2, .imm = 2},
                     {.op = Op::Ret}}}};
      fn.members = {{.cls = "Ex", .field = ""}, {.cls = "Ex", .field = "code"}, {.cls = "Caught", .field = "n"}};
      fn.handlers = {{.start_block = 1, .end_block = 3, .catch_class = "Ex", .handler_block = 2, .ex_reg = 1}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "caught";
      fn.ret = Type::i32();
      fn.regs = {{"c", Type::ref_class("Caught")}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstObj, .dst = 0, .a = 0},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 0, .imm = 1},
                     {.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "Caught", .field = ""}, {.cls = "Caught", .field = "n"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "folds";
      fn.ret = Type::bool_();
      fn.regs = {{"a", Type::ref_class("Zero")},
                 {"b", Type::ref_class("Zero")},
                 {"p", Type::ref_class("Plain")},
                 {"q", Type::ref_class("Plain")},
                 {"s", Type::ref_class("Shape")},
                 {"n", Type::ref_class("Shape").or_null()},
                 {"es", Type::ref_array(Type::ref_class("Op"), ArrayKind::Immutable)},
                 {"fs", Type::ref_array(Type::ref_class("Op"), ArrayKind::Immutable)},
                 {"c", Type::ref_class("Config")},
                 {"t", Type::bool_()},
                 {"u", Type::bool_()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstObj, .dst = 0, .a = 0},
                     {.op = Op::ConstObj, .dst = 1, .a = 0},
                     {.op = Op::ConstObj, .dst = 2, .a = 0, .imm = 1},
                     {.op = Op::ConstObj, .dst = 3, .a = 1, .imm = 1},
                     {.op = Op::ConstEntries, .dst = 6, .imm = 2},
                     {.op = Op::ConstEntries, .dst = 7, .imm = 2},
                     {.op = Op::ConstObj, .dst = 8, .a = 0, .imm = 3},
                     {.op = Op::Mov, .dst = 4, .a = 0},
                     {.op = Op::ConstNull, .dst = 5},
                     {.op = Op::Eq, .mod = kit::test::mod(TypeKind::Ref), .dst = 9, .a = 0, .b = 1},
                     {.op = Op::Ne, .mod = kit::test::mod(TypeKind::Ref), .dst = 10, .a = 2, .b = 3},
                     {.op = Op::And, .mod = kit::test::mod(TypeKind::Bool), .dst = 9, .a = 9, .b = 10},
                     {.op = Op::Eq, .mod = kit::test::mod(TypeKind::Ref), .dst = 10, .a = 6, .b = 7},
                     {.op = Op::And, .mod = kit::test::mod(TypeKind::Bool), .dst = 9, .a = 9, .b = 10},
                     {.op = Op::Ne, .mod = kit::test::mod(TypeKind::Ref), .dst = 10, .a = 4, .b = 5},
                     {.op = Op::And, .mod = kit::test::mod(TypeKind::Bool), .dst = 9, .a = 9, .b = 10},
                     {.op = Op::Ret, .a = 9}}}};
      fn.members = {{.cls = "Zero", .field = ""},
                    {.cls = "Plain", .field = ""},
                    {.cls = "Op", .field = ""},
                    {.cls = "Config", .field = ""}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "generic";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.type_params = {{.name = "T", .bound = Type::void_()}};
      fn.regs = {{"x", Type::param("T", 0)},
                 {"z", Type::ref_class("Zero")},
                 {"c", Type::ref_class("Config")},
                 {"es", Type::ref_array(Type::ref_class("Op"), ArrayKind::Immutable)},
                 {"s", Type::ref_class("Shape")},
                 {"t", Type::bool_()},
                 {"r", Type::i32()},
                 {"y", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstObj, .dst = 1, .a = 0},
                     {.op = Op::ConstObj, .dst = 2, .a = 0, .imm = 1},
                     {.op = Op::ConstEntries, .dst = 3, .imm = 2},
                     {.op = Op::CallIface, .dst = 6},
                     {.op = Op::CallIface, .dst = 7, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 6, .b = 7},
                     {.op = Op::ArrayLen, .dst = 7, .a = 3},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 6, .b = 7},
                     {.op = Op::Mov, .dst = 4, .a = 1},
                     {.op = Op::IsType, .dst = 5, .a = 4},
                     {.op = Op::Br, .a = 5, .b = 1, .c = 2}}},
                   {"yes",
                    {{.op = Op::ConstI32, .dst = 7, .imm = 1000},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 6, .b = 7},
                     {.op = Op::Jmp, .b = 2}}},
                   {"done", {{.op = Op::Ret, .a = 6}}}};
      fn.calls = {{.callee = "Shape", .args = {1}, .method = "area"},
                  {.callee = "Shape", .args = {2}, .method = "area"}};
      fn.members = {{.cls = "Zero", .field = ""}, {.cls = "Config", .field = ""}, {.cls = "Op", .field = ""}};
      fn.type_ops = {Type::ref_class("Zero")};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "generics";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"k", Type::i32()},   {"r", Type::i32()},   {"x", Type::i32()},           {"i", Type::i32()},
                 {"one", Type::i32()}, {"t", Type::bool_()}, {"b", Type::ref_class("Box")}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 1},
                     {.op = Op::ConstI32, .dst = 3},
                     {.op = Op::ConstI32, .dst = 4, .imm = 1},
                     {.op = Op::New, .dst = 6},
                     {.op = Op::Jmp, .b = 1}}},
                   {"loop",
                    {{.op = Op::Call, .dst = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 1, .b = 2},
                     {.op = Op::Call, .dst = 2, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 1, .b = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 4},
                     {.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 3, .b = 0},
                     {.op = Op::Br, .a = 5, .b = 1, .c = 2}}},
                   {"done", {{.op = Op::Ret, .a = 1}}}};
      fn.calls = {{.callee = "generic", .args = {3}, .type_args = {Type::i32()}},
                  {.callee = "generic", .args = {6}, .type_args = {Type::ref_class("Box")}}};
      fn.members = {{.cls = "Box", .field = ""}};
    }
  });
}
