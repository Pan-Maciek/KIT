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
    for (uint32_t i = 0; i < module_.function_count(); ++i) {
      const Function& fn = module_.function(i);
      if (fn.name.ends_with("compileForHost")) body_entry_ = fn.name;
      if (fn.name.ends_with("compileStubForHost")) stub_entry_ = fn.name;
    }
    if (auto ready = vm_->init_globals(); !ready) jit_fatal(ready.error());
  }

  // The code of a described body, or of a described stub.
  std::vector<uint8_t> body(std::span<const uint8_t> description) { return call(body_entry_, description); }
  std::vector<uint8_t> stub(std::span<const uint8_t> description) { return call(stub_entry_, description); }

 private:
  std::vector<uint8_t> call(const std::string& entry, std::span<const uint8_t> description) {
    ArrayObject* in = vm_->heap().alloc_array(vm_->types().u8_array_mt(), static_cast<uint32_t>(description.size()));
    if (!in) jit_fatal("the Kit JIT ran out of memory");
    std::memcpy(in->data(), description.data(), description.size());
    const Value arg{Type::ref_array(Type::u8(), ArrayKind::Mutable), reinterpret_cast<uint64_t>(in)};
    auto result = vm_->call(entry, {&arg, 1});
    if (!result) jit_fatal(std::format("the Kit JIT failed: {}", result.error()));
    const auto* out = reinterpret_cast<const ArrayObject*>(result->bits);
    const auto* data = reinterpret_cast<const uint8_t*>(out->data());
    return {data, data + out->length};
  }

  Module module_;
  std::unique_ptr<Vm> vm_;
  std::string body_entry_, stub_entry_;
};

// Runs `use` on the one compiler of the process: making it compiles the whole of the Kit JIT.
template <typename Use>
std::vector<uint8_t> with_compiler(const JitOptions& options, Use use) {
  static std::mutex mutex;
  static std::unique_ptr<KitCompiler> compiler;
  const std::lock_guard lock(mutex);
  if (!compiler) compiler = std::make_unique<KitCompiler>(options.kit_compiler);
  return use(*compiler);
}

}  // namespace

void* JitImpl::binding_stub(const Function& fn) {
  if (options.kit_compiler.empty()) return backend->binding_stub(fn);
  const std::vector<uint8_t> description = describe_binding_stub(fn);
  void* entry = backend->install(with_compiler(options, [&](KitCompiler& c) { return c.stub(description); }));
  if (!entry) jit_fatal("cannot generate extern stub");
  if (options.log) log::write("jit", "made the stub of {} with the Kit JIT", fn.name);
  return entry;
}

void* JitImpl::leaf_stub(LeafFn leaf, uint32_t body_id) {
  if (options.kit_compiler.empty()) return backend->leaf_stub(leaf, vm, body_id, slow_stub);
  const std::vector<uint8_t> description = describe_leaf_stub(leaf, vm, body_id, slow_stub);
  void* entry = backend->install(with_compiler(options, [&](KitCompiler& c) { return c.stub(description); }));
  if (!entry) jit_fatal("cannot generate native stub");
  return entry;
}

bool JitImpl::compile_with_kit(const FnBody& b) {
  const std::vector<uint8_t> description = describe_one(b);
  if (description.empty()) return false;
  const std::vector<uint8_t> output = with_compiler(options, [&](KitCompiler& c) { return c.body(description); });
  auto replacements = read_replacements(output);
  if (!replacements) jit_fatal(replacements.error());
  auto it = replacements->find(b.id);
  if (it == replacements->end()) jit_fatal(std::format("the Kit JIT cannot compile '{}'", b.fn->name));
  CodeBlock& block = it->second.block;
  const std::size_t code_size = block.code.size();
  // Its table goes after it.
  if (!block.refs.empty()) jit_backend::pad_code(block.code, sizeof(uint64_t));
  for (const TableRef& r : block.refs) {
    const uint64_t value = runtime_value(b, r.kind, r.a, r.b);
    jit_backend::link(block.code, r.offset, static_cast<int64_t>(block.code.size()));
    const auto* bytes = reinterpret_cast<const uint8_t*>(&value);
    block.code.insert(block.code.end(), bytes, bytes + sizeof value);
  }
  // Shared code, as in build(): one copy for the instantiations that compile to the same bytes and pool slots.
  const bool share = shares(b);
  std::string key;
  void* entry = nullptr;
  if (share) {
    const std::vector<PoolSlot>& slots = it->second.slots;
    key = shared_key(b, 0, slots, block.code);
    if (auto found = shared_code.find(key); found != shared_code.end()) entry = found->second;
    fill_pool(b, b, 0, slots);
  }
  const bool same = entry != nullptr;
  if (!same && !(entry = backend->install(block.code))) jit_fatal(std::format("cannot compile '{}'", b.fn->name));
  if (share && !same) shared_code.emplace(std::move(key), entry);
  if (block.handlers.size() != b.fn->handlers.size())
    jit_fatal(std::format("the Kit JIT's code of '{}' lacks its handlers", b.fn->name));
  if (!block.handlers.empty()) add_handler_code(entry, code_size, block.handlers);
  b.tier_code[0] = entry;
  install(b, 0);
  ++stats.compiled;
  if (same) ++stats.shared;
  else stats.code_bytes += code_size;
  if (options.log)
    log::write("jit", "compiled {} with the Kit JIT ({} bytes{})", body_name(b), code_size,
               same ? ", shared" : "");
  return true;
}

}  // namespace kit
