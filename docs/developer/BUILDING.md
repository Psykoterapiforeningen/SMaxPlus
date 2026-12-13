# Building & Testing SMaxPlus

This guide covers build dependencies, compiling from source, running the test suite, and advanced installer options for developers and contributors.

For an overview of the codebase, subsystems, and CI workflows, see [ARCHITECTURE.md](ARCHITECTURE.md).

## Dependencies

### Build Tools
- **CMake** ≥ 3.24
- **Ninja** (optional, recommended)
- **C++20 compiler** (GCC, Clang, or MinGW-w64 / MSYS2 UCRT64 on Windows)

### Libraries
- **Qt 6**: Core, Concurrent, Gui, Network, Widgets, Qml, Quick, QuickControls2, QuickDialogs2, Svg, PrintSupport, Test
- **KDE Frameworks 6**: CoreAddons, I18n, Config, IconThemes, Kirigami, QQC2DesktopStyle, SyntaxHighlighting, Breeze Icons

### Runtime Tools
- `maxima` — symbolic computer algebra engine
- `gnuplot` — 2D/3D plotting engine
- `pdflatex` + `dvisvgm` *(optional)* — full LaTeX cell compilation (falls back to the built-in 2D math renderer when absent or disabled in Settings). For LaTeX regression tests, install both tools. Opened notebooks use the built-in renderer until the user chooses **Notebook → Trust Notebook LaTeX…**

SMaxPlus can install missing Maxima and Gnuplot packages on request via WinGet or via `pkexec` with APT, DNF, Pacman or Zypper. These are optional runtime tools. The `tst_toolinstaller` suite uses a stand-in process and temporary files, so it requires no package manager, network or administrator access.

## Build & Run

```bash
cmake -B build -G Ninja -DBUILD_TESTING=ON
cmake --build build -j$(nproc)
./build/smaxplus
```

## Running Tests

Run the QtTest suite headless:

```bash
QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure
```

The `tst_notebookpages` suite covers page ranges, Outline updates, cross-page links, undo, evaluation, file compatibility, and recovery. The evaluation case skips when Maxima is unavailable. To check the UI manually, create pages from both **Outline** and **Pages**, collapse one page, move a cell to another, then delete and undo a page. Save and reopen the notebook and check the page order, empty pages, and selected tab.

The notebook tests cover copying a plot as SVG and pasting it into an Image cell while preserving the original vector data, exporting a captured Maxima plot as PNG through `WorkspaceManager`, and comparing streamed saves against the in-memory JSON representation. The plot toolbar tests check responsive wrapping, consistent control heights, spacing, and math output visibility.

Run `QT_QPA_PLATFORM=offscreen ctest --test-dir build -R '^tst_(recovery|qml_app|maximasession)$' --output-on-failure` for the recovery and failed-calculation checks. The recovery suite uses temporary directories and ends a separate test process after its first autosave. The QML suite opens the startup prompt and recovers a draft.

The QML suites (`tst_plottoolbar`, `tst_qml_cells`, `tst_qml_dockviews`, `tst_qml_app`) embed the application's QML and JavaScript from `SMAX_QML_FILES` through `smax_attach_qml_resources`. Rebuild the affected test after editing those files. To exercise the generated module lookup used on Windows, run the following in Bash or MSYS2 from the project root. CTest enables Qt console logging on Windows.

```bash
cmake --build build --target tst_plottoolbar tst_qml_cells tst_qml_dockviews tst_qml_app
QT_QPA_PLATFORM=offscreen QML_IMPORT_PATH="$PWD/build" ctest --test-dir build -R '^tst_(plottoolbar|qml_.*)$' -V
```

For repeatable Linux timing and memory measurements, see the [performance audit](PERFORMANCE.md). The optional benchmark target is excluded from normal builds and CTest.

To test Maxima expressions in Plot cells, put both `maxima` and `gnuplot` on `PATH`. Run `QT_QPA_PLATFORM=offscreen ctest --test-dir build -R 'tst_(gnuplotengine|maximasession|notebookio|plottoolbar)' --output-on-failure`. The live cases cover notebook order, preservation of `%`, and navigation from expression bounds. The toolbar test checks `Shift+Enter` with numeric and expression input. Live cases skip when their executables are unavailable.

To check the first-save filename suggestion manually, create an unsaved notebook, set its title in **Notebook → Notebook Settings…**, and use **Save** (or close the unsaved notebook and choose **Save**). The save dialog should suggest `<title>.smax` in its current folder; the filename remains editable. **Save As** on an already saved notebook should continue to start with that notebook's current filename.

To run just the built-in 2D math renderer regressions, add `-R tst_latexparser` to the test command. These tests cover Maxima-style notation and expression nesting limits without launching Maxima.

To verify QML startup cleanly offscreen (exit code `124` from `timeout` indicates clean startup):

```bash
XDG_RUNTIME_DIR=/tmp/xdg-runtime QT_QPA_PLATFORM=offscreen bash -c '
  mkdir -p "$XDG_RUNTIME_DIR" && chmod 700 "$XDG_RUNTIME_DIR"
  timeout 3 ./build/smaxplus
  test $? -eq 124
'
```

For a keyboard navigation check, use **Ctrl+Tab** and **Shift+Tab** from an editable cell. In Notebook Settings, use **Tab** from the LaTeX preamble to reach the dialog buttons. With MCP enabled, tab to its status indicator and open Settings with **Space**.

When checking compact layouts, narrow the notebook with both dock panels open. Check that plot navigation and linked-cell status stay grouped at the left, export/link actions align at the right when they fit, and the groups wrap onto separate lines when they do not; confirm that buttons and labels stay centered and consistently spaced, and repeat with a 3D plot to include its extra controls. Also check that captured Maxima plots can be exported as PNG, insertion actions wrap, and a 100% image fits with a visible scrollbar. Narrow a dock panel until its tabs overflow, then check that the scrollbar sits below the tabs, the tabs remain scrollable, and widening the panel removes the extra scrollbar lane. In the Reference view, repeat this check for the category filters. Open completion near the bottom of the window and check that it opens above the cursor when space below runs out.

To check menu mnemonics under the desktop style, launch the app and press **Alt** to show the access keys. Check that the **Cell**, **View**, and **Help** actions each have distinct keys and that **Variables & Symbols** and **Apply & Plot** retain their ampersands.

## Install from Source

```bash
cmake --install build --prefix /usr/local
```

## Advanced Installer Options

The installer scripts (`scripts/install.sh` and `scripts/install.ps1`) support installing specific releases, prereleases, or CI builds from `main` or a specific commit. If no stable release exists, they fall back to the latest prerelease with a warning.

### Linux (`scripts/install.sh`)

Pass options after `bash -s --` (for example, `... | bash -s -- --main`):

```bash
curl -fsSL https://raw.githubusercontent.com/Psykoterapiforeningen/SMaxPlus/main/scripts/install.sh | bash -s -- [OPTIONS]
```

| Option | Description |
| --- | --- |
| `--prefix <dir>` | Set the installation prefix. Defaults to `~/.local` for regular users and `/usr/local` for root. |
| `--system` | Install to `/usr/local` instead of `~/.local` |
| `--prerelease` | Include prereleases when selecting the latest release |
| `--version <tag>` | Install a specific release tag |
| `--main` | Install the latest `main` branch CI build |
| `--commit <sha>` | Install a CI build for a specific commit SHA |
| `--token <token>` | GitHub token for downloading CI artifacts |
| `--repo <owner/repo>` | Fetch releases or builds from a different GitHub repository. |
| `--uninstall` | Remove an existing installation |

### Windows (`scripts/install.ps1`)

To pass parameters when running from the web, invoke the scriptblock directly (for example, `& ([scriptblock]::Create((irm https://raw.githubusercontent.com/Psykoterapiforeningen/SMaxPlus/main/scripts/install.ps1))) -Main`), or set environment variables such as `$env:SMAXPLUS_VERSION = "main"` or `$env:SMAXPLUS_PRERELEASE = "1"`:

| Parameter | Description |
| --- | --- |
| `-InstallDir <dir>` | Set the installation directory. Defaults to `%LOCALAPPDATA%\SMaxPlus`. |
| `-Prerelease` | Include prereleases when selecting the latest release |
| `-Version <tag>` | Install a specific release tag |
| `-Main` | Install the latest `main` branch CI build |
| `-Commit <sha>` | Install a CI build for a specific commit SHA |
| `-Token <token>` | GitHub token for downloading CI artifacts |
| `-Repo <owner/repo>` | Fetch releases or builds from a different GitHub repository. |
| `-NoPath` | Skip adding the installation directory to the user PATH. |
| `-NoShortcut` | Skip creating a Start Menu shortcut. |
| `-DesktopShortcut` | Also create a Desktop shortcut. |
| `-Uninstall` | Remove an existing installation |

> **Note:** Installing from `main` or a specific commit downloads GitHub Actions build artifacts, which requires GitHub authentication (either sign in with `gh auth login`, set `GITHUB_TOKEN`, or pass `--token` / `-Token`).
