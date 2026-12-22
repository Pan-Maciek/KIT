// The Vm the Kit JIT runs in compiles nothing: the JIT must never need itself (JitOptions::sealed).

#include <sys/wait.h>
#include <unistd.h>

#include <csignal>
#include <string>

#include "jit/support.h"

TEST(jit_sealed_vm_compiles_nothing) {
  const Module m = kit::test::fixture([](Module& module) {
    auto& fn = module.functions.emplace_back();
    fn.name = "no_code";
    fn.ret = Type::i32();
    fn.regs = {{"r", Type::i32()}};
    fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 0, .imm = 1}, {.op = Op::Ret, .a = 0}}}};
  });
  int out[2];
  CHECK(pipe(out) == 0);
  const pid_t child = fork();
  if (child == 0) {
    dup2(out[1], STDERR_FILENO);
    JitOptions options;
    options.sealed = true;
    Vm vm(m, {}, options);
    (void)vm.call("no_code", {});
    _exit(0);
  }
  close(out[1]);
  std::string said;
  char buffer[512];
  for (ssize_t n; (n = read(out[0], buffer, sizeof buffer)) > 0;) said.append(buffer, static_cast<std::size_t>(n));
  close(out[0]);
  int status = 0;
  CHECK(waitpid(child, &status, 0) == child);
  CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
  CHECK(said == "kit: jit: no precompiled code for 'no_code', and this Vm compiles none\n");
}
