# Builds the self-hosted `kit` image (`kit.kimg`), `std.kimg`, and unified
# self-contained `kit` executable using `KITRT --image BOOT_KIMG`:
#   1. Compile std/*.k and compiler/sources.txt + driver/src/*.k as parts.
#   2. Link and verify -> TMP_KIMG (deterministic, un-precompiled).
#   3. Use TMP_KIMG to compile std/*.k -> TMP_STD_KIMG (`std.kimg`).
#   4. Use TMP_KIMG to package `kit` (`kitrt` + `kit.kimg` + Resources + `--precompile`).
#   5. Atomically rename outputs into place.
#
#   cmake -DKITRT=<kitrt> -DSRC_DIR=<repo> -DBOOT_KIMG=<bootstrap/kit.kimg>
#         -DOUT_KIMG=<kit.kimg> -DOUT_STD_KIMG=<std.kimg> -DOUT_KIT=<kit>
#         -P cmake/build_kit.cmake

file(GLOB STD_FILES "${SRC_DIR}/std/*.k")
list(SORT STD_FILES)
set(STD_ARGS)
set(RES_ARGS)
foreach(f ${STD_FILES})
  get_filename_component(name ${f} NAME)
  list(APPEND STD_ARGS --std "${f}")
  list(APPEND RES_ARGS --resource "std/${name}=${f}")
endforeach()

file(GLOB STD_TEST_FILES "${SRC_DIR}/std-test/*.k")
list(SORT STD_TEST_FILES)
foreach(f ${STD_TEST_FILES})
  get_filename_component(name ${f} NAME)
  list(APPEND RES_ARGS --resource "std-test/${name}=${f}")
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
  --unset=KIT_IMAGE
  --unset=KIT_KITC
)

function(run_step label)
  execute_process(COMMAND ${CLEAN_ENV} ${ARGN} OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${label} failed (exit ${rc}):\nstderr:\n${err}\nstdout:\n${out}")
  endif()
endfunction()

set(TMP_KIMG "${OUT_KIMG}.tmp.kimg")
set(TMP_KIT_STD_KIMG "${OUT_KIMG}.std.tmp.kimg")
set(TMP_KIT_PART_KIMG "${OUT_KIMG}.part.tmp.kimg")
set(TMP_STD_KIMG "${OUT_STD_KIMG}.tmp")
set(TMP_KIT "${OUT_KIT}.tmp")

# 1. Compile std and compiler+driver+cli as separate binary parts.
run_step("boot compile std part"
  "${KITRT}" --image "${BOOT_KIMG}" -- compile ${STD_ARGS} --emit-module std --emit-kimg "${TMP_KIT_STD_KIMG}" --part)
run_step("boot compile kit part"
  "${KITRT}" --image "${BOOT_KIMG}" -- compile ${STD_ARGS} --external std --emit-kimg "${TMP_KIT_PART_KIMG}" --part ${COMPILER_SRCS})

# 2. Link and verify deterministic un-precompiled kit.kimg.
run_step("boot link kit.kimg"
  "${KITRT}" --image "${BOOT_KIMG}" -- compile --link "${TMP_KIT_STD_KIMG}" "${TMP_KIT_PART_KIMG}" -o "${TMP_KIMG}")
run_step("boot verify kit.kimg"
  "${KITRT}" --image "${BOOT_KIMG}" -- compile --verify "${TMP_KIMG}")
file(REMOVE "${TMP_KIT_STD_KIMG}" "${TMP_KIT_PART_KIMG}")

# 3. Compile std.kimg with the new kit.kimg.
run_step("kit compile std.kimg"
  "${KITRT}" --image "${TMP_KIMG}" -- compile ${STD_ARGS} --emit-module std --emit-kimg "${TMP_STD_KIMG}" --part)

# 4. Package unified self-contained `kit` executable (kitrt + kit.kimg + Resources + precompiled Code).
list(APPEND RES_ARGS --resource "std.kimg=${TMP_STD_KIMG}")
run_step("package kit executable"
  "${KITRT}" --image "${TMP_KIMG}" -- compile --package --runtime "${KITRT}" --kimg "${TMP_KIMG}" ${RES_ARGS} --precompile -o "${TMP_KIT}")

# 5. Atomically rename outputs into place.
file(RENAME "${TMP_KIMG}" "${OUT_KIMG}")
file(RENAME "${TMP_STD_KIMG}" "${OUT_STD_KIMG}")
file(RENAME "${TMP_KIT}" "${OUT_KIT}")
