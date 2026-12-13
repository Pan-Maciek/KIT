; Comments
(line_comment) @comment
(block_comment) @comment
((block_comment) @comment.doc
  (#match? @comment.doc "^/\\*\\*"))

; Literals
(integer_literal) @number
(double_literal) @number.float
(boolean_literal) @boolean
(null_literal) @constant.builtin
(char_literal) @string
(string_literal) @string
(escape_sequence) @string.escape

; String interpolation
(interpolation
  "${" @punctuation.special
  "}" @punctuation.special)
(interpolation
  "$" @punctuation.special
  (simple_identifier) @variable)

; Annotations
(annotation
  "@" @attribute
  name: (simple_identifier) @attribute)

; Keywords
[
  "package"
  "import"
] @keyword.import

[
  "fun"
] @keyword.function

[
  "val"
  "var"
  "class"
  "interface"
  "object"
  "struct"
  "type"
  "typealias"
  "init"
] @keyword

[
  "if"
  "else"
  "when"
  "while"
  "do"
  "for"
  "try"
  "catch"
  "finally"
] @keyword.control

(break_expression) @keyword.control
(continue_expression) @keyword.control

[
  "return"
  "throw"
] @keyword.return

[
  "in"
  "!in"
  "is"
  "!is"
  "as"
  "as?"
  "typeof"
  "until"
  "downTo"
  "step"
  "shl"
  "shr"
  "ushr"
  "and"
  "or"
  "xor"
  "ref"
] @keyword.operator

(modifier) @keyword.modifier

(this_expression) @variable.special
(super_expression) @variable.special

; Types
(simple_user_type
  name: (simple_identifier) @type)

((simple_user_type
  name: (simple_identifier) @type.builtin)
  (#match? @type.builtin "^(Int|Long|Double|Float|Short|Byte|UByte|UShort|UInt|ULong|Boolean|Char|String|Unit|Nothing|Any|Array|ImmutableArray|ReadOnlyArray)$"))

(type_parameter
  name: (simple_identifier) @type)

(class_declaration
  name: (simple_identifier) @type)

(type_alias
  name: (simple_identifier) @type)

(enum_entry
  name: (simple_identifier) @constant)

; Declarations & Parameters
(function_declaration
  name: (simple_identifier) @function)

(parameter
  name: (simple_identifier) @variable.parameter)

(constructor_parameter
  name: (simple_identifier) @property)

(lambda_parameter
  name: (simple_identifier) @variable.parameter)

(variable_declaration
  name: (simple_identifier) @variable)

; Calls & Navigation
(call_expression
  function: (simple_identifier) @function)

(call_expression
  function: (navigation_expression
    member: (simple_identifier) @function.method))

((call_expression
  function: (simple_identifier) @function.builtin)
  (#match? @function.builtin "^(println|print|eprint|eprintln|arrayOf|arrayOfNulls|allocArray|defaultValue|hashOf|panic)$"))

(navigation_expression
  member: (simple_identifier) @property)

(callable_reference
  member: (simple_identifier) @function)

; Constants by naming convention (ALL_CAPS)
((simple_identifier) @constant
  (#match? @constant "^[A-Z][A-Z0-9_]*$"))

; Operators
[
  "+"
  "-"
  "*"
  "/"
  "%"
  "++"
  "--"
  "!"
  "&&"
  "||"
  "=="
  "!="
  "==="
  "!=="
  "<"
  "<="
  ">"
  ">="
  "="
  "+="
  "-="
  "*="
  "/="
  "%="
  ".."
  "..<"
  "?."
  "?:"
  "!!"
  "?"
  "->"
  "::"
] @operator

; Punctuation
[
  "("
  ")"
  "["
  "]"
  "{"
  "}"
] @punctuation.bracket

[
  ","
  "."
  ":"
  ";"
] @punctuation.delimiter
