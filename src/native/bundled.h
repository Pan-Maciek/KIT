#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  const char* name;
  void (*address)(void);
  const char* signature;  // Result then arguments: i/I = i32/u32, l/L = i64/u64, d = f64, v = void.
} KitNativeSymbol;

extern const KitNativeSymbol kit_native_symbols[];

#ifdef __cplusplus
}
#endif
