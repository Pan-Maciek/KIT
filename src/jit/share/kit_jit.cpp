// The JIT written in Kit as this JIT's tier 0 compiler (JitOptions::kit_compiler). It runs in a Vm of
// its own, which this JIT compiles: bytes go in (a description of one body) and bytes come out (its code).

#include <cstring>
#include <fstream>
#include <memory>
#include <mutex>

#include "image/image.h"
#include "jit/share/backend.h"
#include "jit/share/jit_internal.h"
#include "runtime/log.h"
#include "runtime/object.h"

namespace kit {

namespace {

class KitCompiler {
 public:
  explicit KitCompiler(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    const std::vector<uint8_t> bytes(std::istreambuf_iterator<char>(file), {});
    if (!file) jit_fatal(std::format("KIT_JIT_KIT: cannot read '{}'", path));
    auto loaded = image::load(bytes);
    if (!loaded) jit_fatal(std::format("KIT_JIT_KIT: {}", loaded.error()));
    module_ = std::move(*loaded);
    HeapOptions heap;
    heap.stress_from_env = false;  // the program under test is stressed, not its compiler
    JitOptions options;
    options.kit_compiler.clear();
    vm_ = std::make_unique<Vm>(module_, heap, options);
    for (const Function& fn : module_.functions)
      if (fn.name.ends_with("compileForHost")) entry_ = fn.name;
    if (auto ready = vm_->init_globals(); !ready) jit_fatal(ready.error());
  }

  std::vector<uint8_t> compile(std::span<const uint8_t> description) {
    ArrayObject* in = vm_->heap().alloc_array(vm_->types().u8_array_mt(), static_cast<uint32_t>(description.size()));
    if (!in) jit_fatal("the Kit JIT ran out of memory");
    std::memcpy(in->data(), description.data(), description.size());
    const Value arg{Type::ref_array(Type::u8(), ArrayKind::Mutable), reinterpret_cast<uint64_t>(in)};
    auto result = vm_->call(entry_, {&arg, 1});
    if (!result) jit_fatal(std::format("the Kit JIT failed: {}", result.error()));
    const auto* out = reinterpret_cast<const ArrayObject*>(result->bits);
    const auto* data = reinterpret_cast<const uint8_t*>(out->data());
    return {data, data + out->length};
  }

 private:
  Module module_;
  std::unique_ptr<Vm> vm_;
  std::string entry_;
};

}  // namespace

bool JitImpl::compile_with_kit(const FnBody& b) {
  const std::vector<uint8_t> description = describe_one(b);
  if (description.empty()) return false;
  // One compiler per process: making it compiles the whole of the Kit JIT.
  static std::mutex mutex;
  static std::unique_ptr<KitCompiler> compiler;
  std::vector<uint8_t> output;
  {
    const std::lock_guard lock(mutex);
    if (!compiler) compiler = std::make_unique<KitCompiler>(options.kit_compiler);
    output = compiler->compile(description);
  }
  auto replacements = read_replacements(output);
  if (!replacements) jit_fatal(replacements.error());
  auto it = replacements->find(b.id);
  if (it == replacements->end()) return false;  // an instruction it lacks
  CodeBlock& block = it->second;
  for (const Reloc& r : block.relocs) jit_backend::patch_reloc(block.code, r, reloc_value(b, r.kind, r.a, r.b));
  void* entry = backend->install(block.code);
  if (!entry) jit_fatal(std::format("cannot compile '{}'", b.fn->name));
  b.tier_code[0] = entry;
  install(b, 0);
  ++stats.compiled;
  stats.code_bytes += block.code.size();
  if (options.log) log::write("jit", "compiled {} with the Kit JIT ({} bytes)", body_name(b), block.code.size());
  return true;
}

}  // namespace kit
