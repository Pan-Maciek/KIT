/// <reference types="tree-sitter-cli/dsl" />

const PREC = {
  COMMENT: 0,
  ASSIGNMENT: 1,
  ELVIS: 2,
  OR: 3,
  AND: 4,
  IN: 5,
  EQUALITY: 6,
  COMPARISON: 7,
  BITWISE: 8,
  RANGE: 9,
  ADDITIVE: 10,
  MULTIPLICATIVE: 11,
  TYPE_CHECK: 12,
  PREFIX: 13,
  POSTFIX: 14,
  CALL: 15,
  NAVIGATION: 16,
  PRIMARY: 17,
};

module.exports = grammar({
  name: 'kit',

  extras: ($) => [
    /\s+/,
    $.line_comment,
    $.block_comment,
  ],

  externals: ($) => [
    $.block_comment,
    $._when_end,
  ],

  word: ($) => $.identifier,

  conflicts: ($) => [
    [$.simple_user_type, $._primary_expression],
    [$.lambda_literal, $.block],
    [$.function_type_parameter, $.tuple_type_element],
    [$.function_type_parameter, $.parenthesized_type],
    [$.binary_expression, $.call_expression],
    [$.binary_expression, $.unary_expression, $.call_expression],
    [$.error_set_type, $.lambda_literal],
    [$._primary_expression, $.lambda_parameter],
    [$.simple_user_type, $._primary_expression, $.lambda_parameter],
  ],

  rules: {
    source_file: ($) => seq(
      optional($.package_header),
      repeat($.import_header),
      repeat($._statement),
    ),

    // -------------------------------------------------------------------------
    // Comments
    // -------------------------------------------------------------------------

    line_comment: (_) => token(prec(PREC.COMMENT, seq('//', /[^\r\n]*/))),

    // -------------------------------------------------------------------------
    // Package & Imports
    // -------------------------------------------------------------------------

    package_header: ($) => prec.right(seq(
      'package',
      field('name', $.qualified_identifier),
      optional(';'),
    )),

    import_header: ($) => prec.right(seq(
      'import',
      field('path', choice($.qualified_identifier, $.wildcard_import)),
      optional(seq('as', field('alias', $.simple_identifier))),
      optional(';'),
    )),

    wildcard_import: ($) => seq(
      $.simple_identifier,
      repeat(seq('.', $.simple_identifier)),
      '.',
      '*',
    ),

    qualified_identifier: ($) => prec.left(seq(
      $.simple_identifier,
      repeat(seq('.', $.simple_identifier)),
    )),

    // -------------------------------------------------------------------------
    // Modifiers & Annotations
    // -------------------------------------------------------------------------

    modifiers: ($) => prec.right(repeat1(choice(
      $.annotation,
      $.modifier,
    ))),

    annotation: ($) => prec.right(seq(
      '@',
      field('name', $.simple_identifier),
      optional($.value_arguments),
    )),

    modifier: (_) => choice(
      'private',
      'protected',
      'internal',
      'sealed',
      'enum',
      'override',
      'final',
      'external',
      'lateinit',
      'inline',
      'operator',
      'constructor',
    ),

    // -------------------------------------------------------------------------
    // Declarations
    // -------------------------------------------------------------------------

    _declaration: ($) => choice(
      $.function_declaration,
      $.class_declaration,
      $.type_alias,
      $.error_set_declaration,
      $.property_declaration,
    ),

    function_declaration: ($) => prec.right(seq(
      optional($.modifiers),
      'fun',
      optional(field('type_parameters', $.type_parameters)),
      field('name', $.simple_identifier),
      field('parameters', $.parameters),
      optional(seq(':', field('return_type', $._return_type))),
      optional(choice(
        field('body', $.block),
        seq('=', field('body', $._expression)),
      )),
    )),

    parameters: ($) => seq(
      '(',
      optional(commaSep1($.parameter)),
      optional(','),
      ')',
    ),

    parameter: ($) => seq(
      field('name', $.simple_identifier),
      ':',
      field('type', $._type),
    ),

    class_declaration: ($) => prec.right(seq(
      optional($.modifiers),
      field('kind', choice(
        'class',
        'trait',
        'struct',
        'object',
        seq('error', 'class'),
        seq('error', 'object'),
      )),
      field('name', $.simple_identifier),
      optional(field('type_parameters', $.type_parameters)),
      optional(field('primary_constructor', $.primary_constructor)),
      optional(seq(':', commaSep1($.delegation_specifier))),
      optional(field('body', $.class_body)),
    )),

    primary_constructor: ($) => seq(
      '(',
      optional(commaSep1($.constructor_parameter)),
      optional(','),
      ')',
    ),

    constructor_parameter: ($) => seq(
      optional($.modifiers),
      optional(field('mutability', choice('val', 'var'))),
      field('name', $.simple_identifier),
      ':',
      field('type', $._type),
    ),

    delegation_specifier: ($) => prec.right(seq(
      field('type', $.user_type),
      optional($.value_arguments),
      optional(seq('by', field('delegate', $.simple_identifier))),
    )),

    class_body: ($) => seq(
      '{',
      optional($.enum_entries),
      repeat(choice(
        $._declaration,
        $.init_block,
        ';',
      )),
      '}',
    ),

    enum_entries: ($) => prec.right(seq(
      commaSep1($.enum_entry),
      optional(','),
      optional(';'),
    )),

    enum_entry: ($) => prec.right(seq(
      field('name', $.simple_identifier),
      optional($.value_arguments),
    )),

    init_block: ($) => seq(
      'init',
      $.block,
    ),

    type_alias: ($) => seq(
      optional($.modifiers),
      'type',
      field('name', $.simple_identifier),
      '=',
      field('target', $._type),
    ),

    error_set_declaration: ($) => seq(
      optional($.modifiers),
      'error',
      'set',
      field('name', $.simple_identifier),
      '=',
      field('target', $._type),
    ),

    property_declaration: ($) => prec.right(seq(
      optional($.modifiers),
      optional('ref'),
      field('mutability', choice('val', 'var')),
      choice(
        $.variable_declaration,
        $.multi_variable_declaration,
      ),
      choice(
        seq(optional(choice(
          seq('=', field('value', $._expression)),
          seq('by', field('delegate', $._expression)),
        ))),
        repeat1($.property_accessor),
      ),
    )),

    variable_declaration: ($) => seq(
      field('name', $.simple_identifier),
      optional(seq(':', field('type', $._type))),
    ),

    multi_variable_declaration: ($) => seq(
      '(',
      commaSep1($.variable_declaration),
      optional(','),
      ')',
    ),

    property_accessor: ($) => prec.right(seq(
      choice('get', 'set'),
      '(',
      optional(field('parameter', $.simple_identifier)),
      ')',
      choice(
        seq('=', field('body', $._expression)),
        field('body', $.block),
      ),
    )),

    // -------------------------------------------------------------------------
    // Generics & Types
    // -------------------------------------------------------------------------

    type_parameters: ($) => seq(
      '<',
      commaSep1($.type_parameter),
      optional(','),
      '>',
    ),

    type_parameter: ($) => seq(
      optional('error'),
      field('name', $.simple_identifier),
      optional(seq(':', field('bound', $._type))),
      optional(seq('=', field('default', $.empty_error_set))),
    ),

    empty_error_set: (_) => seq('{', '}'),

    type_arguments: ($) => seq(
      '<',
      commaSep1($.type_projection),
      optional(','),
      '>',
    ),

    type_projection: ($) => $._type,

    _type: ($) => choice(
      $.nullable_type,
      $._type_no_nullable,
    ),

    nullable_type: ($) => prec.left(1, seq(
      $._type_no_nullable,
      '?',
    )),

    _type_no_nullable: ($) => choice(
      $.user_type,
      $.function_type,
      $.tuple_type,
      $.parenthesized_type,
      $.error_set_type,
    ),

    error_set_type: ($) => seq(
      '{',
      optional(commaSep1($._type)),
      optional(','),
      '}',
    ),

    _return_type: ($) => prec.right(1, choice(
      seq(field('errors', $._type), '!', field('result', $._type)),
      seq('!', field('result', $._type)),
      $._type,
    )),

    user_type: ($) => prec.left(seq(
      $.simple_user_type,
      repeat(seq('.', $.simple_user_type)),
    )),

    simple_user_type: ($) => prec.right(seq(
      field('name', $.simple_identifier),
      optional(field('type_arguments', $.type_arguments)),
    )),

    function_type: ($) => prec.right(seq(
      '(',
      optional($.function_type_parameters),
      ')',
      '->',
      field('return_type', $._return_type),
    )),

    function_type_parameters: ($) => seq(
      commaSep1($.function_type_parameter),
      optional(','),
    ),

    function_type_parameter: ($) => seq(
      optional(seq(field('name', $.simple_identifier), ':')),
      field('type', $._type),
    ),

    tuple_type: ($) => seq(
      '(',
      $.tuple_type_element,
      ',',
      commaSep1($.tuple_type_element),
      optional(','),
      ')',
    ),

    tuple_type_element: ($) => seq(
      optional(seq(field('name', $.simple_identifier), ':')),
      field('type', $._type),
    ),

    parenthesized_type: ($) => seq('(', $._type, ')'),

    // -------------------------------------------------------------------------
    // Statements & Blocks
    // -------------------------------------------------------------------------

    block: ($) => seq(
      '{',
      repeat($._statement),
      '}',
    ),

    _statement: ($) => choice(
      $._declaration,
      $.assignment,
      $.while_statement,
      $.do_while_statement,
      $.for_statement,
      $._expression,
      ';',
    ),

    assignment: ($) => prec.right(PREC.ASSIGNMENT, seq(
      field('left', $._expression),
      field('operator', choice('=', '+=', '-=', '*=', '/=', '%=')),
      field('right', $._expression),
    )),

    while_statement: ($) => prec.right(seq(
      'while',
      '(',
      field('condition', $._expression),
      ')',
      field('body', choice($.block, $._statement)),
    )),

    do_while_statement: ($) => prec.right(seq(
      'do',
      optional(field('body', choice($.block, $._statement))),
      'while',
      '(',
      field('condition', $._expression),
      ')',
    )),

    for_statement: ($) => prec.right(seq(
      'for',
      '(',
      field('variable', choice($.variable_declaration, $.multi_variable_declaration)),
      'in',
      field('iterable', $._expression),
      ')',
      field('body', choice($.block, $._statement)),
    )),

    // -------------------------------------------------------------------------
    // Expressions
    // -------------------------------------------------------------------------

    _expression: ($) => choice(
      $.binary_expression,
      $.type_check_expression,
      $.unary_expression,
      $.postfix_expression,
      $.call_expression,
      $.index_expression,
      $.navigation_expression,
      $._primary_expression,
    ),

    _primary_expression: ($) => choice(
      $.integer_literal,
      $.double_literal,
      $.char_literal,
      $.string_literal,
      $.raw_string_literal,
      $.boolean_literal,
      $.null_literal,
      $.this_expression,
      $.super_expression,
      $.if_expression,
      $.when_expression,
      $.try_expression,
      $.return_expression,
      $.throw_expression,
      $.break_expression,
      $.continue_expression,
      $.typeof_expression,
      $.lambda_literal,
      $.tuple_literal,
      $.parenthesized_expression,
      $.simple_identifier,
    ),

    binary_expression: ($) => {
      const table = [
        [PREC.ELVIS, '?:', 'right'],
        [PREC.OR, '||', 'left'],
        [PREC.AND, '&&', 'left'],
        [PREC.IN, choice('in', '!in'), 'left'],
        [PREC.EQUALITY, choice('==', '!=', '===', '!=='), 'left'],
        [PREC.COMPARISON, choice('<', '<=', '>', '>='), 'left'],
        [PREC.BITWISE, choice('shl', 'shr', 'ushr', 'and', 'or', 'xor'), 'left'],
        [PREC.RANGE, choice('..', '..<', 'until', 'downTo', 'step'), 'left'],
        [PREC.ADDITIVE, choice('+', '-'), 'left'],
        [PREC.MULTIPLICATIVE, choice('*', '/', '%'), 'left'],
      ];

      return choice(...table.map(([precedence, operator, assoc]) => {
        const fn = assoc === 'right' ? prec.right : prec.left;
        return fn(precedence, seq(
          field('left', $._expression),
          field('operator', operator),
          field('right', $._expression),
        ));
      }));
    },

    type_check_expression: ($) => prec.left(PREC.TYPE_CHECK, seq(
      field('value', $._expression),
      field('operator', choice('is', '!is', 'as', 'as?')),
      field('type', $._type),
    )),

    unary_expression: ($) => prec.right(PREC.PREFIX, seq(
      field('operator', choice('-', '+', '!', '++', '--')),
      field('operand', $._expression),
    )),

    postfix_expression: ($) => prec.left(PREC.POSTFIX, seq(
      field('operand', $._expression),
      field('operator', choice('++', '--', '!!')),
    )),

    call_expression: ($) => prec.left(PREC.CALL, seq(
      field('function', $._expression),
      optional(field('type_arguments', $.type_arguments)),
      choice(
        seq(
          field('arguments', $.value_arguments),
          optional(field('trailing_lambda', $.lambda_literal)),
        ),
        field('trailing_lambda', $.lambda_literal),
      ),
    )),

    value_arguments: ($) => seq(
      '(',
      optional(commaSep1($._expression)),
      optional(','),
      ')',
    ),

    index_expression: ($) => prec.left(PREC.CALL, seq(
      field('object', $._expression),
      '[',
      commaSep1($._expression),
      optional(','),
      ']',
    )),

    navigation_expression: ($) => prec.left(PREC.NAVIGATION, seq(
      field('object', $._expression),
      field('operator', choice('.', '?.')),
      field('member', $.simple_identifier),
    )),

    parenthesized_expression: ($) => seq(
      '(',
      $._expression,
      ')',
    ),

    tuple_literal: ($) => seq(
      '(',
      $.tuple_element,
      ',',
      commaSep1($.tuple_element),
      optional(','),
      ')',
    ),

    tuple_element: ($) => seq(
      optional(seq(field('name', $.simple_identifier), '=')),
      field('value', $._expression),
    ),

    if_expression: ($) => prec.right(seq(
      'if',
      '(',
      field('condition', $._expression),
      ')',
      field('consequence', choice($.block, $._statement)),
      optional(seq(
        optional(';'),
        'else',
        field('alternative', choice($.block, $._statement)),
      )),
    )),

    when_expression: ($) => seq(
      'when',
      optional(field('subject', $.when_subject)),
      '{',
      repeat($.when_entry),
      '}',
    ),

    when_subject: ($) => seq(
      '(',
      choice(
        seq('val', $.variable_declaration, '=', $._expression),
        $._expression,
      ),
      ')',
    ),

    when_entry: ($) => seq(
      choice(
        'else',
        seq(commaSep1($.when_condition), optional(',')),
      ),
      '->',
      field('body', choice(
        seq($.block, optional(';')),
        seq($._statement, choice(';', $._when_end)),
      )),
    ),

    when_condition: ($) => choice(
      seq(choice('in', '!in'), $._expression),
      seq(choice('is', '!is'), $._type),
      $._expression,
    ),

    try_expression: ($) => prec.right(seq(
      choice('try', 'try?', 'try!'),
      choice(
        seq(
          field('body', $.block),
          repeat1($.catch_block),
        ),
        seq(
          field('operand', $._expression),
          optional($.catch_handler),
        ),
      ),
    )),

    catch_block: ($) => seq(
      'catch',
      '(',
      $.variable_declaration,
      ')',
      $.block,
    ),

    catch_handler: ($) => seq(
      'catch',
      '{',
      repeat($.when_entry),
      '}',
    ),

    return_expression: ($) => prec.right(seq(
      'return',
      optional($._expression),
    )),

    throw_expression: ($) => prec.right(seq(
      'throw',
      $._expression,
    )),

    break_expression: (_) => 'break',
    continue_expression: (_) => 'continue',

    typeof_expression: ($) => seq(
      'typeof',
      '(',
      field('type', $._type),
      ')',
    ),

    lambda_literal: ($) => seq(
      '{',
      optional(seq(
        field('parameters', $.lambda_parameters),
        '->',
      )),
      repeat(choice($._statement, ',')),
      '}',
    ),

    lambda_parameters: ($) => seq(
      commaSep1($.lambda_parameter),
      optional(','),
    ),

    lambda_parameter: ($) => seq(
      field('name', $.simple_identifier),
      optional(seq(':', field('type', $._type))),
    ),

    // -------------------------------------------------------------------------
    // Literals & Identifiers
    // -------------------------------------------------------------------------

    boolean_literal: (_) => choice('true', 'false'),
    null_literal: (_) => 'null',
    this_expression: (_) => 'this',
    super_expression: (_) => 'super',

    integer_literal: (_) => token(choice(
      /0[xX][0-9a-fA-F][0-9a-fA-F_]*[uU]?[lL]?/,
      /0[bB][01][01_]*[uU]?[lL]?/,
      /[0-9][0-9_]*[uU]?[lL]?/,
    )),

    double_literal: (_) => token(choice(
      /[0-9][0-9_]*\.[0-9][0-9_]*([eE][+-]?[0-9][0-9_]*)?/,
      /\.[0-9][0-9_]*([eE][+-]?[0-9][0-9_]*)?/,
      /[0-9][0-9_]*[eE][+-]?[0-9][0-9_]*/,
    )),

    char_literal: ($) => seq(
      "'",
      choice(
        $.escape_sequence,
        /[^'\\\r\n]/,
      ),
      "'",
    ),

    string_literal: ($) => seq(
      '"',
      repeat(choice(
        $.string_content,
        $.escape_sequence,
        $.interpolation,
        '$',
      )),
      '"',
    ),

    string_content: (_) => token.immediate(prec(1, /[^"\\$\r\n]+/)),

    raw_string_literal: ($) => seq(
      optional($.raw_string_prefix),
      alias(token(/"{3,}/), $.raw_string_delimiter),
      repeat(choice(
        $.raw_string_content,
        $.raw_interpolation,
        '$',
        '"',
      )),
      alias(token(/"{3,}/), $.raw_string_delimiter),
    ),

    raw_string_prefix: (_) => token(/\${1,4}/),

    raw_string_content: (_) => token.immediate(prec(-1, /([^"$]|\$[^{"$])+/)),

    raw_interpolation: ($) => choice(
      seq(
        choice('${', '$${', '$$${', '$$$${'),
        field('value', $._expression),
        '}',
      ),
      seq(
        choice('$', '$$', '$$$', '$$$$'),
        field('variable', alias(token.immediate(/[A-Za-z_][A-Za-z0-9_]*/), $.simple_identifier)),
      ),
    ),

    escape_sequence: (_) => token.immediate(choice(
      /\\u[0-9a-fA-F]{4}/,
      /\\[ntrb'"\\$]/,
    )),

    interpolation: ($) => choice(
      seq('${', field('value', $._expression), '}'),
      seq('$', field('variable', alias(token.immediate(prec(2, /[a-zA-Z_][a-zA-Z0-9_]*/)), $.simple_identifier))),
    ),

    simple_identifier: ($) => choice(
      $.identifier,
      prec(-1, choice(
        'private',
        'protected',
        'internal',
        'open',
        'abstract',
        'sealed',
        'enum',
        'override',
        'final',
        'external',
        'lateinit',
        'inline',
        'operator',
        'constructor',
        'out',
        'reified',
        'struct',
        'trait',
        'type',
        'error',
        'init',
        'import',
        'until',
        'downTo',
        'step',
        'shl',
        'shr',
        'ushr',
        'and',
        'or',
        'xor',
        'ref',
        'catch',
        'get',
        'set',
        'by',
        'it',
      )),
    ),

    identifier: (_) => /[a-zA-Z_][a-zA-Z0-9_]*/,
  },
});

function commaSep1(rule) {
  return seq(rule, repeat(seq(',', rule)));
}
