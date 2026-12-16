# Kit Language Support for VS Code

The extension provides syntax highlighting, comment toggling, bracket matching,
and indentation for Kit source files. It starts `kit lsp` when you open a Kit
file and uses that server for language features such as diagnostics, hover,
go-to-definition, document symbols, and semantic highlighting.

## Language server setup

Install a Kit build with `kit lsp` support and make `kit` available on the VS Code
extension host's PATH. To use a different binary, set `kit.path` in VS Code
settings. You can use an absolute path, a path starting with `~/`, or a path
relative to the first workspace folder, such as `./build/kit`. Changing the
setting restarts the server.

Use **Format Document** to format the current Kit file through the server.
To format on save, add this to your VS Code settings.

```json
{
  "[kit]": {
    "editor.defaultFormatter": "kit.kit-lang",
    "editor.formatOnSave": true
  }
}
```

Set `kit.trace.server` to `messages` or `verbose` to inspect LSP traffic in the
**Kit Language Server** output channel.

## Developing locally

```sh
cd editors/vscode
npm install
npm run compile
code --extensionDevelopmentPath="$PWD" ../..
```

Use `npm run watch` to rebuild TypeScript as you edit. Reload the Extension
Development Host after changing the client or grammar.

To package and install the extension locally, run the following from
`editors/vscode`. Packaging compiles the TypeScript automatically.

```sh
npx @vscode/vsce package
code --install-extension kit-lang-0.1.0.vsix
```
