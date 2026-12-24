// Precompiled programs (runtime/saved.h): compiling every reachable body, saving the Vm it was done in,
// and starting a Vm from that.

#include <algorithm>
#include <format>
#include <map>

#include "image/image.h"
#include "jit/share/backend.h"
#include "jit/share/code_memory.h"
#include "jit/share/jit_internal.h"
#include "jit/share/os.h"
#include "runtime/log.h"

namespace kit {

// Places the blocks after one table that has each value they read once.
void JitImpl::link(Program& p) {
  std::map<std::pair<ValueKind, uint64_t>, uint32_t> words;
  std::vector<uint32_t> word_of;  // per reference, in order
  for (std::size_t i = 0; i < p.blocks.size(); ++i) {
    for (const TableRef& r : p.blocks[i].refs) {
      const uint64_t value = runtime_value(*vm.bodies_[p.owners[i]], r.kind, r.a, r.b);
      auto [it, added] = words.try_emplace({r.kind, value}, static_cast<uint32_t>(p.table.size()));
      if (added) p.table.push_back({p.owners[i], r.kind, r.a, r.b});
      word_of.push_back(it->second);
    }
  }
  const auto room = static_cast<int64_t>(table_bytes(p.table.size()));
  std::size_t next = 0;
  for (const CodeBlock& block : p.blocks) {
    jit_backend::pad_code(p.code, kCodeAlign);
    const std::size_t start = p.code.size();
    p.code.insert(p.code.end(), block.code.begin(), block.code.end());
    for (const TableRef& r : block.refs)
      jit_backend::link(std::span(p.code).subspan(start), r.offset,
                        int64_t{word_of[next++]} * 8 - room - static_cast<int64_t>(start));
    p.starts.push_back(static_cast<uint32_t>(start));
  }
}

std::vector<uint8_t> JitImpl::precompile(std::span<const uint32_t> function_offsets,
                                         std::unordered_map<uint32_t, Replacement> overrides) {
  // The Kit JIT compiles all at once, unless the caller brought code of its own.
  const bool kit = overrides.empty() && uses_kit();
  if (kit) overrides = compile_all_with_kit(describe_bodies());
  const std::vector<uint8_t> scanned = vm.load_reachable();
  precompiling = true;
  Program p;
  std::unordered_map<std::string, uint32_t> shared_blocks;
  for (std::size_t id = 0; id < scanned.size(); ++id) {
    const FnBody& b = *vm.bodies_[id];
    Program::Body& c = p.bodies.emplace_back();
    if (!scanned[id] || b.fn->is_extern() || b.fn->blocks.empty()) continue;
    CodeBlock block;
    const bool share = shares(b);
    if (auto it = overrides.find(static_cast<uint32_t>(id)); it != overrides.end()) {
      block = std::move(it->second.block);
      if (block.handlers.size() != b.fn->handlers.size())
        jit_fatal(std::format("the replacement code of '{}' lacks its handlers", b.fn->name));
      c.slots = std::move(it->second.slots);
      c.extra_slots = it->second.extra_slots;
      c.ref_slots = std::move(it->second.ref_slots);
      overrides.erase(it);
    } else {
      if (kit) jit_fatal(std::format("the Kit JIT made no code of '{}'", b.fn->name));
      jit_backend::BodyImage image = backend->compile_body(*this, b, 0, nullptr, share, false);
      if (image.failed) jit_fatal(std::format("cannot compile '{}'", b.fn->name));
      block.code = std::move(image.code);
      block.refs = std::move(image.refs);
      c.slots = std::move(image.slots);
      for (const ExceptionHandler& h : b.fn->handlers) block.handlers.push_back(image.block_offsets[h.handler_block]);
    }
    c.block = static_cast<uint32_t>(p.blocks.size());
    if (share) {
      auto [it, added] = shared_blocks.emplace(shared_key(b, 0, c.slots, block.code), c.block);
      if (!added) {
        c.block = it->second;
        continue;
      }
    }
    p.blocks.push_back(std::move(block));
    p.owners.push_back(static_cast<uint32_t>(id));
  }
  precompiling = false;
  if (!overrides.empty()) jit_fatal("replacement code for a body that has none");
  // Code refers to bodies by id, so it may only mention bodies the walk made.
  if (vm.bodies_.size() != scanned.size()) jit_fatal("precompiling reached a body the walk missed");
  link(p);
  return save(p, function_offsets);
}

namespace {

// The literals of the program, as they will lie in memory: objects name their types by offset and nothing else, so
// they are the same anywhere.
class LiteralWriter {
 public:
  uint32_t add(const void* object, std::size_t size) {
    const auto [it, added] = at_.try_emplace(object, static_cast<uint32_t>(bytes.size()));
    if (added) {
      const auto* p = static_cast<const std::byte*>(object);
      bytes.insert(bytes.end(), p, p + size);
      bytes.resize((bytes.size() + 7) / 8 * 8);
    }
    return it->second;
  }
  uint32_t offset_of(const void* object) const { return at_.at(object); }
  std::vector<std::byte> bytes;

 private:
  std::unordered_map<const void*, uint32_t> at_;
};

}  // namespace

std::vector<uint8_t> JitImpl::save(const Program& p, std::span<const uint32_t> function_offsets) {
  SavedWriter out;
  TypeWriter types;
  const Module& m = vm.module_;
  out.put(SavedPart::Counts, std::vector{static_cast<uint32_t>(m.function_count()), static_cast<uint32_t>(m.classes.size())});

  // What values the code reads are made of, first of all: finding some of them makes types and objects.
  LiteralWriter literals;
  auto literal = [&](const Object* o) {
    const MethodTable* mt = o->mt(vm.types_.mt_base());
    return literals.add(o, mt->kind == ObjectKind::Closure ? sizeof(ClosureObject)
                                                           : mt->base_size + vm.types_.string_view(o).size());
  };
  auto word = [&](const FnBody& b, ValueKind kind, uint32_t a, uint32_t bb) {
    const uint64_t value = runtime_value(b, kind, a, bb);
    switch (kind) {
      case ValueKind::Body: return saved_word(SavedBase::Body, reinterpret_cast<const FnBody*>(value)->id);
      case ValueKind::MemberMt:
      case ValueKind::RegMt:
      case ValueKind::ClosureMt:
        return value ? saved_word(SavedBase::Type, reinterpret_cast<const MethodTable*>(value)->mt_off) : 0;
      case ValueKind::String:
      case ValueKind::ClosureSingleton:
        return value ? saved_word(SavedBase::Literal, literal(reinterpret_cast<const Object*>(value))) : 0;
      case ValueKind::ImmortalInstance: return saved_word(SavedBase::Immortal, uint64_t{a} << 16 | bb);
      case ValueKind::ImmortalEntries: return saved_word(SavedBase::Entries, a);
      case ValueKind::Branch:
      case ValueKind::Receiver:
      case ValueKind::SpecMtOff:
      case ValueKind::SpecCalleeId: jit_fatal("precompiled code reads a profile");
      default: return saved_word(SavedBase::Plain, value);
    }
  };
  std::vector<uint64_t> table, pool;
  for (const Program::Word& w : p.table) table.push_back(word(*vm.bodies_[w.body], w.kind, w.a, w.b));

  std::vector<SavedBody> bodies;
  std::vector<uint32_t> first_body(m.function_count(), kNoIndex);
  std::vector<SavedStrings> strings(m.function_count());
  std::vector<uint32_t> literal_at, ref_slots;
  for (std::size_t id = 0; id < p.bodies.size(); ++id) {
    const FnBody& b = *vm.bodies_[id];
    const Program::Body& c = p.bodies[id];
    if (first_body[b.fn_index] == kNoIndex) {
      strings[b.fn_index] = {static_cast<uint32_t>(literal_at.size()), static_cast<uint32_t>(b.strings->size())};
      for (const StringObject* s : *b.strings) literal_at.push_back(literal(reinterpret_cast<const Object*>(s)));
    }
    bodies.push_back({b.fn_index, types.add_list(b.inst), static_cast<uint32_t>(b.inst.size()), first_body[b.fn_index],
                      c.block, static_cast<uint32_t>(pool.size()), static_cast<uint32_t>(c.slots.size()),
                      b.singleton ? literal(b.singleton) : kNoIndex, c.extra_slots,
                      static_cast<uint32_t>(ref_slots.size()), static_cast<uint32_t>(c.ref_slots.size())});
    ref_slots.insert(ref_slots.end(), c.ref_slots.begin(), c.ref_slots.end());
    first_body[b.fn_index] = static_cast<uint32_t>(id);
    for (const PoolSlot& s : c.slots) pool.push_back(word(b, s.kind, s.a, s.b));
  }
  if (vm.bodies_.size() != p.bodies.size()) jit_fatal("saving the program made another body");

  std::vector<SavedGvmKey> gvm_keys;
  for (const Vm::GvmKey& k : vm.gvm_keys_)
    gvm_keys.push_back({k.iface->mt_off, k.decl_class, k.slot, types.add_list(k.args), static_cast<uint32_t>(k.args.size())});
  std::vector<SavedBlock> blocks;
  std::vector<uint32_t> handlers;
  for (std::size_t i = 0; i < p.blocks.size(); ++i) {
    const CodeBlock& b = p.blocks[i];
    blocks.push_back({p.starts[i], static_cast<uint32_t>(b.code.size()), static_cast<uint32_t>(handlers.size()),
                      static_cast<uint32_t>(b.handlers.size())});
    handlers.insert(handlers.end(), b.handlers.begin(), b.handlers.end());
  }
  std::vector<SavedAccessor> accessors;
  for (const auto& [key, a] : std::map(uniform_accessors.begin(), uniform_accessors.end()))
    accessors.push_back({static_cast<uint32_t>(key >> 32), static_cast<uint32_t>(key), a.offset,
                         static_cast<uint8_t>(a.kind), static_cast<uint8_t>(a.trap), a.setter, 0});
  vm.types_.save(out, types);

  if (options.log)
    log::write("jit", "precompiled {} blocks: {} bytes, {} table words, {} pool words", p.blocks.size(), p.code.size(),
               table.size(), pool.size());
  out.put(SavedPart::Names, types.names);
  out.put(SavedPart::Types, types.stream);
  out.put(SavedPart::InstTypes, types.lists);
  out.put(SavedPart::GvmKeys, gvm_keys);
  out.put(SavedPart::Strings, strings);
  out.put(SavedPart::LiteralAt, literal_at);
  out.put(SavedPart::Bodies, bodies);
  out.put(SavedPart::FirstBody, first_body);
  out.put(SavedPart::Blocks, blocks);
  out.put(SavedPart::Handlers, handlers);
  out.put(SavedPart::RefSlots, ref_slots);
  out.put(SavedPart::Accessors, accessors);
  out.put(SavedPart::SoleImplementors, sole_implementor);
  if (!function_offsets.empty()) {
    out.put(SavedPart::FunctionOffsets, function_offsets);
    out.put(SavedPart::FunctionNames, image::index_names(m));
  }
  out.put(SavedPart::Literals, literals.bytes);
  out.put(SavedPart::Pool, pool);
  out.put(SavedPart::Table, table);
  out.put(SavedPart::Code, p.code);
  return out.finish();
}

uint64_t JitImpl::loaded(uint64_t word) {
  const uint64_t value = saved_value(word);
  auto address = [](const void* p) { return reinterpret_cast<uint64_t>(p); };
  switch (saved_base(word)) {
    case SavedBase::Plain: return value;
    case SavedBase::Type: return address(vm.types_.mt_base() + value);
    case SavedBase::Body: return address(vm.body_address(static_cast<uint32_t>(value)));
    case SavedBase::Literal: return address(vm.saved_->part<std::byte>(SavedPart::Literals).data() + value);
    case SavedBase::Immortal: return address(vm.immortal_base_.at(value >> 16) + (value & 0xFFFF) * vm.immortal_stride_.at(value >> 16));
    case SavedBase::Entries: return address(vm.immortal_entries(static_cast<uint32_t>(value)));
  }
  jit_fatal("corrupt code section");
}

void JitImpl::load_saved() {
  const Saved& saved = *vm.saved_;
  const auto table = saved.part<uint64_t>(SavedPart::Table);
  const auto code = saved.part<uint8_t>(SavedPart::Code);
  for (uint64_t& w : table) w = loaded(w);
  if (!code.empty()) {
    const std::size_t pages = (code.size() + kSavedPage - 1) / kSavedPage * kSavedPage;
    if (!options.perf_map && jit_os::make_executable(code.data(), pages)) {
      saved_code = code.data();
    } else {
      // The table goes along.
      const std::size_t room = table_bytes(table.size());
      const std::vector<uint8_t> all(code.data() - room, code.data() + code.size());
      const void* copy = backend->install(all);
      if (!copy) jit_fatal("cannot load the precompiled code");
      saved_code = static_cast<const uint8_t*>(copy) + room;
    }
  }
  const std::size_t bodies = saved.part<SavedBody>(SavedPart::Bodies).size();
  for (uint32_t id = 0; id < bodies; ++id) {
    code_table[id] = slow_stub;
    body_table[id] = vm.body_address(id);
  }
  saved_block_runs.resize(saved.part<SavedBlock>(SavedPart::Blocks).size());
  if (options.log)
    log::write("jit", "loaded {} precompiled blocks of {} bodies", saved.part<SavedBlock>(SavedPart::Blocks).size(), bodies);
}

void JitImpl::install_saved(const FnBody& b) {
  if (!vm.saved_) return;
  const auto bodies = vm.saved_->part<SavedBody>(SavedPart::Bodies);
  if (b.id >= bodies.size() || bodies[b.id].block == kNoIndex) return;
  const SavedBody& saved = bodies[b.id];
  const SavedBlock& block = vm.saved_->part<SavedBlock>(SavedPart::Blocks)[saved.block];
  const auto pool = vm.saved_->part<uint64_t>(SavedPart::Pool).subspan(saved.pool, saved.pool_count);
  for (uint64_t& w : pool) w = loaded(w);
  // Shared code always loads these, also when its pool is empty.
  b.entry_frame[0] = &b;
  b.entry_pool[0] = pool.data();
  auto* entry = const_cast<uint8_t*>(saved_code) + block.start;
  if (block.handler_count != 0) {
    const auto handlers = vm.saved_->part<uint32_t>(SavedPart::Handlers).subspan(block.handlers, block.handler_count);
    add_handler_code(entry, block.size, {handlers.begin(), handlers.end()});
  }
  b.jit_code = b.tier_code[0] = entry;
  if (saved.extra_slots != 0) {
    // Only here: a body without this code must not have slots that nothing zeroes in its map.
    FnBody& grown = const_cast<FnBody&>(b);
    grown.frame_slots += saved.extra_slots;
    grown.ref_map.words.resize((grown.frame_slots + 63) / 64, 0);
    for (const uint32_t slot : vm.saved_->part<uint32_t>(SavedPart::RefSlots).subspan(saved.refs, saved.ref_count))
      grown.ref_map.words[slot / 64] |= uint64_t{1} << (slot % 64);
  }
  ++stats.precompiled;
  if (saved_block_runs[saved.block]) ++stats.shared;
  else note_code(entry, block.size, b);
  saved_block_runs[saved.block] = true;
}

}  // namespace kit
