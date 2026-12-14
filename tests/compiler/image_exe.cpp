// Tests for `.kimg` Resources section (kind 10) and Kit executable packager
// (`compiler/image/Resources.k`, `compiler/image/Exe.k`, `--package`).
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

std::vector<uint8_t> read_bytes(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  REQUIRE(in.good());
  return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

struct KitcResult {
  int exit_code = 0;
  std::string output;
};

Vm& shared_kitc_vm() {
  static auto* vm = [] {
    HeapOptions heap_options;
    heap_options.initial_size = std::size_t{64} << 20;
    heap_options.stress_from_env = false;
    JitOptions jit_options = JitOptions::from_env();
    jit_options.log = false;
    return new Vm(kitc_module(), heap_options, std::move(jit_options));
  }();
  return *vm;
}

KitcResult run_kitc(const std::vector<std::string>& args) {
  const Module& kitc = kitc_module();
  const Function* fn = kitc.find(kitc.entry_name());
  REQUIRE(fn != nullptr);
  Vm& vm = shared_kitc_vm();
  vm.clear_exit_code();
  std::string out;
  vm.capture_output = &out;
  vm.capture_stderr = &out;

  std::expected<Value, std::string> r;
  {
    HandleScope scope(vm.heap());
    ArrayObject* raw =
        vm.heap().alloc_array(vm.types().string_array_mt(), static_cast<uint32_t>(args.size()));
    REQUIRE(raw != nullptr);
    Handle<ArrayObject> arr(vm.heap(), raw);
    for (std::size_t i = 0; i < args.size(); ++i) {
      StringObject* str = vm.heap().alloc_string(vm.types().string_mt(), args[i]);
      REQUIRE(str != nullptr);
      vm.heap().store_ref(arr.get(), arr->data() + 8 * i, str);
    }
    Value v{fn->regs[0].type, reinterpret_cast<uint64_t>(arr.get())};
    r = vm.call(kitc.entry_name(), std::span(&v, 1));
  }
  vm.capture_output = nullptr;
  vm.capture_stderr = nullptr;
  if (!r) {
    out += r.error();
    return {1, out};
  }
  int rc = vm.exit_code().value_or(0);
  vm.clear_exit_code();
  return {rc, out};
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
  std::vector<SourceFile> files = image_test::compiler_sources();
  files.push_back({"driver.k", std::string(image_test::kHexDriver) + R"KIT(
fun checkBytesEq(a: ReadOnlyArray<UByte>, b: ReadOnlyArray<UByte>): Boolean {
    if (a.size != b.size) return false
    for (i in 0 until a.size) {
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
    unsorted.add(ImgResource("std/Core.k", d1))
    unsorted.add(ImgResource("std.kimg", d2Bytes))
    unsorted.add(ImgResource("a.txt", d1))

    val sorted = ArrayList<ImgResource>()
    sorted.add(ImgResource("a.txt", d1))
    sorted.add(ImgResource("std.kimg", d2Bytes))
    sorted.add(ImgResource("std/Core.k", d1))
    sorted.add(ImgResource("z.txt", d3))

    val enc1 = encodeResourcesSection(unsorted)
    val enc2 = encodeResourcesSection(sorted)
    if (!checkBytesEq(enc1, enc2)) { print("determinism failed"); return }

    val dec = decodeResourcesSection(enc1)
    if (dec == null) { print("decode failed"); return }
    if (dec.size() != 4) { print("count mismatch"); return }
    if (dec[0].name != "a.txt" || !checkBytesEq(dec[0].data, d1)) { print("entry 0 mismatch"); return }
    if (dec[1].name != "std.kimg" || !checkBytesEq(dec[1].data, d2Bytes)) { print("entry 1 mismatch"); return }
    if (dec[2].name != "std/Core.k" || !checkBytesEq(dec[2].data, d1)) { print("entry 2 mismatch"); return }
    if (dec[3].name != "z.txt" || !checkBytesEq(dec[3].data, d3)) { print("entry 3 mismatch"); return }

    // Corrupt / truncated section must return null.
    val trunc = copyOfRange(enc1, 0, enc1.size - 1)
    if (decodeResourcesSection(trunc) != null) { print("truncated should fail"); return }

    // Build a minimal IrModule and attach Resources.
    val diags = Diagnostics()
    val prog = Program()
    val stdMod = prog.addModule("std", false)
    val appMod = prog.addModule("app", false)
    addSource("fun stub(): Int = 1\n".toByteArray(), "std/Stub.k", stdMod, diags, prog)
    addSource("fun main(): Int = 42\n".toByteArray(), "app.k", appMod, diags, prog)
    checkSources(prog, diags)
    val ir = lowerProgram(prog)

    val plainKimg = encodeImage(ir)
    val noRes = readImageResources(plainKimg)
    if (noRes == null) { print("noRes null"); return }
    if (!noRes.isEmpty()) { print("expected empty resources"); return }

    val withRes = encodeImage(ir, null, unsorted)
    val readImg = readImage(withRes)
    if (readImg.image == null) { print("readImage failed: ${readImg.error!!}"); return }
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

  // C++ image::load_verified must cleanly skip section 10 and run the module.
  auto loaded = image::load_verified(kimg);
  if (!loaded) std::println(stderr, "load_verified: {}", loaded.error());
  REQUIRE(loaded.has_value());
  Vm loaded_vm(*loaded);
  auto res = loaded_vm.call("main", {});
  REQUIRE(res.has_value());
  CHECK_EQ(res->as_i32(), 42);
}

TEST(image_exe_kit_cpp_parity) {
  TempDir dir("parity");
  std::vector<SourceFile> fib_src = {{"examples/fib.k", image_test::read_source("examples/fib.k")}};
  auto fib_kimg = compile_kimg(fib_src);
  REQUIRE(fib_kimg.has_value());
  fs::path kimg_path = dir.path / "fib.kimg";
  write_bytes(kimg_path, *fib_kimg);

  fs::path kitrt_path = fs::path(KIT_BINARY_DIR) / "kitrt";
  REQUIRE(fs::exists(kitrt_path));
  std::vector<uint8_t> runtime_bytes = read_bytes(kitrt_path);

  fs::path cpp_exe = dir.path / "fib_cpp";
  auto cpp_res = image::write_executable(runtime_bytes, *fib_kimg, cpp_exe.string());
  REQUIRE(cpp_res.has_value());

  fs::path kit_exe = dir.path / "fib_kit";
  auto kitc_res = run_kitc({"--package", "--runtime", kitrt_path.string(), "--kimg", kimg_path.string(),
                            "-o", kit_exe.string()});
  if (kitc_res.exit_code != 0) std::println(stderr, "{}", kitc_res.output);
  REQUIRE(kitc_res.exit_code == 0);

  CHECK(read_bytes(kit_exe) == read_bytes(cpp_exe));
}

TEST(image_exe_package_precompile_resources_and_run) {
  TempDir dir("e2e");
  std::vector<SourceFile> fib_src = {{"examples/fib.k", image_test::read_source("examples/fib.k")}};
  auto fib_kimg = compile_kimg(fib_src);
  REQUIRE(fib_kimg.has_value());
  fs::path kimg_path = dir.path / "fib.kimg";
  write_bytes(kimg_path, *fib_kimg);

  fs::path kitrt_path = fs::path(KIT_BINARY_DIR) / "kitrt";
  fs::path std_kimg_path = fs::path(KIT_BINARY_DIR) / "std.kimg";
  fs::path std_io_path = fs::path(KIT_SOURCE_DIR) / "std" / "IO.k";
  REQUIRE(fs::exists(kitrt_path));
  REQUIRE(fs::exists(std_kimg_path));
  REQUIRE(fs::exists(std_io_path));

  fs::path pkg_exe = dir.path / "fib_pkg";
  auto kitc_res = run_kitc({"--package",
                            "--runtime", kitrt_path.string(),
                            "--kimg", kimg_path.string(),
                            "--resource", "std/IO.k=" + std_io_path.string(),
                            "--resource", "std.kimg=" + std_kimg_path.string(),
                            "--precompile",
                            "-o", pkg_exe.string()});
  if (kitc_res.exit_code != 0) std::println(stderr, "{}", kitc_res.output);
  REQUIRE(kitc_res.exit_code == 0);

  // Verify C++ read_embedded_image, code_section, and load_verified.
  auto embedded = image::read_embedded_image(pkg_exe.string());
  REQUIRE(embedded.has_value());
  REQUIRE(embedded->has_value());
  CHECK(!image::code_section(**embedded).empty());
  auto loaded = image::load_verified(**embedded);
  REQUIRE(loaded.has_value());

  // Run the standalone packaged executable.
  auto run_res = run_exe(pkg_exe, {"10"});
  CHECK_EQ(run_res.exit_code, 0);
  CHECK_EQ(run_res.stdout_text, std::string("55\n"));

  // Verify Kit's Exe.k readers on the packaged executable.
  std::vector<SourceFile> files = image_test::compiler_sources();
  files.push_back({"driver.k", "fun verifyExe() {\n"
                               "    val path = \"" + pkg_exe.string() + "\"\n"
                               "    val fRes = readExeFooter(path)\n"
                               "    if (fRes.error != null || fRes.footer == null) { print(\"footer failed\"); return }\n"
                               "    val imgRes = readEmbeddedImage(path)\n"
                               "    if (imgRes.error != null || imgRes.bytes == null) { print(\"img failed\"); return }\n"
                               "    val res = readImageResources(imgRes.bytes!!)\n"
                               "    if (res == null) { print(\"res null\"); return }\n"
                               "    if (res.size() != 2) { print(\"res count\"); return }\n"
                               "    if (res[0].name != \"std.kimg\" || res[1].name != \"std/IO.k\") { print(\"res names\"); return }\n"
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
