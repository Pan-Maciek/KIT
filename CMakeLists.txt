cmake_minimum_required(VERSION 3.28)
# The JIT only has an x86-64 backend: unsupported targets fail at configure time (cmake/jit_platform.cmake).
# On Apple silicon, build for x86_64 (the default below) and run under Rosetta 2.
if(APPLE AND NOT CMAKE_OSX_ARCHITECTURES)
  set(CMAKE_OSX_ARCHITECTURES x86_64 CACHE STRING "Target architecture" FORCE)
endif()
project(kit VERSION 0.1.0 LANGUAGES C CXX ASM)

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
    # Worktrees share results: paths below the source directory count as relative, and the build directory
    # does not count. (The debug info of a shared object names the worktree that first compiled it.)
    set(KIT_CCACHE_ENV CCACHE_SLOPPINESS=pch_defines,time_macros CCACHE_BASEDIR=${CMAKE_CURRENT_SOURCE_DIR}
      CCACHE_NOHASHDIR=1)
    set(CMAKE_CXX_COMPILER_LAUNCHER ${CMAKE_COMMAND} -E env ${KIT_CCACHE_ENV} ${KIT_CCACHE})
  endif()
  find_program(KIT_MOLD mold)
  if(KIT_MOLD)
    add_link_options(-fuse-ld=mold)
  endif()
endif()

# No C++ modules here: scanning every file for them costs a preprocessor run that ccache cannot cache.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

if(KIT_DEBUG_OPTIMIZE AND NOT KIT_SANITIZE)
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
  add_compile_options(-O2 -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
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
# Share one checkout between the trees (build/, build/asan, build/release): the first tree clones
# it into build/_deps/asmjit-src and the others reuse it, so no per-tree clone or network access.
# It is only reused while it is at the pinned commit; asmjit itself is still compiled per tree.
set(_kit_asmjit_shared "${CMAKE_CURRENT_SOURCE_DIR}/build/_deps/asmjit-src")
if(NOT FETCHCONTENT_SOURCE_DIR_ASMJIT AND NOT CMAKE_BINARY_DIR STREQUAL "${CMAKE_CURRENT_SOURCE_DIR}/build"
   AND EXISTS "${_kit_asmjit_shared}/CMakeLists.txt" AND EXISTS "${_kit_asmjit_shared}/.git/HEAD")
  file(READ "${_kit_asmjit_shared}/.git/HEAD" _kit_asmjit_head)
  string(STRIP "${_kit_asmjit_head}" _kit_asmjit_head)
  if(_kit_asmjit_head STREQUAL KIT_ASMJIT_COMMIT)
    set(FETCHCONTENT_SOURCE_DIR_ASMJIT "${_kit_asmjit_shared}" CACHE PATH "Shared asmjit checkout" FORCE)
  endif()
endif()
set(ASMJIT_STATIC ON CACHE BOOL "" FORCE)
set(ASMJIT_TEST OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(asmjit)
# ---------------------------------------------------------------------------

# Picks the JIT sources and defines for the target (os, arch).
include(cmake/jit_platform.cmake)

# The linker extracts the empty table only when no project table object preceded this archive.
add_library(kitnative STATIC src/native/bundled.c src/native/empty_project.c)
# Compiled code in an image is only good for the runtime it was compiled by.
file(GLOB_RECURSE KIT_RUNTIME_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/src/*.def" "${CMAKE_CURRENT_SOURCE_DIR}/src/*.c")
add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/runtime_abi.cpp
  COMMAND ${CMAKE_COMMAND} -DSRC_DIR=${CMAKE_CURRENT_SOURCE_DIR}/src
    "-DCONFIG=${CMAKE_BUILD_TYPE} ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION} ${CMAKE_CXX_FLAGS} ${KIT_JIT_COMPILE_DEFS}"
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/runtime_abi.cpp -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/runtime_abi.cmake
  DEPENDS ${KIT_RUNTIME_FILES} cmake/runtime_abi.cmake VERBATIM)
add_library(kitcore STATIC
  src/ir/type.cpp
  src/ir/op.cpp
  src/ir/ir.cpp
  src/ir/link.cpp
  src/ir/printer.cpp
  src/ir/lexer.cpp
  src/ir/string_literal.cpp
  src/image/image.cpp
  src/image/exe.cpp
  src/runtime/layout.cpp
  src/runtime/saved.cpp
  ${CMAKE_CURRENT_BINARY_DIR}/runtime_abi.cpp
  src/runtime/heap.cpp
  src/runtime/gc_workers.cpp
  src/runtime/scavenge.cpp
  src/runtime/mark_compact.cpp
  src/vm/task.cpp
  src/vm/value.cpp
  src/vm/natives.cpp
  src/vm/daemon_natives.cpp
  src/vm/vm.cpp
  src/vm/run.cpp
  ${KIT_JIT_SOURCES}
)
target_compile_definitions(kitcore PRIVATE ${KIT_JIT_COMPILE_DEFS})
target_include_directories(kitcore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(kitcore PRIVATE kit_warnings)
if(KIT_FAST_BUILD)
  # Found through the include path: the generated header would name src/pch.h by its absolute path, and no
  # worktree could use what another one compiled.
  target_precompile_headers(kitcore PRIVATE <pch.h>)
endif()
# The full collection counts bits for every object it moves.
if(KIT_TARGET_ARCH STREQUAL "x64")
  set_source_files_properties(src/runtime/mark_compact.cpp PROPERTIES COMPILE_OPTIONS -mpopcnt SKIP_PRECOMPILE_HEADERS ON)
endif()
find_package(Threads REQUIRED)
target_link_libraries(kitcore PUBLIC kitnative asmjit::asmjit Threads::Threads)

# Standard library and test library sources (embedded as Resources in kit.kimg).
file(GLOB_RECURSE KIT_STD_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/std/kit/*.kit")
list(SORT KIT_STD_FILES)
file(GLOB_RECURSE KIT_TESTLIB_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/std/test/*.kit")
list(SORT KIT_TESTLIB_FILES)

# The runtime of built executables and of `kit` itself: no compiler or verifier.
add_library(kit_startup OBJECT src/cli/kitrt.cpp)
target_link_libraries(kit_startup PRIVATE kitcore kit_warnings)
add_executable(kitrt $<TARGET_OBJECTS:kit_startup>)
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
# Keep the dependencies of kit and of built executables to the glibc family.
# Not with sanitizers: their runtimes are shared libraries anyway.
if(KIT_STATIC_RUNTIME AND NOT KIT_SANITIZE AND NOT APPLE)  # macOS has no static libc++/libgcc to link
  target_link_options(kitrt PRIVATE -static-libstdc++ -static-libgcc)
endif()

# Ship a relocatable link kit beside the compiler. Keep the host linker independent
# of build-tree paths and optional build accelerators (e.g. mold).
set(KIT_LINK_DIR "${CMAKE_CURRENT_BINARY_DIR}/kit-native")
set(KIT_LINK_FLAGS -pthread)
if(APPLE)
  list(APPEND KIT_LINK_FLAGS -arch x86_64 -Wl,-S)
else()
  list(APPEND KIT_LINK_FLAGS -Wl,--strip-debug)
endif()
if(KIT_SANITIZE)
  list(APPEND KIT_LINK_FLAGS -fsanitize=address,undefined)
elseif(KIT_STATIC_RUNTIME AND NOT APPLE)
  list(APPEND KIT_LINK_FLAGS -static-libstdc++ -static-libgcc)
endif()
string(JOIN "\n" KIT_LINK_TEXT ${KIT_LINK_FLAGS})
file(GENERATE OUTPUT "${KIT_LINK_DIR}/link.flags" CONTENT "${KIT_LINK_TEXT}\n")
add_custom_target(kit_link_files
  COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_OBJECTS:kit_startup> "${KIT_LINK_DIR}/kitrt.o"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:kitcore> $<TARGET_FILE:kitnative>
          "${CMAKE_CURRENT_SOURCE_DIR}/src/native/bundled.h" "${KIT_LINK_DIR}"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:asmjit::asmjit> "${KIT_LINK_DIR}/libasmjit.a"
  DEPENDS kit_startup kitcore kitnative asmjit::asmjit
  VERBATIM)
include(cmake/native_toolchain.cmake)
add_dependencies(kitrt kit_link_files)

# Unified self-hosted `kit` executable (kitrt + kit.kimg with bundled Resources + precompiled Code),
# built from bootstrap/kit.kimg via `kitrt --image`.
# The compiler is a kit.toml project (compiler/).
file(GLOB_RECURSE KIT_COMPILER_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/compiler/*.kit")
file(GLOB_RECURSE KIT_TEMPLATE_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/templates/*")
set(KITC_SRCS ${KIT_COMPILER_SOURCES} ${KIT_TEMPLATE_FILES})
list(APPEND KITC_SRCS "${CMAKE_CURRENT_SOURCE_DIR}/compiler/kit.toml")
set(KIT_PREBUILT_KIMG_DIR "" CACHE PATH "Directory containing prebuilt kit.kimg and std.kimg")
set(KIT_BOOT_KIMG ${CMAKE_CURRENT_SOURCE_DIR}/bootstrap/kit.kimg)
set(KIT_IMAGE ${CMAKE_CURRENT_BINARY_DIR}/kit.kimg)
set(STD_IMAGE ${CMAKE_CURRENT_BINARY_DIR}/std.kimg)  # std as a module part, linked into every .kit program
set(KIT_BIN ${CMAKE_CURRENT_BINARY_DIR}/kit)
# kitrt with the Kit JIT: the runtime of kit and of what it builds (cmake/build_kit.cmake). The bare kitrt, which
# compiles with the C++ JIT, only bootstraps them.
set(KIT_JIT_RUNTIME ${CMAKE_CURRENT_BINARY_DIR}/kitrt-jit)
set(KIT_JIT_HOST_IMAGE ${KIT_JIT_RUNTIME}.kimg)
file(GLOB_RECURSE KIT_JIT_KIT_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/jit/*.kit" "${CMAKE_CURRENT_SOURCE_DIR}/jit/*.toml")
add_custom_command(
  OUTPUT ${KIT_IMAGE} ${STD_IMAGE} ${KIT_BIN} ${KIT_JIT_RUNTIME} ${KIT_JIT_HOST_IMAGE}
  COMMAND ${CMAKE_COMMAND}
    -DKITRT=$<TARGET_FILE:kitrt>
    -DSRC_DIR=${CMAKE_CURRENT_SOURCE_DIR}
    -DBOOT_KIMG=${KIT_BOOT_KIMG}
    -DOUT_KIMG=${KIT_IMAGE}
    -DOUT_STD_KIMG=${STD_IMAGE}
    -DOUT_KIT=${KIT_BIN}
    -DOUT_KITRT_JIT=${KIT_JIT_RUNTIME}
    "-DPREBUILT_KIMG_DIR=${KIT_PREBUILT_KIMG_DIR}"
    -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/build_kit.cmake
  DEPENDS kitrt ${KIT_BOOT_KIMG} ${KITC_SRCS} ${KIT_JIT_KIT_SOURCES} ${KIT_STD_FILES} ${KIT_TESTLIB_FILES} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/build_kit.cmake
          ${CMAKE_CURRENT_SOURCE_DIR}/cmake/stdlib.cmake
    ${CMAKE_CURRENT_SOURCE_DIR}/cmake/project_parts.cmake
  COMMENT "Building unified self-hosted kit executable"
)
add_custom_target(kit_exe ALL DEPENDS ${KIT_BIN} ${KIT_IMAGE} ${STD_IMAGE} ${KIT_JIT_RUNTIME})

file(GLOB KIT_FEATURE_TESTS CONFIGURE_DEPENDS tests/compiler/*.cpp tests/jit/*.cpp)
add_executable(kit_tests
  tests/test_main.cpp
  tests/support/compile_helper.cpp
  tests/support/paths.cpp
  tests/ir/model.cpp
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
add_dependencies(kit_tests kit_exe)
target_include_directories(kit_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
target_link_libraries(kit_tests PRIVATE kitcore kit_warnings)
if(KIT_FAST_BUILD)
  target_precompile_headers(kit_tests REUSE_FROM kitcore)
endif()
# GCC rejects the shared header if a macro it was built with is missing, and
# tests including platform-guarded headers need the target defines either way.
target_compile_definitions(kit_tests PRIVATE ${KIT_JIT_COMPILE_DEFS}
  KIT_JIT_RUNTIME_FILE="${KIT_JIT_RUNTIME}")  # tests/test_main.cpp: kit_tests carries no Kit JIT of its own
# Only for this file: in every compile command, the paths would keep worktrees from sharing ccache results.
set_source_files_properties(tests/support/paths.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON COMPILE_DEFINITIONS
  "PATHS_SOURCE_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}\";PATHS_BINARY_DIR=\"${CMAKE_CURRENT_BINARY_DIR}\"")

enable_testing()

# The unit suite runs as parallel ctest tests (plain, and with a collection at every allocation);
# `kit_tests [FILTER]` still runs everything in one process. The image tests, which compile the whole
# compiler and take most of the time, have their own shards.
set(KIT_TEST_SHARDS 6)
set(KIT_IMAGE_TEST_SHARDS 6)
function(kit_unit_shards name count)
  math(EXPR last "${count} - 1")
  foreach(shard RANGE ${last})
    add_test(NAME ${name}_shard${shard} COMMAND kit_tests --shard ${shard}/${count} ${ARGN})
    string(REPLACE kit_tests kit_tests_gc_stress stress_name ${name})
    add_test(NAME ${stress_name}_shard${shard} COMMAND kit_tests --shard ${shard}/${count} ${ARGN})
    set_tests_properties(${stress_name}_shard${shard} PROPERTIES ENVIRONMENT "KIT_GC_STRESS=1")
  endforeach()
endfunction()
kit_unit_shards(kit_tests ${KIT_TEST_SHARDS} --skip-file tests/compiler/image_)
kit_unit_shards(kit_tests_image ${KIT_IMAGE_TEST_SHARDS} --file tests/compiler/image_)
file(GLOB KIT_K_EXAMPLES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/examples/*.kit)
list(SORT KIT_K_EXAMPLES)
add_test(NAME example_check COMMAND ${KIT_BIN} check ${KIT_K_EXAMPLES})

# Heap examples: stdout must match tests/expected/<expected>.out, both
# normally and with --gc-stress.
function(kit_k_test_expected name expected)
  add_test(NAME ${name}
    COMMAND ${CMAKE_COMMAND} -DKIT=${KIT_BIN} "-DARGS=${ARGN}"
      -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/tests/expected/${expected}.out
      -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_example.cmake)
endfunction()
kit_k_test_expected(example_arrays arrays ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/programs/arrays.kit)
kit_k_test_expected(example_arrays_gc_stress arrays --gc-stress ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/programs/arrays.kit)
kit_k_test_expected(example_strings strings ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/programs/strings.kit)
kit_k_test_expected(example_strings_gc_stress strings --gc-stress ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/programs/strings.kit)
# Larger runs, normal mode only (stress mode is quadratic).
kit_k_test_expected(example_binary_trees_10 binary_trees_10 ${CMAKE_CURRENT_SOURCE_DIR}/examples/binary_trees.kit 10)
add_test(NAME example_linked_list_100000 COMMAND ${KIT_BIN} run --max-heap 67108864 ${CMAKE_CURRENT_SOURCE_DIR}/examples/linked_list.kit 100000)
set_tests_properties(example_linked_list_100000 PROPERTIES PASS_REGULAR_EXPRESSION "\n4999950000\n4999950000\n$")
add_test(NAME example_linked_list_oom COMMAND ${KIT_BIN} run --max-heap 1048576 ${CMAKE_CURRENT_SOURCE_DIR}/examples/linked_list.kit 100000)
set_tests_properties(example_linked_list_oom PROPERTIES PASS_REGULAR_EXPRESSION "runtime error: out of memory.*\n  at .*build")

# IR verifier rejection tests (tests/verify/): Kit programs run against the compiler's
# own sources; their output, every case with its errors, must match the snapshot.
file(GLOB_RECURSE KIT_VERIFY_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/compiler/*.kit)
list(FILTER KIT_VERIFY_SOURCES EXCLUDE REGEX
  "/compiler/(entry|cli|daemon|tooling/(lsp|project))/|/tooling/(Resources|analysis/WorkspaceEffects)\\.kit$")
list(SORT KIT_VERIFY_SOURCES)
file(GLOB KIT_VERIFY_TESTS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tests/verify/*.kit)
list(SORT KIT_VERIFY_TESTS)
kit_k_test_expected(verifier verify ${KIT_VERIFY_SOURCES} ${KIT_VERIFY_TESTS})

# Effect inference tests (tests/effects/): same compiler sources, with the verifier tests' Suite harness.
file(GLOB KIT_EFFECT_TESTS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tests/effects/*.kit)
list(SORT KIT_EFFECT_TESTS)
kit_k_test_expected(effects effects ${KIT_VERIFY_SOURCES} ${CMAKE_CURRENT_SOURCE_DIR}/tests/verify/Harness.kit ${KIT_EFFECT_TESTS})

# Smoke test: the pinned asmjit builds, links statically and can JIT code.
add_executable(asmjit_smoke tests/asmjit_smoke.cpp)
target_link_libraries(asmjit_smoke PRIVATE asmjit::asmjit kit_warnings)
add_test(NAME asmjit_smoke COMMAND asmjit_smoke)
set_tests_properties(asmjit_smoke PROPERTIES PASS_REGULAR_EXPRESSION "^42\n$")

# `kit <args>` on .kit sources; passes if stdout matches `regex`.
function(kit_k_test name regex)
  add_test(NAME ${name} COMMAND ${KIT_BIN} ${ARGN})
  set_tests_properties(${name} PROPERTIES PASS_REGULAR_EXPRESSION "${regex}")
endfunction()

# `kit run <args>`; stdout must match tests/expected/<expected>.out exactly.
# (Defined above for examples; kept here only for any extra targets below.)

# .kit examples: compiled from source; checks the value main returns.
function(kit_k_example name expected)
  kit_k_test(example_k_${name} "^${expected}\n$" run ${CMAKE_CURRENT_SOURCE_DIR}/examples/${name}.kit ${ARGN})
endfunction()
kit_k_example(fib 6765 20)
kit_k_example(primes 1229 10000)
kit_k_example(collatz 6171 10000)
kit_k_test(example_split_bill "^Ada: 3[.]34\nBen: 3[.]33\nCy: 3[.]33\n$"
  run ${CMAKE_CURRENT_SOURCE_DIR}/examples/split_bill.kit 1000 Ada Ben Cy)
kit_k_test(example_split_pennies "^Ada: 0[.]01\nBen: 0[.]00\n$"
  run ${CMAKE_CURRENT_SOURCE_DIR}/examples/split_bill.kit 1 Ada Ben)
add_test(NAME example_split_invalid COMMAND ${KIT_BIN} run ${CMAKE_CURRENT_SOURCE_DIR}/examples/split_bill.kit invalid Ada)
set_tests_properties(example_split_invalid PROPERTIES WILL_FAIL TRUE)
kit_k_test(example_wc "^1 3 12 sample.txt\n1 3 12 sample.txt\n2 6 24 total\n$"
  run ${CMAKE_CURRENT_SOURCE_DIR}/examples/wc.kit -- sample.txt sample.txt)
set_tests_properties(example_wc PROPERTIES WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/programs)
function(kit_fixture name expected)
  kit_k_test(fixture_${name} "^${expected}\n$" run ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/programs/${name}.kit ${ARGN})
endfunction()
kit_fixture(gcd 6)
kit_fixture(sqrt "1\\.41421356237309[0-9]*")
kit_fixture(fizzbuzz 2705 100)
kit_fixture(hello "Hello, kit!")
kit_k_test(example_k_sort_50 "true\n-3224970318600070888\n-3224970318600070888\n$"
  run --gc-stress ${CMAKE_CURRENT_SOURCE_DIR}/examples/sort.kit 50)
kit_k_test_expected(example_k_linked_list_300 linked_list_300 ${CMAKE_CURRENT_SOURCE_DIR}/examples/linked_list.kit 300)
kit_k_test_expected(example_k_linked_list_300_gc_stress linked_list_300
  --gc-stress ${CMAKE_CURRENT_SOURCE_DIR}/examples/linked_list.kit 300)
kit_k_test_expected(example_k_binary_trees_6 binary_trees_6 ${CMAKE_CURRENT_SOURCE_DIR}/examples/binary_trees.kit 6)
kit_k_test_expected(example_k_binary_trees_6_gc_stress binary_trees_6
  --gc-stress ${CMAKE_CURRENT_SOURCE_DIR}/examples/binary_trees.kit 6)
kit_k_test(example_k_fib_long "^2880067194370816120\n$"
  run ${CMAKE_CURRENT_SOURCE_DIR}/examples/fib.kit --entry fibLong 90)
kit_k_test(example_k_ir "fun gcd\\(%a: i32, %b: i32\\): i32" compile --emit-kir ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/programs/gcd.kit)
kit_k_test(example_k_type_error "type_error\\.kit:3:14: error: operator '\\+' cannot be applied to Int and Long"
  check ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/type_error.kit)
kit_k_test(example_k_argv "^2\nalpha\nbeta\n$"
  run --gc-stress ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/argv.kit alpha beta)
kit_k_test(example_k_multi_file "^multi:\ninput\\.kit\n16\n$"
  run --gc-stress ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/multi_a.kit ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/multi_b.kit -- input.kit)

# kit.toml projects (docs/design/modules.md): path dependencies, packages shared
# across modules, internal visibility, module tests, and manifest errors.
set(KIT_PROJECTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/projects)
kit_k_test(project_run "^# hits 2\n# misses 1\n0\n$" run ${KIT_PROJECTS}/app)
kit_k_test(project_run_toml "^# hits 2\n# misses 1\n0\n$" run ${KIT_PROJECTS}/app/kit.toml)
kit_k_test(project_module_tests "^2\n$" run --with-tests ${KIT_PROJECTS}/metrics-core --entry metrics.registryTest)
# `kit test`: loose files and a project; passing, failing and filtered runs.
set(KIT_TESTRUNNER ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/testrunner)
kit_k_test(test_runner_pass "^PASS typedAssertions\nPASS valueAssertions\nPASS globalsStartFresh\nPASS globalsStartFreshAgain\nPASS lazyStateStartsFresh\nPASS lazyStateStartsFreshAgain\n6 passed, 0 failed\n$"
  test ${KIT_TESTRUNNER}/Passing.kit)
kit_k_test(test_runner_fail "FAIL wrongInt\n[^\n]*expected 3 but was 2.*FAIL wrongString\n[^\n]*expected \"b\" but was \"a\".*FAIL wrongValue\n[^\n]*expected equal values.*FAIL exits\n     called exitProcess\\(0\\)\nPASS stillRuns\n1 passed, 4 failed\n$"
  test ${KIT_TESTRUNNER}/Failing.kit)
kit_k_test(test_runner_filter "^PASS stillRuns\n1 passed, 0 failed\n$" test ${KIT_TESTRUNNER}/Failing.kit --filter still)
kit_k_test(test_runner_project "^PASS metrics\\.countsIncrements\n1 passed, 0 failed\n$" test ${KIT_PROJECTS}/metrics-core)
kit_k_test(test_runner_bad_signature "a '@Test' function takes no parameters" test ${KIT_TESTRUNNER}/BadSignature.kit)
# `compile --project` without `--std` uses the bundled one.
file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/compile-project)
kit_k_test(compile_project_bundled_std "^$" compile --project ${KIT_PROJECTS}/metrics-core --out-dir ${CMAKE_CURRENT_BINARY_DIR}/compile-project)
kit_k_test(compile_project_needs_out_dir "'--project' requires '--out-dir DIR'" compile --project ${KIT_PROJECTS}/metrics-core)
kit_k_test(compile_without_arena "needs an arena, but the program has no 'kit.memory.Arena'"
  compile --std ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/noarena/EmptyStd.kit ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/noarena/NoArena.kit)
kit_k_test(overloading "genericClass\n6 passed, 0 failed\n$" test ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/overloading/Overloads.kit)
kit_k_test(kit_std_test "5 passed, 0 failed\n$" test ${CMAKE_CURRENT_SOURCE_DIR}/tests/kit/StdTestAssertTest.kit)
kit_k_test(kit_std_test_gc_stress "5 passed, 0 failed\n$" test --gc-stress ${CMAKE_CURRENT_SOURCE_DIR}/tests/kit/StdTestAssertTest.kit)
kit_k_test(native_buffer "3 passed, 0 failed\n$" test ${CMAKE_CURRENT_SOURCE_DIR}/tests/kit/NativeBufferTest.kit)
kit_k_test(native_buffer_gc_stress "3 passed, 0 failed\n$" test --gc-stress ${CMAKE_CURRENT_SOURCE_DIR}/tests/kit/NativeBufferTest.kit)
kit_k_test(kit_std_console_style "10 passed, 0 failed\n$" test ${CMAKE_CURRENT_SOURCE_DIR}/tests/kit/StdConsoleStyleTest.kit)
kit_k_test(kit_std_console_stream "6 passed, 0 failed\n$" test ${CMAKE_CURRENT_SOURCE_DIR}/tests/kit/StdConsoleStreamTest.kit)
kit_k_test(kit_std_console_stream_gc_stress "6 passed, 0 failed\n$" test --gc-stress ${CMAKE_CURRENT_SOURCE_DIR}/tests/kit/StdConsoleStreamTest.kit)
kit_k_test(kit_std_console_model "19 passed, 0 failed\n$" test ${CMAKE_CURRENT_SOURCE_DIR}/tests/kit/StdConsoleModelTest.kit)
kit_k_test(kit_std_console_values "15 passed, 0 failed\n$" test ${CMAKE_CURRENT_SOURCE_DIR}/tests/kit/StdConsoleValuesTest.kit)
kit_k_test(kit_std_console_suggest "13 passed, 0 failed\n$" test ${CMAKE_CURRENT_SOURCE_DIR}/tests/kit/StdConsoleSuggestTest.kit)
kit_k_test(kit_std_console_parse "49 passed, 0 failed\n$" test ${CMAKE_CURRENT_SOURCE_DIR}/tests/kit/StdConsoleParseTest.kit)
kit_k_test(kit_std_console_parse_gc_stress "49 passed, 0 failed\n$" test --gc-stress ${CMAKE_CURRENT_SOURCE_DIR}/tests/kit/StdConsoleParseTest.kit)
kit_k_test(kit_std_console_help "12 passed, 0 failed\n$" test ${CMAKE_CURRENT_SOURCE_DIR}/tests/kit/StdConsoleHelpTest.kit)
kit_k_test(kit_std_console_run "6 passed, 0 failed\n$" test ${CMAKE_CURRENT_SOURCE_DIR}/tests/kit/StdConsoleRunTest.kit)
kit_k_test(kit_std_console_completion "15 passed, 0 failed\n$" test ${CMAKE_CURRENT_SOURCE_DIR}/tests/kit/StdConsoleCompletionTest.kit)
kit_k_test(kit_std_console_completion_gc_stress "15 passed, 0 failed\n$" test --gc-stress ${CMAKE_CURRENT_SOURCE_DIR}/tests/kit/StdConsoleCompletionTest.kit)
kit_k_test(kit_std_preconditions "5 passed, 0 failed\n$" test ${CMAKE_CURRENT_SOURCE_DIR}/tests/kit/StdPreconditionTest.kit)
kit_k_test(kit_std_api "14 passed, 0 failed\n$" test ${CMAKE_CURRENT_SOURCE_DIR}/tests/kit/StdApiTest.kit)
kit_k_test(kit_std_json "30 passed, 0 failed\n$" test ${CMAKE_CURRENT_SOURCE_DIR}/tests/kit/StdJsonTest.kit)
kit_k_test(kit_std_toml "2 passed, 0 failed\n$" test ${CMAKE_CURRENT_SOURCE_DIR}/tests/kit/StdTomlTest.kit)
kit_k_test(kit_std_zip "4 passed, 0 failed\n$" test ${CMAKE_CURRENT_SOURCE_DIR}/tests/kit/StdZipTest.kit)
kit_k_test(kit_std_path "1 passed, 0 failed\n$" test ${CMAKE_CURRENT_SOURCE_DIR}/tests/kit/StdPathTest.kit)

# Compile the tooling tests with the compiler once. The doc and
# formatter cases read std sources and corpus files relative to the repo root.
file(GLOB KIT_TOOLING_TESTS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/tooling/*.kit")
kit_k_test(tooling "22 passed, 0 failed\n$" test ${KIT_COMPILER_SOURCES}
  "${CMAKE_CURRENT_SOURCE_DIR}/tests/compiler/fixtures/StdPaths.kit" ${KIT_TOOLING_TESTS})
set_tests_properties(tooling PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

# Compile-diagnostic tests (ported from tests/compiler/*.cpp): each case compiles a snippet
# against std read from disk and checks the compiler's diagnostics.
file(GLOB KIT_DIAGNOSTIC_TESTS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/diagnostics/*.kit")
list(SORT KIT_DIAGNOSTIC_TESTS)
set(KIT_DIAGNOSTIC_HARNESS "${CMAKE_CURRENT_SOURCE_DIR}/tests/diagnostics/DiagHarness.kit")
list(REMOVE_ITEM KIT_DIAGNOSTIC_TESTS ${KIT_DIAGNOSTIC_HARNESS})
# Split by file into tests that run in parallel.
set(KIT_DIAGNOSTIC_SHARDS 6)
set(index 0)
foreach(file IN LISTS KIT_DIAGNOSTIC_TESTS)
  math(EXPR shard "${index} % ${KIT_DIAGNOSTIC_SHARDS}")
  list(APPEND KIT_DIAGNOSTIC_SHARD${shard} ${file})
  math(EXPR index "${index} + 1")
endforeach()
math(EXPR last_shard "${KIT_DIAGNOSTIC_SHARDS} - 1")
foreach(shard RANGE ${last_shard})
  kit_k_test(diagnostics_shard${shard} "passed, 0 failed\n$" test ${KIT_COMPILER_SOURCES}
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/compiler/fixtures/StdPaths.kit" ${KIT_DIAGNOSTIC_HARNESS}
    ${KIT_DIAGNOSTIC_SHARD${shard}})
  set_tests_properties(diagnostics_shard${shard} PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endforeach()

# Pure region-model tests (compiler/image/regions/): canonical records and transfers only;
# no image codec or verifier pass yet.
file(GLOB KIT_REGION_TESTS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/regions/*.kit")
list(SORT KIT_REGION_TESTS)
kit_k_test(regions "[0-9]+ passed, 0 failed\n$" test ${KIT_VERIFY_SOURCES} ${KIT_REGION_TESTS})

# The JIT written in Kit (jit/), each module tested as its own project.
kit_k_test(asm_x64_tests "[0-9]+ passed, 0 failed" test ${CMAKE_CURRENT_SOURCE_DIR}/jit/asm-x64)
kit_k_test(jit_core_tests "[0-9]+ passed, 0 failed" test ${CMAKE_CURRENT_SOURCE_DIR}/jit/core)
# In parts that run at the same time: each compares some programs, the last compiles whole images.
function(jit_kit_test part names images)
  add_test(NAME jit_kit_${part}
    COMMAND ${CMAKE_COMMAND} -DKIT=${KIT_BIN} -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR} "-DNAMES=${names}"
            "-DIMAGES=${images}" -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/jit_kit/${part}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/jit_kit.cmake)
endfunction()
jit_kit_test(calls "leaves;calls;loops;virtual;exact;pins;ssa;ssalength;inline;inlinebounds;dead;bits;pressure;frameless;inlinestruct" "")
jit_kit_test(values "faults;generics;alloc;stale;registers" "")
jit_kit_test(errors "helpers;errors;throws;wide" "")
jit_kit_test(images "" "jit/host;compiler")
add_test(NAME jit_kit_generations
  COMMAND ${CMAKE_COMMAND} -DKITRT=$<TARGET_FILE:kitrt> -DKITRT_JIT=${KIT_JIT_RUNTIME} -DKIT_IMAGE=${KIT_IMAGE}
    -DJIT_IMAGE=${KIT_JIT_HOST_IMAGE} -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/jit_kit/generations
    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/jit_generations.cmake)

# Kit-language behavioural tests: one `kit test` invocation compiles every file
# once and runs each `@Test` with fresh globals; GC stress is the same suite.
file(GLOB KIT_LANGUAGE_TESTS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/language/*.kit")
list(SORT KIT_LANGUAGE_TESTS)
kit_k_test(language "0 failed" test ${KIT_LANGUAGE_TESTS})
kit_k_test(language_gc_stress "0 failed" test --gc-stress ${KIT_LANGUAGE_TESTS})
kit_k_test(test_runner_fail_throws "FAIL nothingThrown\n[^\n]*expected an exception, but none was thrown.*FAIL okExpected\n[^\n]*expected a successful result.*FAIL errorExpected\n[^\n]*expected a failed result.*FAIL valueDiffers\n[^\n]*different value.*PASS throwsPasses\n1 passed, 4 failed\n$"
  test ${KIT_TESTRUNNER}/FailingThrows.kit)
kit_k_test(project_check_library "metrics-core: ok" check ${KIT_PROJECTS}/metrics-core)
# `run`, `build` and `check` without inputs use the project in the current directory.
kit_k_test(project_run_cwd "^# hits 2\n# misses 1\n0\n$" run)
kit_k_test(project_check_cwd "^\\.: ok\n$" check)
set_tests_properties(project_run_cwd project_check_cwd PROPERTIES WORKING_DIRECTORY ${KIT_PROJECTS}/app)
add_test(NAME project_build_cwd COMMAND sh -c
  "${KIT_BIN} build -o ${CMAKE_CURRENT_BINARY_DIR}/demo-app-cwd && ${CMAKE_CURRENT_BINARY_DIR}/demo-app-cwd")
set_tests_properties(project_build_cwd PROPERTIES PASS_REGULAR_EXPRESSION "^# hits 2\n# misses 1\n0\n$"
  WORKING_DIRECTORY ${KIT_PROJECTS}/app)
# Without -o a project's output is named after its module, in the current directory.
add_test(NAME project_build_default_name COMMAND sh -c
  "set -e; rm -rf default-name; mkdir default-name; cd default-name
   ${KIT_BIN} build ${KIT_PROJECTS}/app
   ./demo-app
   ${KIT_BIN} build --image-only ${KIT_PROJECTS}/app
   ${KIT_BIN} build ${KIT_PROJECTS}/metrics-core
   ls")
set_tests_properties(project_build_default_name PROPERTIES PASS_REGULAR_EXPRESSION
  "^# hits 2\n# misses 1\n0\ndemo-app\ndemo-app\\.kimg\nmetrics-core\\.klib\n$")
# Each `kit new` template yields a project whose tests pass and that builds.
add_test(NAME project_new COMMAND sh -c
  "set -e; rm -rf new-projects; mkdir new-projects; cd new-projects
   ${KIT_BIN} new app hello-app
   ${KIT_BIN} new lib hello-lib
   ${KIT_BIN} test hello-app
   ${KIT_BIN} test hello-lib
   ${KIT_BIN} run hello-app
   ${KIT_BIN} build hello-lib
   ! ${KIT_BIN} new app hello-app
   ! ${KIT_BIN} new app ../nope")
set_tests_properties(project_new PROPERTIES PASS_REGULAR_EXPRESSION
  "1 passed, 0 failed\n.*1 passed, 0 failed\nHello, hello-app!\n.*already exists.*invalid module name")
# The compiler's own manifest, checked by the `kit` it produced.
kit_k_test(project_check_compiler "compiler: ok" check ${CMAKE_CURRENT_SOURCE_DIR}/compiler)
# Project-loading tests compiled with the compiler's project package.
file(GLOB KIT_PROJECT_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/compiler/tooling/project/*.kit")
file(GLOB KIT_PROJECT_TESTS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/project/*.kit")
kit_k_test(project_tests "[0-9]+ passed, 0 failed\n$" test ${KIT_PROJECT_SOURCES} ${KIT_PROJECT_TESTS})
# Its project tests read tests/data/projects by relative path.
set_tests_properties(project_tests PROPERTIES WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
# An executable built from a project starts at its module-qualified entry ([demo-app]main).
add_test(NAME project_build_exe COMMAND sh -c
  "${KIT_BIN} build ${KIT_PROJECTS}/app -o ${CMAKE_CURRENT_BINARY_DIR}/demo-app && ${CMAKE_CURRENT_BINARY_DIR}/demo-app")
set_tests_properties(project_build_exe PROPERTIES PASS_REGULAR_EXPRESSION "^# hits 2\n# misses 1\n0\n$")
# Libraries built as .klib bundles; the app links their precompiled IR and
# type-checks against the sources inside them.
add_test(NAME project_bundles COMMAND ${CMAKE_COMMAND} -DKIT=${KIT_BIN} -DPROJECTS=${KIT_PROJECTS}
  -DWORK=${CMAKE_CURRENT_BINARY_DIR}/bundles -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/bundle_project.cmake)
set_tests_properties(project_bundles PROPERTIES PASS_REGULAR_EXPRESSION "^# hits 2\n# misses 1\n0\nexit 0\n$")
add_test(NAME project_bundle_missing_dep COMMAND ${CMAKE_COMMAND} -DKIT=${KIT_BIN} -DPROJECTS=${KIT_PROJECTS}
  -DWORK=${CMAKE_CURRENT_BINARY_DIR}/bundles-missing -DMODE=missing -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/bundle_project.cmake)
set_tests_properties(project_bundle_missing_dep PROPERTIES PASS_REGULAR_EXPRESSION
  "needs module 'metrics-core' \\(version 0.1.0\\), which is not part of this project.*exit 1")
# Two modules using one tuple shape, from sources and from a .klib bundle.
kit_k_test(project_tuples "^11 22\ntrue\ntrue\n$" run ${KIT_PROJECTS}/tuples-app)
add_test(NAME project_tuples_bundle COMMAND ${CMAKE_COMMAND} -DKIT=${KIT_BIN} -DPROJECTS=${KIT_PROJECTS}
  -DWORK=${CMAKE_CURRENT_BINARY_DIR}/bundles-tuples -DMODE=tuples -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/bundle_project.cmake)
set_tests_properties(project_tuples_bundle PROPERTIES PASS_REGULAR_EXPRESSION "^11 22\ntrue\ntrue\nexit 0\n$")
# Constrained integer widths across a module boundary, from sources and from a .klib bundle.
set(KIT_WIDTHS_OUTPUT "7\n-16\n-4096\ntrue\n2\n1\n255\nu3\nu4\nu8\n2\n32\n-4294967296\n51\n-27\n")
kit_k_test(project_widths "^${KIT_WIDTHS_OUTPUT}$" run ${KIT_PROJECTS}/widths-app)
add_test(NAME project_widths_bundle COMMAND ${CMAKE_COMMAND} -DKIT=${KIT_BIN} -DPROJECTS=${KIT_PROJECTS}
  -DWORK=${CMAKE_CURRENT_BINARY_DIR}/bundles-widths -DMODE=widths -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/bundle_project.cmake)
set_tests_properties(project_widths_bundle PROPERTIES PASS_REGULAR_EXPRESSION "^${KIT_WIDTHS_OUTPUT}exit 0\n$")
add_test(NAME project_numeric_enums COMMAND ${CMAKE_COMMAND} -DKIT=${KIT_BIN} -DPROJECTS=${KIT_PROJECTS}
  -DWORK=${CMAKE_CURRENT_BINARY_DIR}/numeric-enum-project -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/numeric_enum_project.cmake)
foreach(bad cycle rename internal)
  set(dir ${KIT_PROJECTS}/bad-${bad})
  if(bad STREQUAL "cycle")
    set(dir ${KIT_PROJECTS}/bad-cycle-a)
  endif()
  add_test(NAME project_bad_${bad} COMMAND sh -c "${KIT_BIN} run ${dir} 2>&1; test $? -eq 1")
endforeach()
set_tests_properties(project_bad_cycle PROPERTIES PASS_REGULAR_EXPRESSION "module dependency cycle: cycle-a -> cycle-b -> cycle-a")
set_tests_properties(project_bad_rename PROPERTIES PASS_REGULAR_EXPRESSION "dependencies cannot be renamed")
set_tests_properties(project_bad_internal PROPERTIES PASS_REGULAR_EXPRESSION "cannot access 'value': it is internal in module 'metrics-core'")

# KIT_JIT_DUMP prints compiled code.
add_test(NAME cli_jit_dump
  COMMAND ${CMAKE_COMMAND} -E env KIT_JIT_DUMP=fib
    sh -c "${KIT_BIN} run ${CMAKE_CURRENT_SOURCE_DIR}/examples/fib.kit 10 2>&1")
set_tests_properties(cli_jit_dump PROPERTIES PASS_REGULAR_EXPRESSION "^jit: fib(\\[[^]]*\\])? \\([0-9]+ bytes\\)\npush r15\n.*\n55\n$")

# The generated opcode table (compiler/common/OpTable.kit) must match src/ir/ops.def; the
# unit test image_optable also compares every row with the C++ tables, so this only
# needs a Python interpreter, not a hard build dependency.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
  add_test(NAME op_table_generated
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_op_table.py --check)
  add_test(NAME docs_and_manifest
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_docs.py)
  add_test(NAME check_docs_files
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/tooling/check_docs_test.py)
  add_test(NAME land_command
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/tooling/land_test.py ${CMAKE_CURRENT_BINARY_DIR})
  add_test(NAME bench_command
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/tooling/bench_test.py)
  add_test(NAME perf_map
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/tooling/perf_map_test.py $<TARGET_FILE_DIR:kitrt>/kit)
  add_test(NAME jit_portable_boundary
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_jit_boundary.py)
endif()

# Self-contained executables (`kit build`): build, run, move elsewhere, rerun.
function(kit_build_example name src expected)
  add_test(NAME build_exe_${name}
    COMMAND ${CMAKE_COMMAND} -DKIT=${KIT_BIN} -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/examples/${src}
      -DWORK=${CMAKE_CURRENT_BINARY_DIR}/build_exe/${name} -DNAME=${name} "-DARGS=${ARGN}"
      -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/tests/expected/${expected}.out -DSTRESS=1 -DARG_ERROR=1
      -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/build_exe.cmake)
endfunction()
kit_build_example(fib fib.kit fib_20 20)
kit_build_example(binary_trees binary_trees.kit binary_trees_6 6)
add_test(NAME c_interop_project
  COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/native_project.sh ${KIT_BIN}
    ${CMAKE_C_COMPILER} ${CMAKE_AR} ${CMAKE_CURRENT_BINARY_DIR}/native_project)
add_test(NAME c_interop_run COMMAND ${KIT_BIN} run ${CMAKE_CURRENT_SOURCE_DIR}/tests/jit/c_interop.kit)
set_tests_properties(c_interop_run PROPERTIES PASS_REGULAR_EXPRESSION "^passed\n$"
  ENVIRONMENT "KIT_T1_CALLS=2;KIT_TIER_CALLS=10")
add_test(NAME c_interop_build
  COMMAND ${CMAKE_COMMAND} -DKIT=${KIT_BIN} -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/tests/jit/c_interop.kit
    -DWORK=${CMAKE_CURRENT_BINARY_DIR}/build_exe/c_interop -DNAME=c_interop
    -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/tests/expected/c_interop.out
    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/build_exe.cmake)
# The image path on its own: build a .kimg and run it with `kit run`.
add_test(NAME build_image_only
  COMMAND ${CMAKE_COMMAND} -E chdir ${CMAKE_CURRENT_BINARY_DIR}
    sh -c "${KIT_BIN} build --image-only ${CMAKE_CURRENT_SOURCE_DIR}/examples/primes.kit -o primes.kimg && ${KIT_BIN} run primes.kimg 10000")
set_tests_properties(build_image_only PROPERTIES PASS_REGULAR_EXPRESSION "^1229\n$")
add_test(NAME cli_ir_inspect
  COMMAND ${CMAKE_COMMAND} -E chdir ${CMAKE_CURRENT_BINARY_DIR}
    sh -c "${KIT_BIN} build --image-only ${CMAKE_CURRENT_SOURCE_DIR}/examples/fib.kit -o fib_inspect.kimg && ${KIT_BIN} ir inspect -c fib_inspect.kimg main && ${KIT_BIN} ir inspect -s fib_inspect.kimg")
set_tests_properties(cli_ir_inspect PROPERTIES PASS_REGULAR_EXPRESSION "fun main\\(%n: i32\\): i32.*0: %t\\.1 = call fibLong\\[i32\\]\\(%n\\).*header: version 37.*sections \\(10\\):.*Effects +offset")
# KIT_JIT_DUMP makes an executable compile afresh instead of loading its code.
add_test(NAME build_exe_jit_dump
  COMMAND ${CMAKE_COMMAND} -E chdir ${CMAKE_CURRENT_BINARY_DIR}
    sh -c "${KIT_BIN} build ${CMAKE_CURRENT_SOURCE_DIR}/examples/fib.kit -o fib_compiled && KIT_JIT_DUMP=fib ./fib_compiled 10 2>&1")
set_tests_properties(build_exe_jit_dump PROPERTIES PASS_REGULAR_EXPRESSION "^jit: fib(\\[[^]]*\\])? \\([0-9]+ bytes\\)\n.*\n55\n$")
# GC options of a built executable come from the environment; runtime errors
# go to stderr with a non-zero exit code.
add_test(NAME build_exe_oom
  COMMAND ${CMAKE_COMMAND} -E chdir ${CMAKE_CURRENT_BINARY_DIR}
    sh -c "${KIT_BIN} build ${CMAKE_CURRENT_SOURCE_DIR}/examples/linked_list.kit -o linked_list_oom && KIT_MAX_HEAP=1048576 ./linked_list_oom 100000; echo exit=$?")
set_tests_properties(build_exe_oom PROPERTIES PASS_REGULAR_EXPRESSION "linked_list_oom: runtime error: out of memory.*exit=1")
add_test(NAME kitrt_image_mode
  COMMAND ${CMAKE_COMMAND} -E chdir ${CMAKE_CURRENT_BINARY_DIR}
    sh -c "$<TARGET_FILE:kitrt> --image ${KIT_IMAGE} -- --help && KIT_IMAGE=${KIT_IMAGE} $<TARGET_FILE:kitrt> --help")
set_tests_properties(kitrt_image_mode PROPERTIES PASS_REGULAR_EXPRESSION "Usage: kit .*run.*Usage: kit .*run")

# 2-stage self-hosted compiler bootstrap fixed-point test (kit -> kit1 -> kit2).
add_test(NAME self_host_bootstrap
  COMMAND ${CMAKE_COMMAND} -DKIT=${KIT_BIN} -DKITRT=${KIT_JIT_RUNTIME}
    -DSRC_DIR=${CMAKE_CURRENT_SOURCE_DIR} -DWORK=${CMAKE_CURRENT_BINARY_DIR}/bootstrap
    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/bootstrap.cmake)
# Slow, and the sanitizer tree skips it (tools/check.sh); the Debug tree covers it.
set_tests_properties(self_host_bootstrap PROPERTIES LABELS bootstrap)

foreach(part answers projects changes failures)
  add_test(NAME compiler_daemon_${part}
    COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/tooling/daemon.sh ${KIT_BIN} ${CMAKE_CURRENT_SOURCE_DIR} ${part})
endforeach()
foreach(part package run fmt lsp query effects types refactor build)
  add_test(NAME unified_cli_${part}
    COMMAND ${CMAKE_COMMAND} -DKITRT=${KIT_JIT_RUNTIME} -DKITC_IMAGE=${KIT_IMAGE}
      -DSTD_KIMG=${STD_IMAGE} -DSRC_DIR=${CMAKE_CURRENT_SOURCE_DIR}
      -DKIT_SELF=${CMAKE_CURRENT_BINARY_DIR}/unified_cli_work/package/kit-self
      -DWORK=${CMAKE_CURRENT_BINARY_DIR}/unified_cli_work/${part} -DPART=${part}
      -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/unified_cli.cmake)
  set_tests_properties(unified_cli_${part} PROPERTIES FIXTURES_REQUIRED unified_cli_exe)
endforeach()
set_tests_properties(unified_cli_package PROPERTIES FIXTURES_REQUIRED "" FIXTURES_SETUP unified_cli_exe)
