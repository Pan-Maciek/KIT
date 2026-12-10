# 2-stage self-hosting bootstrap fixed-point test for compiler/*.k:
#   Stage 0: C++ `kit` compiles compiler/*.k -> kitc0.kimg
#   Stage 1: kitc0 compiles compiler/*.k (+ std/*.k) -> kitc1.kir -> kitc1.kimg
#   Stage 2: kitc1 compiles compiler/*.k (+ std/*.k) -> kitc2.kir -> kitc2.kimg
#   Verify:  kitc1.kir == kitc2.kir and kitc1.kimg == kitc2.kimg byte-for-byte,
#            and kitc1 compiles & runs example .k programs accurately.
#
#   cmake -DKIT=<kit> -DSRC_DIR=<repo> -DWORK=<dir> -P bootstrap.cmake

file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK})

file(GLOB STD_FILES ${SRC_DIR}/std/*.k)
list(SORT STD_FILES)
set(STD_ARGS)
foreach(f ${STD_FILES})
  list(APPEND STD_ARGS --std ${f})
endforeach()

set(COMPILER_SRCS
  ${SRC_DIR}/compiler/Diag.k
  ${SRC_DIR}/compiler/Lexer.k
  ${SRC_DIR}/compiler/Ast.k
  ${SRC_DIR}/compiler/Parser.k
  ${SRC_DIR}/compiler/Types.k
  ${SRC_DIR}/compiler/Sema.k
  ${SRC_DIR}/compiler/Ir.k
  ${SRC_DIR}/compiler/Lower.k
  ${SRC_DIR}/compiler/Main.k
)

function(run_step label)
  execute_process(COMMAND ${ARGN} OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${label} failed (exit ${rc}):\nstderr:\n${err}\nstdout:\n${out}")
  endif()
endfunction()

# Stage 0: C++ kit compiles compiler/*.k -> kitc0.kimg
run_step("stage0 build kitc0.kimg"
  ${KIT} build --image-only ${COMPILER_SRCS} -o ${WORK}/kitc0.kimg)

# Stage 1: kitc0 compiles compiler/*.k -> kitc1.kir -> kitc1.kimg
run_step("stage1 compile kitc1.kir"
  ${KIT} run ${WORK}/kitc0.kimg -- ${STD_ARGS} ${COMPILER_SRCS} -o ${WORK}/kitc1.kir)
run_step("stage1 verify kitc1.kir"
  ${KIT} check ${WORK}/kitc1.kir)
run_step("stage1 build kitc1.kimg"
  ${KIT} build --image-only ${WORK}/kitc1.kir -o ${WORK}/kitc1.kimg)

# Stage 2: kitc1 compiles compiler/*.k -> kitc2.kir -> kitc2.kimg
run_step("stage2 compile kitc2.kir"
  ${KIT} run ${WORK}/kitc1.kimg -- ${STD_ARGS} ${COMPILER_SRCS} -o ${WORK}/kitc2.kir)
run_step("stage2 verify kitc2.kir"
  ${KIT} check ${WORK}/kitc2.kir)
run_step("stage2 build kitc2.kimg"
  ${KIT} build --image-only ${WORK}/kitc2.kir -o ${WORK}/kitc2.kimg)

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
