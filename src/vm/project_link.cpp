#include "vm/project_link.h"

#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <vector>

#include "image/exe.h"
#include "image/image.h"

extern char** environ;

namespace kit {
namespace {

namespace fs = std::filesystem;
using Args = std::vector<std::string>;

Args unpack(std::string_view bytes) {
  Args result;
  while (!bytes.empty()) {
    auto end = bytes.find('\0');
    result.emplace_back(bytes.substr(0, end));
    if (end == bytes.npos) break;
    bytes.remove_prefix(end + 1);
  }
  return result;
}

// Never pass project paths or user arguments through a shell.
std::expected<int, std::string> spawn(Args args) {
  std::vector<char*> argv;
  for (auto& arg : args) argv.push_back(arg.data());
  argv.push_back(nullptr);
  pid_t pid;
  int err = posix_spawnp(&pid, argv.front(), nullptr, nullptr, argv.data(), environ);
  if (err) return std::unexpected(std::format("cannot start '{}': {}", args.front(), std::strerror(err)));
  int status;
  while (waitpid(pid, &status, 0) < 0) {
    if (errno != EINTR) return std::unexpected(std::format("waitpid failed: {}", std::strerror(errno)));
  }
  return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

struct Workspace {
  fs::path path;
  ~Workspace() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
};

// Preserve the compiler image and its resources. The child uses the ordinary
// build/run/test paths, with the project's symbols available even to precompile.
std::expected<void, std::string> attach_compiler(const fs::path& exe) {
  if (auto* env = std::getenv("KIT_IMAGE"); env && *env) return {};
  auto image = image::read_embedded_image(image::self_exe_path());
  if (!image) return std::unexpected(image.error());
  if (!*image) return std::unexpected("no embedded compiler image");
  const auto& bytes = **image;
  std::ofstream out(exe, std::ios::binary | std::ios::app);
  uint64_t size = fs::file_size(exe);
  uint64_t offset = (size + image::kImageAlign - 1) & ~(image::kImageAlign - 1);
  out << std::string(offset - size, '\0');
  out.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
  out.write(image::kExeMagic, 8);
  auto put = [&](uint64_t value, int width) {
    for (int i = 0; i < width; ++i) out.put(static_cast<char>(value >> (8 * i)));
  };
  put(offset, 8);
  put(bytes.size(), 8);
  put(image::kFormatVersion, 4);
  put(0, 4);
  put(image::fnv1a64(bytes), 8);
  out.close();
  if (!out) return std::unexpected("cannot append compiler image to temporary executable");
  return {};
}

// Use the host glibc loader with a private library search path. Do not
// propagate LLVM's dependencies to the compiler child or the user's program.
Args tool(const fs::path& llvm, const char* name) {
  return {"/lib64/ld-linux-x86-64.so.2", "--library-path", llvm / "lib", llvm / name};
}

const char* override_driver(const char* env) {
  auto* value = std::getenv(env);
  return value && *value ? value : nullptr;
}

}  // namespace

std::string run_linked_compiler(std::string_view source, std::string_view archives,
                                std::string_view program, std::string_view request) try {
  auto dir = fs::canonical(image::self_exe_path()).parent_path() / "kit-native";
  for (auto name : {"bundled.h", "kitrt.o", "libkitcore.a", "libkitnative.a", "libasmjit.a", "link.flags"}) {
    if (!fs::is_regular_file(dir / name)) return "missing runtime artifact: " + (dir / name).string();
  }
  auto libs = unpack(archives);
  for (auto& lib : libs) {
    if (lib.empty() || !fs::is_regular_file(lib)) return "missing static archive: " + lib;
    // A .a suffix alone also admits shared objects and linker scripts.
    std::ifstream archive(lib, std::ios::binary);
    char magic[8];
    if (!archive.read(magic, sizeof magic) ||
        (std::string_view(magic, 8) != "!<arch>\n" && std::string_view(magic, 8) != "!<thin>\n"))
      return "invalid static archive: " + lib;
    lib = fs::absolute(lib).string();
  }
  auto pattern = (fs::temp_directory_path() / "kit-link-XXXXXX").string();
  if (!mkdtemp(pattern.data())) return std::format("cannot create temporary directory: {}", std::strerror(errno));
  Workspace tmp{pattern};
  auto c = tmp.path / "symbols.c";
  auto obj = tmp.path / "symbols.o";
  auto exe = tmp.path / "kit";
  std::ofstream file(c);
  file << source;
  file.close();
  if (!file) return "cannot write generated binding table";
  std::string mode;
  if (!(std::ifstream(dir / "toolchain") >> mode) || (mode != "llvm" && mode != "host"))
    return "missing or invalid native toolchain configuration: " + (dir / "toolchain").string();
  const auto llvm = dir / "llvm";
  const auto sys = llvm / "sysroot";
  const auto* cc = override_driver("CC");
  const auto* cxx = override_driver("CXX");
  const bool bundled_cc = mode == "llvm" && !cc;
  const bool bundled_ld = mode == "llvm" && !cxx;
  Args compile = bundled_cc ? tool(llvm, "clang") : Args{cc ? cc : "cc"};
  if (bundled_cc)
    compile.insert(compile.end(), {"-ffreestanding", "-nostdinc", "-isystem", llvm / "include", "-fPIC"});
  compile.insert(compile.end(), {"-I", dir, "-c", c, "-o", obj});
#ifdef __APPLE__
  compile.insert(compile.end(), {"-arch", "x86_64"});
#endif
  auto compiled = spawn(compile);
  if (!compiled) return compiled.error();
  if (*compiled) return "failed to compile generated native bindings with " +
                        (bundled_cc ? (llvm / "clang").string() : compile.front());

  Args link = bundled_ld ? tool(llvm, "ld.lld") : Args{cxx ? cxx : "c++"};
  if (bundled_ld) {
    link.insert(link.end(), {"-pie", "--eh-frame-hdr", "--strip-debug", "-z", "relro", "-z", "now",
                             "--dynamic-linker", "/lib64/ld-linux-x86-64.so.2",
                             sys / "Scrt1.o", sys / "crti.o", sys / "crtbeginS.o"});
  }
  link.insert(link.end(), {"-o", exe, obj, dir / "kitrt.o", dir / "libkitcore.a",
                           dir / "libkitnative.a", dir / "libasmjit.a"});
  link.insert(link.end(), libs.begin(), libs.end());
  if (bundled_ld) {
    link.insert(link.end(), {sys / "libstdc++.a", sys / "libm.so.6", sys / "libgcc.a", sys / "libgcc_eh.a",
                             sys / "libc.so.6", sys / "libc_nonshared.a", "--as-needed",
                             sys / "ld-linux-x86-64.so.2", sys / "crtendS.o", sys / "crtn.o"});
  } else {
    std::ifstream flags(dir / "link.flags");
    for (std::string flag; std::getline(flags, flag);)
      if (!flag.empty()) link.push_back(flag);
    if (!flags.eof()) return "cannot read runtime link.flags";
  }
  auto ld = spawn(link);
  if (!ld) return ld.error();
  if (*ld) return "failed to link project static libraries with " +
                  (bundled_ld ? (llvm / "ld.lld").string() : link.front());
  if (auto result = attach_compiler(exe); !result) return result.error();
  // Keep the compiled image and operation metadata private to this invocation.
  // Neither project sources nor potentially large test lists go through argv.
  auto kimg = tmp.path / "program.kimg";
  auto json = tmp.path / "request.json";
  auto write = [](const fs::path& path, std::string_view data) {
    std::ofstream out(path, std::ios::binary);
    out << data;
    out.close();
    return out.good();
  };
  if (!write(kimg, program) || !write(json, request)) return "cannot write native project handoff";
  auto rc = spawn({exe, "--resume-native", kimg, json});
  return rc ? std::to_string(*rc) : rc.error();
} catch (const fs::filesystem_error& e) {
  return e.what();
}

}  // namespace kit
