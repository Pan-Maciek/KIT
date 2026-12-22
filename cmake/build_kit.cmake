# Builds the self-hosted `kit` image (`kit.kimg`), `std.kimg`, and unified
# self-contained `kit` executable using `KITRT --image BOOT_KIMG`:
#   1. Compile std/**/*.kit and the compiler/kit.toml project as parts.
#   2. Link and verify -> TMP_KIMG (deterministic, un-precompiled).
#   3. Use TMP_KIMG to compile std/**/*.kit -> TMP_STD_KIMG (`std.kimg`).
#   4. Compile jit/host, the Kit JIT, and give it to the runtime as its JIT segment -> `kitrt-jit`: first
#      precompiled by the C++ JIT, then again by that Kit JIT.
#   5. Use `kitrt-jit` to package `kit` (`kitrt-jit` + `kit.kimg` + Resources + `--precompile`).
#   6. Atomically rename outputs into place.
#
#   cmake -DKITRT=<kitrt> -DSRC_DIR=<repo> -DBOOT_KIMG=<bootstrap/kit.kimg>
#         -DOUT_KIMG=<kit.kimg> -DOUT_STD_KIMG=<std.kimg> -DOUT_KIT=<kit>
#         -DOUT_KITRT_JIT=<kitrt-jit> -P cmake/build_kit.cmake

include("${SRC_DIR}/cmake/stdlib.cmake")
foreach(kind app lib console)
  list(APPEND RES_ARGS --resource-zip "templates/${kind}.zip=${SRC_DIR}/templates/${kind}")
endforeach()

include("${CMAKE_CURRENT_LIST_DIR}/project_parts.cmake")

# Content-keyed skip. The build system re-runs this step whenever a dependency's timestamp changes
# (checkout, stash, a relinked but byte-identical kitrt, ...). Hash everything the outputs derive
# from and, when it matches the stamp from the last successful run and the outputs exist, just
# refresh the outputs' timestamps instead of re-bootstrapping the compiler (~10 s).
file(GLOB_RECURSE _KIT_INPUTS
  "${SRC_DIR}/compiler/*.kit" "${SRC_DIR}/templates/*" "${SRC_DIR}/jit/*.kit" "${SRC_DIR}/jit/*.toml")
list(APPEND _KIT_INPUTS "${KITRT}" "${BOOT_KIMG}" ${STD_FILES} ${STD_TEST_FILES}
  "${SRC_DIR}/compiler/kit.toml"
  "${CMAKE_CURRENT_LIST_FILE}" "${CMAKE_CURRENT_LIST_DIR}/stdlib.cmake"
  "${CMAKE_CURRENT_LIST_DIR}/project_parts.cmake")
if(PREBUILT_KIMG_DIR)
  list(APPEND _KIT_INPUTS "${PREBUILT_KIMG_DIR}/kit.kimg" "${PREBUILT_KIMG_DIR}/std.kimg")
endif()
set(_KIT_KEY "")
foreach(f IN LISTS _KIT_INPUTS)
  if(EXISTS "${f}")
    file(SHA256 "${f}" _h)
  else()
    set(_h missing)
  endif()
  string(APPEND _KIT_KEY "${f} ${_h}\n")
endforeach()
string(SHA256 _KIT_KEY "${_KIT_KEY}")
set(_KIT_STAMP "${OUT_KIT}.inputs")
if(EXISTS "${_KIT_STAMP}" AND EXISTS "${OUT_KITRT_JIT}" AND EXISTS "${OUT_KIMG}" AND EXISTS "${OUT_STD_KIMG}" AND EXISTS "${OUT_KIT}")
  file(READ "${_KIT_STAMP}" _old_key)
  string(STRIP "${_old_key}" _old_key)
  if(_old_key STREQUAL _KIT_KEY)
    message(STATUS "kit inputs unchanged (${_KIT_KEY}); keeping existing kit, kit.kimg, std.kimg")
    file(TOUCH_NOCREATE "${OUT_KIMG}" "${OUT_STD_KIMG}" "${OUT_KIT}" "${OUT_KITRT_JIT}")
    return()
  endif()
endif()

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
set(TMP_JIT "${OUT_KITRT_JIT}.tmp")

set(RUNNER "${KITRT}")
if(HOST_KITRT AND EXISTS "${HOST_KITRT}")
  set(RUNNER "${HOST_KITRT}")
endif()

set(USE_PREBUILT FALSE)
if(PREBUILT_KIMG_DIR
   AND EXISTS "${PREBUILT_KIMG_DIR}/kit.kimg"
   AND EXISTS "${PREBUILT_KIMG_DIR}/std.kimg")
  set(USE_PREBUILT TRUE)
  file(GLOB_RECURSE COMPILER_INPUTS "${SRC_DIR}/compiler/*.kit")
  list(APPEND COMPILER_INPUTS
    "${BOOT_KIMG}"
    "${SRC_DIR}/compiler/kit.toml"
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

# 4. The Kit JIT: its image (std and the jit/host project, linked), then the runtime that carries it. The C++ JIT
# precompiles it first, being all the bare runtime has; the Kit JIT made so then precompiles itself.
file(REMOVE_RECURSE "${TMP_PARTS}")
file(MAKE_DIRECTORY "${TMP_PARTS}")
run_step("compile std part for the JIT"
  "${RUNNER}" --image "${TMP_KIMG}" -- compile ${STD_ARGS} --emit-module std --emit-kimg "${TMP_PARTS}/std.kimg" --part)
run_step("compile jit/host"
  "${RUNNER}" --image "${TMP_KIMG}" -- compile ${STD_ARGS} --project "${SRC_DIR}/jit/host" --out-dir "${TMP_PARTS}")
read_project_parts("${TMP_PARTS}" JIT_PARTS)
run_step("link jit-host.kimg"
  "${RUNNER}" --image "${TMP_KIMG}" -- compile --link "${TMP_PARTS}/std.kimg" ${JIT_PARTS} -o "${TMP_PARTS}/jit-host.kimg")
run_step("precompile the JIT with the C++ JIT"
  "${RUNNER}" --image "${TMP_KIMG}" -- compile --jit-runtime --runtime "${KITRT}" --kimg "${TMP_PARTS}/jit-host.kimg" -o "${TMP_JIT}.1")
run_step("precompile the JIT with itself"
  "${TMP_JIT}.1" --image "${TMP_KIMG}" -- compile --jit-runtime --runtime "${KITRT}" --kimg "${TMP_PARTS}/jit-host.kimg" -o "${TMP_JIT}")
file(COPY_FILE "${TMP_PARTS}/jit-host.kimg" "${OUT_KITRT_JIT}.kimg")
file(REMOVE "${TMP_JIT}.1")
file(REMOVE_RECURSE "${TMP_PARTS}")

# 5. Package unified self-contained `kit` executable (kitrt-jit + kit.kimg + Resources + precompiled Code).
list(APPEND RES_ARGS --resource "std.kimg=${TMP_STD_KIMG}")
run_step("package kit executable"
  "${TMP_JIT}" --image "${TMP_KIMG}" -- compile --package --runtime "${TMP_JIT}" --kimg "${TMP_KIMG}" ${RES_ARGS} --precompile -o "${TMP_KIT}")

# 6. Atomically rename outputs into place.
file(RENAME "${TMP_JIT}" "${OUT_KITRT_JIT}")
file(RENAME "${TMP_KIMG}" "${OUT_KIMG}")
file(RENAME "${TMP_STD_KIMG}" "${OUT_STD_KIMG}")
file(RENAME "${TMP_KIT}" "${OUT_KIT}")
file(WRITE "${_KIT_STAMP}" "${_KIT_KEY}\n")
