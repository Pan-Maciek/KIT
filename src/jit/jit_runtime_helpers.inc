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

uint64_t scalar_hash(TypeKind k, const uint8_t* p) {
  if (k == TypeKind::F64) return jit_hash_f64(load_field<double>(p));
  if (k == TypeKind::Bool) return field_bits(k, p) ? 1231 : 1237;
  const uint64_t x = field_bits(k, p);
  const bool wide = k == TypeKind::I64 || k == TypeKind::U64;
  return x ^ (x >> (wide ? 32 : 16));
}

// Optional values: absent equals absent only; the payload follows the flag at half the size.
bool opt_equals(TypeKind k, const uint8_t* a, const uint8_t* b) {
  if ((a[0] != 0) != (b[0] != 0)) return false;
  if (a[0] == 0) return true;
  const uint32_t at = storage_size(Type(k));
  if (k == TypeKind::F64) return jit_eq_f64_same(load_field<double>(a + at), load_field<double>(b + at));
  return field_bits(k, a + at) == field_bits(k, b + at);
}

uint64_t opt_hash(TypeKind k, const uint8_t* a) { return a[0] ? scalar_hash(k, a + storage_size(Type(k))) : 0; }

bool struct_equals(const ValueLayout& v, const uint8_t* a, const uint8_t* b) {
  const StructInfo& st = *v.info;
  for (std::size_t i = 0; i < st.fields.size(); ++i) {
    const StructField& f = st.fields[i];
    const uint8_t *x = a + f.offset, *y = b + f.offset;
    if (const ValueLayout* inner = v.field_layouts[i]) {
      if (f.type.is_opt_value()) {
        const uint32_t flag = inner->opt.flag;
        if ((x[flag] != 0) != (y[flag] != 0)) return false;
        if (x[flag] == 0) continue;
      }
      if (!struct_equals(*inner, x, y)) return false;
    } else if (f.type.is_opt_value()) {
      if (!opt_equals(f.type.kind, x, y)) return false;
    } else if (f.type.kind == TypeKind::F64) {
      if (!jit_eq_f64_same(load_field<double>(x), load_field<double>(y))) return false;
    } else if (field_bits(f.type.kind, x) != field_bits(f.type.kind, y)) {
      return false;
    }
  }
  return true;
}

uint64_t struct_hash(const ValueLayout& v, const uint8_t* a) {
  const StructInfo& st = *v.info;
  uint64_t h = 1;
  for (std::size_t i = 0; i < st.fields.size(); ++i) {
    const StructField& f = st.fields[i];
    const uint8_t* p = a + f.offset;
    uint64_t x;
    if (const ValueLayout* inner = v.field_layouts[i]) {
      const bool absent = f.type.is_opt_value() && p[inner->opt.flag] == 0;
      x = absent ? 0 : struct_hash(*inner, p);
    } else if (f.type.is_opt_value()) x = opt_hash(f.type.kind, p);
    else x = scalar_hash(f.type.kind, p);
    h = h * 31 + x;
  }
  return h;
}

template <typename F>
uint64_t fn_addr(F* f) {
  return reinterpret_cast<uint64_t>(f);
}
