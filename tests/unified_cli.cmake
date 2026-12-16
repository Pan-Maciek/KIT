# End-to-end integration test for the unified self-hosted `kit` CLI.
#
#   cmake -DKITRT=<kitrt> -DKITC_IMAGE=<kitc.kimg> -DSTD_KIMG=<std.kimg>
#         -DSRC_DIR=<repo> -DWORK=<dir> -P unified_cli.cmake

file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK})

file(GLOB STD_FILES ${SRC_DIR}/std/*.k)
list(SORT STD_FILES)
file(GLOB STD_TEST_FILES ${SRC_DIR}/std-test/*.k)
list(SORT STD_TEST_FILES)

set(RES_ARGS)
set(STD_ARGS)
foreach(f ${STD_FILES})
  get_filename_component(name ${f} NAME)
  list(APPEND RES_ARGS --resource "std/${name}=${f}")
  list(APPEND STD_ARGS --std ${f})
endforeach()
foreach(f ${STD_TEST_FILES})
  get_filename_component(name ${f} NAME)
  list(APPEND RES_ARGS --resource "std-test/${name}=${f}")
endforeach()
list(APPEND RES_ARGS --resource "std.kimg=${STD_KIMG}")

function(run_expect label expected_rc expected_out)
  execute_process(COMMAND ${ARGN}
                  OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE rc)
  if(NOT rc EQUAL ${expected_rc})
    message(FATAL_ERROR "${label}: expected exit ${expected_rc}, got ${rc}\nstderr:\n${err}\nstdout:\n${out}")
  endif()
  if(NOT "${expected_out}" STREQUAL "" AND NOT out STREQUAL "${expected_out}")
    message(FATAL_ERROR "${label}: stdout mismatch\n--- expected ---\n${expected_out}\n--- got ---\n${out}\n--- stderr ---\n${err}")
  endif()
endfunction()

function(run_match label expected_rc regex)
  execute_process(COMMAND ${ARGN}
                  OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE rc)
  if(NOT rc EQUAL ${expected_rc})
    message(FATAL_ERROR "${label}: expected exit ${expected_rc}, got ${rc}\nstderr:\n${err}\nstdout:\n${out}")
  endif()
  if(NOT out MATCHES "${regex}")
    message(FATAL_ERROR "${label}: stdout did not match '${regex}'\n--- got ---\n${out}\n--- stderr ---\n${err}")
  endif()
endfunction()

set(KIT_SELF ${WORK}/kit-self)
run_expect("package kit-self" 0 ""
  ${KITRT} --image ${KITC_IMAGE} --
  --package --runtime ${KITRT} --kimg ${KITC_IMAGE} ${RES_ARGS} --precompile -o ${KIT_SELF})

# 1. run
run_expect("run fib 20" 0 "6765\n"
  ${KIT_SELF} run ${SRC_DIR}/examples/fib.k 20)
run_expect("run fibLong 90" 0 "2880067194370816120\n"
  ${KIT_SELF} run ${SRC_DIR}/examples/fib.k --entry fibLong 90)
run_expect("run project app" 0 "# hits 2\n# misses 1\n0\n"
  ${KIT_SELF} run ${SRC_DIR}/tests/data/projects/app)

# 2. check & compile --emit-kir
run_match("check gcd.k" 0 ": ok\n$"
  ${KIT_SELF} check ${SRC_DIR}/tests/data/programs/gcd.k)
run_match("check metrics-core" 0 ": ok\n$"
  ${KIT_SELF} check ${SRC_DIR}/tests/data/projects/metrics-core)
run_match("compile --emit-kir gcd.k" 0 "fun gcd"
  ${KIT_SELF} compile --emit-kir ${SRC_DIR}/tests/data/programs/gcd.k)

# 3. test
run_match("test Passing.k" 0 "passed, 0 failed\n$"
  ${KIT_SELF} test ${SRC_DIR}/tests/data/testrunner/Passing.k)
run_match("test Failing.k" 1 "FAIL "
  ${KIT_SELF} test ${SRC_DIR}/tests/data/testrunner/Failing.k)
run_match("test Failing.k --filter still" 0 "1 passed, 0 failed\n$"
  ${KIT_SELF} test ${SRC_DIR}/tests/data/testrunner/Failing.k --filter still)

execute_process(COMMAND ${KIT_SELF} test driver
                WORKING_DIRECTORY ${SRC_DIR}
                OUTPUT_VARIABLE drv_out ERROR_VARIABLE drv_err RESULT_VARIABLE drv_rc)
if(NOT drv_rc EQUAL 0 OR NOT drv_out MATCHES "passed, 0 failed\n$")
  message(FATAL_ERROR "test driver failed (rc=${drv_rc}):\n${drv_out}\n${drv_err}")
endif()

# 3b. version, machine-readable check and test output
run_expect("version" 0 "kit 0.1.0 (x86_64)\n"
  ${KIT_SELF} version)
run_expect("--version" 0 "kit 0.1.0 (x86_64)\n"
  ${KIT_SELF} --version)
run_expect("version --json" 0 "{\"version\":\"0.1.0\",\"arch\":\"x86_64\"}\n"
  ${KIT_SELF} version --json)

run_match("check --json gcd.k" 0 "^\\{\"ok\":true,\"diagnostics\":\\[\\]\\}\n$"
  ${KIT_SELF} check --json ${SRC_DIR}/tests/data/programs/gcd.k)
run_match("check --json type_error.k" 1 "\"ok\":false.*\"line\":[0-9]+.*\"severity\":\"error\""
  ${KIT_SELF} check --json ${SRC_DIR}/tests/data/type_error.k)

run_match("test --list Passing.k" 0 "valueAssertions\t[^\n]*Passing\\.k:[0-9]+\n"
  ${KIT_SELF} test --list ${SRC_DIR}/tests/data/testrunner/Passing.k)
run_match("test --list --json Passing.k" 0 "^\\{\"tests\":\\[\\{\"name\":\"[a-zA-Z]+\",\"file\":\"[^\"]*Passing\\.k\",\"line\":[0-9]+,\"col\":[0-9]+\\}"
  ${KIT_SELF} test --list --json ${SRC_DIR}/tests/data/testrunner/Passing.k)
run_match("test --list metrics-core" 0 "^metrics\\.countsIncrements\t[^\n]*RegistryTest\\.k:[0-9]+\n$"
  ${KIT_SELF} test --list ${SRC_DIR}/tests/data/projects/metrics-core)
run_match("test --list --json metrics-core" 0 "^\\{\"tests\":\\[\\{\"name\":\"metrics\\.countsIncrements\""
  ${KIT_SELF} test --list --json ${SRC_DIR}/tests/data/projects/metrics-core)

run_match("test --json Passing.k" 0 "^\\{\"passed\":4,\"failed\":0,"
  ${KIT_SELF} test --json ${SRC_DIR}/tests/data/testrunner/Passing.k)
run_match("test --json Failing.k" 1 "\"passed\":1,\"failed\":4.*\"status\":\"fail\""
  ${KIT_SELF} test --json ${SRC_DIR}/tests/data/testrunner/Failing.k)
run_match("test --json Failing.k --filter still" 0 "^\\{\"passed\":1,\"failed\":0,"
  ${KIT_SELF} test --json ${SRC_DIR}/tests/data/testrunner/Failing.k --filter still)

# 4. build (executables, .klib, --image-only)
run_expect("build fib_self" 0 ""
  ${KIT_SELF} build ${SRC_DIR}/examples/fib.k -o ${WORK}/fib_self)
run_expect("run fib_self 20" 0 "6765\n"
  ${WORK}/fib_self 20)

run_expect("build demo_self" 0 ""
  ${KIT_SELF} build ${SRC_DIR}/tests/data/projects/app -o ${WORK}/demo_self)
run_expect("run demo_self" 0 "# hits 2\n# misses 1\n0\n"
  ${WORK}/demo_self)

run_expect("build metrics.klib" 0 ""
  ${KIT_SELF} build ${SRC_DIR}/tests/data/projects/metrics-core -o ${WORK}/metrics.klib)
if(NOT EXISTS ${WORK}/metrics.klib)
  message(FATAL_ERROR "metrics.klib was not created")
endif()

run_expect("build --image-only primes.kimg" 0 ""
  ${KIT_SELF} build --image-only ${SRC_DIR}/examples/primes.k -o ${WORK}/primes.kimg)
run_expect("run primes.kimg 10000" 0 "1229\n"
  ${KIT_SELF} run ${WORK}/primes.kimg 10000)

# 5. ir inspect
run_match("ir inspect primes.kimg" 0 "fun main"
  ${KIT_SELF} ir inspect -c ${WORK}/primes.kimg main)
run_match("ir inspect -s primes.kimg" 0 "header: version"
  ${KIT_SELF} ir inspect -s ${WORK}/primes.kimg)

# 6. compile
run_match("compile --help" 0 "usage: kitc"
  ${KIT_SELF} compile --help)
run_expect("compile gcd.k" 0 ""
  ${KIT_SELF} compile ${STD_ARGS} ${SRC_DIR}/tests/data/programs/gcd.k --emit-kimg ${WORK}/gcd_c.kimg)
run_match("check gcd_c.kimg" 0 ": ok\n$"
  ${KIT_SELF} check ${WORK}/gcd_c.kimg)
