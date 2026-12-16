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
(raw_string_literal) @string
(escape_sequence) @string.escape

; String interpolation
(interpolation
  "${" @punctuation.special
  "}" @punctuation.special)
(interpolation
  "$" @punctuation.special
  variable: (simple_identifier) @variable)
(raw_interpolation
  "${" @punctuation.special
  "}" @punctuation.special)
(raw_interpolation
  "$" @punctuation.special)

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
  "trait"
  "object"
  "struct"
  "enum"
  "type"
  "error"
  "set"
  "constructor"
  "init"
  "get"
  "by"
  "ref"
] @keyword

[
  "if"
  "else"
  "when"
  "while"
  "do"
  "for"
  "try"
  "try?"
  "try!"
  "catch"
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
] @keyword.operator

(modifier) @keyword.modifier

(this_expression) @variable.special
(super_expression) @variable.special

; Types
(simple_user_type
  name: (simple_identifier) @type)

((simple_user_type
  name: (simple_identifier) @type.builtin)
  (#match? @type.builtin "^(Int|Long|UInt|ULong|Double|Byte|Short|UByte|UShort|Boolean|Char|String|Unit|Nothing|Any|Error|Exception|Array|ImmutableArray|ReadOnlyArray)$"))

(type_parameter
  name: (simple_identifier) @type)

(class_declaration
  name: (simple_identifier) @type)

(type_alias
  name: (simple_identifier) @type)

(error_set_declaration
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

(property_accessor
  parameter: (simple_identifier) @variable.parameter)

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
