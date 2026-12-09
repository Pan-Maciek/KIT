cmake_minimum_required(VERSION 3.28)
project(kit VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

option(KIT_SANITIZE "Build with AddressSanitizer + UndefinedBehaviorSanitizer" OFF)
option(KIT_WERROR "Treat warnings as errors" OFF)

# Warnings shared by every kit target.
add_library(kit_warnings INTERFACE)
target_compile_options(kit_warnings INTERFACE -Wall -Wextra -Wpedantic)
if(KIT_WERROR)
  target_compile_options(kit_warnings INTERFACE -Werror)
endif()

if(KIT_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

# --- asmjit (JIT backend) --------------------------------------------------
# Will be added later via FetchContent, something like:
#
# include(FetchContent)
# FetchContent_Declare(asmjit
#   GIT_REPOSITORY https://github.com/asmjit/asmjit.git
#   GIT_TAG        <pinned commit>)
# set(ASMJIT_STATIC ON CACHE BOOL "" FORCE)
# FetchContent_MakeAvailable(asmjit)
# target_link_libraries(kitcore PUBLIC asmjit::asmjit)
# ---------------------------------------------------------------------------

add_library(kitcore STATIC
  src/ir/type.cpp
  src/ir/op.cpp
  src/ir/ir.cpp
  src/ir/builder.cpp
  src/ir/printer.cpp
  src/ir/lexer.cpp
  src/ir/parser.cpp
  src/ir/verifier.cpp
  src/vm/value.cpp
  src/vm/interpreter.cpp
)
target_include_directories(kitcore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(kitcore PRIVATE kit_warnings)

# .k front end: lexer, parser, checker, lowering to IR.
add_library(kitfront STATIC
  src/front/diag.cpp
  src/front/lexer.cpp
  src/front/types.cpp
  src/front/parser.cpp
  src/front/sema.cpp
  src/front/lower.cpp
  src/front/compile.cpp
)
target_link_libraries(kitfront PUBLIC kitcore PRIVATE kit_warnings)

add_executable(kit src/main.cpp)
target_link_libraries(kit PRIVATE kitcore kitfront kit_warnings)

add_executable(kit_tests
  tests/test_main.cpp
  tests/test_parser.cpp
  tests/test_verifier.cpp
  tests/test_interpreter.cpp
  tests/test_front.cpp
)
target_link_libraries(kit_tests PRIVATE kitcore kitfront kit_warnings)
target_compile_definitions(kit_tests PRIVATE KIT_EXAMPLES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/examples")

enable_testing()
add_test(NAME kit_tests COMMAND kit_tests)
add_test(NAME example_fib COMMAND kit run ${CMAKE_CURRENT_SOURCE_DIR}/examples/fib.kir 20)
set_tests_properties(example_fib PROPERTIES PASS_REGULAR_EXPRESSION "^6765\n$")
add_test(NAME example_check COMMAND kit check
  ${CMAKE_CURRENT_SOURCE_DIR}/examples/fib.kir
  ${CMAKE_CURRENT_SOURCE_DIR}/examples/sum.kir
  ${CMAKE_CURRENT_SOURCE_DIR}/examples/factorial.kir
  ${CMAKE_CURRENT_SOURCE_DIR}/examples/float.kir
  ${CMAKE_CURRENT_SOURCE_DIR}/examples/convert.kir
  ${CMAKE_CURRENT_SOURCE_DIR}/examples/arrays.kir)

# .k examples: compiled from source; checks the value main returns.
function(kit_example name expected)
  add_test(NAME example_k_${name} COMMAND kit run ${CMAKE_CURRENT_SOURCE_DIR}/examples/${name}.k ${ARGN})
  set_tests_properties(example_k_${name} PROPERTIES PASS_REGULAR_EXPRESSION "^${expected}\n$")
endfunction()
kit_example(fib 6765 20)
kit_example(primes 1229 10000)
kit_example(collatz 6171 10000)
kit_example(gcd 6)
kit_example(sqrt "1\\.41421356237309[0-9]*")
kit_example(fizzbuzz 2705 100)
add_test(NAME example_k_fib_long COMMAND kit run ${CMAKE_CURRENT_SOURCE_DIR}/examples/fib.k --entry fibLong 90)
set_tests_properties(example_k_fib_long PROPERTIES PASS_REGULAR_EXPRESSION "^2880067194370816120\n$")
add_test(NAME example_k_ir COMMAND kit ir ${CMAKE_CURRENT_SOURCE_DIR}/examples/gcd.k)
set_tests_properties(example_k_ir PROPERTIES PASS_REGULAR_EXPRESSION "fun gcd\\(%a: i32, %b: i32\\): i32")
add_test(NAME example_k_type_error COMMAND kit check ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/type_error.k)
set_tests_properties(example_k_type_error PROPERTIES
  PASS_REGULAR_EXPRESSION "type_error\\.k:3:14: error: operator '\\+' cannot be applied to Int and Long")
