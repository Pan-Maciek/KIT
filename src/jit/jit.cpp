// Baseline JIT: the public face (docs/internals/jit.md). The portable runtime
// side is in jit/share/, the operating system in jit/os/, the instruction set in
// jit/cpu/ and what needs both in jit/os_cpu/.

#include "jit/jit.h"

#include <cstdio>
#include <cstdlib>
#include <string_view>

#include "jit/share/backend.h"
#include "runtime/log.h"

namespace kit {

void jit_fatal(std::string_view what) {
  std::fprintf(stderr, "kit: jit: %.*s\n", static_cast<int>(what.size()), what.data());
  std::abort();
}

namespace {

// `0`, `false`, `off` and `no` disable a flag; any other set value enables it.
bool env_flag(const char* name, bool* out) {
  const char* t = std::getenv(name);
  if (!t || !*t) return false;
  char* end = nullptr;
  const unsigned long n = std::strtoul(t, &end, 10);
  if (end != t && *end == '\0') {
    *out = n != 0;
    return true;
  }
  const std::string_view v(t);
  *out = !(v == "false" || v == "off" || v == "no");
  return true;
}

}  // namespace

std::string JitOptions::default_kit_compiler() {
  const char* path = std::getenv("KIT_JIT_KIT");
  return path ? path : "";
}

JitOptions JitOptions::from_env() {
  JitOptions o;
  o.log = log::from_env().jit;
  if (const char* d = std::getenv("KIT_JIT_DUMP"); d && *d) o.dump = d;
  if (const char* t = std::getenv("KIT_TIER_CALLS"); t && *t) o.tier_calls = static_cast<uint32_t>(std::strtoul(t, nullptr, 10));
  if (const char* t = std::getenv("KIT_TIER_LOOPS"); t && *t) o.tier_loops = static_cast<uint32_t>(std::strtoul(t, nullptr, 10));
  if (const char* t = std::getenv("KIT_T1_CALLS"); t && *t) o.t1_calls = static_cast<uint32_t>(std::strtoul(t, nullptr, 10));
  if (const char* t = std::getenv("KIT_T1_LOOPS"); t && *t) o.t1_loops = static_cast<uint32_t>(std::strtoul(t, nullptr, 10));
  if (const char* t = std::getenv("KIT_BET_SAMPLES"); t && *t) o.bet_samples = static_cast<uint32_t>(std::strtoul(t, nullptr, 10));
  env_flag("KIT_INLINE", &o.inlining);
  env_flag("KIT_PIN", &o.pin_loops);
  env_flag("KIT_SSA", &o.ssa);
  env_flag("KIT_SHARE", &o.sharing);
  env_flag("KIT_UNIFORM", &o.uniform_fields);
  env_flag("KIT_AOT_OPT", &o.aot_opt);
  env_flag("KIT_PERF_MAP", &o.perf_map);
  env_flag("KIT_EXACT", &o.exact_calls);
  env_flag("KIT_CHECK_FACTS", &o.check_facts);
  if (const char* t = std::getenv("KIT_INLINE_MAX"); t && *t) o.inline_max_instrs = static_cast<uint32_t>(std::strtoul(t, nullptr, 10));
  return o;
}

Jit::Jit(Vm& vm, JitOptions options) : impl_(std::make_unique<JitImpl>(vm, std::move(options))) {}
Jit::~Jit() = default;

void Jit::add_body(const FnBody& b) {
  // Precompiled and tiered callers use the same body slot. No process address goes in the image.
  if (b.fn->binding_kind == BindingKind::C || b.fn->binding_kind == BindingKind::Intrinsic) {
    b.jit_code = impl_->backend->binding_stub(*b.fn);
  } else if (b.fn->binding_kind == BindingKind::Native) {
    if (LeafFn leaf = impl_->vm.leaf_native(*b.fn)) b.jit_code = impl_->backend->leaf_stub(leaf, impl_->vm, b.id, impl_->slow_stub);
  } else {
    impl_->install_saved(b);
  }
  impl_->code_table[b.id] = b.jit_code ? b.jit_code : impl_->slow_stub;
  impl_->body_table[b.id] = &b;
}

void Jit::ensure_compiled(const FnBody& b) {
  if (!b.jit_code) impl_->compile(b);
}

std::expected<std::optional<uint64_t>, std::string> Jit::enter(const FnBody& b, uint64_t* regs) {
  return impl_->enter(b, regs);
}

std::vector<uint8_t> Jit::precompile(std::span<const uint32_t> function_offsets) {
  return impl_->precompile(function_offsets);
}
std::expected<std::vector<uint8_t>, std::string> Jit::precompile_with(std::span<const uint8_t> replacements,
                                                                     std::span<const uint32_t> function_offsets) {
  auto blocks = read_replacements(replacements);
  if (!blocks) return std::unexpected(blocks.error());
  return impl_->precompile(function_offsets, std::move(*blocks));
}
std::vector<uint8_t> Jit::describe_bodies() { return impl_->describe_bodies(); }

const JitStats& Jit::stats() const { return impl_->stats; }

}  // namespace kit
