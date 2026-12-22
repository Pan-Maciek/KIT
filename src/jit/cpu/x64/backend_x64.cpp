// The x86-64 side of jit/share/backend.h: owns asmjit's code memory and turns
// the template compiler's labels into plain offsets.

#include "jit/share/platform.h"
KIT_JIT_REQUIRE_ARCH_X64;

#include <asmjit/x86.h>

#include <array>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <format>
#include <memory>
#include <utility>

#include "jit/cpu/x64/asmjit_support.h"
#include "jit/cpu/x64/body_compiler.h"
#include "jit/os_cpu/sysv_x64/stubs_offsets.h"
#include "jit/os_cpu/sysv_x64/stubs_sysv_x64.h"
#include "jit/share/backend.h"
#include "jit/share/code_memory.h"
#include "jit/share/layout_offsets.h"
#include "native/bindings.h"

namespace kit::jit_backend {

namespace {

static_assert(KIT_FRAME_SIZE == kFrameSize && KIT_FRAME_REGS == kOffFrameRegs);
static_assert(KIT_TASK_FRAME_TOP == kOffTaskFrameTop && KIT_CTX_TASK == kOffCtxTask);
static_assert(KIT_CTX_CODE_TABLE == kOffCtxCodeTable);
static_assert(KIT_REC_SAVED_RSP == kOffRecSavedRsp && KIT_REC_STATUS == kOffRecStatus);
static_assert(KIT_RAISE_PENDING == kRaisePending);
static_assert(KIT_CCALL_TARGET == offsetof(CCall, target) && KIT_CCALL_RESULT == offsetof(CCall, result));
static_assert(KIT_CCALL_MARSHAL == offsetof(CCall, marshal) && KIT_CCALL_RET == offsetof(CCall, ret));
static_assert(KIT_CCALL_NPARAMS == offsetof(CCall, nparams) && KIT_CCALL_NGP == offsetof(CCall, ngp));
static_assert(KIT_CCALL_NFP == offsetof(CCall, nfp) && KIT_CCALL_NSTACK == offsetof(CCall, nstack));
static_assert(KIT_CCALL_GP == offsetof(CCall, gp) && KIT_CCALL_FP == offsetof(CCall, fp));
static_assert(KIT_CCALL_STACK == offsetof(CCall, stack));
static_assert(KIT_LEAF_FN == offsetof(LeafCall, leaf) && KIT_LEAF_VM == offsetof(LeafCall, vm));
static_assert(KIT_LEAF_SLOW == offsetof(LeafCall, slow) && KIT_LEAF_BODY == offsetof(LeafCall, body_id));

// The code generator below is the only place that calls asmjit: tier 0 code of the Kit JIT needs none of it.
// KIT_NO_ASMJIT=1 makes reaching it fatal, to check that.
void require_asmjit(const FnBody& b) {
  static const bool forbidden = [] {
    const char* v = std::getenv("KIT_NO_ASMJIT");
    return v && std::string_view(v) == "1";
  }();
  if (forbidden) jit_fatal(std::format("KIT_NO_ASMJIT: '{}' would be compiled with asmjit", b.fn->name));
}

class X64Backend final : public Backend {
 public:
  RuntimeStubs runtime_stubs() override {
    RuntimeStubs stubs;
    stubs.entry = kit_jit_entry;
    stubs.unwind = kit_jit_unwind;
    stubs.slow = reinterpret_cast<void*>(&kit_jit_slow);
    stubs.resume = kit_jit_resume;
    return stubs;
  }

  void* binding_stub(const Function& fn) override {
    // The loader has checked the sole registered intrinsic, exit(Int): Nothing.
    if (fn.binding_kind == BindingKind::Intrinsic) return reinterpret_cast<void*>(&kit_jit_exit);
    const auto* target = reinterpret_cast<const void*>(c_symbol(fn.binding_name)->address);
    if (void (*direct)() = one_scalar(fn)) return thunk(target, direct);
    CCall& call = c_calls_.emplace_back();
    std::vector<uint32_t>& stack = c_stacks_.emplace_back();
    call.fn = &fn;
    call.target = target;
    call.result = &fn.ret;
    call.nparams = fn.num_params;
    for (uint32_t i = 0; i < fn.num_params; ++i) {
      const Type type = fn.regs[i].type;
      const char arg = abi_code(type);
      if (arg == 'b' || arg == 'B' || arg == 'p' || arg == 'P') call.marshal = 1;
      if (type == Type::f64()) {
        if (call.nfp < std::size(call.fp)) call.fp[call.nfp++] = i;
        else stack.push_back(i);
      } else if (call.ngp < std::size(call.gp)) {
        call.gp[call.ngp++] = i;
      } else {
        stack.push_back(i);
      }
    }
    call.nstack = static_cast<uint32_t>(stack.size());
    call.stack = stack.data();
    if (abi_code(fn.ret) == 'P') call.ret = KIT_RET_POINTER;
    else if (fn.ret == Type::f64()) call.ret = KIT_RET_DOUBLE;
    else if (fn.ret.is_void()) call.ret = KIT_RET_NONE;
    else if (fn.ret == Type::i32() || fn.ret == Type::u32()) call.ret = KIT_RET_INT32;
    else call.ret = KIT_RET_WORD;
    return thunk(&call, &kit_jit_ccall);
  }

  void* leaf_stub(LeafFn leaf, Vm& vm, uint32_t body_id, void* slow) override {
    return thunk(&leaf_calls_.emplace_back(LeafCall{leaf, &vm, slow, body_id}), &kit_jit_leaf);
  }

  BodyImage compile_body(JitImpl& j, const FnBody& b, int tier, const std::vector<DeoptPoint>* plan, bool share,
                         bool dump) override {
    require_asmjit(b);
    BodyImage out;
    asmjit::CodeHolder code;
    code.init(asmjit::Environment::host(), asmjit::CpuInfo::host().features());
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

  void* install(std::span<const uint8_t> bytes) override { return memory_.install(bytes); }

 private:
  // The routine for `fn` if it has one argument and needs no CCall, else null.
  static void (*one_scalar(const Function& fn))() {
    if (fn.num_params != 1) return nullptr;
    const char arg = abi_code(fn.regs[0].type), ret = abi_code(fn.ret);
    const bool word = ret == 'l' || ret == 'L';
    if (arg == 'd') return word ? &kit_jit_c_of_double : nullptr;
    if (arg != 'i' && arg != 'I' && arg != 'l' && arg != 'L') return nullptr;
    if (word) return &kit_jit_c_word;
    if (ret == 'i' || ret == 'I') return &kit_jit_c_int32;
    return ret == 'd' ? &kit_jit_c_to_double : nullptr;
  }
  // Code that enters `routine` with `data` in r11: what a code table entry can hold.
  void* thunk(const void* data, void (*routine)()) {
    std::array<uint8_t, 22> code = {0x49, 0xBB, 0, 0, 0, 0, 0, 0, 0, 0,  // mov r11, data
                                    0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0,  // mov rax, routine
                                    0xFF, 0xE0};                         // jmp rax
    const uint64_t words[] = {reinterpret_cast<uint64_t>(data), reinterpret_cast<uint64_t>(routine)};
    std::memcpy(code.data() + 2, &words[0], 8);
    std::memcpy(code.data() + 12, &words[1], 8);
    void* entry = memory_.install(code);
    if (!entry) jit_fatal("cannot generate extern stub");
    return entry;
  }

  CodeMemory memory_;
  // What the thunks of external functions point at. Deques, so that they stay where they are.
  std::deque<CCall> c_calls_;
  std::deque<std::vector<uint32_t>> c_stacks_;
  std::deque<LeafCall> leaf_calls_;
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
