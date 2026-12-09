// Smoke test for the pinned asmjit: JIT-compile add(a, b) with the
// x86::Compiler (virtual registers + register allocation) and call it.
#include <asmjit/x86.h>

#include <cstdio>

using namespace asmjit;

int main() {
  JitRuntime rt;
  CodeHolder code;
  code.init(rt.environment(), rt.cpu_features());

  x86::Compiler cc(&code);
  FuncNode* fn = cc.add_func(FuncSignature::build<int, int, int>());
  x86::Gp a = cc.new_gp32("a");
  x86::Gp b = cc.new_gp32("b");
  fn->set_arg(0, a);
  fn->set_arg(1, b);
  cc.add(a, b);
  cc.ret(a);
  cc.end_func();
  if (cc.finalize() != Error::kOk) return 1;

  int (*add)(int, int) = nullptr;
  if (rt.add(&add, &code) != Error::kOk) return 1;
  std::printf("%d\n", add(40, 2));
  return 0;
}
