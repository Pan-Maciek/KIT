(function_declaration
  body: (block) @function.inside) @function.around

(class_declaration
  body: (class_body) @class.inside) @class.around

(lambda_literal) @function.inside

(line_comment) @comment.around
(block_comment) @comment.around
