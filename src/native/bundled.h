#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Shared by std's @C bindings and compatibility handlers for the bootstrap image.
int64_t kit_double_to_bits(double value);
double kit_bits_to_double(int64_t bits);
int32_t kit_i32_popcount(int32_t x);
int32_t kit_i32_leading_zeros(int32_t x);
int32_t kit_i32_trailing_zeros(int32_t x);
int32_t kit_i64_popcount(int64_t x);
int32_t kit_i64_leading_zeros(int64_t x);
int32_t kit_i64_trailing_zeros(int64_t x);

typedef struct {
  const char* name;
  void (*address)(void);
  // Parameter-only b/B = borrowed byte pointer (non-null/nullable).
  // p/P = opaque pointer (non-null/nullable). Only P is valid as a result.
  const char* signature;  // Result then arguments: i/I = i32/u32, l/L = i64/u64, d = f64, v = void.
} KitNativeSymbol;

extern const KitNativeSymbol kit_native_symbols[];
extern const KitNativeSymbol kit_project_symbols[];

#ifdef __cplusplus
}
#endif
