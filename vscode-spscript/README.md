# Spectra3D Script for VS Code

VS Code extension for the **Spectra3D Script** language (`.sps` files) with fully redesigned syntax highlighting and a clean modular architecture.

## Features

* **Syntax highlighting** — keywords, types, strings, f-strings, multi-line strings `"""..."""`, comments, numbers, built-in functions, methods, engine API, engine classes, operators and punctuation;
* **Compilation errors** in the Problems panel (with line and column);
* **Autocompletion** for keywords, types, built-in functions and engine classes;
* **Run file** in the integrated terminal (`F5` / `Ctrl+F5`);
* **Compile without running** (`Ctrl+B`);
* **Check file** without running (`SPScript: Check File`);
* **Auto-check on save**;
* **Portable compiler discovery** — the compiler is located from the active file's directory upwards (`build/bin/spsc.exe`, `bin/spsc.exe`, `out/sdk/bin/spsc.exe`), then in the workspace folders, then on `PATH`. Works when the `.sps` file lives in a different project than the compiler.

## Installation

1. Copy the `vscode-spscript` folder to the VS Code extensions directory:

   ```
   %USERPROFILE%\.vscode\extensions\spectra3d.spscript-0.1.0
   ```

2. Restart VS Code (or run `Developer: Reload Window`).

## Settings

| Setting                  | Type    | Default | Description                                                    |
|--------------------------|---------|---------|----------------------------------------------------------------|
| `spscript.compilerPath`  | string  | `""`    | Path to `spsc`. When empty: active file directory upwards, workspace folders, then `PATH` |
| `spscript.outputDirectory`| string | `"out"` | Directory for `.spc` files                                     |
| `spscript.runArguments`  | string  | `""`    | Extra compiler arguments when running                          |
| `spscript.enableDiagnostics`| boolean | `true` | Show errors and warnings in Problems                           |
| `spscript.checkOnSave`   | boolean | `true`  | Auto-check file on save                                        |

Example `settings.json`:

```json
{
  "spscript.compilerPath": "C:\\__Spectra3D_Scripts\\bin\\spsc.exe",
  "spscript.outputDirectory": "out"
}
```

## Commands

| Command                                      | Action                                                  |
|----------------------------------------------|---------------------------------------------------------|
| `SPScript: Run File`                         | Compiles and runs the current file                      |
| `SPScript: Run File With Arguments…`         | The same, but with extra arguments                      |
| `SPScript: Compile File (no run)`            | Compiles only to `.spc`                                 |
| `SPScript: Check File`                       | Shows errors in Problems                                |
| `SPScript: Select Compiler...`               | Picks `spsc.exe` manually and saves it in the settings  |

## Keyboard shortcuts

| Keys       | Action            | When                          |
|------------|-------------------|-------------------------------|
| `F5`       | Run file          | editorLangId == spscript      |
| `Ctrl+F5`  | Run file          | editorLangId == spscript      |
| `Ctrl+B`   | Compile file      | editorLangId == spscript      |

## Compiler output format

The compiler prints errors in the standard format:

```text
file.sps:12:5: error: unexpected token ';'
```

Errors appear in the **Problems** panel (Ctrl+Shift+M) and are highlighted in the editor.
