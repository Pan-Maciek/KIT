# 2-stage self-hosting bootstrap fixed-point test for the unified `kit`:
#   Stage 1: `kit` compiles std + the compiler/kit.toml project, links + verifies -> kit1.kimg,
#            then packages `kit1` (kitrt + kit1.kimg + Resources + --precompile).
#   Stage 2: `kit1` compiles std + the compiler/kit.toml project, links + verifies -> kit2.kimg.
#   Verify:  kit1.kimg == kit2.kimg byte-for-byte,
#            and `kit1` compiles & runs example .kit programs accurately (whole
#            program, and as a part linked with its std part).
#
#   cmake -DKIT=<kit> -DKITRT=<kitrt> -DSRC_DIR=<repo> -DWORK=<dir> -P bootstrap.cmake

file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK})

include("${SRC_DIR}/cmake/stdlib.cmake")
foreach(kind app lib console)
  list(APPEND RES_ARGS --resource-zip "templates/${kind}.zip=${SRC_DIR}/templates/${kind}")
endforeach()

include(${SRC_DIR}/cmake/project_parts.cmake)

function(run_step label)
  execute_process(COMMAND ${ARGN} OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${label} failed (exit ${rc}):\nstderr:\n${err}\nstdout:\n${out}")
  endif()
endfunction()

# build_stage(KIT_EXE N): KIT_EXE compiles std + the compiler project -> kitN.kimg
function(build_stage kit_exe n)
  run_step("stage${n} compile std part"
    ${kit_exe} compile ${STD_ARGS} --emit-module std --emit-kimg ${WORK}/std${n}.kimg --part)
  file(MAKE_DIRECTORY ${WORK}/parts${n})
  run_step("stage${n} compile compiler project"
    ${kit_exe} compile ${STD_ARGS} --project ${SRC_DIR}/compiler --out-dir ${WORK}/parts${n})
  read_project_parts(${WORK}/parts${n} parts)
  run_step("stage${n} link kit${n}.kimg"
    ${kit_exe} compile --link ${WORK}/std${n}.kimg ${parts} -o ${WORK}/kit${n}.kimg)
  run_step("stage${n} verify kit${n}.kimg"
    ${kit_exe} compile --verify ${WORK}/kit${n}.kimg)
endfunction()

build_stage(${KIT} 1)
run_step("stage1 package kit1"
  ${KIT} compile --package --runtime ${KITRT} --kimg ${WORK}/kit1.kimg
    ${RES_ARGS} --resource "std.kimg=${WORK}/std1.kimg" --precompile -o ${WORK}/kit1)

build_stage(${WORK}/kit1 2)

# Fixed-point comparison: kit1.kimg == kit2.kimg
run_step("fixed-point compare .kimg"
  ${CMAKE_COMMAND} -E compare_files ${WORK}/kit1.kimg ${WORK}/kit2.kimg)

# Smoke test: kit1 compiles & runs examples/fib.kit and examples/binary_trees.kit
execute_process(COMMAND ${WORK}/kit1 run ${SRC_DIR}/examples/fib.kit 20
                OUTPUT_VARIABLE fib_out ERROR_VARIABLE fib_err RESULT_VARIABLE fib_rc)
if(NOT fib_rc EQUAL 0 OR NOT fib_out STREQUAL "6765\n")
  message(FATAL_ERROR "kit1 fib.kit output mismatch (rc=${fib_rc}): '${fib_out}' stderr: '${fib_err}'")
endif()

execute_process(COMMAND ${WORK}/kit1 run ${SRC_DIR}/examples/binary_trees.kit 6
                OUTPUT_VARIABLE bt_out ERROR_VARIABLE bt_err RESULT_VARIABLE bt_rc)
file(READ ${SRC_DIR}/tests/expected/binary_trees_6.out bt_expected)
if(NOT bt_rc EQUAL 0 OR NOT bt_out STREQUAL bt_expected)
  message(FATAL_ERROR "kit1 binary_trees.kit output mismatch (rc=${bt_rc}):\n--- expected\n${bt_expected}\n--- got\n${bt_out}")
endif()

# kit1 compiles a program as a part (std external) that links with its std part.
run_step("kit1 compile fib.kit as a part"
  ${WORK}/kit1 compile ${STD_ARGS} --external std ${SRC_DIR}/examples/fib.kit --emit-kimg ${WORK}/fib-part.kimg --part)
execute_process(COMMAND ${WORK}/kit1 run ${WORK}/std1.kimg ${WORK}/fib-part.kimg -- 20
                OUTPUT_VARIABLE fibp_out ERROR_VARIABLE fibp_err RESULT_VARIABLE fibp_rc)
if(NOT fibp_rc EQUAL 0 OR NOT fibp_out STREQUAL "6765\n")
  message(FATAL_ERROR "kit1 fib.kit (linked parts) output mismatch (rc=${fibp_rc}): '${fibp_out}' stderr: '${fibp_err}'")
endif()
