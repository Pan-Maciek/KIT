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

  std::string src = R"(
    fun main() {
      val dir = "@DIR@"
      val entries = listDirectory(dir)!!
      for (i in 0 until entries.size()) {
        val e = entries.get(i)
        println("${e.name} ${e.isDirectory} ${e.isFile}")
      }
      println("${isDirectory(dir + "/to-dir")} ${isFile(dir + "/to-file")} ${isFile(dir)} ${isFile(dir + "/none")}")
      println(listDirectory(dir + "/a.txt") == null)
      println(canonicalPath(dir + "/to-dir/../sub/./x") == canonicalPath(dir)!! + "/sub/x")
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
