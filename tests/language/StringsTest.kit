// Ported from tests/compiler/strings.cpp: string literal runtime behaviour.

package language.strings

import kit.core.*
import kit.test.*

@Test
fun stringLengths() {
    assertThat("hello".length + "".length + "€".length).isEqualTo(5 + 0 + 3)
}

@Test
fun rawStringBlankLines() {
    assertThat(captureOutput {
  println("""  	
    a

  
      
    b  
    """)
    }).isEqualTo("a\n\n\n  \nb  \n")
}

@Test
fun rawStringCrlf() {
    assertThat(captureOutput {
  val n = 1
  println($"""
    a

    $n
    b
    """)
    }).isEqualTo("a\n\n1\nb\n")
}

@Test
fun rawStringIndentation() {
    assertThat(captureOutput {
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
    }).isEqualTo("[    indented\nbase\n]\n[]\n[]\n[x]\n")
}

@Test
fun rawStringLiteral() {
    assertThat(captureOutput {
  println("""
      Hello $name, ${price}
      path\to\n {x}
      """)
  println("""say "hi" now""")
  println(""""has """ inside"""")
  println("""  spaced  """)
  println(""" $x""".length)
    }).isEqualTo("Hello \$name, \${price}\npath\\to\\n {x}\nsay \"hi\" now\nhas \"\"\" inside\n  spaced  \n3\n")
}

class RawStringP(val x: Int) {
  override fun toString(): String = $"""P($x)"""
}

@Test
fun rawStringTemplates() {
    assertThat(captureOutput {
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
  println($"""$name""" + $"""${RawStringP(1)}$price""")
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
    }).isEqualTo("Hello Bob\nTotal: 10\nCost: \$5 and \$5 \$\n{ \"\$schema\": \"x\", \"name\": \"Bob\", \"total\": 10 }\n\$\$name Bob \$Bob\nuser \"Bob\" ok\nBobP(1)5\nno holes {here}\n<Bob>1\n2\n  5\nend 5\n")
}

@Test
fun stringEscapes() {
    assertThat(captureOutput {
  println("Hello, kit!")
  println("")
  println("a\tb\nc\\d\"e\'f\$g")
  println("\u0041\u00e9\u20ac\uD83D\uDE00")
  println("utf8: ąćęłńóśźż")
  println()
    }).isEqualTo("Hello, kit!\n\na\tb\nc\\d\"e'f\$g\nAé€😀\nutf8: ąćęłńóśźż\n\n")
}

class TemplateP(val x: Int) {
  override fun toString(): String = "P($x)"
  fun self() = "$this/${this.x}"
}
trait Base { override fun toString(): String = "base" }
class Sub : Base { override fun toString(): String = "sub" }
enum class Color { Red, Green }
trait Named { override fun toString(): String }
class N : Named { override fun toString(): String = "n" }
fun <T : Named> bounded(t: T) = "<$t>"
fun emptyString() = ""
fun evalInt(f: () -> Int) = f()

@Test
fun stringTemplates() {
    assertThat(captureOutput {
  val i = 42
  val b: Byte = -5
  println("i=$i l=${1234567890123L} d=${1.5} z=${i > 0} c=${'x'} b=$b")
  println("$i$i ${i + 1}$ $ 5$")
  println("\$i ${"in ${"ner $i"} \"q\""}")
  println("${emptyString()}${evalInt { val k = 2; k * 3 }}")
  val s: String? = null
  val p: TemplateP? = null
  val e: Color? = null
  println("$s $p $e ${null}")
  println("${TemplateP(1)} ${TemplateP(2).self()} ${Color.Green} ${Color.entries[0]}")
  val base: Base = Sub()
  println("$base ${bounded(N())}")
  var n = 0
  println("${n++} ${n++} $n ${if (n > 1) "big" else "small"}")
  println("${
    n +
    1
  }")
  println("ą $i ę")
    }).isEqualTo("i=42 l=1234567890123 d=1.5 z=true c=x b=-5\n4242 43\$ \$ 5\$\n\$i in ner 42 \"q\"\n6\nnull null null null\nP(1) P(2)/2 Green Red\nsub <n>\n0 1 2 big\n3\ną 42 ę\n")
}

