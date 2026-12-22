# Selects the JIT sources and defines for the target (os, arch). Sets
# KIT_TARGET_OS, KIT_TARGET_ARCH, KIT_JIT_TARGET, KIT_JIT_SOURCES and
# KIT_JIT_COMPILE_DEFS. Include after project().
#
# Layout under src/jit: share/ (portable), os/<os>/, cpu/<arch>/, and
# os_cpu/<os_arch>/ (sysv_x64/ is what the x64 POSIX targets share).

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(KIT_TARGET_OS linux)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
  set(KIT_TARGET_OS macos)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Windows")
  set(KIT_TARGET_OS windows)
else()
  message(FATAL_ERROR "Unsupported JIT target OS '${CMAKE_SYSTEM_NAME}'.")
endif()

# On Apple platforms CMAKE_OSX_ARCHITECTURES, not the host processor, says what is
# built (an x86_64 build on Apple silicon runs under Rosetta 2).
if(APPLE AND CMAKE_OSX_ARCHITECTURES)
  list(LENGTH CMAKE_OSX_ARCHITECTURES kit_arch_count)
  if(kit_arch_count GREATER 1)
    message(FATAL_ERROR "The JIT supports one target architecture per build, got CMAKE_OSX_ARCHITECTURES='${CMAKE_OSX_ARCHITECTURES}'.")
  endif()
  set(kit_processor "${CMAKE_OSX_ARCHITECTURES}")
else()
  set(kit_processor "${CMAKE_SYSTEM_PROCESSOR}")
endif()

if(kit_processor MATCHES "^(x86_64|AMD64|amd64)$")
  set(KIT_TARGET_ARCH x64)
elseif(kit_processor MATCHES "^(arm64|aarch64|ARM64)$")
  set(KIT_TARGET_ARCH arm64)
else()
  message(FATAL_ERROR "Unsupported JIT target architecture '${kit_processor}'.")
endif()

set(KIT_JIT_TARGET "${KIT_TARGET_OS}_${KIT_TARGET_ARCH}")
if(NOT KIT_JIT_TARGET MATCHES "^(linux_x64|macos_x64)$")
  message(FATAL_ERROR "Unsupported JIT target '${KIT_JIT_TARGET}'. Supported targets: linux_x64, macos_x64.")
endif()

set(KIT_JIT_SOURCES
  src/jit/jit.cpp
  src/jit/inliner.cpp
  src/jit/ssa.cpp
  src/jit/share/analysis.cpp
  src/jit/share/exceptions.cpp
  src/jit/share/kit_jit.cpp
  src/jit/share/host.cpp
  src/jit/share/lifecycle.cpp
  src/jit/share/saved_code.cpp
  src/jit/share/runtime_helpers.cpp
)
set(KIT_JIT_COMPILE_DEFS)

if(KIT_TARGET_OS STREQUAL "linux")
  list(APPEND KIT_JIT_SOURCES
    src/jit/os/posix/os_posix.cpp
    src/jit/os/linux/os_linux.cpp)
  list(APPEND KIT_JIT_COMPILE_DEFS KIT_TARGET_OS_LINUX=1 KIT_TARGET_OS_POSIX=1)
elseif(KIT_TARGET_OS STREQUAL "macos")
  list(APPEND KIT_JIT_SOURCES
    src/jit/os/posix/os_posix.cpp
    src/jit/os/macos/os_macos.cpp)
  list(APPEND KIT_JIT_COMPILE_DEFS KIT_TARGET_OS_MACOS=1 KIT_TARGET_OS_POSIX=1)
endif()

if(KIT_TARGET_ARCH STREQUAL "x64")
  list(APPEND KIT_JIT_SOURCES
    src/jit/cpu/x64/backend_x64.cpp
    src/jit/cpu/x64/body_compiler.cpp
    src/jit/cpu/x64/registers.cpp
    src/jit/cpu/x64/frames.cpp
    src/jit/cpu/x64/calls.cpp
    src/jit/cpu/x64/arithmetic.cpp
    src/jit/cpu/x64/branches.cpp
    src/jit/cpu/x64/heap.cpp
    src/jit/cpu/x64/wide.cpp
    src/jit/cpu/x64/dispatch.cpp)
  list(APPEND KIT_JIT_COMPILE_DEFS KIT_TARGET_ARCH_X64=1)
endif()

if(KIT_JIT_TARGET STREQUAL "linux_x64")
  list(APPEND KIT_JIT_SOURCES
    src/jit/os_cpu/sysv_x64/stubs_sysv_x64.cpp
    src/jit/os_cpu/linux_x64/stubs_linux_x64.cpp)
elseif(KIT_JIT_TARGET STREQUAL "macos_x64")
  list(APPEND KIT_JIT_SOURCES
    src/jit/os_cpu/sysv_x64/stubs_sysv_x64.cpp
    src/jit/os_cpu/macos_x64/stubs_macos_x64.cpp)
endif()
