#include "bundled.h"
#include <stdint.h>
#include <string.h>

// Preserve all IEEE-754 bits, including signed zero and NaN payloads.
int64_t kit_double_to_bits(double value) {
  int64_t bits;
  memcpy(&bits, &value, sizeof bits);
  return bits;
}

double kit_bits_to_double(int64_t bits) {
  double value;
  memcpy(&value, &bits, sizeof value);
  return value;
}

// clz and ctz are undefined on zero. Kit returns the width in that case.
int32_t kit_i32_popcount(int32_t x) { return __builtin_popcount((uint32_t)x); }
int32_t kit_i32_leading_zeros(int32_t x) { return x ? __builtin_clz((uint32_t)x) : 32; }
int32_t kit_i32_trailing_zeros(int32_t x) { return x ? __builtin_ctz((uint32_t)x) : 32; }
int32_t kit_i64_popcount(int64_t x) { return __builtin_popcountll((uint64_t)x); }
int32_t kit_i64_leading_zeros(int64_t x) { return x ? __builtin_clzll((uint64_t)x) : 64; }
int32_t kit_i64_trailing_zeros(int64_t x) { return x ? __builtin_ctzll((uint64_t)x) : 64; }

int32_t native_add(int32_t a, int32_t b) { return (int32_t)((uint32_t)a + (uint32_t)b); }
uint32_t native_xor(uint32_t a, uint32_t b) { return a ^ b; }
uint64_t native_add_u64(uint64_t a, uint64_t b) { return a + b; }
int64_t native_identity(int64_t a) { return a; }
void native_noop(void) {}

// Borrowed NativeBuffer payloads: the pointer and the element count come from Kit.
int32_t native_buffer_present(uint8_t* buffer) { return buffer != 0; }
int32_t native_fill_buffer(uint8_t* buffer, uint64_t size) {
  for (uint64_t i = 0; i < size; ++i) buffer[i] = (uint8_t)i;
  return (int32_t)size;
}
int32_t native_add_buffers(uint8_t* dst, uint8_t* src, uint64_t n, int32_t delta) {
  for (uint64_t i = 0; i < n; ++i) dst[i] = (uint8_t)(dst[i] + src[i] + delta);
  return (int32_t)n;
}
double native_scale_buffer(uint8_t* buffer, uint64_t n, double factor) {
  uint64_t sum = 0;
  for (uint64_t i = 0; i < n; ++i) sum += buffer[i];
  return (double)sum * factor;
}
double native_mix(int32_t a, double b, int64_t c, double d) { return a - b + (double)c * d; }

// Exhaust both register banks, then interleave stack arguments.
double native_many(int32_t a, int32_t b, int32_t c, int32_t d, int32_t e, int32_t f,
                   double g, double h, double i, double j, double k, double l, double m, double n,
                   int64_t o, double p, int32_t q) {
  return (double)a - b + c - d + e - f + g - h + i - j + k - l + m - n + (double)o - p + 2.0 * q;
}

#define SYMBOL(f, sig) {#f, (void (*)(void))f, sig}
const KitNativeSymbol kit_native_symbols[] = {
    SYMBOL(kit_double_to_bits, "ld"), SYMBOL(kit_bits_to_double, "dl"),
    SYMBOL(kit_i32_popcount, "ii"), SYMBOL(kit_i32_leading_zeros, "ii"), SYMBOL(kit_i32_trailing_zeros, "ii"),
    SYMBOL(kit_i64_popcount, "il"), SYMBOL(kit_i64_leading_zeros, "il"), SYMBOL(kit_i64_trailing_zeros, "il"),
    SYMBOL(native_add, "iii"), SYMBOL(native_xor, "III"), SYMBOL(native_add_u64, "LLL"),
    SYMBOL(native_identity, "ll"), SYMBOL(native_noop, "v"), SYMBOL(native_mix, "didld"),
    SYMBOL(native_buffer_present, "iB"),
    SYMBOL(native_fill_buffer, "ibL"), SYMBOL(native_add_buffers, "ibbLi"), SYMBOL(native_scale_buffer, "dbLd"),
    SYMBOL(native_many, "diiiiiiddddddddldi"), {0, 0, 0}};
