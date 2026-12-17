# Kit Extension for Zed

Syntax highlighting, bracket matching, auto-indentation, code outline, and text objects for Kit (`.k`) source files in [Zed](https://zed.dev).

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
