cmake_minimum_required(VERSION 3.28)
project(kit VERSION 0.1.0 LANGUAGES CXX ASM)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

option(KIT_SANITIZE "Build with AddressSanitizer + UndefinedBehaviorSanitizer" OFF)
option(KIT_WERROR "Treat warnings as errors" OFF)
option(KIT_STATIC_RUNTIME "Link libstdc++ and libgcc statically into kit and kitrt" ON)
option(KIT_DEBUG_OPTIMIZE "Compile Debug builds with -Og (the tests run 2-9x faster)" ON)

if(KIT_DEBUG_OPTIMIZE)
  add_compile_options($<$<CONFIG:Debug>:-Og>)
endif()

# Warnings shared by every kit target.
add_library(kit_warnings INTERFACE)
target_compile_options(kit_warnings INTERFACE $<$<COMPILE_LANGUAGE:CXX>:-Wall;-Wextra;-Wpedantic>)
if(KIT_WERROR)
  target_compile_options(kit_warnings INTERFACE $<$<COMPILE_LANGUAGE:CXX>:-Werror>)
endif()

if(KIT_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
  # Line tables are enough for sanitizer reports; full -g makes a much larger tree.
  add_compile_options($<$<CONFIG:Debug>:-g1>)
endif()

# --- asmjit (JIT backend) --------------------------------------------------
# Pinned commit of asmjit master (asmjit has no release tags). Built statically
# into kit so executables stay self-contained. Bump KIT_ASMJIT_COMMIT to update.
include(FetchContent)
set(KIT_ASMJIT_COMMIT c5e044a02494a0f01c2399940b7cd50e59880d67)
FetchContent_Declare(asmjit
  GIT_REPOSITORY https://github.com/asmjit/asmjit.git
  GIT_TAG        ${KIT_ASMJIT_COMMIT}
  SYSTEM)  # treat its headers as system headers: no kit warnings inside asmjit
set(ASMJIT_STATIC ON CACHE BOOL "" FORCE)
set(ASMJIT_TEST OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(asmjit)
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
  src/ir/string_literal.cpp
  src/image/image.cpp
  src/image/load_verified.cpp
  src/image/exe.cpp
  src/runtime/layout.cpp
  src/runtime/heap.cpp
  src/runtime/gc_workers.cpp
  src/runtime/scavenge.cpp
  src/runtime/mark_compact.cpp
  src/vm/task.cpp
  src/vm/value.cpp
  src/vm/natives.cpp
  src/vm/interpreter.cpp
  src/vm/run.cpp
  src/jit/jit.cpp
  src/jit/precompiled.cpp
)
target_include_directories(kitcore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(kitcore PRIVATE kit_warnings)
# The full collection counts bits for every object it moves.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  set_source_files_properties(src/runtime/mark_compact.cpp PROPERTIES COMPILE_OPTIONS -mpopcnt)
endif()
find_package(Threads REQUIRED)
target_link_libraries(kitcore PUBLIC asmjit::asmjit Threads::Threads)

# The switch interpreter's loop, for everything but kitrt (which defines its own
# stub). An object library, so that it needs no particular link order.
add_library(kitinterp OBJECT src/vm/switch_loop.cpp)
target_link_libraries(kitinterp PUBLIC kitcore PRIVATE kit_warnings)

# Bootstrap runner: kitcore + CLI without the .k front end (builds kitc from bootstrap/kitc.kir).
add_executable(kit_boot src/main.cpp)
target_compile_definitions(kit_boot PRIVATE KIT_BOOT)
target_link_libraries(kit_boot PRIVATE kitcore kitinterp kit_warnings)

# Embed std/*.k into kitfront so every .k program gets the standard library
# without needing files on disk at runtime.
file(GLOB KIT_STD_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/std/*.k")
set(KIT_STDLIB_HEADER "${CMAKE_CURRENT_BINARY_DIR}/generated/stdlib_embedded.h")
add_custom_command(
  OUTPUT "${KIT_STDLIB_HEADER}"
  COMMAND ${CMAKE_COMMAND} -DSTD_DIR=${CMAKE_CURRENT_SOURCE_DIR}/std -DOUT=${KIT_STDLIB_HEADER}
    -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_stdlib.cmake
  DEPENDS ${KIT_STD_FILES} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_stdlib.cmake
  COMMENT "Embedding std/*.k"
)
# The assertion library of test builds (std-test/*.k), embedded the same way.
file(GLOB KIT_TESTLIB_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/std-test/*.k")
set(KIT_TESTLIB_HEADER "${CMAKE_CURRENT_BINARY_DIR}/generated/testlib_embedded.h")
add_custom_command(
  OUTPUT "${KIT_TESTLIB_HEADER}"
  COMMAND ${CMAKE_COMMAND} -DSTD_DIR=${CMAKE_CURRENT_SOURCE_DIR}/std-test -DOUT=${KIT_TESTLIB_HEADER}
    -DARRAY=kTestLibFiles -DPREFIX=std-test -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_stdlib.cmake
  DEPENDS ${KIT_TESTLIB_FILES} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_stdlib.cmake
  COMMENT "Embedding std-test/*.k"
)

# Self-hosted compiler (compiler/*.k) built from bootstrap/kitc.kir via kit_boot,
# then embedded into kitfront as kitc.kimg (KIT_KITC still overrides at runtime).
set(KITC_SRCS Diag Lexer Ast Parser Types SemaFlow SemaTables Sema SemaBody Ir Lower ProjectBuild Main)
list(TRANSFORM KITC_SRCS PREPEND ${CMAKE_CURRENT_SOURCE_DIR}/compiler/)
list(TRANSFORM KITC_SRCS APPEND .k)
# kitc also holds driver/ (kit.toml projects and .klib bundles).
file(GLOB KIT_DRIVER_SRCS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/driver/src/*.k")
list(APPEND KITC_SRCS ${KIT_DRIVER_SRCS})
set(KITC_BOOT_KIR ${CMAKE_CURRENT_SOURCE_DIR}/bootstrap/kitc.kir)
set(KITC_KIR ${CMAKE_CURRENT_BINARY_DIR}/kitc.kir)
set(KITC_IMAGE ${CMAKE_CURRENT_BINARY_DIR}/kitc.kimg)
set(STD_IMAGE ${CMAKE_CURRENT_BINARY_DIR}/std.kimg)  # std as a module part, linked into every .k program
add_custom_command(
  OUTPUT ${KITC_IMAGE} ${KITC_KIR} ${STD_IMAGE}
  COMMAND ${CMAKE_COMMAND}
    -DKIT_BOOT=$<TARGET_FILE:kit_boot>
    -DSRC_DIR=${CMAKE_CURRENT_SOURCE_DIR}
    -DBOOT_KIR=${KITC_BOOT_KIR}
    -DOUT_KIR=${KITC_KIR}
    -DOUT_KIMG=${KITC_IMAGE}
    -DOUT_STD_KIMG=${STD_IMAGE}
    -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/build_kitc.cmake
  DEPENDS kit_boot ${KITC_BOOT_KIR} ${KITC_SRCS} ${KIT_STD_FILES} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/build_kitc.cmake
  COMMENT "Building kitc.kimg (self-hosted compiler)"
)
add_custom_target(kitc_image ALL DEPENDS ${KITC_IMAGE} ${KITC_KIR} ${STD_IMAGE})

set(KITC_EMBEDDED_ASM "${CMAKE_CURRENT_BINARY_DIR}/generated/kitc_embedded.S")
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/cmake/kitc_embedded.S.in "${KITC_EMBEDDED_ASM}" @ONLY)
set_source_files_properties("${KITC_EMBEDDED_ASM}" PROPERTIES OBJECT_DEPENDS "${KITC_IMAGE};${STD_IMAGE}")

# .k front end: drives the embedded self-hosted compiler (kitc.kimg).
add_library(kitfront STATIC
  src/compile.cpp
  "${KIT_STDLIB_HEADER}"
  "${KIT_TESTLIB_HEADER}"
  "${KITC_EMBEDDED_ASM}"
)
add_dependencies(kitfront kitc_image)
target_include_directories(kitfront PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_link_libraries(kitfront PUBLIC kitcore PRIVATE kit_warnings)

# The runtime of built executables: no compiler, verifier or interpreter. It is embedded
# into kit, and `kit build` appends the program's image to a copy of it.
add_executable(kitrt src/kitrt.cpp)
target_link_libraries(kitrt PRIVATE kitcore kit_warnings)
# Stripped, since kit and every built executable carry a copy (a Debug build
# keeps the symbol table).
target_link_options(kitrt PRIVATE $<IF:$<CONFIG:Debug>,LINKER:--strip-debug,-s>)

set(KITRT_BIN "${CMAKE_CURRENT_BINARY_DIR}/kitrt")
set(KITRT_EMBEDDED_ASM "${CMAKE_CURRENT_BINARY_DIR}/generated/kitrt_embedded.S")
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/cmake/kitrt_embedded.S.in "${KITRT_EMBEDDED_ASM}" @ONLY)
set_source_files_properties("${KITRT_EMBEDDED_ASM}" PROPERTIES OBJECT_DEPENDS "${KITRT_BIN}")

add_executable(kit src/main.cpp "${KITRT_EMBEDDED_ASM}")
add_dependencies(kit kitrt)
target_link_libraries(kit PRIVATE kitcore kitfront kitinterp kit_warnings)
# Keep the dependencies of kit and of built executables to the glibc family.
# Not with sanitizers: their runtimes are shared libraries anyway.
if(KIT_STATIC_RUNTIME AND NOT KIT_SANITIZE)
  target_link_options(kit PRIVATE -static-libstdc++ -static-libgcc)
  target_link_options(kitrt PRIVATE -static-libstdc++ -static-libgcc)
endif()

add_executable(kit_tests
  tests/test_main.cpp
  tests/test_parser.cpp
  tests/test_verifier.cpp
  tests/test_interpreter.cpp
  tests/test_heap.cpp
  tests/test_objects.cpp
  tests/test_front.cpp
  tests/test_image.cpp
  tests/test_generics.cpp
  tests/test_closures.cpp
  tests/test_jit.cpp
)
target_link_libraries(kit_tests PRIVATE kitcore kitfront kitinterp kit_warnings)
target_compile_definitions(kit_tests PRIVATE KIT_EXAMPLES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/examples"
  KIT_OUTCOMES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/expected/vm")

enable_testing()

# Baseline JIT is on by default (Phase J3, docs/jit.md): <name>_interp runs
# the same command in the C++ interpreter to cross-check reference semantics.
set(KIT_INTERP_ENV "KIT_JIT=0")
set(KIT_JIT0_ENV "KIT_JIT=1;KIT_JIT_THRESHOLD=0")
function(kit_add_test name)
  add_test(NAME ${name} COMMAND ${ARGN})
  add_test(NAME ${name}_interp COMMAND ${ARGN})
  set_tests_properties(${name}_interp PROPERTIES ENVIRONMENT "${KIT_INTERP_ENV}")
endfunction()
function(kit_test_regex name regex)
  set_tests_properties(${name} ${name}_interp PROPERTIES PASS_REGULAR_EXPRESSION "${regex}")
endfunction()

kit_add_test(kit_tests kit_tests)
add_test(NAME kit_tests_jit0 COMMAND kit_tests)
set_tests_properties(kit_tests_jit0 PROPERTIES ENVIRONMENT "${KIT_JIT0_ENV}")
kit_add_test(example_fib kit run ${CMAKE_CURRENT_SOURCE_DIR}/examples/fib.kir 20)
kit_test_regex(example_fib "^6765\n$")
add_test(NAME example_check COMMAND kit check
  ${CMAKE_CURRENT_SOURCE_DIR}/examples/fib.kir
  ${CMAKE_CURRENT_SOURCE_DIR}/examples/sum.kir
  ${CMAKE_CURRENT_SOURCE_DIR}/examples/factorial.kir
  ${CMAKE_CURRENT_SOURCE_DIR}/examples/float.kir
  ${CMAKE_CURRENT_SOURCE_DIR}/examples/convert.kir
  ${CMAKE_CURRENT_SOURCE_DIR}/examples/arrays.kir
  ${CMAKE_CURRENT_SOURCE_DIR}/examples/strings.kir
  ${CMAKE_CURRENT_SOURCE_DIR}/examples/linked_list.kir
  ${CMAKE_CURRENT_SOURCE_DIR}/examples/binary_trees.kir)

# The whole unit-test suite again with a collection at every allocation.
add_test(NAME kit_tests_gc_stress COMMAND kit_tests)
set_tests_properties(kit_tests_gc_stress PROPERTIES ENVIRONMENT "KIT_GC_STRESS=1")
add_test(NAME kit_tests_interp_gc_stress COMMAND kit_tests)
set_tests_properties(kit_tests_interp_gc_stress PROPERTIES ENVIRONMENT "KIT_GC_STRESS=1;${KIT_INTERP_ENV}")
add_test(NAME kit_tests_jit0_gc_stress COMMAND kit_tests)
set_tests_properties(kit_tests_jit0_gc_stress PROPERTIES ENVIRONMENT "KIT_GC_STRESS=1;${KIT_JIT0_ENV}")

# Heap examples: stdout must match tests/expected/<expected>.out, both
# normally and with --gc-stress.
function(kit_example name expected)
  set(args "${CMAKE_CURRENT_SOURCE_DIR}/examples/${name}.kir;${ARGN}")
  foreach(suffix "" "_interp")
    add_test(NAME example_${expected}${suffix}
      COMMAND ${CMAKE_COMMAND} -DKIT=$<TARGET_FILE:kit> "-DARGS=${args}"
        -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/tests/expected/${expected}.out
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_example.cmake)
    add_test(NAME example_${expected}_gc_stress${suffix}
      COMMAND ${CMAKE_COMMAND} -DKIT=$<TARGET_FILE:kit> "-DARGS=--gc-stress;${args}"
        -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/tests/expected/${expected}.out
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_example.cmake)
  endforeach()
  set_tests_properties(example_${expected}_interp example_${expected}_gc_stress_interp PROPERTIES ENVIRONMENT "${KIT_INTERP_ENV}")
endfunction()
kit_example(arrays arrays)
kit_example(strings strings)
kit_example(linked_list linked_list_300 300)
kit_example(binary_trees binary_trees_6 6)
# Larger runs, normal mode only (stress mode is quadratic).
foreach(suffix "" "_interp")
  add_test(NAME example_binary_trees_10${suffix}
    COMMAND ${CMAKE_COMMAND} -DKIT=$<TARGET_FILE:kit>
      "-DARGS=${CMAKE_CURRENT_SOURCE_DIR}/examples/binary_trees.kir;10"
      -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/tests/expected/binary_trees_10.out
      -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_example.cmake)
endforeach()
set_tests_properties(example_binary_trees_10_interp PROPERTIES ENVIRONMENT "${KIT_INTERP_ENV}")
kit_add_test(example_linked_list_100000
  kit run --max-heap 67108864 ${CMAKE_CURRENT_SOURCE_DIR}/examples/linked_list.kir 100000)
kit_test_regex(example_linked_list_100000 "\n4999950000\n4999950000\n$")
kit_add_test(example_linked_list_oom
  kit run --max-heap 1048576 ${CMAKE_CURRENT_SOURCE_DIR}/examples/linked_list.kir 100000)
kit_test_regex(example_linked_list_oom "runtime error: out of memory.*\n  at build")

# Smoke test: the pinned asmjit builds, links statically and can JIT code.
add_executable(asmjit_smoke tests/asmjit_smoke.cpp)
target_link_libraries(asmjit_smoke PRIVATE asmjit::asmjit kit_warnings)
add_test(NAME asmjit_smoke COMMAND asmjit_smoke)
set_tests_properties(asmjit_smoke PROPERTIES PASS_REGULAR_EXPRESSION "^42\n$")

# `kit <args>` on .k sources; passes if stdout matches `regex`.
function(kit_k_test name regex)
  kit_add_test(${name} kit ${ARGN})
  kit_test_regex(${name} "${regex}")
endfunction()

# `kit run <args>`; stdout must match tests/expected/<expected>.out exactly.
function(kit_k_test_expected name expected)
  foreach(suffix "" "_interp")
    add_test(NAME ${name}${suffix}
      COMMAND ${CMAKE_COMMAND} -DKIT=$<TARGET_FILE:kit> "-DARGS=${ARGN}"
        -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/tests/expected/${expected}.out
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_example.cmake)
  endforeach()
  set_tests_properties(${name}_interp PROPERTIES ENVIRONMENT "${KIT_INTERP_ENV}")
endfunction()

# .k examples: compiled from source; checks the value main returns.
function(kit_k_example name expected)
  kit_k_test(example_k_${name} "^${expected}\n$" run ${CMAKE_CURRENT_SOURCE_DIR}/examples/${name}.k ${ARGN})
endfunction()
kit_k_example(fib 6765 20)
kit_k_example(primes 1229 10000)
kit_k_example(collatz 6171 10000)
kit_k_example(gcd 6)
kit_k_example(sqrt "1\\.41421356237309[0-9]*")
kit_k_example(fizzbuzz 2705 100)
kit_k_example(hello "Hello, kit!")
kit_k_test(example_k_sort_50 "true\n-3224970318600070888\n-3224970318600070888\n$"
  run --gc-stress ${CMAKE_CURRENT_SOURCE_DIR}/examples/sort.k 50)
kit_k_test_expected(example_k_linked_list_300 linked_list_300 ${CMAKE_CURRENT_SOURCE_DIR}/examples/linked_list.k 300)
kit_k_test_expected(example_k_linked_list_300_gc_stress linked_list_300
  --gc-stress ${CMAKE_CURRENT_SOURCE_DIR}/examples/linked_list.k 300)
kit_k_test_expected(example_k_binary_trees_6 binary_trees_6 ${CMAKE_CURRENT_SOURCE_DIR}/examples/binary_trees.k 6)
kit_k_test_expected(example_k_binary_trees_6_gc_stress binary_trees_6
  --gc-stress ${CMAKE_CURRENT_SOURCE_DIR}/examples/binary_trees.k 6)
kit_k_test(example_k_fib_long "^2880067194370816120\n$"
  run ${CMAKE_CURRENT_SOURCE_DIR}/examples/fib.k --entry fibLong 90)
kit_k_test(example_k_ir "fun gcd\\(%a: i32, %b: i32\\): i32" ir ${CMAKE_CURRENT_SOURCE_DIR}/examples/gcd.k)
kit_k_test(example_k_type_error "type_error\\.k:3:14: error: operator '\\+' cannot be applied to Int and Long"
  check ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/type_error.k)
kit_k_test(example_k_argv "^2\nalpha\nbeta\n$"
  run --gc-stress ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/argv.k alpha beta)
kit_k_test(example_k_multi_file "^multi:\ninput\\.k\n14\n$"
  run --gc-stress ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/multi_a.k ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/multi_b.k -- input.k)

# kit.toml projects (docs/modules.md): path dependencies, packages shared
# across modules, internal visibility, module tests, and manifest errors.
set(KIT_PROJECTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/projects)
kit_k_test(project_run "^# hits 2\n# misses 1\n0\n$" run ${KIT_PROJECTS}/app)
kit_k_test(project_run_toml "^# hits 2\n# misses 1\n0\n$" run ${KIT_PROJECTS}/app/kit.toml)
kit_k_test(project_module_tests "^2\n$" run --with-tests ${KIT_PROJECTS}/metrics-core --entry metrics.registryTest)
# `kit test`: loose files and a project; passing, failing and filtered runs.
set(KIT_TESTRUNNER ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/testrunner)
kit_k_test(test_runner_pass "^PASS typedAssertions\nPASS valueAssertions\nPASS globalsStartFresh\nPASS globalsStartFreshAgain\n4 passed, 0 failed\n$"
  test ${KIT_TESTRUNNER}/Passing.k)
kit_k_test(test_runner_fail "FAIL wrongInt\n[^\n]*expected 3 but was 2.*FAIL wrongString\n[^\n]*expected \"b\" but was \"a\".*FAIL wrongValue\n[^\n]*expected equal values.*FAIL exits\n     called exitProcess\\(0\\)\nPASS stillRuns\n1 passed, 4 failed\n$"
  test ${KIT_TESTRUNNER}/Failing.k)
kit_k_test(test_runner_filter "^PASS stillRuns\n1 passed, 0 failed\n$" test ${KIT_TESTRUNNER}/Failing.k --filter still)
kit_k_test(test_runner_project "^PASS metrics\\.countsIncrements\n1 passed, 0 failed\n$" test ${KIT_PROJECTS}/metrics-core)
kit_k_test(test_runner_bad_signature "a '@Test' function takes no parameters" test ${KIT_TESTRUNNER}/BadSignature.k)
kit_k_test(overloading "genericClass\n6 passed, 0 failed\n$" test ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/overloading/Overloads.k)
kit_k_test(project_check_library "metrics-core: ok" check ${KIT_PROJECTS}/metrics-core)
# The build tooling being rewritten in kit has its tests as @Test functions.
kit_k_test(driver "[0-9]+ passed, 0 failed\n$" test ${CMAKE_CURRENT_SOURCE_DIR}/driver)
# Its project tests read tests/data/projects by relative path.
set_tests_properties(driver driver_interp PROPERTIES WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
# An executable built from a project starts at its module-qualified entry ([demo-app]main).
add_test(NAME project_build_exe COMMAND sh -c
  "$<TARGET_FILE:kit> build ${KIT_PROJECTS}/app -o ${CMAKE_CURRENT_BINARY_DIR}/demo-app && ${CMAKE_CURRENT_BINARY_DIR}/demo-app")
set_tests_properties(project_build_exe PROPERTIES PASS_REGULAR_EXPRESSION "^# hits 2\n# misses 1\n0\n$")
# Libraries built as .klib bundles; the app links their precompiled IR and
# type-checks against the sources inside them.
add_test(NAME project_bundles COMMAND ${CMAKE_COMMAND} -DKIT=$<TARGET_FILE:kit> -DPROJECTS=${KIT_PROJECTS}
  -DWORK=${CMAKE_CURRENT_BINARY_DIR}/bundles -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/bundle_project.cmake)
set_tests_properties(project_bundles PROPERTIES PASS_REGULAR_EXPRESSION "^# hits 2\n# misses 1\n0\nexit 0\n$")
add_test(NAME project_bundle_missing_dep COMMAND ${CMAKE_COMMAND} -DKIT=$<TARGET_FILE:kit> -DPROJECTS=${KIT_PROJECTS}
  -DWORK=${CMAKE_CURRENT_BINARY_DIR}/bundles-missing -DMODE=missing -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/bundle_project.cmake)
set_tests_properties(project_bundle_missing_dep PROPERTIES PASS_REGULAR_EXPRESSION
  "needs module 'metrics-core' \\(version 0.1.0\\), which is not part of this project.*exit 1")
# Two modules using one tuple shape, from sources and from a .klib bundle.
kit_k_test(project_tuples "^11 22\ntrue\ntrue\n$" run ${KIT_PROJECTS}/tuples-app)
add_test(NAME project_tuples_bundle COMMAND ${CMAKE_COMMAND} -DKIT=$<TARGET_FILE:kit> -DPROJECTS=${KIT_PROJECTS}
  -DWORK=${CMAKE_CURRENT_BINARY_DIR}/bundles-tuples -DMODE=tuples -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/bundle_project.cmake)
set_tests_properties(project_tuples_bundle PROPERTIES PASS_REGULAR_EXPRESSION "^11 22\ntrue\ntrue\nexit 0\n$")
foreach(bad cycle rename internal)
  set(dir ${KIT_PROJECTS}/bad-${bad})
  if(bad STREQUAL "cycle")
    set(dir ${KIT_PROJECTS}/bad-cycle-a)
  endif()
  add_test(NAME project_bad_${bad} COMMAND sh -c "$<TARGET_FILE:kit> run ${dir} 2>&1; test $? -eq 1")
endforeach()
set_tests_properties(project_bad_cycle PROPERTIES PASS_REGULAR_EXPRESSION "module dependency cycle: cycle-a -> cycle-b -> cycle-a")
set_tests_properties(project_bad_rename PROPERTIES PASS_REGULAR_EXPRESSION "dependencies cannot be renamed")
set_tests_properties(project_bad_internal PROPERTIES PASS_REGULAR_EXPRESSION "cannot access 'value': it is internal in module 'metrics-core'")

# JIT is on by default; --no-jit / KIT_JIT=0 force the interpreter, and
# --jit / KIT_JIT=1 override KIT_JIT=0. KIT_JIT_DUMP prints compiled code.
add_test(NAME cli_jit_default
  COMMAND ${CMAKE_COMMAND} -E env --unset=KIT_JIT KIT_JIT_THRESHOLD=0 KIT_JIT_DUMP=fib
    sh -c "$<TARGET_FILE:kit> run ${CMAKE_CURRENT_SOURCE_DIR}/examples/fib.kir 10 2>&1")
set_tests_properties(cli_jit_default PROPERTIES PASS_REGULAR_EXPRESSION "^jit: fib \\([0-9]+ bytes\\)\npush r15\n.*\n55\n$")
add_test(NAME cli_jit_flag
  COMMAND ${CMAKE_COMMAND} -E env KIT_JIT=0 KIT_JIT_THRESHOLD=0 KIT_JIT_DUMP=fib
    sh -c "$<TARGET_FILE:kit> run --jit ${CMAKE_CURRENT_SOURCE_DIR}/examples/fib.kir 10 2>&1")
set_tests_properties(cli_jit_flag PROPERTIES PASS_REGULAR_EXPRESSION "^jit: fib \\([0-9]+ bytes\\)\npush r15\n.*\n55\n$")
add_test(NAME cli_no_jit_flag
  COMMAND ${CMAKE_COMMAND} -E env KIT_JIT=1 KIT_JIT_THRESHOLD=0 KIT_JIT_DUMP=fib
    sh -c "$<TARGET_FILE:kit> run --no-jit ${CMAKE_CURRENT_SOURCE_DIR}/examples/fib.kir 10 2>&1")
set_tests_properties(cli_no_jit_flag PROPERTIES PASS_REGULAR_EXPRESSION "^55\n$")
add_test(NAME cli_jit_env_off
  COMMAND ${CMAKE_COMMAND} -E env KIT_JIT=0 KIT_JIT_THRESHOLD=0 KIT_JIT_DUMP=fib
    sh -c "$<TARGET_FILE:kit> run ${CMAKE_CURRENT_SOURCE_DIR}/examples/fib.kir 10 2>&1")
set_tests_properties(cli_jit_env_off PROPERTIES PASS_REGULAR_EXPRESSION "^55\n$")
add_test(NAME cli_jit_env
  COMMAND ${CMAKE_COMMAND} -E env KIT_JIT=1 KIT_JIT_THRESHOLD=0 KIT_JIT_DUMP=*
    sh -c "$<TARGET_FILE:kit> run ${CMAKE_CURRENT_SOURCE_DIR}/examples/fib.kir 10 2>&1")
set_tests_properties(cli_jit_env PROPERTIES PASS_REGULAR_EXPRESSION "jit: fib \\([0-9]+ bytes\\)\npush r15\n.*\n55\n$")

# Self-contained executables (`kit build`): build, run, move elsewhere, rerun.
function(kit_build_example name src expected)
  add_test(NAME build_exe_${name}
    COMMAND ${CMAKE_COMMAND} -DKIT=$<TARGET_FILE:kit> -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/examples/${src}
      -DWORK=${CMAKE_CURRENT_BINARY_DIR}/build_exe/${name} -DNAME=${name} "-DARGS=${ARGN}"
      -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/tests/expected/${expected}.out -DSTRESS=1 -DARG_ERROR=1
      -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/build_exe.cmake)
endfunction()
kit_build_example(fib fib.k fib_20 20)
kit_build_example(binary_trees binary_trees.kir binary_trees_6 6)
kit_build_example(binary_trees_k binary_trees.k binary_trees_6 6)
# The image path on its own: build a .kimg and run it with `kit run`.
add_test(NAME build_image_only
  COMMAND ${CMAKE_COMMAND} -E chdir ${CMAKE_CURRENT_BINARY_DIR}
    sh -c "$<TARGET_FILE:kit> build --image-only ${CMAKE_CURRENT_SOURCE_DIR}/examples/primes.k -o primes.kimg && $<TARGET_FILE:kit> run primes.kimg 10000")
set_tests_properties(build_image_only PROPERTIES PASS_REGULAR_EXPRESSION "^1229\n$")
# A built executable has no interpreter: KIT_JIT=0 does not stop it compiling.
add_test(NAME build_exe_always_compiles
  COMMAND ${CMAKE_COMMAND} -E chdir ${CMAKE_CURRENT_BINARY_DIR}
    sh -c "$<TARGET_FILE:kit> build ${CMAKE_CURRENT_SOURCE_DIR}/examples/fib.kir -o fib_compiled && KIT_JIT=0 KIT_JIT_DUMP=fib ./fib_compiled 10 2>&1")
set_tests_properties(build_exe_always_compiles PROPERTIES PASS_REGULAR_EXPRESSION "^jit: fib \\([0-9]+ bytes\\)\n.*\n55\n$")
# GC options of a built executable come from the environment; runtime errors
# go to stderr with a non-zero exit code.
add_test(NAME build_exe_oom
  COMMAND ${CMAKE_COMMAND} -E chdir ${CMAKE_CURRENT_BINARY_DIR}
    sh -c "$<TARGET_FILE:kit> build ${CMAKE_CURRENT_SOURCE_DIR}/examples/linked_list.kir -o linked_list_oom && KIT_MAX_HEAP=1048576 ./linked_list_oom 100000; echo exit=$?")
set_tests_properties(build_exe_oom PROPERTIES PASS_REGULAR_EXPRESSION "linked_list_oom: runtime error: out of memory.*exit=1")

# 2-stage self-hosted compiler bootstrap fixed-point test (kitc.kimg -> kitc1 -> kitc2).
add_test(NAME self_host_bootstrap
  COMMAND ${CMAKE_COMMAND} -DKIT=$<TARGET_FILE:kit> -DKITC_IMAGE=${KITC_IMAGE}
    -DSRC_DIR=${CMAKE_CURRENT_SOURCE_DIR} -DWORK=${CMAKE_CURRENT_BINARY_DIR}/bootstrap
    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/bootstrap.cmake)
add_test(NAME self_host_bootstrap_interp
  COMMAND ${CMAKE_COMMAND} -DKIT=$<TARGET_FILE:kit> -DKITC_IMAGE=${KITC_IMAGE}
    -DSRC_DIR=${CMAKE_CURRENT_SOURCE_DIR} -DWORK=${CMAKE_CURRENT_BINARY_DIR}/bootstrap_interp
    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/bootstrap.cmake)
set_tests_properties(self_host_bootstrap_interp PROPERTIES ENVIRONMENT "${KIT_INTERP_ENV}")
