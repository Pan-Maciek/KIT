// Tests for `.kimg` Resources section (kind 10) and Kit executable packager
// (`compiler/image/Resources.kit`, `compiler/image/Exe.kit`, `--package`).
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

#include "support/compile_helper.h"
#include "compiler/image_support.h"
#include "compiler/support.h"
#include "image/exe.h"
#include "image/image.h"
#include "vm/vm.h"

namespace fs = std::filesystem;
using namespace kit;

namespace {

struct TempDir {
  fs::path path;
  explicit TempDir(std::string_view tag) {
    path = fs::temp_directory_path() /
           std::format("kit-exe-test-{}-{}", static_cast<long>(::getpid()), tag);
    fs::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
};

void write_bytes(const fs::path& p, std::span<const uint8_t> data) {
  std::ofstream out(p, std::ios::binary);
  REQUIRE(out.good());
  out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
  REQUIRE(out.good());
}

struct ProcResult {
  int exit_code = -1;
  std::string stdout_text;
};

ProcResult run_exe(const fs::path& exe, const std::vector<std::string>& args) {
  int pipefd[2];
  REQUIRE(::pipe(pipefd) == 0);
  pid_t pid = ::fork();
  REQUIRE(pid >= 0);
  if (pid == 0) {
    ::close(pipefd[0]);
    ::dup2(pipefd[1], STDOUT_FILENO);
    ::dup2(pipefd[1], STDERR_FILENO);
    ::close(pipefd[1]);
    std::vector<char*> argv;
    std::string exe_str = exe.string();
    argv.push_back(exe_str.data());
    std::vector<std::string> copy = args;
    for (auto& a : copy) argv.push_back(a.data());
    argv.push_back(nullptr);
    ::execv(exe_str.c_str(), argv.data());
    ::_exit(127);
  }
  ::close(pipefd[1]);
  std::string out;
  char buf[4096];
  for (;;) {
    ssize_t n = ::read(pipefd[0], buf, sizeof buf);
    if (n <= 0) break;
    out.append(buf, static_cast<std::size_t>(n));
  }
  ::close(pipefd[0]);
  int status = 0;
  REQUIRE(::waitpid(pid, &status, 0) == pid);
  int rc = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
  return {rc, out};
}

}  // namespace

TEST(image_resources_roundtrip_and_determinism) {
  if (image_test::gc_stress_env()) return;
  std::vector<SourceFile> files = image_test::compiler_sources();
  files.push_back({"driver.kit", std::string(image_test::kHexDriver) + R"KIT(
fun checkBytesEq(a: ReadOnlyArray<UByte>, b: ReadOnlyArray<UByte>): Boolean {
    if (a.size != b.size) return false
    for (i in 0..<a.size) {
        if (a[i] != b[i]) return false
    }
    return true
}

fun testResources() {
    val d1 = "println(1)".toByteArray()
    val d2 = ByteBuffer()
    d2.put(0.toUByte())
    d2.put(1.toUByte())
    d2.put(255.toUByte())
    val d2Bytes = d2.toImmutableArray()
    val d3 = ByteBuffer().toImmutableArray()

    // Unsorted vs sorted input must produce identical bytes.
    val unsorted = ArrayList<ImgResource>()
    unsorted.add(ImgResource("z.txt", d3))
    unsorted.add(ImgResource("std/Core.kit", d1))
    unsorted.add(ImgResource("std.kimg", d2Bytes))
    unsorted.add(ImgResource("a.txt", d1))

    val sorted = ArrayList<ImgResource>()
    sorted.add(ImgResource("a.txt", d1))
    sorted.add(ImgResource("std.kimg", d2Bytes))
    sorted.add(ImgResource("std/Core.kit", d1))
    sorted.add(ImgResource("z.txt", d3))

    val enc1 = encodeResourcesSection(unsorted)
    val enc2 = encodeResourcesSection(sorted)
    if (!checkBytesEq(enc1, enc2)) { print("determinism failed"); return }

    val dec = decodeResourcesSection(enc1)
    if (dec == null) { print("decode failed"); return }
    if (dec.size() != 4) { print("count mismatch"); return }
    if (dec[0].name != "a.txt" || !checkBytesEq(dec[0].data, d1)) { print("entry 0 mismatch"); return }
    if (dec[1].name != "std.kimg" || !checkBytesEq(dec[1].data, d2Bytes)) { print("entry 1 mismatch"); return }
    if (dec[2].name != "std/Core.kit" || !checkBytesEq(dec[2].data, d1)) { print("entry 2 mismatch"); return }
    if (dec[3].name != "z.txt" || !checkBytesEq(dec[3].data, d3)) { print("entry 3 mismatch"); return }

    // Corrupt / truncated section must return null.
    val trunc = copyOfRange(enc1, 0, enc1.size - 1)
    if (decodeResourcesSection(trunc) != null) { print("truncated should fail"); return }

    // Build a minimal IrModule and attach Resources.
    val diags = Diagnostics()
    val prog = Program()
    val stdMod = prog.addModule("std", false)
    val appMod = prog.addModule("app", false)
    addSource("fun stub(): Int = 1\n".toByteArray(), "std/Stub.kit", stdMod, diags, prog)
    addSource("fun main(): Int = 42\n".toByteArray(), "app.kit", appMod, diags, prog)
    checkSources(prog, diags)
    val ir = lowerProgram(prog)

    val plainKimg = encodeImage(ir)
    val noRes = readImageResources(plainKimg)
    if (noRes == null) { print("noRes null"); return }
    if (!noRes.isEmpty()) { print("expected empty resources"); return }

    val withRes = encodeImage(ir, null, unsorted)
    try readImage(withRes) catch { else -> { print("readImage failed: ${ex.message}"); return } }
    val gotRes = readImageResources(withRes)
    if (gotRes == null) { print("readImageResources null"); return }
    if (gotRes.size() != 4) { print("gotRes count mismatch"); return }
    if (gotRes[1].name != "std.kimg" || !checkBytesEq(gotRes[1].data, d2Bytes)) { print("gotRes[1] mismatch"); return }

    print("OK:" + imageHex(withRes))
}
)KIT"});
  auto r = compile(files);
  if (!r.ok()) std::println(stderr, "{}", r.error_text);
  REQUIRE(r.ok());
  Vm vm(*r.module);
  std::string s;
  vm.capture_output = &s;
  auto out = vm.call("testResources", {});
  REQUIRE(out.has_value());
  if (!s.starts_with("OK:")) std::println(stderr, "driver output: {}", s);
  REQUIRE(s.starts_with("OK:"));
  std::vector<uint8_t> kimg = image_test::from_hex(std::string_view(s).substr(3));

  // C++ image::load must cleanly skip section 10 and run the module.
  auto loaded = image::load(kimg);
  if (!loaded) std::println(stderr, "load: {}", loaded.error());
  REQUIRE(loaded.has_value());
  Vm loaded_vm(*loaded);
  auto res = loaded_vm.call("main", {});
  REQUIRE(res.has_value());
  CHECK_EQ(res->as_i32(), 42);
}

TEST(image_exe_package_precompile_resources_and_run) {
  if (image_test::gc_stress_env()) return;
  TempDir dir("e2e");
  std::vector<SourceFile> fib_src = {{"examples/fib.kit", image_test::read_source("examples/fib.kit")}};
  auto fib_kimg = compile_kimg(fib_src);
  REQUIRE(fib_kimg.has_value());
  fs::path kimg_path = dir.path / "fib.kimg";
  write_bytes(kimg_path, *fib_kimg);

  fs::path kitrt_path = fs::path(KIT_BINARY_DIR) / "kitrt";
  fs::path std_kimg_path = fs::path(KIT_BINARY_DIR) / "std.kimg";
  fs::path std_io_path = fs::path(KIT_SOURCE_DIR) / "std/kit/io/IO.kit";
  REQUIRE(fs::exists(kitrt_path));
  REQUIRE(fs::exists(std_kimg_path));
  REQUIRE(fs::exists(std_io_path));

  fs::path pkg_exe = dir.path / "fib_pkg";
  auto kitc_res = run_kitc_compile({"--package",
                                    "--runtime", kitrt_path.string(),
                                    "--kimg", kimg_path.string(),
                                    "--resource", "std/kit/io/IO.kit=" + std_io_path.string(),
                                    "--resource", "std.kimg=" + std_kimg_path.string(),
                                    "--precompile",
                                    "-o", pkg_exe.string()});
  if (kitc_res.exit_code != 0) std::println(stderr, "{}", kitc_res.output);
  REQUIRE(kitc_res.exit_code == 0);

  // Verify C++ read_embedded_image, code_section, and load.
  auto embedded = image::read_embedded_image(pkg_exe.string());
  REQUIRE(embedded.has_value());
  REQUIRE(embedded->has_value());
  CHECK(!image::code_section(**embedded).empty());
  auto loaded = image::load(**embedded);
  REQUIRE(loaded.has_value());

  // Run the standalone packaged executable.
  auto run_res = run_exe(pkg_exe, {"10"});
  CHECK_EQ(run_res.exit_code, 0);
  CHECK_EQ(run_res.stdout_text, std::string("55\n"));

  // Code that another build of the runtime made is ignored, and the program compiled as it runs.
  auto exe = image::read_file_bytes(pkg_exe.string());
  REQUIRE(exe.has_value());
  const auto section = image::code_section(**embedded);
  const auto code_at = std::ranges::search(*exe, section.first(64)).begin() - exe->begin();
  CHECK_EQ(code_at % 4096, 0);  // so that it is used where it is mapped
  (*exe)[static_cast<std::size_t>(code_at) + 8] ^= 1;
  const fs::path stale = dir.path / "fib_stale";
  REQUIRE(image::write_file_atomic(stale.string(), *exe, 0755).has_value());
  auto stale_res = run_exe(stale, {"10"});
  CHECK_EQ(stale_res.exit_code, 0);
  CHECK_EQ(stale_res.stdout_text, std::string("55\n"));

  // Verify Kit's Exe.kit readers on the packaged executable.
  std::vector<SourceFile> files = image_test::compiler_sources();
  files.push_back({"driver.kit", "import kit.io.*; fun verifyExe() {\n"
                               "    val path = \"" + pkg_exe.string() + "\"\n"
                               "    val footer = try? ExeFooter.read(path)\n"
                               "    if (footer == null) { print(\"footer failed\"); return }\n"
                               "    val image = try? readEmbeddedImage(path)\n"
                               "    if (image == null) { print(\"img failed\"); return }\n"
                               "    val res = readImageResources(image)\n"
                               "    if (res == null) { print(\"res null\"); return }\n"
                               "    if (res.size() != 2) { print(\"res count\"); return }\n"
                               "    if (res[0].name != \"std.kimg\" || res[1].name != \"std/kit/io/IO.kit\") { print(\"res names\"); return }\n"
                               "    print(\"OK\")\n"
                               "}\n"});
  auto r = compile(files);
  if (!r.ok()) std::println(stderr, "{}", r.error_text);
  REQUIRE(r.ok());
  Vm vm(*r.module);
  std::string s;
  vm.capture_output = &s;
  auto out = vm.call("verifyExe", {});
  REQUIRE(out.has_value());
  CHECK_EQ(s, std::string("OK"));
}

TEST(image_exe_package_with_resources_keeps_code) {
  if (image_test::gc_stress_env()) return;
  TempDir dir("e2e-keep-code");
  std::vector<SourceFile> fib_src = {{"examples/fib.kit", image_test::read_source("examples/fib.kit")}};
  auto fib_kimg = compile_kimg(fib_src);
  REQUIRE(fib_kimg.has_value());
  fs::path kimg_path = dir.path / "fib.kimg";
  write_bytes(kimg_path, *fib_kimg);

  fs::path kitrt_path = fs::path(KIT_BINARY_DIR) / "kitrt";
  fs::path std_io_path = fs::path(KIT_SOURCE_DIR) / "std/kit/io/IO.kit";
  REQUIRE(fs::exists(kitrt_path));
  REQUIRE(fs::exists(std_io_path));

  // Precompile once to get an image with a Code section.
  fs::path precompiled = dir.path / "fib_pre";
  auto pre_res = run_kitc_compile({"--package",
                                   "--runtime", kitrt_path.string(),
                                   "--kimg", kimg_path.string(),
                                   "--precompile",
                                   "-o", precompiled.string()});
  if (pre_res.exit_code != 0) std::println(stderr, "{}", pre_res.output);
  REQUIRE(pre_res.exit_code == 0);
  auto embedded = image::read_embedded_image(precompiled.string());
  REQUIRE(embedded.has_value());
  REQUIRE(embedded->has_value());
  const auto original_code = image::code_section(**embedded);
  CHECK(!original_code.empty());
  fs::path pre_kimg_path = dir.path / "fib_pre.kimg";
  write_bytes(pre_kimg_path, **embedded);

  // Adding a resource without --precompile must keep the existing Code section.
  fs::path repackaged = dir.path / "fib_repack";
  auto res = run_kitc_compile({"--package",
                               "--runtime", kitrt_path.string(),
                               "--kimg", pre_kimg_path.string(),
                               "--resource", "std/kit/io/IO.kit=" + std_io_path.string(),
                               "-o", repackaged.string()});
  if (res.exit_code != 0) std::println(stderr, "{}", res.output);
  REQUIRE(res.exit_code == 0);
  auto embedded2 = image::read_embedded_image(repackaged.string());
  REQUIRE(embedded2.has_value());
  REQUIRE(embedded2->has_value());
  const auto kept_code = image::code_section(**embedded2);
  CHECK(!kept_code.empty());
  CHECK(std::equal(kept_code.begin(), kept_code.end(), original_code.begin(), original_code.end()));
  auto run_res = run_exe(repackaged, {"10"});
  CHECK_EQ(run_res.exit_code, 0);
  CHECK_EQ(run_res.stdout_text, std::string("55\n"));
}
