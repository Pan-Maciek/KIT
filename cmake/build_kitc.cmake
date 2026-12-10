# Builds the self-hosted compiler IR (`kitc.kir`) and image (`kitc.kimg`)
# from `compiler/*.k` using `KIT_BOOT` running `BOOT_KIR`.
#
# Then the new kitc compiles std/*.k as a module part (`OUT_STD_KIMG`), which
# every .k program is linked with.
#
#   cmake -DKIT_BOOT=<kit_boot> -DSRC_DIR=<repo> -DBOOT_KIR=<bootstrap/kitc.kir>
#         -DOUT_KIR=<kitc.kir> -DOUT_KIMG=<kitc.kimg> -DOUT_STD_KIMG=<std.kimg>
#         -P cmake/build_kitc.cmake

file(GLOB STD_FILES "${SRC_DIR}/std/*.k")
list(SORT STD_FILES)
set(STD_ARGS)
foreach(f ${STD_FILES})
  list(APPEND STD_ARGS --std "${f}")
endforeach()

set(COMPILER_SRCS
  "${SRC_DIR}/compiler/Diag.k"
  "${SRC_DIR}/compiler/Lexer.k"
  "${SRC_DIR}/compiler/Ast.k"
  "${SRC_DIR}/compiler/Parser.k"
  "${SRC_DIR}/compiler/Types.k"
  "${SRC_DIR}/compiler/Sema.k"
  "${SRC_DIR}/compiler/Ir.k"
  "${SRC_DIR}/compiler/Lower.k"
  "${SRC_DIR}/compiler/Main.k"
)

set(CLEAN_ENV
  ${CMAKE_COMMAND} -E env
  --unset=KIT_GC_STRESS
  --unset=KIT_GC_STATS
  --unset=KIT_JIT_DUMP
  --unset=KIT_JIT_THRESHOLD
  --unset=KIT_JIT_OSR_THRESHOLD
  --unset=KIT_JIT
)

function(run_step label)
  execute_process(COMMAND ${CLEAN_ENV} ${ARGN} OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${label} failed (exit ${rc}):\nstderr:\n${err}\nstdout:\n${out}")
  endif()
endfunction()

set(TMP_KIR "${OUT_KIR}.tmp")
set(TMP_KIMG "${OUT_KIMG}.tmp.kimg")

run_step("kit_boot compile kitc.kir"
  "${KIT_BOOT}" run --jit --heap-size 67108864 "${BOOT_KIR}" -- ${STD_ARGS} ${COMPILER_SRCS} -o "${TMP_KIR}")
run_step("kit_boot check kitc.kir"
  "${KIT_BOOT}" check "${TMP_KIR}")
run_step("kit_boot build kitc.kimg"
  "${KIT_BOOT}" build --image-only "${TMP_KIR}" -o "${TMP_KIMG}")

set(TMP_STD_KIR "${OUT_STD_KIMG}.tmp.kir")
set(TMP_STD_KIMG "${OUT_STD_KIMG}.tmp")
run_step("kitc compile std part"
  "${KIT_BOOT}" run --jit "${TMP_KIMG}" -- ${STD_ARGS} --emit-module std -o "${TMP_STD_KIR}")
run_step("kit_boot build std.kimg"
  "${KIT_BOOT}" build --part "${TMP_STD_KIR}" -o "${TMP_STD_KIMG}")
file(REMOVE "${TMP_STD_KIR}")

file(RENAME "${TMP_KIR}" "${OUT_KIR}")
file(RENAME "${TMP_KIMG}" "${OUT_KIMG}")
file(RENAME "${TMP_STD_KIMG}" "${OUT_STD_KIMG}")
