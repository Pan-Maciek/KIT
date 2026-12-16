#include "bundled.h"
#include <stdint.h>

int32_t native_add(int32_t a, int32_t b) { return (int32_t)((uint32_t)a + (uint32_t)b); }
uint32_t native_xor(uint32_t a, uint32_t b) { return a ^ b; }
uint64_t native_add_u64(uint64_t a, uint64_t b) { return a + b; }
int64_t native_identity(int64_t a) { return a; }
void native_noop(void) {}
double native_mix(int32_t a, double b, int64_t c, double d) { return a - b + (double)c * d; }

// Exhaust both register banks, then interleave stack arguments.
double native_many(int32_t a, int32_t b, int32_t c, int32_t d, int32_t e, int32_t f,
                   double g, double h, double i, double j, double k, double l, double m, double n,
                   int64_t o, double p, int32_t q) {
  return (double)a - b + c - d + e - f + g - h + i - j + k - l + m - n + (double)o - p + 2.0 * q;
}

#define SYMBOL(f, sig) {#f, (void (*)(void))f, sig}
const KitNativeSymbol kit_native_symbols[] = {
    SYMBOL(native_add, "iii"), SYMBOL(native_xor, "III"), SYMBOL(native_add_u64, "LLL"),
    SYMBOL(native_identity, "ll"), SYMBOL(native_noop, "v"), SYMBOL(native_mix, "didld"),
    SYMBOL(native_many, "diiiiiiddddddddldi"), {0, 0, 0}};
