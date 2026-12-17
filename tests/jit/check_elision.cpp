#include "jit/support.h"

// Null and bounds checks proven redundant in SSA views (elide_checks): the loops that are provably in range lose
// their checks, every other access keeps its check and raises as before.
TEST(jit_elide_checks) {
  Module m = kit::test::fixture([](Module& m) {
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "for_sum";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"a", Type::ref_array(Type::i32())},
                 {"s", Type::i32()},
                 {"i", Type::i32()},
                 {"n", Type::i32()},
                 {"c", Type::bool_()},
                 {"v", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 1},
                     {.op = Op::ConstI32, .dst = 2},
                     {.op = Op::ArrayLen, .dst = 3, .a = 0},
                     {.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 2, .b = 3},
                     {.op = Op::Br, .a = 4, .b = 1, .c = 5}}},
                   {"init",
                    {{.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 3, .imm = 1},
                     {.op = Op::Jmp, .b = 2}}},
                   {"body",
                    {{.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 0, .b = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 1, .b = 5},
                     {.op = Op::Jmp, .b = 3}}},
                   {"cont",
                    {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 2, .b = 3},
                     {.op = Op::Br, .a = 4, .b = 5, .c = 4}}},
                   {"inc",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::Jmp, .b = 2}}},
                   {"done", {{.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "previous_zero";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"a", Type::ref_array(Type::i32())},
                 {"s", Type::i32()},
                 {"i", Type::i32()},
                 {"n", Type::i32()},
                 {"c", Type::bool_()},
                 {"v", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 1},
                     {.op = Op::ConstI32, .dst = 2},
                     {.op = Op::ArrayLen, .dst = 3, .a = 0},
                     {.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 2, .b = 3},
                     {.op = Op::Br, .a = 4, .b = 1, .c = 5}}},
                   {"init",
                    {{.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 3, .imm = 1},
                     {.op = Op::Jmp, .b = 2}}},
                   {"body",
                    {{.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 2, .imm = 1},
                     {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 0, .b = 5},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 1, .b = 5},
                     {.op = Op::Jmp, .b = 3}}},
                   {"cont",
                    {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 2, .b = 3},
                     {.op = Op::Br, .a = 4, .b = 5, .c = 4}}},
                   {"inc",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::Jmp, .b = 2}}},
                   {"done", {{.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "previous";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"a", Type::ref_array(Type::i32())},
                 {"s", Type::i32()},
                 {"i", Type::i32()},
                 {"n", Type::i32()},
                 {"c", Type::bool_()},
                 {"v", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 1},
                     {.op = Op::ConstI32, .dst = 2, .imm = 1},
                     {.op = Op::ArrayLen, .dst = 3, .a = 0},
                     {.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 2, .b = 3},
                     {.op = Op::Br, .a = 4, .b = 1, .c = 5}}},
                   {"init",
                    {{.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 3, .imm = 1},
                     {.op = Op::Jmp, .b = 2}}},
                   {"body",
                    {{.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 2, .imm = 1},
                     {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 0, .b = 5},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 1, .b = 5},
                     {.op = Op::Jmp, .b = 3}}},
                   {"cont",
                    {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 2, .b = 3},
                     {.op = Op::Br, .a = 4, .b = 5, .c = 4}}},
                   {"inc",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::Jmp, .b = 2}}},
                   {"done", {{.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "offsets";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"a", Type::ref_array(Type::i32())}, {"x", Type::i32()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 0, .imm = 3},
            {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 0, .imm = 1},
            {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 0, .imm = 4},
            {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 0, .imm = -1},
            {.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "while_sum";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"a", Type::ref_array(Type::i32())},
                 {"s", Type::i32()},
                 {"i", Type::i32()},
                 {"n", Type::i32()},
                 {"c", Type::bool_()},
                 {"v", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 1},
                     {.op = Op::ConstI32, .dst = 2},
                     {.op = Op::ArrayLen, .dst = 3, .a = 0},
                     {.op = Op::Jmp, .b = 1}}},
                   {"head",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 2, .b = 3},
                     {.op = Op::Br, .a = 4, .b = 2, .c = 3}}},
                   {"body",
                    {{.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 0, .b = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 1, .b = 5},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "scale";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"a", Type::ref_array(Type::i32())},
                 {"k", Type::i32()},
                 {"i", Type::i32()},
                 {"n", Type::i32()},
                 {"c", Type::bool_()},
                 {"v", Type::i32()},
                 {"w", Type::i32()}};
      fn.blocks = {
          {"entry", {{.op = Op::ConstI32, .dst = 2}, {.op = Op::ArrayLen, .dst = 3, .a = 0}, {.op = Op::Jmp, .b = 1}}},
          {"head",
           {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 2, .b = 3},
            {.op = Op::Br, .a = 4, .b = 2, .c = 3}}},
          {"body",
           {{.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 0, .b = 2},
            {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 5, .b = 1},
            {.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::I32), .a = 0, .b = 2, .c = 6},
            {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 0, .b = 2},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
            {.op = Op::Jmp, .b = 1}}},
          {"done",
           {{.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 6, .a = 0},
            {.op = Op::Ret, .a = 6}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "le_sum";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"a", Type::ref_array(Type::i32())},
                 {"s", Type::i32()},
                 {"i", Type::i32()},
                 {"n", Type::i32()},
                 {"c", Type::bool_()},
                 {"v", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 1},
                     {.op = Op::ConstI32, .dst = 2},
                     {.op = Op::ArrayLen, .dst = 3, .a = 0},
                     {.op = Op::Jmp, .b = 1}}},
                   {"head",
                    {{.op = Op::Le, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 2, .b = 3},
                     {.op = Op::Br, .a = 4, .b = 2, .c = 3}}},
                   {"body",
                    {{.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 0, .b = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 1, .b = 5},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "neg_start";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"a", Type::ref_array(Type::i32())},
                 {"from", Type::i32()},
                 {"s", Type::i32()},
                 {"i", Type::i32()},
                 {"n", Type::i32()},
                 {"c", Type::bool_()},
                 {"v", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 2},
                     {.op = Op::Mov, .dst = 3, .a = 1},
                     {.op = Op::ArrayLen, .dst = 4, .a = 0},
                     {.op = Op::Jmp, .b = 1}}},
                   {"head",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 3, .b = 4},
                     {.op = Op::Br, .a = 5, .b = 2, .c = 3}}},
                   {"body",
                    {{.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 0, .b = 3},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 6},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 3, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 2}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "other_len";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"a", Type::ref_array(Type::i32())},
                 {"b", Type::ref_array(Type::i32())},
                 {"s", Type::i32()},
                 {"i", Type::i32()},
                 {"n", Type::i32()},
                 {"c", Type::bool_()},
                 {"v", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 2},
                     {.op = Op::ConstI32, .dst = 3},
                     {.op = Op::ArrayLen, .dst = 4, .a = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"head",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 3, .b = 4},
                     {.op = Op::Br, .a = 5, .b = 2, .c = 3}}},
                   {"body",
                    {{.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 0, .b = 3},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 6},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 3, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 2}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "down";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"a", Type::ref_array(Type::i32())},
                 {"start", Type::i32()},
                 {"s", Type::i32()},
                 {"i", Type::i32()},
                 {"c", Type::bool_()},
                 {"v", Type::i32()}};
      fn.blocks = {
          {"entry", {{.op = Op::ConstI32, .dst = 2}, {.op = Op::Mov, .dst = 3, .a = 1}, {.op = Op::Jmp, .b = 1}}},
          {"head",
           {{.op = Op::Ge, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 3},
            {.op = Op::Br, .a = 4, .b = 2, .c = 3}}},
          {"body",
           {{.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 0, .b = 3},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 5},
            {.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 3, .imm = 1},
            {.op = Op::Jmp, .b = 1}}},
          {"done", {{.op = Op::Ret, .a = 2}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "nul_len";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"a", Type::ref_array(Type::i32()).or_null()}, {"n", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::ArrayLen, .dst = 1, .a = 0}, {.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "first_twice";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"a", Type::ref_array(Type::i32())},
                 {"i", Type::i32()},
                 {"x", Type::i32()},
                 {"y", Type::i32()},
                 {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 0, .b = 1},
                     {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 0, .b = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 2, .b = 3},
                     {.op = Op::Ret, .a = 4}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "make";
      fn.ret = Type::ref_array(Type::i32());
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()}, {"a", Type::ref_array(Type::i32())}, {"i", Type::i32()}, {"c", Type::bool_()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 0},
                     {.op = Op::ConstI32, .dst = 2},
                     {.op = Op::Jmp, .b = 1}}},
                   {"head",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 2, .b = 0},
                     {.op = Op::Br, .a = 3, .b = 2, .c = 3}}},
                   {"body",
                    {{.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::I32), .a = 1, .b = 2, .c = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "run";
      fn.ret = Type::i32();
      fn.num_params = 3;
      fn.regs = {{"which", Type::i32()},
                 {"n", Type::i32()},
                 {"x", Type::i32()},
                 {"a", Type::ref_array(Type::i32())},
                 {"b", Type::ref_array(Type::i32())},
                 {"r", Type::i32()},
                 {"c", Type::bool_()},
                 {"null", Type::ref_array(Type::i32()).or_null()},
                 {"three", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 8, .imm = 3},
                     {.op = Op::Call, .dst = 3},
                     {.op = Op::Call, .dst = 4, .imm = 1},
                     {.op = Op::ConstNull, .dst = 7},
                     {.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 6, .a = 0},
                     {.op = Op::Br, .a = 6, .b = 1, .c = 2}}},
                   {"c0", {{.op = Op::Call, .dst = 5, .imm = 2}, {.op = Op::Ret, .a = 5}}},
                   {"t1",
                    {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 6, .a = 0, .imm = 1},
                     {.op = Op::Br, .a = 6, .b = 3, .c = 4}}},
                   {"c1", {{.op = Op::Call, .dst = 5, .imm = 3}, {.op = Op::Ret, .a = 5}}},
                   {"t2",
                    {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 6, .a = 0, .imm = 2},
                     {.op = Op::Br, .a = 6, .b = 5, .c = 6}}},
                   {"c2", {{.op = Op::Call, .dst = 5, .imm = 4}, {.op = Op::Ret, .a = 5}}},
                   {"t3",
                    {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 6, .a = 0, .imm = 3},
                     {.op = Op::Br, .a = 6, .b = 7, .c = 8}}},
                   {"c3", {{.op = Op::Call, .dst = 5, .imm = 5}, {.op = Op::Ret, .a = 5}}},
                   {"t4",
                    {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 6, .a = 0, .imm = 4},
                     {.op = Op::Br, .a = 6, .b = 9, .c = 10}}},
                   {"c4", {{.op = Op::Call, .dst = 5, .imm = 6}, {.op = Op::Ret, .a = 5}}},
                   {"t5",
                    {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 6, .a = 0, .imm = 5},
                     {.op = Op::Br, .a = 6, .b = 11, .c = 12}}},
                   {"c5", {{.op = Op::Call, .dst = 5, .imm = 7}, {.op = Op::Ret, .a = 5}}},
                   {"t6",
                    {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 6, .a = 0, .imm = 6},
                     {.op = Op::Br, .a = 6, .b = 13, .c = 14}}},
                   {"c6", {{.op = Op::Call, .dst = 5, .imm = 8}, {.op = Op::Ret, .a = 5}}},
                   {"t7",
                    {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 6, .a = 0, .imm = 7},
                     {.op = Op::Br, .a = 6, .b = 15, .c = 16}}},
                   {"c7", {{.op = Op::Call, .dst = 5, .imm = 9}, {.op = Op::Ret, .a = 5}}},
                   {"t8", {{.op = Op::Call, .dst = 5, .imm = 10}, {.op = Op::Ret, .a = 5}}}};
      fn.calls = {{.callee = "make", .args = {1}},         {.callee = "make", .args = {8}},
                  {.callee = "for_sum", .args = {3}},      {.callee = "while_sum", .args = {3}},
                  {.callee = "scale", .args = {3, 2}},     {.callee = "le_sum", .args = {3}},
                  {.callee = "neg_start", .args = {3, 2}}, {.callee = "other_len", .args = {3, 4}},
                  {.callee = "down", .args = {3, 2}},      {.callee = "first_twice", .args = {3, 2}},
                  {.callee = "nul_len", .args = {7}}};
    }
  });
  uint64_t elided = 0;
  for (int which = 0; which <= 8; ++which) {
    for (int n : {0, 1, 5, 40}) {
      for (int x : {-1, 0, 2, 4, 5, 39, 40, 41}) {
        std::vector<Value> args{Value::of_i32(which), Value::of_i32(n), Value::of_i32(x)};
        const std::vector<Outcome> base = run_all(m, "run", args, {}, {});
        struct Thresholds {
          uint32_t calls, loops, t1_calls, t1_loops;
        };
        for (auto [calls, loops, t1_calls, t1_loops] :
             {Thresholds{0, 0, 0, 0}, {1, 2, 1, 2}, {0, 3, 4000, 4000}, {3, 5, 6, 9}}) {
          for (bool inlining : {true, false}) {
            JitOptions o;
            o.tier_calls = calls;
            o.tier_loops = loops;
            o.t1_calls = t1_calls;
            o.t1_loops = t1_loops;
            o.ssa = true;
            o.inlining = inlining;
            JitStats stats;
            const std::vector<Outcome> got = run_all(m, "run", args, o, {}, &stats);
            elided += stats.checks_elided;
            for (std::size_t i = 0; i < base.size(); ++i) {
              if (got[i].show() != base[i].show()) {
                std::println(stderr, "  run({}, {}, {}) tier {}/{}/{}/{} inlining {}:\n  base: {}\n  got:  {}", which,
                             n, x, calls, loops, t1_calls, t1_loops, inlining, base[i].show(), got[i].show());
                CHECK(false);
              }
            }
          }
        }
      }
    }
  }
  CHECK(elided > 0);

  // Which functions lose which checks, straight from the SSA form.
  auto count = [&](std::string_view name) {
    const Function& fn = *m.find(name);
    std::vector<std::span<const Instr>> code;
    for (const Block& b : fn.blocks) code.emplace_back(b.instrs);
    auto ssa = build_ssa(fn, code);
    REQUIRE(ssa.has_value());
    optimize_ssa(*ssa);
    const uint32_t n = elide_checks(*ssa);
    CHECK_EQ(verify_ssa(*ssa), std::string());
    return n;
  };
  CHECK_EQ(count("for_sum"), 2u);  // null and bounds
  CHECK_EQ(count("previous"), 2u);
  CHECK_EQ(count("previous_zero"), 1u);  // i - 1 can be negative
  CHECK_EQ(count("offsets"), 4u);        // three null checks, only index 1 in bounds
  CHECK_EQ(count("while_sum"), 2u);
  CHECK_EQ(count("scale"), 7u);   // 3 null and 3 bounds checks in the loop, the null check after it; index 0 stays
  CHECK_EQ(count("le_sum"), 1u);  // only the null check: index n is out of range
  CHECK_EQ(count("neg_start"), 1u);
  CHECK_EQ(count("other_len"), 0u);    // i < len(b) says nothing about a
  CHECK_EQ(count("down"), 0u);         // i >= 0 but nothing bounds it above
  CHECK_EQ(count("first_twice"), 0u);  // CSE removed the entire second load
}
