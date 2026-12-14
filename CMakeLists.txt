cmake_minimum_required(VERSION 3.28)
# The JIT only has an x86-64 backend. On Apple silicon, build for x86_64 and run under Rosetta 2
# (set CMAKE_OSX_ARCHITECTURES=arm64 to build the non-running native tree).
if(APPLE AND NOT CMAKE_OSX_ARCHITECTURES)
  set(CMAKE_OSX_ARCHITECTURES x86_64 CACHE STRING "Target architecture" FORCE)
endif()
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

# Faster rebuilds: ccache (also caches precompiled-header builds) and the mold linker, when installed.
option(KIT_FAST_BUILD "Use ccache, mold and precompiled headers when available" ON)
if(KIT_FAST_BUILD)
  find_program(KIT_CCACHE ccache)
  if(KIT_CCACHE)
    set(CMAKE_CXX_COMPILER_LAUNCHER ${CMAKE_COMMAND} -E env CCACHE_SLOPPINESS=pch_defines,time_macros ${KIT_CCACHE})
  endif()
  find_program(KIT_MOLD mold)
  if(KIT_MOLD)
    add_link_options(-fuse-ld=mold)
  endif()
endif()

if(KIT_DEBUG_OPTIMIZE)
  add_compile_options($<$<CONFIG:Debug>:-Og>)
endif()
# Line tables and function names are enough for gdb backtraces and sanitizer reports;
# full -g makes compiles about 30% slower and the tree much larger. Use -DKIT_FULL_DEBUG_INFO=ON for locals.
option(KIT_FULL_DEBUG_INFO "Debug builds: -g instead of -g1" OFF)
if(NOT KIT_FULL_DEBUG_INFO)
  set(CMAKE_CXX_FLAGS_DEBUG "-g1")
  set(CMAKE_ASM_FLAGS_DEBUG "-g1")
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
  src/vm/vm.cpp
  src/vm/run.cpp
  src/jit/jit.cpp
  src/jit/inliner.cpp
  src/jit/ssa.cpp
  src/jit/precompiled.cpp
)
target_include_directories(kitcore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(kitcore PRIVATE kit_warnings)
if(KIT_FAST_BUILD)
  target_precompile_headers(kitcore PRIVATE src/pch.h)
endif()
# The full collection counts bits for every object it moves.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  set_source_files_properties(src/runtime/mark_compact.cpp PROPERTIES COMPILE_OPTIONS -mpopcnt SKIP_PRECOMPILE_HEADERS ON)
endif()
find_package(Threads REQUIRED)
target_link_libraries(kitcore PUBLIC asmjit::asmjit Threads::Threads)

# Bootstrap runner: kitcore + CLI without the .k front end (builds kitc from bootstrap/kitc.kimg).
add_executable(kit_boot src/cli/main.cpp)
target_compile_definitions(kit_boot PRIVATE KIT_BOOT)
target_link_libraries(kit_boot PRIVATE kitcore kit_warnings)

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

# Self-hosted compiler (compiler/sources.txt) built from bootstrap/kitc.kir via kit_boot,
# then embedded into kitfront as kitc.kimg (KIT_KITC still overrides at runtime).
set(KITC_MANIFEST "${CMAKE_CURRENT_SOURCE_DIR}/compiler/sources.txt")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${KITC_MANIFEST}")
file(STRINGS "${KITC_MANIFEST}" KITC_SRCS)
list(TRANSFORM KITC_SRCS PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/compiler/")
# kitc also holds driver/ (kit.toml projects and .klib bundles).
file(GLOB KIT_DRIVER_SRCS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/driver/src/*.k")
list(APPEND KITC_SRCS ${KIT_DRIVER_SRCS})
set(KITC_BOOT_KIMG ${CMAKE_CURRENT_SOURCE_DIR}/bootstrap/kitc.kimg)
set(KITC_IMAGE ${CMAKE_CURRENT_BINARY_DIR}/kitc.kimg)
set(STD_IMAGE ${CMAKE_CURRENT_BINARY_DIR}/std.kimg)  # std as a module part, linked into every .k program
add_custom_command(
  OUTPUT ${KITC_IMAGE} ${STD_IMAGE}
  COMMAND ${CMAKE_COMMAND}
    -DKIT_BOOT=$<TARGET_FILE:kit_boot>
    -DSRC_DIR=${CMAKE_CURRENT_SOURCE_DIR}
    -DBOOT_KIMG=${KITC_BOOT_KIMG}
    -DOUT_KIMG=${KITC_IMAGE}
    -DOUT_STD_KIMG=${STD_IMAGE}
    -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/build_kitc.cmake
  DEPENDS kit_boot ${KITC_BOOT_KIMG} ${KITC_MANIFEST} ${KITC_SRCS} ${KIT_STD_FILES} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/build_kitc.cmake
  COMMENT "Building kitc.kimg (self-hosted compiler)"
)
add_custom_target(kitc_image ALL DEPENDS ${KITC_IMAGE} ${STD_IMAGE})

set(KITC_EMBEDDED_ASM "${CMAKE_CURRENT_BINARY_DIR}/generated/kitc_embedded.S")
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/cmake/kitc_embedded.S.in "${KITC_EMBEDDED_ASM}" @ONLY)
set_source_files_properties("${KITC_EMBEDDED_ASM}" PROPERTIES OBJECT_DEPENDS "${KITC_IMAGE};${STD_IMAGE}")

# .k front end: drives the embedded self-hosted compiler (kitc.kimg).
add_library(kitfront STATIC
  src/cli/compile.cpp
  "${KIT_STDLIB_HEADER}"
  "${KIT_TESTLIB_HEADER}"
  "${KITC_EMBEDDED_ASM}"
)
add_dependencies(kitfront kitc_image)
target_include_directories(kitfront PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_link_libraries(kitfront PUBLIC kitcore PRIVATE kit_warnings)

# The runtime of built executables: no compiler or verifier. It is embedded
# into kit, and `kit build` appends the program's image to a copy of it.
add_executable(kitrt src/cli/kitrt.cpp)
target_link_libraries(kitrt PRIVATE kitcore kit_warnings)
# Stripped, since kit and every built executable carry a copy (a Debug build
# keeps the symbol table).
if(APPLE)
  # ld64: -S drops debug symbols, -x also the local ones.
  target_link_options(kitrt PRIVATE LINKER:-S $<$<NOT:$<CONFIG:Debug>>:LINKER:-x>)
  # `kit build` appends the image to a copy of kitrt; macOS kills (and some endpoint security
  # tools delete) executables without a signature, so sign the runtime before it is embedded.
  add_custom_command(TARGET kitrt POST_BUILD COMMAND codesign -s - -f $<TARGET_FILE:kitrt>)
else()
  target_link_options(kitrt PRIVATE $<IF:$<CONFIG:Debug>,LINKER:--strip-debug,-s>)
endif()

set(KITRT_BIN "${CMAKE_CURRENT_BINARY_DIR}/kitrt")
set(KITRT_EMBEDDED_ASM "${CMAKE_CURRENT_BINARY_DIR}/generated/kitrt_embedded.S")
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/cmake/kitrt_embedded.S.in "${KITRT_EMBEDDED_ASM}" @ONLY)
set_source_files_properties("${KITRT_EMBEDDED_ASM}" PROPERTIES OBJECT_DEPENDS "${KITRT_BIN}")

add_executable(kit src/cli/main.cpp "${KITRT_EMBEDDED_ASM}")
add_dependencies(kit kitrt)
target_link_libraries(kit PRIVATE kitcore kitfront kit_warnings)
# Keep the dependencies of kit and of built executables to the glibc family.
# Not with sanitizers: their runtimes are shared libraries anyway.
if(KIT_STATIC_RUNTIME AND NOT KIT_SANITIZE AND NOT APPLE)  # macOS has no static libc++/libgcc to link
  target_link_options(kit PRIVATE -static-libstdc++ -static-libgcc)
  target_link_options(kitrt PRIVATE -static-libstdc++ -static-libgcc)
endif()

# Temporary test-only KIR text parser/printer while remaining C++ tests migrate.
add_library(kit_test_kir STATIC
  tests/kir_legacy/parser.cpp
  tests/kir_legacy/printer.cpp
  tests/kir_legacy/lexer.cpp
  tests/kir_legacy/string_literal.cpp
)
target_include_directories(kit_test_kir BEFORE PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/tests/kir_legacy")
target_link_libraries(kit_test_kir PUBLIC kitcore PRIVATE kit_warnings)

file(GLOB KIT_FEATURE_TESTS CONFIGURE_DEPENDS tests/compiler/*.cpp tests/jit/*.cpp)
add_executable(kit_tests
  tests/test_main.cpp
  tests/ir/parser.cpp
  tests/ir/verifier.cpp
  tests/vm/vm.cpp
  tests/runtime/heap.cpp
  tests/runtime/objects.cpp
  ${KIT_FEATURE_TESTS}
  tests/image/image.cpp
  tests/integration/linking.cpp
  tests/integration/generics.cpp
  tests/integration/closures.cpp
  tests/integration/structs.cpp
)
target_include_directories(kit_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
target_link_libraries(kit_tests PRIVATE kit_test_kir kitcore kitfront kit_warnings)
if(KIT_FAST_BUILD)
  target_precompile_headers(kit_tests REUSE_FROM kitcore)
endif()
target_compile_definitions(kit_tests PRIVATE KIT_EXAMPLES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/examples"
  KIT_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
  KIT_BINARY_DIR="${CMAKE_CURRENT_BINARY_DIR}"
  KIT_OUTCOMES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/expected/vm")

enable_testing()

# The unit suite runs as KIT_TEST_SHARDS parallel ctest tests (plain, and with a collection at
# every allocation); `kit_tests [FILTER]` still runs everything in one process.
set(KIT_TEST_SHARDS 6)
math(EXPR KIT_LAST_SHARD "${KIT_TEST_SHARDS} - 1")
foreach(shard RANGE ${KIT_LAST_SHARD})
  add_test(NAME kit_tests_shard${shard} COMMAND kit_tests --shard ${shard}/${KIT_TEST_SHARDS})
  add_test(NAME kit_tests_gc_stress_shard${shard} COMMAND kit_tests --shard ${shard}/${KIT_TEST_SHARDS})
  set_tests_properties(kit_tests_gc_stress_shard${shard} PROPERTIES ENVIRONMENT "KIT_GC_STRESS=1")
endforeach()
file(GLOB KIT_K_EXAMPLES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/examples/*.k)
list(SORT KIT_K_EXAMPLES)
add_test(NAME example_check COMMAND kit check ${KIT_K_EXAMPLES})

# Heap examples: stdout must match tests/expected/<expected>.out, both
# normally and with --gc-stress.
function(kit_k_test_expected name expected)
  add_test(NAME ${name}
    COMMAND ${CMAKE_COMMAND} -DKIT=$<TARGET_FILE:kit> "-DARGS=${ARGN}"
      -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/tests/expected/${expected}.out
      -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_example.cmake)
endfunction()
kit_k_test_expected(example_arrays arrays ${CMAKE_CURRENT_SOURCE_DIR}/examples/arrays.k)
kit_k_test_expected(example_arrays_gc_stress arrays --gc-stress ${CMAKE_CURRENT_SOURCE_DIR}/examples/arrays.k)
kit_k_test_expected(example_strings strings ${CMAKE_CURRENT_SOURCE_DIR}/examples/strings.k)
kit_k_test_expected(example_strings_gc_stress strings --gc-stress ${CMAKE_CURRENT_SOURCE_DIR}/examples/strings.k)
# Larger runs, normal mode only (stress mode is quadratic).
kit_k_test_expected(example_binary_trees_10 binary_trees_10 ${CMAKE_CURRENT_SOURCE_DIR}/examples/binary_trees.k 10)
add_test(NAME example_linked_list_100000 COMMAND kit run --max-heap 67108864 ${CMAKE_CURRENT_SOURCE_DIR}/examples/linked_list.k 100000)
set_tests_properties(example_linked_list_100000 PROPERTIES PASS_REGULAR_EXPRESSION "\n4999950000\n4999950000\n$")
add_test(NAME example_linked_list_oom COMMAND kit run --max-heap 1048576 ${CMAKE_CURRENT_SOURCE_DIR}/examples/linked_list.k 100000)
set_tests_properties(example_linked_list_oom PROPERTIES PASS_REGULAR_EXPRESSION "runtime error: out of memory.*\n  at .*build")

# Smoke test: the pinned asmjit builds, links statically and can JIT code.
add_executable(asmjit_smoke tests/asmjit_smoke.cpp)
target_link_libraries(asmjit_smoke PRIVATE asmjit::asmjit kit_warnings)
add_test(NAME asmjit_smoke COMMAND asmjit_smoke)
set_tests_properties(asmjit_smoke PROPERTIES PASS_REGULAR_EXPRESSION "^42\n$")

# `kit <args>` on .k sources; passes if stdout matches `regex`.
function(kit_k_test name regex)
  add_test(NAME ${name} COMMAND kit ${ARGN})
  set_tests_properties(${name} PROPERTIES PASS_REGULAR_EXPRESSION "${regex}")
endfunction()

# `kit run <args>`; stdout must match tests/expected/<expected>.out exactly.
# (Defined above for examples; kept here only for any extra targets below.)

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

# kit.toml projects (docs/design/modules.md): path dependencies, packages shared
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
kit_k_test(kit_std_test "3 passed, 0 failed\n$" test ${CMAKE_CURRENT_SOURCE_DIR}/tests/kit/StdTestAssertTest.k)
kit_k_test(kit_std_test_gc_stress "3 passed, 0 failed\n$" test --gc-stress ${CMAKE_CURRENT_SOURCE_DIR}/tests/kit/StdTestAssertTest.k)
kit_k_test(project_check_library "metrics-core: ok" check ${KIT_PROJECTS}/metrics-core)
# The build tooling being rewritten in kit has its tests as @Test functions.
kit_k_test(driver "[0-9]+ passed, 0 failed\n$" test ${CMAKE_CURRENT_SOURCE_DIR}/driver)
# Its project tests read tests/data/projects by relative path.
set_tests_properties(driver PROPERTIES WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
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

# KIT_JIT_DUMP prints compiled code.
add_test(NAME cli_jit_dump
  COMMAND ${CMAKE_COMMAND} -E env KIT_JIT_DUMP=fib
    sh -c "$<TARGET_FILE:kit> run ${CMAKE_CURRENT_SOURCE_DIR}/examples/fib.k 10 2>&1")
set_tests_properties(cli_jit_dump PROPERTIES PASS_REGULAR_EXPRESSION "^jit: fib(\\[[^]]*\\])? \\([0-9]+ bytes\\)\npush r15\n.*\n55\n$")

# The generated opcode table (compiler/image/OpTable.k) must match src/ir/ops.def; the
# unit test image_optable also compares every row with the C++ tables, so this only
# needs a Python interpreter, not a hard build dependency.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
  add_test(NAME op_table_generated
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_op_table.py --check)
endif()

# Self-contained executables (`kit build`): build, run, move elsewhere, rerun.
function(kit_build_example name src expected)
  add_test(NAME build_exe_${name}
    COMMAND ${CMAKE_COMMAND} -DKIT=$<TARGET_FILE:kit> -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/examples/${src}
      -DWORK=${CMAKE_CURRENT_BINARY_DIR}/build_exe/${name} -DNAME=${name} "-DARGS=${ARGN}"
      -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/tests/expected/${expected}.out -DSTRESS=1 -DARG_ERROR=1
      -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/build_exe.cmake)
endfunction()
kit_build_example(fib fib.k fib_20 20)
kit_build_example(binary_trees binary_trees.k binary_trees_6 6)
# The image path on its own: build a .kimg and run it with `kit run`.
add_test(NAME build_image_only
  COMMAND ${CMAKE_COMMAND} -E chdir ${CMAKE_CURRENT_BINARY_DIR}
    sh -c "$<TARGET_FILE:kit> build --image-only ${CMAKE_CURRENT_SOURCE_DIR}/examples/primes.k -o primes.kimg && $<TARGET_FILE:kit> run primes.kimg 10000")
set_tests_properties(build_image_only PROPERTIES PASS_REGULAR_EXPRESSION "^1229\n$")
add_test(NAME cli_javap
  COMMAND ${CMAKE_COMMAND} -E chdir ${CMAKE_CURRENT_BINARY_DIR}
    sh -c "$<TARGET_FILE:kit> build --image-only ${CMAKE_CURRENT_SOURCE_DIR}/examples/fib.k -o fib_javap.kimg && $<TARGET_FILE:kit> javap -c fib_javap.kimg main && $<TARGET_FILE:kit> fmt --image-info -s fib_javap.kimg")
set_tests_properties(cli_javap PROPERTIES PASS_REGULAR_EXPRESSION "fun main\\(%n: i32\\): i32.*0: %t\\.1 = call fibLong\\[i32\\]\\(%n\\).*header: version 23.*sections \\(8\\):")
# KIT_JIT_DUMP makes an executable compile afresh instead of loading its code.
add_test(NAME build_exe_jit_dump
  COMMAND ${CMAKE_COMMAND} -E chdir ${CMAKE_CURRENT_BINARY_DIR}
    sh -c "$<TARGET_FILE:kit> build ${CMAKE_CURRENT_SOURCE_DIR}/examples/fib.k -o fib_compiled && KIT_JIT_DUMP=fib ./fib_compiled 10 2>&1")
set_tests_properties(build_exe_jit_dump PROPERTIES PASS_REGULAR_EXPRESSION "^jit: fib(\\[[^]]*\\])? \\([0-9]+ bytes\\)\n.*\n55\n$")
# GC options of a built executable come from the environment; runtime errors
# go to stderr with a non-zero exit code.
add_test(NAME build_exe_oom
  COMMAND ${CMAKE_COMMAND} -E chdir ${CMAKE_CURRENT_BINARY_DIR}
    sh -c "$<TARGET_FILE:kit> build ${CMAKE_CURRENT_SOURCE_DIR}/examples/linked_list.k -o linked_list_oom && KIT_MAX_HEAP=1048576 ./linked_list_oom 100000; echo exit=$?")
set_tests_properties(build_exe_oom PROPERTIES PASS_REGULAR_EXPRESSION "linked_list_oom: runtime error: out of memory.*exit=1")
add_test(NAME kitrt_image_mode
  COMMAND ${CMAKE_COMMAND} -E chdir ${CMAKE_CURRENT_BINARY_DIR}
    sh -c "$<TARGET_FILE:kitrt> --image ${KITC_IMAGE} -- --help && KIT_IMAGE=${KITC_IMAGE} $<TARGET_FILE:kitrt> --help")
set_tests_properties(kitrt_image_mode PROPERTIES PASS_REGULAR_EXPRESSION "usage:.*kit run.*usage:.*kit run")

# 2-stage self-hosted compiler bootstrap fixed-point test (kitc.kimg -> kitc1 -> kitc2).
add_test(NAME self_host_bootstrap
  COMMAND ${CMAKE_COMMAND} -DKIT=$<TARGET_FILE:kit> -DKITC_IMAGE=${KITC_IMAGE}
    -DSRC_DIR=${CMAKE_CURRENT_SOURCE_DIR} -DWORK=${CMAKE_CURRENT_BINARY_DIR}/bootstrap
    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/bootstrap.cmake)
# Slow, and the sanitizer tree skips it (tools/check.sh); the Debug tree covers it.
set_tests_properties(self_host_bootstrap PROPERTIES LABELS bootstrap)

add_test(NAME unified_cli
  COMMAND ${CMAKE_COMMAND} -DKITRT=$<TARGET_FILE:kitrt> -DKITC_IMAGE=${KITC_IMAGE}
    -DSTD_KIMG=${STD_IMAGE} -DSRC_DIR=${CMAKE_CURRENT_SOURCE_DIR}
    -DWORK=${CMAKE_CURRENT_BINARY_DIR}/unified_cli_work
    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/unified_cli.cmake)
