(class_declaration
  (modifiers)? @context
  kind: _ @context
  name: (simple_identifier) @name) @item

(function_declaration
  (modifiers)? @context
  "fun" @context
  name: (simple_identifier) @name) @item

(type_alias
  (modifiers)? @context
  name: (simple_identifier) @name) @item

(property_declaration
  (modifiers)? @context
  mutability: _ @context
  (variable_declaration
    name: (simple_identifier) @name)) @item

(enum_entry
  name: (simple_identifier) @name) @item

(init_block
  "init" @name) @item
