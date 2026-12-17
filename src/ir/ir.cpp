#include "ir/ir.h"

#include <algorithm>
#include <iterator>

namespace kit {

SourceMark Block::position(std::size_t i) const {
  const auto after = std::ranges::upper_bound(marks, i, {}, [](const SourceMark& m) { return std::size_t{m.instr}; });
  return after == marks.begin() ? SourceMark{} : *std::prev(after);
}

void Block::append(const Instr& in, const SourceMark& at) {
  const SourceMark last = marks.empty() ? SourceMark{} : marks.back();
  if (at.line == 0 ? last.line != 0 : !at.same_position(last)) {
    SourceMark m = at.line == 0 ? SourceMark{} : at;
    m.instr = static_cast<uint32_t>(instrs.size());
    marks.push_back(m);
  }
  instrs.push_back(in);
}

int32_t Function::add_const(int64_t v) {
  for (std::size_t i = 0; i < consts.size(); ++i)
    if (consts[i] == v) return static_cast<int32_t>(i);
  consts.push_back(v);
  return static_cast<int32_t>(consts.size() - 1);
}

uint32_t ClassInfo::field_index(std::string_view field) const {
  for (std::size_t i = 0; i < fields.size(); ++i)
    if (fields[i].name == field) return static_cast<uint32_t>(i);
  return kUnresolved;
}

uint32_t StructInfo::field_index(std::string_view field) const {
  for (std::size_t i = 0; i < fields.size(); ++i)
    if (fields[i].name == field) return static_cast<uint32_t>(i);
  return kUnresolved;
}

uint32_t ClassInfo::vmethod_index(std::string_view name, std::string_view sig) const {
  uint32_t found = kUnresolved;
  // From the end: with equal signatures from two declaring classes, the most derived declaration is meant.
  for (std::size_t i = vtable.size(); i-- > 0;) {
    if (vtable[i].name != name) continue;
    if (!sig.empty()) {
      if (vtable[i].open_sig() == sig) return static_cast<uint32_t>(i);
      continue;
    }
    if (found != kUnresolved) return kUnresolved;  // ambiguous without a signature
    found = static_cast<uint32_t>(i);
  }
  return found;
}

std::string VMethodInfo::sig() const { return signature_suffix(params); }

bool Function::matches_ref(std::string_view ref) const {
  auto [n, sg] = split_fn_ref(ref);
  return n == name && (sg.empty() || sg == sig());
}

std::string Function::sig() const {
  std::vector<Type> ps;
  ps.reserve(num_params);
  for (uint16_t i = 0; i < num_params; ++i) ps.push_back(regs[i].type);
  return signature_suffix(ps);
}

std::pair<std::string_view, std::string_view> split_fn_ref(std::string_view ref) {
  std::size_t start = 0;
  if (!ref.empty() && ref[0] == '[') {
    start = ref.find(']');
    start = start == std::string_view::npos ? 0 : start + 1;
  }
  std::size_t b = ref.find('[', start);
  if (b == std::string_view::npos) return {ref, {}};
  return {ref.substr(0, b), ref.substr(b)};
}

std::vector<Type> ClassInfo::param_types() const {
  std::vector<Type> out;
  out.reserve(type_params.size());
  for (std::size_t i = 0; i < type_params.size(); ++i)
    out.push_back(Type::param(type_params[i].name, static_cast<uint32_t>(i)));
  return out;
}

Type ClassInfo::self_type() const { return Type::ref_class(name, param_types()); }

std::string Module::resolve_entry(std::string_view name) const {
  if (find(name)) return std::string(name);
  std::string found;
  for (const Function& f : functions) {
    if (f.name.empty() || f.name[0] != '[') continue;
    std::size_t close = f.name.find(']');
    if (close == std::string::npos || std::string_view(f.name).substr(close + 1) != name) continue;
    if (!found.empty()) return {};
    found = f.name;
  }
  return found;
}

const Function* Module::find(std::string_view name) const {
  uint32_t i = index_of(name);
  return i == kUnresolved ? nullptr : &functions[i];
}

uint32_t Module::index_of(std::string_view ref) const {
  auto [name, sig] = split_fn_ref(ref);
  uint32_t found = kUnresolved;
  for (std::size_t i = 0; i < functions.size(); ++i) {
    if (functions[i].name != name) continue;
    if (!sig.empty()) {
      if (functions[i].sig() == sig) return static_cast<uint32_t>(i);
      continue;
    }
    if (found != kUnresolved) return kUnresolved;  // ambiguous without a signature
    found = static_cast<uint32_t>(i);
  }
  return found;
}

bool Module::has_function_named(std::string_view name) const {
  for (const Function& f : functions)
    if (f.name == name) return true;
  return false;
}

const ClassInfo* Module::find_class(std::string_view name) const {
  uint32_t i = class_index(name);
  return i == kUnresolved ? nullptr : &classes[i];
}

uint32_t Module::class_index(std::string_view name) const {
  for (std::size_t i = 0; i < classes.size(); ++i)
    if (classes[i].name == name) return static_cast<uint32_t>(i);
  return kUnresolved;
}

const StructInfo* Module::find_struct(std::string_view name) const {
  uint32_t i = struct_index(name);
  return i == kUnresolved ? nullptr : &structs[i];
}

uint32_t Module::struct_index(std::string_view name) const {
  for (std::size_t i = 0; i < structs.size(); ++i)
    if (structs[i].name == name) return static_cast<uint32_t>(i);
  return kUnresolved;
}

const GlobalInfo* Module::find_global(std::string_view name) const {
  uint32_t i = global_index(name);
  return i == kUnresolved ? nullptr : &globals[i];
}

uint32_t Module::global_index(std::string_view name) const {
  for (std::size_t i = 0; i < globals.size(); ++i)
    if (globals[i].name == name) return static_cast<uint32_t>(i);
  return kUnresolved;
}

}  // namespace kit
