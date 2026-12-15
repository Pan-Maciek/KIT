// Exceptions: finding the handler of a thrown object and going there
// (docs/internals/jit.md, "Exceptions"). Compiled code carries nothing for
// this outside its cold paths: the frames say where each activation is in the
// IR, and the native stack says which compilation it runs.

#include "jit/share/jit_internal.h"

#include <format>
#include <utility>

#if defined(__SANITIZE_ADDRESS__)
#include <sanitizer/asan_interface.h>
#endif

#include "ir/op.h"

namespace kit {

namespace {

// The return address a `call` of compiled code left at `at`. (Compiled frames are not
// instrumented, so ASan may still have the memory marked for an older C++ frame.)
#if defined(__SANITIZE_ADDRESS__)
__attribute__((no_sanitize_address))
#endif
uintptr_t return_address(uint64_t at) {
  return *reinterpret_cast<const uintptr_t*>(at);
}

}  // namespace

void JitImpl::add_handler_code(const void* entry, std::size_t size, std::vector<uint32_t> offsets) {
  const auto start = reinterpret_cast<uintptr_t>(entry);
  handler_code.insert_or_assign(start, HandlerCode{start + size, std::move(offsets)});
}

// The class of `ex` and, by convention, its `message: ref<String>` field.
std::string JitImpl::describe_exception(const Object* ex) const {
  const std::byte* base = vm.types().mt_base();
  const MethodTable* mt = ex->mt(base);
  std::string out = "uncaught exception ";
  out += mt->name_view(base);
  for (const MethodTable* t = mt; t && t->kind == ObjectKind::Class && t->class_index != kNoClass; t = t->parent(base)) {
    const ClassInfo& c = vm.module().classes[t->class_index];
    const uint32_t i = c.field_index("message");
    if (i == kUnresolved) continue;
    if (c.fields[i].type.is_string()) {
      const auto* at = reinterpret_cast<const std::byte*>(ex) + t->field_offsets.span(base)[i];
      if (const StringObject* s = *reinterpret_cast<const StringObject* const*>(at)) {
        out += ": ";
        out += s->view();
      }
    }
    break;
  }
  return out;
}

// The innermost handler of this entry that takes `ex`, with the frames as they are.
std::optional<Landing> JitImpl::find_handler(const Object* ex) const {
  const std::byte* base = vm.types().mt_base();
  const MethodTable* mt = ex->mt(base);
  const EntryRecord* rec = ctx.entry;
  for (Task::Frame* f = task.frame_top; f-- > rec->frame_base;) {
    const auto* fb = static_cast<const FnBody*>(f->body);
    const std::vector<ExceptionHandler>& handlers = fb->fn->handlers;
    if (handlers.empty()) continue;
    const std::size_t bi = fb->block_index(f->pc);
    for (std::size_t i = 0; i < handlers.size(); ++i) {
      if (!handlers[i].covers(bi) || !mt->is_subtype_of(fb->handler_mt[i], base)) continue;
      // Each activation takes 16 bytes of the native stack below the trampoline: the return
      // address into its caller and the frame pointer the prologue pushes. So the stack
      // pointer of this one follows from its depth, and just below it is the address its
      // own call returns to, which names the compilation it runs.
      const uint64_t rsp = rec->saved_rsp - 16 * static_cast<uint64_t>(f - rec->frame_base + 1);
      const uintptr_t ret = return_address(rsp - 8);
      auto code = handler_code.upper_bound(ret - 1);
      if (code == handler_code.begin()) jit_fatal("no handler table for the code of a frame");
      --code;
      if (ret > code->second.end || i >= code->second.offsets.size())
        jit_fatal("no handler table for the code of a frame");
      return Landing{f, rsp, reinterpret_cast<void*>(code->first + code->second.offsets[i]), handlers[i].ex_reg};
    }
  }
  return std::nullopt;
}

// Everything of raising `ex` that needs C++ objects: returns where to resume, or nothing when
// the entry has to be left, its error set. `passed_on`: a native returned the message of an
// exception that left an entry it made (in `pending`).
std::optional<Landing> JitImpl::prepare_throw(Object* ex, bool passed_on) {
  EntryRecord* rec = ctx.entry;
  std::string msg;
  if (passed_on) msg = std::move(pending);
  if (std::optional<Landing> at = find_handler(ex)) {
    at->frame->regs[at->ex_reg] = reinterpret_cast<uint64_t>(ex);
    task.frame_top = at->frame + 1;
    return at;
  }
  if (!passed_on) msg = describe_exception(ex);
  append_trace(msg);
  // An entry inside a native: the object waits for the native to pass the error on.
  if (rec->prev) {
    thrown = ex;
    thrown_to = rec->prev;
    thrown_message = msg;
  }
  error = std::move(msg);
  rec->status = kStatusError;
  task.frame_top = rec->frame_base;
  return std::nullopt;
}

void JitImpl::raise_exception(Object* ex, bool passed_on) {
  // No C++ object with a destructor is alive here: the stack is about to be cut.
  const std::optional<Landing> at = prepare_throw(ex, passed_on);
  if (!at) unwind();
#if defined(__SANITIZE_ADDRESS__)
  __asan_handle_no_return();
#endif
  resume_fn(&ctx, at->frame, at->rsp, at->target);
  __builtin_unreachable();
}

void JitImpl::h_throw(JitContext* ctx, Object* ex, const Instr* in) {
  JitImpl& j = *ctx->impl;
  if (!ex) h_raise(ctx, kRaiseNull, in);
  j.task.top().pc = in;
  // Nothing below allocates on the GC heap, so `ex` stays where it is until it is in a root
  // (the handler's register, or `thrown`).
  j.raise_exception(ex, false);
}

void JitImpl::visit_roots(RootVisitor& roots) const {
  if (thrown) roots.slot(&thrown);
}

}  // namespace kit
