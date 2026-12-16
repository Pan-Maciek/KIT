#include "compiler/support.h"

TEST(front_directory_natives) {
  namespace fs = std::filesystem;
  std::string tmpl = (fs::temp_directory_path() / "kit-dir-test-XXXXXX").string();
  REQUIRE(mkdtemp(tmpl.data()) != nullptr);
  fs::path dir = tmpl;
  fs::create_directories(dir / "sub");
  std::ofstream(dir / "b.txt") << "b";
  std::ofstream(dir / "a.txt") << "a";
  fs::create_directory_symlink("sub", dir / "to-dir");
  fs::create_symlink("a.txt", dir / "to-file");
  fs::create_symlink("nowhere", dir / "dangling");

  std::string src = R"(import kit.io.*;
    fun main() {
      val dir = "@DIR@"
      val entries = try! listDirectory(dir)
      for (i in 0 until entries.size()) {
        val e = entries.get(i)
        println("${e.name} ${e.isDirectory} ${e.isFile}")
      }
      println("${isDirectory(dir + "/to-dir")} ${isFile(dir + "/to-file")} ${isFile(dir)} ${isFile(dir + "/none")}")
      println((try? listDirectory(dir + "/a.txt")) == null)
      println(try! canonicalPath(dir + "/to-dir/../sub/./x") == try! canonicalPath(dir) + "/sub/x")
    }
  )";
  src.replace(src.find("@DIR@"), 5, dir.string());
  std::string out = run_output(src);
  fs::remove_all(dir);
  CHECK_EQ(out, std::string("a.txt false true\n"
                            "b.txt false true\n"
                            "dangling false false\n"
                            "sub true false\n"
                            "to-dir false false\n"
                            "to-file false true\n"
                            "true true false false\n"
                            "true\n"
                            "true\n"));
}

// std/kit/io/IO.k reports failures as typed errors, taken from the errno of the native.
TEST(front_io_errors) {
  namespace fs = std::filesystem;
  std::string tmpl = (fs::temp_directory_path() / "kit-io-test-XXXXXX").string();
  REQUIRE(mkdtemp(tmpl.data()) != nullptr);
  fs::path dir = tmpl;
  std::ofstream(dir / "a.txt") << "caf\xc3\xa9";
  std::ofstream(dir / "bad.bin", std::ios::binary) << "\xff\xfe";
  std::ofstream(dir / "locked.txt") << "x";
  bool can_lock = ::geteuid() != 0;
  if (can_lock) fs::permissions(dir / "locked.txt", fs::perms::none);

  std::string src = R"KIT(import kit.core.*; import kit.io.*;
    fun kind(e: IoError): String = when (e) {
      is NotFound -> "NotFound"
      is PermissionDenied -> "PermissionDenied"
      is IsDirectory -> "IsDirectory"
      is NotDirectory -> "NotDirectory"
      is InvalidUtf8 -> "InvalidUtf8"
      is IoFailure -> "IoFailure(${e.path}: ${e.message})"
    }
    fun readKind(path: String): String {
      val text = try readFileText(path) catch { else -> return kind(ex) }
      return "ok:$text"
    }
    fun bytesKind(path: String): String {
      val data = try readFileBytes(path) catch { else -> return kind(ex) }
      return "bytes:${data.size}"
    }
    fun writeKind(path: String, text: String): String {
      try writeFile(path, text) catch { else -> return kind(ex) }
      return "written"
    }
    fun listKind(path: String): String {
      val entries = try listDirectory(path) catch { else -> return kind(ex) }
      return "entries:${entries.size()}"
    }
    fun canonKind(path: String): String {
      val c = try canonicalPath(path) catch { else -> return kind(ex) }
      return if (c.startsWith("/")) "absolute" else "relative"
    }
    fun main() {
      val dir = "@DIR@"
      println(readKind(dir + "/a.txt"))
      println(readKind(dir + "/missing.txt"))
      println(readKind(dir))
      println(readKind(dir + "/a.txt/inside"))
      println(readKind(dir + "/bad.bin"))
      println(bytesKind(dir + "/bad.bin"))
      println(bytesKind(dir))
      println(if (@LOCK@) readKind(dir + "/locked.txt") else "PermissionDenied")
      println(readKind("/dev/null"))

      println(writeKind(dir + "/out.txt", "hello"))
      println(readKind(dir + "/out.txt"))
      println(writeKind(dir + "/nodir/out.txt", "x"))
      println(writeKind(dir, "x"))
      println(writeKind(dir + "/a.txt/out.txt", "x"))
      println(if (@LOCK@) writeKind(dir + "/locked.txt", "x") else "PermissionDenied")
      val raw = arrayOf<UByte>(1u, 2u, 3u)
      try writeFile(dir + "/raw.bin", raw) catch { else -> println("write failed") }
      println(bytesKind(dir + "/raw.bin"))

      println(listKind(dir))
      println(listKind(dir + "/a.txt"))
      println(listKind(dir + "/missing"))
      println(canonKind(dir + "/./a.txt"))
      println(canonKind(dir + "/a.txt/inside"))

      val f = File(dir + "/file.txt")
      try f.writeText("via File") catch { else -> println("writeText failed") }
      println((try? f.readText()) == "via File")
      try f.writeBytes("bytes".toByteArray()) catch { else -> println("writeBytes failed") }
      println((try! f.readBytes()).size)
      println((try? File(dir + "/missing").readText()) == null)
      println(try File(dir + "/missing").readText() catch { is NotFound -> "fallback"; else -> "other" })
      println((try? File(dir + "/missing").readBytes() ?: "none".toByteArray()).size)
      val fallback = try? readFileText(dir + "/missing") ?: "default"
      println(fallback)
      println(try? readFileText(dir + "/bad.bin") ?: "not utf-8")
    }
  )KIT";
  src.replace(src.find("@DIR@"), 5, dir.string());
  while (src.find("@LOCK@") != std::string::npos) src.replace(src.find("@LOCK@"), 6, can_lock ? "true" : "false");
  std::string out = run_output(src);
  if (can_lock) fs::permissions(dir / "locked.txt", fs::perms::owner_all);
  fs::remove_all(dir);
  CHECK_EQ(out, std::string("ok:café\n"
                            "NotFound\n"
                            "IsDirectory\n"
                            "NotDirectory\n"
                            "InvalidUtf8\n"
                            "bytes:2\n"
                            "IsDirectory\n"
                            "PermissionDenied\n"
                            "IoFailure(/dev/null: Invalid argument)\n"
                            "written\n"
                            "ok:hello\n"
                            "NotFound\n"
                            "IsDirectory\n"
                            "NotDirectory\n"
                            "PermissionDenied\n"
                            "bytes:3\n"
                            "entries:5\n"
                            "NotDirectory\n"
                            "NotFound\n"
                            "absolute\n"
                            "absolute\n"
                            "true\n"
                            "5\n"
                            "true\n"
                            "fallback\n"
                            "4\n"
                            "default\n"
                            "not utf-8\n"));
}
