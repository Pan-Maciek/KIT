#include "vm/run.h"

#include <cstdio>
#include <expected>
#include <print>

#include "ir/printer.h"
#include "ir/string_literal.h"
#include "runtime/log.h"

namespace kit {

int run_module(const Module& m, const std::string& entry, const std::vector<std::string>& fn_args,
               HeapOptions heap_options, bool gc_stats, std::string_view prog, JitOptions jit_options) {
  const Function* fn = m.find(entry);
  const bool log_jit = jit_options.log;
  Vm vm(m, heap_options, std::move(jit_options));
  log::startup("install the code");
  std::vector<Value> values;
  // Exact element type: Array<String> (the array itself may be nullable).
  // Array<String?> is a different array and is not the argument vector.
  bool takes_argv = fn->num_params == 1 && fn->regs[0].type.non_null() == Type::ref_array(Type::ref_string());
  std::expected<Value, std::string> result;
  if (takes_argv) {
    HandleScope scope(vm.heap());
    ArrayObject* raw =
        vm.heap().alloc_array(vm.types().string_array_mt(), static_cast<uint32_t>(fn_args.size()));
    if (!raw) {
      std::println(stderr, "{}: runtime error: out of memory allocating argument array", prog);
      return 1;
    }
    Handle<ArrayObject> arr(vm.heap(), raw);
    for (std::size_t i = 0; i < fn_args.size(); ++i) {
      if (!is_valid_utf8(fn_args[i])) {
        std::println(stderr, "{}: argument {} is not valid UTF-8", prog, i + 1);
        return 1;
      }
      StringObject* s = vm.heap().alloc_string(vm.types().string_mt(), fn_args[i]);
      if (!s) {
        std::println(stderr, "{}: runtime error: out of memory allocating argument string", prog);
        return 1;
      }
      vm.heap().store_ref(arr.get(), arr->data() + 8 * i, s);
    }
    values.push_back(Value{fn->regs[0].type, reinterpret_cast<uint64_t>(arr.get())});
    result = vm.call(entry, values);
  } else {
    if (fn_args.size() != fn->num_params) {
      std::println(stderr, "{}: '{}' expects {} argument(s), got {}", prog, entry, fn->num_params, fn_args.size());
      return 1;
    }
    for (std::size_t i = 0; i < fn_args.size(); ++i) {
      auto v = parse_value(fn->regs[i].type, fn_args[i]);
      if (!v) {
        std::println(stderr, "{}: argument {} ('{}') is not a valid {}", prog, i + 1, fn_args[i],
                     to_string(fn->regs[i].type));
        return 1;
      }
      values.push_back(*v);
    }
    result = vm.call(entry, values);
  }
  log::startup("run");
  if (result && !vm.exit_code() && !result->type.is_void()) std::println("{}", result->to_string());
  std::fflush(stdout);
  if (gc_stats) {
    const HeapStats& st = vm.heap().stats();
    std::println(stderr, "gc: {} collections, {} bytes copied ({} objects), {} bytes allocated ({} objects), heap {} bytes",
                 st.collections, st.bytes_copied, st.objects_copied, st.bytes_allocated, st.objects_allocated,
                 st.capacity);
    std::println(stderr, "gc: {} young ({:.1f} ms), {} full ({:.1f} ms), longest pause {:.1f} ms, {} bytes promoted",
                 st.young_collections, static_cast<double>(st.young_nanos) / 1e6, st.full_collections,
                 static_cast<double>(st.full_nanos) / 1e6, static_cast<double>(st.max_pause_nanos) / 1e6,
                 st.bytes_promoted);
  }
  if (log_jit) {
    const JitStats& st = vm.jit().stats();
    log::write("jit",
               "summary: {} compiled ({} precompiled, {} shared), {} tier-ups, {} tier 3 versions, {} deopts, {} invalidated, "
               "{} OSR entries, {} inlined, {} loops in registers, {} code bytes",
               st.compiled, st.precompiled, st.shared, st.tiered, st.t2_compiled, st.deopts, st.invalidated, st.osr_entries,
               st.inlined, st.pinned_loops, st.code_bytes);
  }
  if (!result) {
    std::println(stderr, "{}: runtime error: {}", prog, result.error());
    return 1;
  }
  if (vm.exit_code()) return *vm.exit_code();
  return 0;
}

}  // namespace kit
