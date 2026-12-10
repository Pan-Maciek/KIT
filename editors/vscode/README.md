# Kit Language Support for VS Code

Basic VS Code extension providing syntax highlighting, comment toggling, bracket matching, auto-closing pairs, and indentation rules for Kit (`.k`) source files.

## Installing locally

### Option 1: Symlink into VS Code's extensions folder (fastest for development)

```sh
ln -s /git/kit/editors/vscode ~/.vscode/extensions/kit-lang
```

Then reload VS Code (`Developer: Reload Window`). Edits to the grammar take effect after reloading.

### Option 2: Try it without installing

```sh
code --extensionDevelopmentPath=/git/kit/editors/vscode /git/kit
```

### Option 3: Package and install as a `.vsix`

```sh
cd editors/vscode
npx @vscode/vsce package
code --install-extension kit-lang-0.1.0.vsix
```
