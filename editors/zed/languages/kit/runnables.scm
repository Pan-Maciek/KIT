; Run and test buttons in the gutter. A match with the `kit-main` or `kit-test` tag offers the tasks
; of that tag from tasks.json. Captures that start with `_` reach the task as `ZED_CUSTOM_<name>`.

; fun main() gets Run.
(
  (function_declaration
    name: (simple_identifier) @run @_kit_main
    (#eq? @_kit_main "main"))
  (#set! tag kit-main)
)

; An @Test function gets Run Test. `kit test --filter` takes the function's name.
(
  (function_declaration
    (modifiers
      (annotation
        name: (simple_identifier) @_kit_annotation))
    name: (simple_identifier) @run @_kit_test_name
    (#eq? @_kit_annotation "Test"))
  (#set! tag kit-test)
)
