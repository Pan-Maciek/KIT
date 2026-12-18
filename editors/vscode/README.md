# Kit Language Support for VS Code

Language support for [Kit](https://github.com/Pan-Maciek/KIT) (`.kit`) and its textual IR (`.kir`).

The extension does not bundle a compiler. It runs the `kit` executable you have installed.

## Features

### Language server

Opening a Kit file or a workspace with a `kit.toml` starts `kit lsp`, which provides:

- diagnostics, hover, go to definition, document symbols, semantic highlighting and formatting;
- completion (calls insert their parentheses and parameter placeholders; symbols of packages you
  have not imported yet are offered and add the import), signature help, find references, rename,
  and inlay hints for inferred types and call-argument parameter names;
- quick fixes, organize imports and a whole-file **fix all** (`source.fixAll`, the safe fixes of
  `kit fmt --fix`), go to type definition and implementation, workspace symbols, and **Run** /
  **Run Test** CodeLens actions;
- unused variables and imports are faded;
- symbol highlighting, folding of declarations and imports, call hierarchy and type hierarchy.

The status bar shows the server state (starting, ready, stopped) with the `kit --version` it runs.
Click it to restart the server.

Semantic highlighting colors identifiers (types, functions, properties, variables) by what they
resolve to. It adds to the TextMate grammar, which still colors keywords, literals, comments and
operators, and everything before the server has analyzed the file.

Which of these you get depends on the version of `kit` you point the extension at.

### Tests

Projects and standalone files with `@Test` functions appear in the **Testing** view, with a run
button in the gutter next to each test. The list comes from `kit test --list --json` and results
from `kit test --json`. It refreshes when `.kit` or `kit.toml` files are saved. While a project does
not compile, its entry shows the error and keeps the last list of tests.

A run of one test passes `--filter` to kit. A run of several, but not all, tests of a project runs
all of them and reports only the ones you picked.

Besides **Run** there is a **Run with GC stress** profile, which adds `--gc-stress` to `kit test`
(a collection at every allocation; slow).

### Run and test from the editor

The **Run** CodeLens above `main` runs the enclosing project (or the file) in a terminal named
**Kit**. The **Run Test** CodeLens runs the test through the Testing view. Unsaved sources of the
project are saved first.

### Commands

| Command | What it does |
|---|---|
| **Kit: Run File or Project** | `kit run` on the project of the current file, or the file itself |
| **Kit: Run Tests** | runs the tests of that project or file |
| **Kit: Format and Apply Safe Fixes** | `kit fmt --fix` on the current file |
| **Kit: Show Documentation** | `kit doc` for the word under the cursor, in the **Kit Documentation** output (needs a `kit` with `kit doc`) |
| **Kit: Restart Language Server** | restarts `kit lsp` |

### Tasks and problems

**Tasks: Run Task → kit** offers `build`, `run`, `test`, `check` and `fmt --check` for each
project (each folder with a `kit.toml`). Without a project they work on the file in the active
editor. Compile errors show up in the **Problems** view through the `$kit` problem matcher.

You can also write your own tasks in `.vscode/tasks.json`:

```json
{
  "version": "2.0.0",
  "tasks": [
    {
      "type": "kit",
      "command": "run",
      "target": "app",
      "args": ["--gc-stats"],
      "problemMatcher": ["$kit"],
      "label": "run app"
    }
  ]
}
```

`command` is one of `build`, `run`, `test`, `check`, `fmt` or `doc`. `target` is a project
directory or a `.kit` file, relative to the workspace folder. For `doc` it is the `--path`, and the
query goes in `args`.

### Editing

- Syntax highlighting, comment toggling, bracket matching and indentation for `.kit`.
- Syntax highlighting for `.kir` files.
- Snippets for Kit declarations (`fun`, `test`, `class`, `struct`, `trait`, `sealed`,
  `errorobject`, `errorclass`, `errorset`, `when`, `try`, `trycatch`, `main`).
- `kit.toml` snippets (`kit-app`, `kit-lib`, `kit-dep`). These need an extension that provides the
  `toml` language.

## Setup

Install a Kit build with `kit lsp` support and make `kit` available on the VS Code extension
host's PATH. To use a different binary, set `kit.path` to an absolute path, a path starting with
`~/`, or a path relative to the first workspace folder, such as `./build/kit`. Changing the setting
restarts the server and reloads the tests.

For `[kit]` files the extension turns on semantic highlighting, makes itself the default formatter
(`kit.kit-lang`), and on an explicit save (not auto save) applies **fix all** and **organize
imports**. Fix all includes prefixing unused variables with `_`, so a variable you have not used
yet is renamed when you save; override `editor.codeActionsOnSave` for `[kit]` to turn that off.
Formatting on save is left to you:

```json
{
  "[kit]": {
    "editor.formatOnSave": true
  }
}
```

Set `kit.trace.server` to `messages` or `verbose` to inspect LSP traffic in the
**Kit Language Server** output channel.

## Developing locally

```sh
cd editors/vscode
pnpm install
pnpm run compile
code --extensionDevelopmentPath="$PWD" ../..
```

Use `pnpm run watch` to rebuild as you edit. Reload the Extension Development Host after changing
the client or grammar. For Cursor, use `cursor` instead of `code`.

## Packaging and publishing

From the repository root:

```sh
make extension              # pnpm install + vsce package → editors/vscode/kit-lang-*.vsix
make extension-install      # package, then install into Cursor or VS Code
```

The extension is bundled with esbuild, then packaged with `--no-dependencies` (vsce 4.1 does not
yet support pnpm's dependency graph; `--pnpm` lands in a newer vsce).
`extension-install` prefers `cursor` on PATH, then `code`. Force a CLI with `EDITOR=cursor` or
`EDITOR=code`. You can also install a built `.vsix` from the editor UI (Extensions → `…` →
**Install from VSIX…**).

Before a Marketplace release:

1. Choose a license. `package.json` says `UNLICENSED` and there is no `LICENSE` file; add both
   before publishing to the Marketplace.
2. Check that the `publisher` in `package.json` is a publisher you own on the Marketplace.
3. Bump `version` and add an entry to `CHANGELOG.md`.
4. `make extension`, then try the extension with a current `kit`: diagnostics, the Testing view,
   both CodeLens actions and a build task with a compile error.
5. `cd editors/vscode && pnpm exec vsce ls` to check the packaged files.

To publish, run `pnpm exec vsce login <publisher>` once (from `editors/vscode`) and then
`pnpm exec vsce publish`.
