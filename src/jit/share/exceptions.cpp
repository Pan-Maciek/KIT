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

uint32_t JitImpl::string_field(const MethodTable* mt, std::string_view name) const {
  if (!mt || mt->kind != ObjectKind::Class || mt->class_index == kNoClass) return 0;
  const ClassInfo& c = vm.module().classes[mt->class_index];
  const uint32_t i = c.field_index(name);
  if (i == kUnresolved) return 0;
  return c.fields[i].type.is_string() ? mt->field_offsets.span(vm.types().mt_base())[i] : 0;
}

namespace {

// The `String` at byte `offset` of `ex` (0: no such field), or null.
const Object* string_at(const Object* ex, uint32_t offset) {
  if (!offset) return nullptr;
  return *reinterpret_cast<const Object* const*>(reinterpret_cast<const std::byte*>(ex) + offset);
}

}  // namespace

// The class of `ex` and, by convention, its `message: ref<String>` field.
std::string JitImpl::describe_exception(const Object* ex) const {
  const std::byte* base = vm.types().mt_base();
  const MethodTable* mt = ex->mt(base);
  std::string out = "uncaught exception ";
  std::string_view name = mt->name_view(base);
  if (name.starts_with("[std]")) name.remove_prefix(5);
  out += name;
  if (const std::string_view s = vm.types().string_view(string_at(ex, string_field(mt, "message"))); !s.empty()) {
    out += ": ";
    out += s;
  }
  return out;
}

Object* JitImpl::record_trace(Object* ex) {
  const uint32_t at = string_field(ex->mt(vm.types().mt_base()), "stackTrace");
  if (!at) return ex;
  if (!vm.types().string_view(string_at(ex, at)).empty()) return ex;
  std::string trace;
  append_trace(trace);
  if (trace.empty()) return ex;
  Heap& heap = vm.heap_;
  HandleScope scope(heap);
  Handle<Object> held(heap, ex);
  StringObject* s = heap.alloc_string(vm.types().string_mt(), std::string_view(trace).substr(1));
  ex = held.get();
  // Out of memory: the exception goes on without a trace.
  if (s) heap.store_ref(ex, reinterpret_cast<std::byte*>(ex) + at, s);
  return ex;
}

// The innermost handler of this entry that takes `mt`, with the frames as they are.
std::optional<Landing> JitImpl::find_handler(const MethodTable* mt) const {
  const std::byte* base = vm.types().mt_base();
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
  const MethodTable* mt = ex->mt(vm.types().mt_base());
  std::string msg;
  if (passed_on) msg = std::move(pending);
  if (std::optional<Landing> at = find_handler(mt)) {
    at->frame->regs[at->ex_reg] = reinterpret_cast<uint64_t>(ex);
    task.frame_top = at->frame + 1;
    abandon_inits(task.frame_top);
    return at;
  }
  if (passed_on) {
    append_trace(msg);
  } else {
    msg = describe_exception(ex);
    // Where it was first thrown, which a rethrow does not change.
    if (const std::string_view s = vm.types().string_view(string_at(ex, string_field(mt, "stackTrace"))); !s.empty()) {
      msg += '\n';
      msg += s;
    } else {
      append_trace(msg);
    }
  }
  // An entry inside a native: the object waits for the native to pass the error on.
  if (rec->prev) {
    thrown = ex;
    thrown_to = rec->prev;
    thrown_message = msg;
  }
  error = std::move(msg);
  rec->status = kStatusError;
  task.frame_top = rec->frame_base;
  abandon_inits(task.frame_top);
  return std::nullopt;
}

void JitImpl::resume(const std::optional<Landing>& at) {
  if (!at) unwind();
#if defined(__SANITIZE_ADDRESS__)
  __asan_handle_no_return();
#endif
  resume_fn(&ctx, at->frame, at->rsp, at->target);
  __builtin_unreachable();
}

void JitImpl::raise_exception(Object* ex, bool passed_on) {
  // No C++ object with a destructor is alive here: the stack is about to be cut.
  resume(prepare_throw(ex, passed_on));
}

void JitImpl::h_throw(JitContext* ctx, Object* ex, const Instr* in) {
  JitImpl& j = *ctx->impl;
  if (!ex) h_raise(ctx, kRaiseNull, in);
  j.task.top().pc = in;
  // The one allocation below: nothing else moves `ex` before it is in a root (the
  // handler's register, or `thrown`).
  ex = j.record_trace(ex);
  j.raise_exception(ex, false);
}

const MethodTable* JitImpl::fault_class(uint32_t kind, NativeFault fault) const {
  std::string_view name;
  switch (kind) {
    case kRaiseNull: name = "[std]NullPointerException"; break;
    case kRaiseDivZero: name = "[std]ArithmeticException"; break;
    case kRaiseBounds:
    case kRaiseNegLen:
    case kRaiseViewBounds: name = "[std]IndexOutOfBoundsException"; break;
    case kRaiseCast: name = "[std]ClassCastException"; break;
    case kRaiseUninitialized: name = "[std]IllegalStateException"; break;
    case kRaiseTrap: name = "[std]PanicException"; break;
    case kRaisePending:
      if (fault == NativeFault::Panic) name = "[std]PanicException";
      else if (fault == NativeFault::OutOfBounds) name = "[std]IndexOutOfBoundsException";
      else if (fault == NativeFault::Closed) name = "[std]IllegalStateException";
      else return nullptr;
      break;
    default: return nullptr;
  }
  const ClassInfo* c = vm.module().find_class(name);
  if (!c || c->is_generic()) return nullptr;
  return vm.types().class_mt(static_cast<uint32_t>(c - vm.module().classes.data()));
}

bool JitImpl::fault_caught(const MethodTable* mt) const { return ctx.entry->prev || find_handler(mt); }

// Makes the exception object of a fault (std/kit/core/Exception.kit: a `message` and a `stackTrace`, its
// other fields null) and finds where it goes, as prepare_throw does.
std::optional<Landing> JitImpl::prepare_fault(uint32_t kind, const Instr* in, const MethodTable* mt) {
  EntryRecord* rec = ctx.entry;
  std::optional<Landing> at = find_handler(mt);
  std::string msg = message(kind, in);  // reads the top frame
  std::string trace;
  append_trace(trace);
  // The frames above the handler's are left for good. They go before the allocations: the
  // faulting one was not at a safepoint, so its slots need not be what a collection can read.
  // (A function with handlers is compiled so that they are.)
  task.frame_top = at ? at->frame + 1 : rec->frame_base;
  abandon_inits(task.frame_top);
  Object* ex = nullptr;
  {
    Heap& heap = vm.heap_;
    HandleScope scope(heap);
    StringObject* m = heap.alloc_string(vm.types().string_mt(), msg);
    if (m) {
      Handle<StringObject> held_message(heap, m);
      StringObject* t = heap.alloc_string(vm.types().string_mt(),
                                          trace.empty() ? std::string_view() : std::string_view(trace).substr(1));
      if (t) {
        Handle<StringObject> held_trace(heap, t);
        ex = heap.alloc_instance(mt);
        if (ex) {
          auto set = [&](std::string_view name, StringObject* value) {
            if (const uint32_t off = string_field(mt, name))
              heap.store_ref(ex, reinterpret_cast<std::byte*>(ex) + off, value);
          };
          set("message", held_message.get());
          set("stackTrace", held_trace.get());
        }
      }
    }
  }
  if (ex && at) {
    at->frame->regs[at->ex_reg] = reinterpret_cast<uint64_t>(ex);
    return at;
  }
  // Out of memory, or an entry inside a native: the error of the fault.
  msg += trace;
  if (ex && rec->prev) {
    thrown = ex;
    thrown_to = rec->prev;
    thrown_message = msg;
  }
  error = std::move(msg);
  rec->status = kStatusError;
  task.frame_top = rec->frame_base;
  abandon_inits(task.frame_top);
  return std::nullopt;
}

void JitImpl::raise_fault(uint32_t kind, const Instr* in, const MethodTable* mt) {
  resume(prepare_fault(kind, in, mt));
}

void JitImpl::visit_roots(RootVisitor& roots) const {
  if (thrown) roots.slot(&thrown);
}

}  // namespace kit
