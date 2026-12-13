# 2-stage self-hosting bootstrap fixed-point test for compiler/sources.txt, built
# like the real kitc (cmake/build_kitc.cmake): std and the compiler are
# separate module parts, linked into one image.
#   Stage 1: build/kitc.kimg compiles std + compiler parts -> kitc1.kimg (+ kitc1.kir, the linked IR)
#   Stage 2: kitc1.kimg does the same -> kitc2.kimg / kitc2.kir
#   Verify:  kitc1.kir == kitc2.kir and kitc1.kimg == kitc2.kimg byte-for-byte,
#            and kitc1 compiles & runs example .k programs accurately (whole
#            program, and as a part linked with its std part).
#
#   cmake -DKIT=<kit> -DKITC_IMAGE=<kitc.kimg> -DSRC_DIR=<repo> -DWORK=<dir> -P bootstrap.cmake

file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK})

file(GLOB STD_FILES ${SRC_DIR}/std/*.k)
list(SORT STD_FILES)
set(STD_ARGS)
foreach(f ${STD_FILES})
  list(APPEND STD_ARGS --std ${f})
endforeach()

file(STRINGS "${SRC_DIR}/compiler/sources.txt" COMPILER_SRCS)
list(TRANSFORM COMPILER_SRCS PREPEND "${SRC_DIR}/compiler/")
file(GLOB DRIVER_SRCS ${SRC_DIR}/driver/src/*.k)
list(SORT DRIVER_SRCS)
list(APPEND COMPILER_SRCS ${DRIVER_SRCS})

function(run_step label)
  execute_process(COMMAND ${ARGN} OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${label} failed (exit ${rc}):\nstderr:\n${err}\nstdout:\n${out}")
  endif()
endfunction()

# build_stage(KITC N): KITC compiles std and the compiler as parts -> kitcN.kimg, kitcN.kir
function(build_stage kitc n)
  run_step("stage${n} compile std part"
    ${KIT} run ${kitc} -- ${STD_ARGS} --emit-module std --emit-kimg ${WORK}/std${n}.kit.kimg --part -o ${WORK}/std${n}.kir)
  run_step("stage${n} compile kitc part"
    ${KIT} run ${kitc} -- ${STD_ARGS} --external std --emit-kimg ${WORK}/part${n}.kit.kimg --part ${COMPILER_SRCS} -o ${WORK}/part${n}.kir)
  run_step("stage${n} native std part image"
    ${KIT} build --part ${WORK}/std${n}.kir -o ${WORK}/std${n}.native.kimg)
  run_step("stage${n} compare std part .kimg"
    ${CMAKE_COMMAND} -E compare_files ${WORK}/std${n}.kit.kimg ${WORK}/std${n}.native.kimg)
  run_step("stage${n} native kitc part image"
    ${KIT} build --part ${WORK}/part${n}.kir -o ${WORK}/part${n}.native.kimg)
  run_step("stage${n} compare kitc part .kimg"
    ${CMAKE_COMMAND} -E compare_files ${WORK}/part${n}.kit.kimg ${WORK}/part${n}.native.kimg)
  run_step("stage${n} link kitc${n}.kimg"
    ${KIT} build --image-only ${WORK}/std${n}.kit.kimg ${WORK}/part${n}.kit.kimg -o ${WORK}/kitc${n}.kimg)
  execute_process(COMMAND ${KIT} fmt ${WORK}/kitc${n}.kimg OUTPUT_FILE ${WORK}/kitc${n}.kir RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "stage${n} kit fmt kitc${n}.kimg failed (exit ${rc})")
  endif()
  run_step("stage${n} verify kitc${n}.kir"
    ${KIT} check ${WORK}/kitc${n}.kir)
endfunction()

build_stage(${KITC_IMAGE} 1)
build_stage(${WORK}/kitc1.kimg 2)

# Fixed-point comparison: kitc1 == kitc2 (both .kir and .kimg)
run_step("fixed-point compare .kir"
  ${CMAKE_COMMAND} -E compare_files ${WORK}/kitc1.kir ${WORK}/kitc2.kir)
run_step("fixed-point compare .kimg"
  ${CMAKE_COMMAND} -E compare_files ${WORK}/kitc1.kimg ${WORK}/kitc2.kimg)

# Smoke test: kitc1 compiles & runs examples/fib.k and examples/binary_trees.k
run_step("kitc1 compile fib.k"
  ${KIT} run ${WORK}/kitc1.kimg -- ${STD_ARGS} ${SRC_DIR}/examples/fib.k -o ${WORK}/fib.kir)
run_step("verify fib.kir"
  ${KIT} check ${WORK}/fib.kir)
execute_process(COMMAND ${KIT} run ${WORK}/fib.kir 20
                OUTPUT_VARIABLE fib_out ERROR_VARIABLE fib_err RESULT_VARIABLE fib_rc)
if(NOT fib_rc EQUAL 0 OR NOT fib_out STREQUAL "6765\n")
  message(FATAL_ERROR "kitc1 fib.k output mismatch (rc=${fib_rc}): '${fib_out}' stderr: '${fib_err}'")
endif()

run_step("kitc1 compile binary_trees.k"
  ${KIT} run ${WORK}/kitc1.kimg -- ${STD_ARGS} ${SRC_DIR}/examples/binary_trees.k -o ${WORK}/bt.kir)
run_step("verify bt.kir"
  ${KIT} check ${WORK}/bt.kir)
execute_process(COMMAND ${KIT} run ${WORK}/bt.kir 6
                OUTPUT_VARIABLE bt_out ERROR_VARIABLE bt_err RESULT_VARIABLE bt_rc)
file(READ ${SRC_DIR}/tests/expected/binary_trees_6.out bt_expected)
if(NOT bt_rc EQUAL 0 OR NOT bt_out STREQUAL bt_expected)
  message(FATAL_ERROR "kitc1 binary_trees.k output mismatch (rc=${bt_rc}):\n--- expected\n${bt_expected}\n--- got\n${bt_out}")
endif()

# kitc1 compiles a program as a part (std external) that links with its std part.
run_step("kitc1 compile fib.k as a part"
  ${KIT} run ${WORK}/kitc1.kimg -- ${STD_ARGS} --external std ${SRC_DIR}/examples/fib.k -o ${WORK}/fib-part.kir)
execute_process(COMMAND ${KIT} run ${WORK}/std1.kir ${WORK}/fib-part.kir -- 20
                OUTPUT_VARIABLE fibp_out ERROR_VARIABLE fibp_err RESULT_VARIABLE fibp_rc)
if(NOT fibp_rc EQUAL 0 OR NOT fibp_out STREQUAL "6765\n")
  message(FATAL_ERROR "kitc1 fib.k (linked parts) output mismatch (rc=${fibp_rc}): '${fibp_out}' stderr: '${fibp_err}'")
endif()
