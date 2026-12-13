# Builds the self-hosted compiler IR (`kitc.kir`) and image (`kitc.kimg`)
# from `compiler/sources.txt` using `KIT_BOOT` running `BOOT_KIR`: std and the
# compiler are compiled as separate module parts and linked.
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

file(STRINGS "${SRC_DIR}/compiler/sources.txt" COMPILER_SRCS)
list(TRANSFORM COMPILER_SRCS PREPEND "${SRC_DIR}/compiler/")
file(GLOB DRIVER_SRCS "${SRC_DIR}/driver/src/*.k")
list(SORT DRIVER_SRCS)
list(APPEND COMPILER_SRCS ${DRIVER_SRCS})

set(CLEAN_ENV
  ${CMAKE_COMMAND} -E env
  --unset=KIT_GC_STRESS
  --unset=KIT_GC_STATS
  --unset=KIT_JIT_DUMP
)

function(run_step label)
  execute_process(COMMAND ${CLEAN_ENV} ${ARGN} OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${label} failed (exit ${rc}):\nstderr:\n${err}\nstdout:\n${out}")
  endif()
endfunction()

set(TMP_KIR "${OUT_KIR}.tmp")
set(TMP_KIMG "${OUT_KIMG}.tmp.kimg")
set(TMP_KITC_STD "${OUT_KIMG}.std.tmp.kir")
set(TMP_KITC_PART "${OUT_KIMG}.part.tmp.kir")
set(TMP_KITC_STD_KIMG "${OUT_KIMG}.std.tmp.kimg")
set(TMP_KITC_PART_KIMG "${OUT_KIMG}.part.tmp.kimg")

set(USE_NATIVE_KIMG FALSE)
if(DEFINED ENV{KIT_NATIVE_KIMG} AND "$ENV{KIT_NATIVE_KIMG}" STREQUAL "1")
  set(USE_NATIVE_KIMG TRUE)
endif()

# kitc uses std as a module too: the seed compiles std and the compiler as
# separate parts, which are linked into kitc.kimg (kitc.kir is the linked IR).
if(USE_NATIVE_KIMG)
  run_step("kit_boot compile std part (for kitc)"
    "${KIT_BOOT}" run --heap-size 67108864 "${BOOT_KIR}" -- ${STD_ARGS} --emit-module std -o "${TMP_KITC_STD}")
  run_step("kit_boot compile kitc part"
    "${KIT_BOOT}" run --heap-size 67108864 "${BOOT_KIR}" -- ${STD_ARGS} --external std ${COMPILER_SRCS}
    -o "${TMP_KITC_PART}")
  run_step("kit_boot link kitc.kimg"
    "${KIT_BOOT}" build --image-only "${TMP_KITC_STD}" "${TMP_KITC_PART}" -o "${TMP_KIMG}")
else()
  run_step("kit_boot compile std part (for kitc)"
    "${KIT_BOOT}" run --heap-size 67108864 "${BOOT_KIR}" -- ${STD_ARGS} --emit-module std --emit-kimg "${TMP_KITC_STD_KIMG}" --part -o "${TMP_KITC_STD}")
  run_step("kit_boot compile kitc part"
    "${KIT_BOOT}" run --heap-size 67108864 "${BOOT_KIR}" -- ${STD_ARGS} --external std --emit-kimg "${TMP_KITC_PART_KIMG}" --part ${COMPILER_SRCS}
    -o "${TMP_KITC_PART}")
  run_step("kit_boot link kitc.kimg"
    "${KIT_BOOT}" build --image-only "${TMP_KITC_STD_KIMG}" "${TMP_KITC_PART_KIMG}" -o "${TMP_KIMG}")
endif()
execute_process(COMMAND ${CLEAN_ENV} "${KIT_BOOT}" fmt "${TMP_KIMG}" OUTPUT_FILE "${TMP_KIR}" ERROR_VARIABLE err
                RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "kit_boot fmt kitc.kimg failed (exit ${rc}): ${err}")
endif()
file(REMOVE "${TMP_KITC_STD}" "${TMP_KITC_PART}" "${TMP_KITC_STD_KIMG}" "${TMP_KITC_PART_KIMG}")

set(TMP_STD_KIR "${OUT_STD_KIMG}.tmp.kir")
set(TMP_STD_KIMG "${OUT_STD_KIMG}.tmp")
if(USE_NATIVE_KIMG)
  run_step("kitc compile std part"
    "${KIT_BOOT}" run "${TMP_KIMG}" -- ${STD_ARGS} --emit-module std -o "${TMP_STD_KIR}")
  run_step("kit_boot build std.kimg"
    "${KIT_BOOT}" build --part "${TMP_STD_KIR}" -o "${TMP_STD_KIMG}")
else()
  run_step("kitc compile std part"
    "${KIT_BOOT}" run "${TMP_KIMG}" -- ${STD_ARGS} --emit-module std --emit-kimg "${TMP_STD_KIMG}" --part -o "${TMP_STD_KIR}")
endif()
file(REMOVE "${TMP_STD_KIR}")

file(RENAME "${TMP_KIR}" "${OUT_KIR}")
file(RENAME "${TMP_KIMG}" "${OUT_KIMG}")
file(RENAME "${TMP_STD_KIMG}" "${OUT_STD_KIMG}")
