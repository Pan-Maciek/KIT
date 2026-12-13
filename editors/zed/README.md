# Kit Extension for Zed

Syntax highlighting, bracket matching, auto-indentation, code outline, and text objects for Kit (`.k`) source files in [Zed](https://zed.dev).

## Installing as a Dev Extension

1. Open Zed.
2. Run **Zed: Install Dev Extension** from the command palette (`Ctrl+Shift+P` / `Cmd+Shift+P`).
3. Select the `editors/zed` directory in this repository.

> **Note:** `extension.toml` points `[grammars.kit]` to `editors/tree-sitter-kit` in the upstream repository. When testing unpushed local grammar changes, you can symlink `editors/tree-sitter-kit` to `editors/zed/grammars/kit` before installing the dev extension (or update `rev` in `extension.toml` to the pushed commit).
