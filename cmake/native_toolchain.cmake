# The packaged link recipe targets the standard Linux x86-64 glibc build.
# Sanitizer and shared-runtime builds need the original compiler driver's flags.
set(kit_can_bundle OFF)
if(KIT_TARGET_OS STREQUAL "linux" AND KIT_STATIC_RUNTIME AND NOT KIT_SANITIZE
   AND EXISTS "/lib64/ld-linux-x86-64.so.2" AND NOT CMAKE_CROSSCOMPILING)
  find_program(KIT_CLANG NAMES clang clang-22 clang-21 clang-20 clang-19 clang-18)
  find_program(KIT_LLD NAMES ld.lld ld.lld-22 ld.lld-21 ld.lld-20 ld.lld-19 ld.lld-18)
  if(KIT_CLANG AND KIT_LLD)
    set(kit_can_bundle ON)
  endif()
endif()
option(KIT_BUNDLE_LLVM "Stage Clang, LLD and native link inputs beside kit" ${kit_can_bundle})
if(KIT_BUNDLE_LLVM)
  if(NOT kit_can_bundle)
    message(FATAL_ERROR "KIT_BUNDLE_LLVM requires Clang and ld.lld on a native Linux glibc static-runtime build without sanitizers")
  endif()
  set(llvm_dir "${KIT_LINK_DIR}/llvm")
  add_custom_command(OUTPUT "${llvm_dir}/ready"
    COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/tools/stage-llvm.sh" "${llvm_dir}"
            "${KIT_CLANG}" "${KIT_LLD}" "${CMAKE_CXX_COMPILER}"
    DEPENDS tools/stage-llvm.sh "${KIT_CLANG}" "${KIT_LLD}" "${CMAKE_CXX_COMPILER}"
    COMMENT "Staging Clang, LLD and native link inputs" VERBATIM)
  add_custom_target(kit_llvm DEPENDS "${llvm_dir}/ready")
  add_dependencies(kit_link_files kit_llvm)
endif()
file(GENERATE OUTPUT "${KIT_LINK_DIR}/toolchain" CONTENT "$<IF:$<BOOL:${KIT_BUNDLE_LLVM}>,llvm,host>\n")
