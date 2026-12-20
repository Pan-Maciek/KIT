#pragma once

// The JIT target, as picked by cmake/jit_platform.cmake, checked against what the
// compiler builds for. Platform files start with one of the KIT_JIT_REQUIRE_*
// guards, before their system includes.

#if defined(KIT_TARGET_OS_LINUX) + defined(KIT_TARGET_OS_MACOS) + defined(KIT_TARGET_OS_WINDOWS) != 1
#error "exactly one KIT_TARGET_OS_* must be defined (cmake/jit_platform.cmake)"
#endif
#if defined(KIT_TARGET_ARCH_X64) + defined(KIT_TARGET_ARCH_ARM64) != 1
#error "exactly one KIT_TARGET_ARCH_* must be defined (cmake/jit_platform.cmake)"
#endif

#if defined(KIT_TARGET_OS_LINUX) && !defined(__linux__)
#error "KIT_TARGET_OS_LINUX does not match the compiler's target OS"
#endif
#if defined(KIT_TARGET_OS_MACOS) && !defined(__APPLE__)
#error "KIT_TARGET_OS_MACOS does not match the compiler's target OS"
#endif
#if defined(KIT_TARGET_OS_WINDOWS) && !defined(_WIN32)
#error "KIT_TARGET_OS_WINDOWS does not match the compiler's target OS"
#endif
#if defined(KIT_TARGET_ARCH_X64) && !defined(__x86_64__) && !defined(_M_X64)
#error "KIT_TARGET_ARCH_X64 does not match the compiler's target architecture"
#endif
#if defined(KIT_TARGET_ARCH_ARM64) && !defined(__aarch64__) && !defined(_M_ARM64)
#error "KIT_TARGET_ARCH_ARM64 does not match the compiler's target architecture"
#endif

#if defined(KIT_TARGET_OS_POSIX)
#define KIT_JIT_REQUIRE_OS_POSIX static_assert(true, "")
#else
#define KIT_JIT_REQUIRE_OS_POSIX static_assert(false, "this file is only for POSIX JIT targets")
#endif

#if defined(KIT_TARGET_OS_LINUX)
#define KIT_JIT_REQUIRE_OS_LINUX static_assert(true, "")
#else
#define KIT_JIT_REQUIRE_OS_LINUX static_assert(false, "this file is only for Linux JIT targets")
#endif

#if defined(KIT_TARGET_OS_MACOS)
#define KIT_JIT_REQUIRE_OS_MACOS static_assert(true, "")
#else
#define KIT_JIT_REQUIRE_OS_MACOS static_assert(false, "this file is only for macOS JIT targets")
#endif

#if defined(KIT_TARGET_ARCH_X64)
#define KIT_JIT_REQUIRE_ARCH_X64 static_assert(true, "")
#else
#define KIT_JIT_REQUIRE_ARCH_X64 static_assert(false, "this file is only for x64 JIT targets")
#endif

#if defined(KIT_TARGET_OS_POSIX) && defined(KIT_TARGET_ARCH_X64)
#define KIT_JIT_REQUIRE_OS_CPU_SYSV_X64 static_assert(true, "")
#else
#define KIT_JIT_REQUIRE_OS_CPU_SYSV_X64 static_assert(false, "this file is only for System V x64 JIT targets")
#endif

#if defined(KIT_TARGET_OS_LINUX) && defined(KIT_TARGET_ARCH_X64)
#define KIT_JIT_REQUIRE_OS_CPU_LINUX_X64 static_assert(true, "")
#else
#define KIT_JIT_REQUIRE_OS_CPU_LINUX_X64 static_assert(false, "this file is only for the linux_x64 JIT target")
#endif

#if defined(KIT_TARGET_OS_MACOS) && defined(KIT_TARGET_ARCH_X64)
#define KIT_JIT_REQUIRE_OS_CPU_MACOS_X64 static_assert(true, "")
#else
#define KIT_JIT_REQUIRE_OS_CPU_MACOS_X64 static_assert(false, "this file is only for the macos_x64 JIT target")
#endif
// AddressSanitizer detection for the stack-switching paths (GCC and Clang).
#if defined(__SANITIZE_ADDRESS__)
#define KIT_JIT_ASAN 1
#endif
#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define KIT_JIT_ASAN 1
#endif
#endif
