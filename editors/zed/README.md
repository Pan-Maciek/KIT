# Kit Extension for Zed

Syntax highlighting, bracket matching, auto-indentation, code outline, and text objects for Kit (`.kit`) source files in [Zed](https://zed.dev).

## Installing as a Dev Extension

1. Open Zed.
2. Run **Zed: Install Dev Extension** from the command palette (`Ctrl+Shift+P` / `Cmd+Shift+P`).
3. Select the `editors/zed` directory in this repository.

> **Note:** `extension.toml` points `[grammars.kit]` to `editors/tree-sitter-kit` in the upstream repository. When testing unpushed local grammar changes, you can symlink `editors/tree-sitter-kit` to `editors/zed/grammars/kit` before installing the dev extension (or update `rev` in `extension.toml` to the pushed commit).

## Language server

Zed starts `kit lsp` for Kit files. Install Kit with LSP support and make `kit`
available on the worktree`s PATH. The server provides diagnostics, hover, go-to-definition, document symbols,
semantic highlighting, formatting, completion, signature help, references, rename, symbol
highlighting, folding and call hierarchy. The tree-sitter grammar stays the source of the
outline, indentation, text objects and base highlighting.

The server also provides parameter-name and type inlay hints, completion that inserts the call and
adds missing imports, a whole-file **fix all** and **organize imports** code action, faded unused
code, and type hierarchy. Enable inlay hints and format or fix on save in Zed settings, for example:

```json
{
  "languages": {
    "Kit": {
      "inlay_hints": { "enabled": true },
      "format_on_save": "on",
      "code_actions_on_format": { "source.fixAll": true, "source.organizeImports": true }
    }
  }
}
```

## Run and test buttons

`languages/kit/runnables.scm` puts a gutter button on `fun main` (tag `kit-main`) and on every
function annotated `@Test` (tag `kit-test`, with the function name as `ZED_CUSTOM_kit_test_name`).
`languages/kit/tasks.json` provides the tasks for those tags: `kit run <file>` and
`kit test <file> --filter <test>`. The query was checked against the tree-sitter grammar in
`editors/tree-sitter-kit` with `tree-sitter query`; the buttons themselves have **not** been
tried in Zed, so treat them as untested there. They run the current file; for a project that spans
several files, copy the tasks to `.zed/tasks.json` with the project directory as the target, for
example:

```json
[
  {
    "label": "kit test $ZED_CUSTOM_kit_test_name",
    "command": "kit",
    "args": ["test", "$ZED_WORKTREE_ROOT", "--filter", "$ZED_CUSTOM_kit_test_name"],
    "tags": ["kit-test"]
  }
]
```

To use a specific executable, set `lsp.kit-lsp.binary.path` in Zed settings.
You can also override the arguments with `lsp.kit-lsp.binary.arguments`, which
defaults to `["lsp"]`.

```json
{
  "lsp": {
    "kit-lsp": {
      "binary": {
        "path": "/absolute/path/to/kit"
      }
    }
  }
}
```
