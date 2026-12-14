// JitImpl static helpers reached from compiled code (C ABI entry points).
// Included only from jit.cpp (same translation unit).

void JitImpl::h_raise(JitContext* ctx, uint32_t kind, const Instr* in) {
  ctx->impl->prepare_raise(kind, in);  // leaves no live C++ objects behind
  ctx->impl->unwind();
}

SlowResult JitImpl::h_slow_call(JitContext* ctx, uint32_t id, uint64_t* regs) { return ctx->impl->slow_call(id, regs); }

void* JitImpl::h_hot(JitContext* ctx, const FnBody* b, uint32_t block, uint32_t from) {
  return ctx->impl->hot(*b, block, from);
}

void* JitImpl::h_deopt(JitContext* ctx, const FnBody* b, uint32_t id) { return ctx->impl->deopt(*b, id); }

Object* JitImpl::h_new(JitContext* ctx, const MethodTable* mt) { return ctx->impl->vm.heap_.alloc_instance(mt); }

ArrayObject* JitImpl::h_new_array(JitContext* ctx, const MethodTable* mt, uint32_t len) {
  return ctx->impl->vm.heap_.alloc_array(mt, len);
}

ClosureObject* JitImpl::h_new_closure(JitContext* ctx, const MethodTable* mt, uint32_t body_id, uint32_t num_caps) {
  return ctx->impl->vm.heap_.alloc_closure(mt, body_id, num_caps);
}

// Vm::prepare_global for compiled code: the body id of the initializer
// to call, -1 to go ahead with the access, or -2 (message in pending).
int64_t JitImpl::h_global(JitContext* ctx, uint32_t gi, uint32_t load) {
  JitImpl& j = *ctx->impl;
  auto res = j.vm.prepare_global(gi, load != 0);
  if (!res) {
    j.pending = std::move(res.error());
    return -2;
  }
  return *res ? static_cast<int64_t>((*res)->id) : -1;
}

// The body id a call.virt / call.iface dispatches to, or -1 (message in pending).
int64_t JitImpl::h_dispatch(JitContext* ctx, Object* recv, const FnBody* caller, uint32_t call_index, uint32_t op) {
  JitImpl& j = *ctx->impl;
  auto res = j.vm.dispatch(*caller, call_index, static_cast<Op>(op), recv->mt());
  if (!res) {
    j.pending = std::move(res.error());
    return -1;
  }
  return (*res)->id;
}

uint64_t JitImpl::h_hash_ref(JitContext* ctx, Object* o) { return ctx->impl->vm.heap().identity_hash(o); }

uint64_t JitImpl::h_eq_struct(JitContext* ctx, const uint8_t* a, const uint8_t* b, uint32_t index) {
  if (static_cast<int32_t>(index) < 0) return opt_equals(static_cast<TypeKind>(-1 - static_cast<int32_t>(index)), a, b);
  const Module& m = ctx->impl->vm.module();
  return struct_equals(m, m.structs[index], a, b);
}

uint64_t JitImpl::h_hash_struct(JitContext* ctx, const uint8_t* a, const uint8_t*, uint32_t index) {
  if (static_cast<int32_t>(index) < 0) return opt_hash(static_cast<TypeKind>(-1 - static_cast<int32_t>(index)), a);
  const Module& m = ctx->impl->vm.module();
  return struct_hash(m, m.structs[index], a);
}

void JitImpl::h_print(JitContext* ctx, uint32_t mod, uint64_t bits) {
  Vm& in = ctx->impl->vm;
  switch (static_cast<TypeKind>(mod)) {
    case TypeKind::I32: in.print_line(std::to_string(as_i32(bits))); break;
    case TypeKind::U32: in.print_line(std::to_string(static_cast<uint32_t>(bits))); break;
    case TypeKind::U64: in.print_line(std::to_string(bits)); break;
    case TypeKind::I64: in.print_line(std::to_string(static_cast<int64_t>(bits))); break;
    case TypeKind::F64: in.print_line(format_f64(std::bit_cast<double>(bits))); break;
    case TypeKind::Bool: in.print_line(bits ? "true" : "false"); break;
    default: {
      auto* str = reinterpret_cast<StringObject*>(bits);
      in.print_line(str ? str->view() : std::string_view("null"));
      break;
    }
  }
}
