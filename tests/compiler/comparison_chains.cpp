#include "support.h"

TEST(front_chain_smart_casts) {
  compile_ok("fun f(a: Int?): Int { if (0 < 1 < a!!) return a; return 0 }");
  compile_ok("fun f(a: Int?): Int { val r = 0 < a!! < 10; return a }");
}
