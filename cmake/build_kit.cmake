# Builds the self-hosted `kit` image (`kit.kimg`), `std.kimg`, and unified
# self-contained `kit` executable using `KITRT --image BOOT_KIMG`:
#   1. Compile std/*.k and the compiler/kit.toml project (with driver/) as parts.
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

foreach(kind app lib)
  list(APPEND RES_ARGS --resource-zip "templates/${kind}.zip=${SRC_DIR}/templates/${kind}")
endforeach()

file(GLOB STD_TEST_FILES "${SRC_DIR}/std-test/*.k")
list(SORT STD_TEST_FILES)
foreach(f ${STD_TEST_FILES})
  get_filename_component(name ${f} NAME)
  list(APPEND RES_ARGS --resource "std-test/${name}=${f}")
endforeach()

include("${CMAKE_CURRENT_LIST_DIR}/project_parts.cmake")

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
set(TMP_PARTS "${OUT_KIMG}.parts.tmp")
set(TMP_STD_KIMG "${OUT_STD_KIMG}.tmp")
set(TMP_KIT "${OUT_KIT}.tmp")

set(RUNNER "${KITRT}")
if(HOST_KITRT AND EXISTS "${HOST_KITRT}")
  set(RUNNER "${HOST_KITRT}")
endif()

set(USE_PREBUILT FALSE)
if(PREBUILT_KIMG_DIR
   AND EXISTS "${PREBUILT_KIMG_DIR}/kit.kimg"
   AND EXISTS "${PREBUILT_KIMG_DIR}/std.kimg")
  set(USE_PREBUILT TRUE)
  file(GLOB_RECURSE COMPILER_INPUTS "${SRC_DIR}/compiler/*.k" "${SRC_DIR}/driver/src/*.k")
  list(APPEND COMPILER_INPUTS
    "${BOOT_KIMG}"
    "${SRC_DIR}/compiler/kit.toml"
    "${SRC_DIR}/driver/kit.toml"
    ${STD_FILES})
  foreach(f ${COMPILER_INPUTS})
    if(NOT "${PREBUILT_KIMG_DIR}/kit.kimg" IS_NEWER_THAN "${f}"
       OR NOT "${PREBUILT_KIMG_DIR}/std.kimg" IS_NEWER_THAN "${f}")
      set(USE_PREBUILT FALSE)
      break()
    endif()
  endforeach()
endif()

if(USE_PREBUILT)
  # Reuse prebuilt deterministic kit.kimg and std.kimg; only package + precompile with this build's kitrt.
  file(COPY_FILE "${PREBUILT_KIMG_DIR}/kit.kimg" "${TMP_KIMG}")
  file(COPY_FILE "${PREBUILT_KIMG_DIR}/std.kimg" "${TMP_STD_KIMG}")
else()
  # 1. Compile std and the compiler project (one binary part per module).
  run_step("boot compile std part"
    "${KITRT}" --image "${BOOT_KIMG}" -- compile ${STD_ARGS} --emit-module std --emit-kimg "${TMP_KIT_STD_KIMG}" --part)
  file(REMOVE_RECURSE "${TMP_PARTS}")
  file(MAKE_DIRECTORY "${TMP_PARTS}")
  run_step("boot compile compiler project"
    "${KITRT}" --image "${BOOT_KIMG}" -- compile ${STD_ARGS} --project "${SRC_DIR}/compiler" --out-dir "${TMP_PARTS}")
  read_project_parts("${TMP_PARTS}" PARTS)

  # 2. Link and verify deterministic un-precompiled kit.kimg.
  run_step("boot link kit.kimg"
    "${KITRT}" --image "${BOOT_KIMG}" -- compile --link "${TMP_KIT_STD_KIMG}" ${PARTS} -o "${TMP_KIMG}")
  run_step("boot verify kit.kimg"
    "${KITRT}" --image "${BOOT_KIMG}" -- compile --verify "${TMP_KIMG}")
  file(REMOVE "${TMP_KIT_STD_KIMG}")
  file(REMOVE_RECURSE "${TMP_PARTS}")

  # 3. Compile std.kimg with the new kit.kimg.
  run_step("kit compile std.kimg"
    "${KITRT}" --image "${TMP_KIMG}" -- compile ${STD_ARGS} --emit-module std --emit-kimg "${TMP_STD_KIMG}" --part)
endif()

# 4. Package unified self-contained `kit` executable (kitrt + kit.kimg + Resources + precompiled Code).
list(APPEND RES_ARGS --resource "std.kimg=${TMP_STD_KIMG}")
run_step("package kit executable"
  "${RUNNER}" --image "${TMP_KIMG}" -- compile --package --runtime "${KITRT}" --kimg "${TMP_KIMG}" ${RES_ARGS} --precompile -o "${TMP_KIT}")

# 5. Atomically rename outputs into place.
file(RENAME "${TMP_KIMG}" "${OUT_KIMG}")
file(RENAME "${TMP_STD_KIMG}" "${OUT_STD_KIMG}")
file(RENAME "${TMP_KIT}" "${OUT_KIT}")
