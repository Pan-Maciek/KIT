// The x86-64 side of jit/share/backend.h: owns asmjit's code memory and turns
// the template compiler's labels into plain offsets.

#include "jit/share/platform.h"
KIT_JIT_REQUIRE_ARCH_X64;

#include <asmjit/x86.h>

#include <cstring>
#include <memory>
#include <utility>

#include "jit/cpu/x64/asmjit_support.h"
#include "jit/cpu/x64/body_compiler.h"
#include "jit/os_cpu/sysv_x64/stubs_sysv_x64.h"
#include "jit/share/backend.h"

namespace kit::jit_backend {

namespace {

class X64Backend final : public Backend {
 public:
  X64Backend() { stubs_ = generate_sysv_x64_stubs(rt_); }

  RuntimeStubs runtime_stubs() override { return stubs_; }

  void* binding_stub(const Function& fn) override { return generate_binding_stub(rt_, fn); }
  void* leaf_stub(LeafFn leaf, Vm& vm, uint32_t body_id, void* slow) override {
    return generate_leaf_stub(rt_, leaf, vm, body_id, slow);
  }

  BodyImage compile_body(JitImpl& j, const FnBody& b, int tier, const std::vector<DeoptPoint>* plan, bool share,
                         bool dump) override {
    BodyImage out;
    asmjit::CodeHolder code;
    code.init(rt_.environment(), rt_.cpu_features());
    x64::JitErrorHandler errors;
    code.set_error_handler(&errors);
    asmjit::StringLogger logger;
    if (dump) code.set_logger(&logger);
    std::vector<asmjit::Label> block_labels, resume_labels;
    {
      asmjit::x86::Assembler a(&code);
      x64::BodyCompiler compiler(j, b, a, out.refs, block_labels, tier, plan, &resume_labels,
                                 share ? &out.slots : nullptr);
      compiler.run();
    }
    if (errors.failed) {
      out.failed = true;
      return out;
    }
    const asmjit::CodeBuffer& buffer = code.text_section()->buffer();
    out.code.assign(buffer.data(), buffer.data() + buffer.size());
    out.block_offsets.reserve(block_labels.size());
    for (const asmjit::Label& l : block_labels)
      out.block_offsets.push_back(static_cast<uint32_t>(code.label_offset(l)));
    out.resume_points.reserve(resume_labels.size());
    for (const asmjit::Label& l : resume_labels)
      out.resume_points.push_back(static_cast<uint32_t>(code.label_offset(l)));
    if (dump) out.listing = logger.data();
    return out;
  }

  void* install(std::span<const uint8_t> bytes) override {
    asmjit::CodeHolder code;
    code.init(rt_.environment(), rt_.cpu_features());
    x64::JitErrorHandler errors;
    code.set_error_handler(&errors);
    {
      asmjit::x86::Assembler a(&code);
      a.embed(bytes.data(), bytes.size());
    }
    void* base = nullptr;
    if (errors.failed || rt_.add(&base, &code) != asmjit::Error::kOk) return nullptr;
    return base;
  }

 private:
  asmjit::JitRuntime rt_;
  RuntimeStubs stubs_;
};

}  // namespace

std::unique_ptr<Backend> make_backend() { return std::make_unique<X64Backend>(); }

void link(std::span<uint8_t> code, uint32_t at, int64_t distance) {
  // A displacement is relative to the end of the instruction, which it ends.
  const int64_t value = distance - (int64_t{at} + 4);
  const auto displacement = static_cast<int32_t>(value);
  if (at > code.size() || code.size() - at < sizeof displacement) jit_fatal("a table reference outside its code");
  if (displacement != value) jit_fatal("the table is too far from the code");
  std::memcpy(code.data() + at, &displacement, sizeof displacement);
}

void pad_code(std::vector<uint8_t>& code, std::size_t alignment) {
  if (alignment == 0) jit_fatal("code alignment is zero");
  code.resize((code.size() + alignment - 1) / alignment * alignment, 0xCC);  // int3
}

}  // namespace kit::jit_backend
