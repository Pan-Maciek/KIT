// Pure runtime helpers and struct equality/hash (called from generated code).
// Included only from jit.cpp (same translation unit).

double jit_fmod(double x, double y) { return std::fmod(x, y); }
uint64_t jit_f64_to_i32(double d) { return static_cast<uint32_t>(f64_to_int<int32_t>(d)); }
uint64_t jit_f64_to_i64(double d) { return static_cast<uint64_t>(f64_to_int<int64_t>(d)); }
uint64_t jit_f64_to_u32(double d) { return f64_to_int<uint32_t>(d); }
uint64_t jit_f64_to_u64(double d) { return f64_to_int<uint64_t>(d); }
uint64_t jit_eq_f64_same(double x, double y) { return x == y || (x != x && y != y); }
uint64_t jit_hash_f64(double d) {
  auto x = static_cast<uint64_t>(f64_to_int<int64_t>(d));
  return x ^ (x >> 32);
}
// call.t on structs (docs/internals/ir.md "Equality and hashing"): field by field, each
// as call.t treats its type.
template <typename T>
T load_field(const uint8_t* p) {
  T v;
  std::memcpy(&v, p, sizeof v);
  return v;
}

// The value of a primitive field as its register holds it (an f64 as its bits).
uint64_t field_bits(TypeKind k, const uint8_t* p) {
  switch (k) {
    case TypeKind::I8: return static_cast<uint32_t>(load_field<int8_t>(p));
    case TypeKind::U8: return load_field<uint8_t>(p);
    case TypeKind::Bool: return load_field<uint8_t>(p) != 0;
    case TypeKind::I16: return static_cast<uint32_t>(load_field<int16_t>(p));
    case TypeKind::U16: return load_field<uint16_t>(p);
    case TypeKind::I64:
    case TypeKind::U64:
    case TypeKind::F64: return load_field<uint64_t>(p);
    default: return load_field<uint32_t>(p);
  }
}

bool struct_equals(const Module& m, const StructInfo& st, const uint8_t* a, const uint8_t* b) {
  for (const StructField& f : st.fields) {
    const uint8_t *x = a + f.offset, *y = b + f.offset;
    if (f.type.is_struct()) {
      if (!struct_equals(m, *m.find_struct(f.type.struct_name()), x, y)) return false;
    } else if (f.type.kind == TypeKind::F64) {
      if (!jit_eq_f64_same(load_field<double>(x), load_field<double>(y))) return false;
    } else if (field_bits(f.type.kind, x) != field_bits(f.type.kind, y)) {
      return false;
    }
  }
  return true;
}

uint64_t struct_hash(const Module& m, const StructInfo& st, const uint8_t* a) {
  uint64_t h = 1;
  for (const StructField& f : st.fields) {
    const uint8_t* p = a + f.offset;
    uint64_t v;
    if (f.type.is_struct()) {
      v = struct_hash(m, *m.find_struct(f.type.struct_name()), p);
    } else if (f.type.kind == TypeKind::F64) {
      v = jit_hash_f64(load_field<double>(p));
    } else if (f.type.kind == TypeKind::Bool) {
      v = field_bits(f.type.kind, p) ? 1231 : 1237;
    } else {
      const uint64_t x = field_bits(f.type.kind, p);
      const bool wide = f.type.kind == TypeKind::I64 || f.type.kind == TypeKind::U64;
      v = x ^ (x >> (wide ? 32 : 16));
    }
    h = h * 31 + v;
  }
  return h;
}

template <typename F>
uint64_t fn_addr(F* f) {
  return reinterpret_cast<uint64_t>(f);
}
