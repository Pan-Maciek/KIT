#include "compiler/support.h"

TEST(front_raw_string_literal) {
  std::string out = run_output(R"KIT(
    fun main() {
      println("""
          Hello $name, ${price}
          path\to\n {x}
          """)
      println("""say "hi" now""")
      println(""""has """ inside"""")
      println("""  spaced  """)
      println(""" $x""".length)
    }
  )KIT");
  CHECK_EQ(out, "Hello $name, ${price}\n"
                "path\\to\\n {x}\n"
                "say \"hi\" now\n"
                "has \"\"\" inside\n"
                "  spaced  \n"
                "3\n");
}

TEST(front_raw_string_indentation) {
  std::string out = run_output(R"KIT(
    fun main() {
      val a = """
          indented
      base

      """
      println("[$a]")
      println("[" + """
        """ + "]")
      println("[" + """

        """ + "]")
      println("[" + """
x
""" + "]")
    }
  )KIT");
  CHECK_EQ(out, "[    indented\nbase\n]\n"
                "[]\n"
                "[]\n"
                "[x]\n");
}

TEST(front_raw_string_blank_lines) {
  // Blanks may follow the opening quotes. A blank line may be shorter than the
  // indentation (it is empty) or longer (the rest is kept).
  CHECK_EQ(run_output("fun main() {\n"
                      "  println(\"\"\"  \t\n"
                      "    a\n"
                      "\n"
                      "  \n"
                      "      \n"
                      "    b  \n"
                      "    \"\"\")\n"
                      "}\n"),
           "a\n\n\n  \nb  \n");
}

TEST(front_raw_string_templates) {
  std::string out = run_output(R"KIT(
    class P(val x: Int) {
      override fun toString(): String = $"""P($x)"""
    }
    fun main() {
      val name = "Bob"
      val price = 5
      println($"""
          Hello $name
          Total: ${price * 2}
          Cost: $5 and $$price $
          """)
      println($$"""
          { "$schema": "x", "name": "$$name", "total": $${price * 2} }
          """)
      println($$$"""$$name $$$name $$$$name""")
      println($"""user "$name" ok""")
      println($"""$name""" + $"""${P(1)}$price""")
      println($"""no holes {here}""")
      // Holes may span lines and hold other strings; their own lines need no
      // indentation, and an interpolated value keeps its line breaks as is.
      val two = "1\n2"
      println($"""
          ${
  if (price > 1) $"""<${"$name"}>""" else ""
          }$two
            ${price}
          end ${price}
          """)
    }
  )KIT");
  CHECK_EQ(out, "Hello Bob\nTotal: 10\nCost: $5 and $5 $\n"
                "{ \"$schema\": \"x\", \"name\": \"Bob\", \"total\": 10 }\n"
                "$$name Bob $Bob\n"
                "user \"Bob\" ok\n"
                "BobP(1)5\n"
                "no holes {here}\n"
                "<Bob>1\n2\n  5\nend 5\n");
}

TEST(front_raw_string_crlf) {
  CHECK_EQ(run_output("fun main() {\r\n  val n = 1\r\n  println($\"\"\"\r\n    a\r\n\r\n    $n\r\n    b\r\n    \"\"\")\r\n}\r\n"),
           "a\n\n1\nb\n");
}

TEST(front_raw_string_errors) {
  auto err = [](std::string_view body) { return compile_err("fun f() = " + std::string(body)); };
  const char* indent = "must start with the same whitespace";
  std::string text = err("\"\"\"\n    ok\n  left\n    \"\"\"");
  CHECK(contains(text, "t.k:3:1: error"));
  CHECK(contains(text, indent));
  // Tabs and spaces do not match, and a line that starts with a hole counts.
  CHECK(contains(err("\"\"\"\n\ta\n  \"\"\""), indent));
  CHECK(contains(err("\"\"\"\n\t\n  \"\"\""), indent));
  CHECK(contains(err("$\"\"\"\n${1}\n  \"\"\""), indent));
  text = err("$\"\"\"\n  ${1} a\n b\n  \"\"\"");
  CHECK(contains(text, "t.k:3:1: error"));

  CHECK(contains(err("\"\"\"text"), "unterminated raw string"));
  CHECK(contains(err("\"\"\"text\n\"\"\""), "unterminated raw string"));
  CHECK(contains(err("\"\"\"\ntext\n"), "unterminated raw string"));
  CHECK(contains(err("\"\"\"\n  text\"\"\""), "must be on their own line"));
  CHECK(contains(err("\"\"\"\n  a \"\"\" b\n  \"\"\""), "must be on their own line"));
  CHECK(contains(err("\"\"\"a\"\"\"\""), "too many quotes"));
  CHECK(contains(err("\"\"\"\n  a\n  \"\"\"\""), "too many quotes"));
  CHECK(contains(err("$\"hi\""), "needs three or more quotes"));
  CHECK(contains(err("$x"), "unexpected character '$'"));
  CHECK(contains(err("$\"\"\"$x\"\"\""), "unresolved reference 'x'"));
  CHECK(contains(err("$\"\"\"${1\n"), "unterminated"));
  CHECK(contains(err("\"\"\"\xff\"\"\""), "not valid UTF-8"));
}
