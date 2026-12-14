// The x86-64 side of jit/share/backend.h.

#include "jit/share/platform.h"
KIT_JIT_REQUIRE_ARCH_X64;

#include <asmjit/x86.h>

#include <cstring>

#include "jit/cpu/x64/body_compiler.h"
#include "jit/share/backend.h"

namespace kit::jit_backend {

void generate_body(JitImpl& j, const FnBody& b, asmjit::CodeHolder& code, std::vector<Reloc>& relocs,
                   std::vector<asmjit::Label>& block_labels, int tier, const std::vector<DeoptPoint>* plan,
                   std::vector<asmjit::Label>* resume_labels, std::vector<PoolSlot>* slots) {
  asmjit::x86::Assembler a(&code);
  x64::BodyCompiler(j, b, a, relocs, block_labels, tier, plan, resume_labels, slots).run();
}

void patch_reloc(std::span<uint8_t> code, const Reloc& r, uint64_t value) {
  std::memcpy(code.data() + r.offset, &value, sizeof value);
}

void pad_code(std::vector<uint8_t>& code, std::size_t alignment) {
  code.resize((code.size() + alignment - 1) / alignment * alignment, 0xCC);  // int3
}

void embed_code(asmjit::CodeHolder& code, std::span<const uint8_t> bytes) {
  asmjit::x86::Assembler a(&code);
  a.embed(bytes.data(), bytes.size());
}

std::string_view arch_name() { return "x64"; }

}  // namespace kit::jit_backend
