// The JIT written in Kit as this JIT's tier 0 compiler (JitOptions::kit_compiler). It runs in a Vm of
// its own, which this JIT compiles: bytes go in (a description of one body) and bytes come out (its code).

#include <cstring>
#include <fstream>
#include <memory>
#include <mutex>

#include "image/exe.h"
#include "image/image.h"
#include "jit/share/backend.h"
#include "jit/share/jit_internal.h"
#include "runtime/log.h"
#include "runtime/object.h"
#include "runtime/saved.h"

namespace kit {

namespace {

std::string& default_jit_file() {
  static std::string path;
  return path;
}

// The image of the default JIT, mapped once: empty if the process carries none.
std::span<uint8_t> default_jit() {
  static const std::span<uint8_t> image = [] {
    const std::string& set = default_jit_file();
    auto found = image::map_jit_segment(set.empty() ? image::self_exe_path() : set);
    if (!found) jit_fatal(found.error());
    if (!set.empty() && found->empty()) jit_fatal(std::format("'{}' has no JIT segment", set));
    return *found;
  }();
  return image;
}

class KitCompiler {
 public:
  // `options` are of the Vm that needs it first: the JIT's own tiers up as that one does.
  explicit KitCompiler(const JitOptions& options) {
    std::span<const uint8_t> bytes;
    bool mapped = true;
    if (const std::string& path = options.kit_compiler; path.empty()) {
      bytes = default_jit();
    } else {
      auto segment = image::map_jit_segment(path);
      if (!segment) jit_fatal(std::format("KIT_JIT_KIT: {}", segment.error()));
      bytes = *segment;
      if (bytes.empty()) {
        auto file = image::read_file_bytes(path);
        if (!file) jit_fatal(std::format("KIT_JIT_KIT: {}", file.error()));
        file_ = std::move(*file);
        bytes = file_;
        mapped = false;
      }
    }
    const std::span<const uint8_t> code = image::code_section(bytes);
    // With the code comes an index of the functions, which are then decoded as they are needed.
    image::LoadOptions load_options{.verify_checksum = !mapped};
    std::unique_ptr<Saved> saved;
    if (mapped && !code.empty()) {
      auto opened = Saved::open(code, true);
      if (!opened) jit_fatal(std::format("the Kit JIT's code cannot be used: {}", opened.error()));
      saved = std::move(*opened);
      load_options.functions = {saved->part<uint32_t>(SavedPart::FunctionOffsets),
                                saved->part<uint64_t>(SavedPart::FunctionNames)};
    }
    auto loaded = image::load(bytes, load_options);
    if (!loaded) jit_fatal(std::format("the Kit JIT: {}", loaded.error()));
    module_ = std::move(*loaded);
    HeapOptions heap;
    heap.stress_from_env = false;  // the program under test is stressed, not its compiler
    JitOptions own;
    own.kit_compiler = "0";  // only the C++ JIT may compile what compiles
    own.tier_calls = options.tier_calls;
    own.tier_loops = options.tier_loops;
    own.t1_calls = options.t1_calls;
    own.t1_loops = options.t1_loops;
    own.precompiled = code;
    own.precompiled_in_place = mapped;
    own.sealed = !code.empty();
    vm_ = std::make_unique<Vm>(module_, heap, own);
    if (own.sealed && !vm_->starts_precompiled()) jit_fatal("the Kit JIT's code cannot be used by this runtime");
    // compileForHost is beside the entry, which only keeps it in the image.
    const std::string_view entry = module_.entry_name();  // "[jit-host]main[...]"
    body_entry_ = std::string(entry.substr(0, entry.find(']') + 1)) + "jit.host.compileForHost";
    if (!module_.find(body_entry_)) jit_fatal(std::format("the Kit JIT has no function '{}'", body_entry_));
    if (auto ready = vm_->init_globals(); !ready) jit_fatal(ready.error());
    log::startup("start the Kit JIT");
  }

  // The code of the described bodies.
  std::vector<uint8_t> compile(std::span<const uint8_t> description) {
    ArrayObject* in = vm_->heap().alloc_array(vm_->types().u8_array_mt(), static_cast<uint32_t>(description.size()));
    if (!in) jit_fatal("the Kit JIT ran out of memory");
    std::memcpy(in->data(), description.data(), description.size());
    const Value arg{Type::ref_array(Type::u8(), ArrayKind::Mutable), reinterpret_cast<uint64_t>(in)};
    auto result = vm_->call(body_entry_, {&arg, 1});
    if (!result) jit_fatal(std::format("the Kit JIT failed: {}", result.error()));
    const auto* out = reinterpret_cast<const ArrayObject*>(result->bits);
    const auto* data = reinterpret_cast<const uint8_t*>(out->data());
    return {data, data + out->length};
  }

 private:
  std::vector<uint8_t> file_;  // of a JIT read rather than mapped
  Module module_;
  std::unique_ptr<Vm> vm_;
  std::string body_entry_;
};

// The one compiler of the process, started when something first has to be compiled, compiles `description`.
std::vector<uint8_t> compile_in_kit(const JitOptions& options, std::span<const uint8_t> description) {
  static std::mutex mutex;
  static std::unique_ptr<KitCompiler> compiler;
  const std::lock_guard lock(mutex);
  if (!compiler) compiler = std::make_unique<KitCompiler>(options);
  return compiler->compile(description);
}

}  // namespace

void set_default_jit_file(std::string path) { default_jit_file() = std::move(path); }

bool JitImpl::uses_kit() const {
  if (options.kit_compiler == "0") return false;
  return !options.kit_compiler.empty() || !default_jit().empty();
}

std::unordered_map<uint32_t, Replacement> JitImpl::compile_all_with_kit(std::span<const uint8_t> description) {
  auto replacements = read_replacements(compile_in_kit(options, description));
  if (!replacements) jit_fatal(replacements.error());
  return std::move(*replacements);
}

bool JitImpl::compile_with_kit(const FnBody& b) {
  const std::vector<uint8_t> description = describe_one(b);
  if (description.empty()) return false;
  auto replacements = compile_all_with_kit(description);
  auto it = replacements.find(b.id);
  if (it == replacements.end()) jit_fatal(std::format("the Kit JIT cannot compile '{}'", b.fn->name));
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
  if (!same) note_code(entry, code_size, b);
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
