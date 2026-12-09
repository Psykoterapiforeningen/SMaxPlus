# SMaxPlus (`dk.insanitysmp.smaxplus`)

A KDE Kirigami mathematical notebook application written in C++20 and QML, adhering to the [KDE Human Interface Guidelines](https://develop.kde.org/hig/) with configurable **Breeze** (`org.kde.desktop`) / **Fusion** interface styles and **System / Light / Dark** color schemes.

## Features

- **Tabbed Notebook Workspace**: Open multiple notebooks simultaneously in a Breeze tabbed interface, each backed by its own persistent **Maxima** computer algebra session (`%iN`/`%oN` state, variables, functions, assumptions).
- **Native 2D Math Renderer**: Parses Maxima's `tex1()` output into a native Qt/QPainter 2D mathematical layout (fractions, radicals, integrals, sums, products, limits, matrices, stretching delimiters, superscripts/subscripts, Greek letters) styled with `Kirigami.Theme` Breeze colors, with automatic fallback to Maxima's 2D Unicode pretty-print plus Linear/LaTeX views and one-click Copy as LaTeX or Maxima.
- **Integrated Gnuplot Plotting**:
  - Dedicated **Plot cells** supporting 2D Cartesian (`y = f(x)`), 3D Surfaces (`z = f(x, y)`), Parametric, Polar, and raw syntax-highlighted Gnuplot scripts.
  - Automatic **inline capture** of Maxima `plot2d`/`plot3d` calls with one-click **Extract to Plot Cell** into a Maxima-bound Gnuplot cell (with an **Auto-update** toggle, bidirectional **Focus Plot Cell / Focus Math Cell** navigation, and **Make Independent** to detach and unlock `Expressions:`).
  - Full **Plot Workbench & Inspector** for configuring per-plot size, X/Y/t ranges, axis titles, grid, legend, samples, 3D view angles, zoom/pan/rotation, collapsible Gnuplot script inspection, and live **Auto-update** (on by default, or explicit **Apply & Plot** when disabled).
  - Separate **Editor** (default: **Breeze (System)**) and **Export** (default: **Classic Gnuplot**) plot styling across **Breeze (System)**, **Breeze Light**, **Breeze Dark**, and **Classic Gnuplot** for SVG, PNG, and PDF exports.
- **Collapsible Cells, Undo/Redo & Dockable Panels**: All Math, Plot, and Markdown cells collapse to a single summary bar (with a separate plot-image collapse chevron on Plot cells and inline Maxima plots). Full per-notebook **Undo/Redo** (`Ctrl+Z` / `Ctrl+Shift+Z`) covers text edits, adding/deleting/moving cells, plot configuration/view changes, Maxima plot extraction/detaching, and clearing outputs. Symmetric resizable Left/Right dock panels host movable, reorderable views (**Palette**, **Outline**, **Plot**, **Symbols**, **Reference**), backed by `KConfig` settings and `Kirigami.InlineMessage` tool status banners.
- **Persistence & Export**: Save/load native JSON `.smax` notebooks and export to **PDF**, **LaTeX (`.tex`)**, **Markdown (`.md`)**, and **Maxima scripts (`.mac`)**.
- **Embedded MCP Server**: Opt-in Model Context Protocol (MCP) server inside the running GUI (`smaxplus --mcp` stdio bridge) so AI assistants can inspect and edit open notebooks live, evaluate Maxima expressions, render Gnuplot plots as PNGs, look up Maxima reference docs, and export notebooks.

## Native Light build

Configure the same desktop application with `SMAX_BUILD_LIGHT=ON` to build a smaller worksheet-focused edition. From the project root, run

```bash
cmake -S . -B build-light -G Ninja -DCMAKE_BUILD_TYPE=Release -DSMAX_BUILD_LIGHT=ON
cmake --build build-light
./build-light/smaxplus
```

Light opens a blank math cell with the palette beside it. Choose a physics or chemistry example, edit its values and press **Shift+Enter** to evaluate with Maxima. The right panel starts closed and can be reopened from **View**. Both editions open and save the same `.smax` notebooks, including plot and Markdown cells. Light omits the MCP server and command-line bridge. The default build produces the full edition.

## Desktop dependencies

- CMake ≥ 3.24, Ninja (optional), C++20 compiler
- Qt 6 (Core, Gui, Network, Widgets, Qml, Quick, QuickControls2, QuickDialogs2, Svg, PrintSupport, Test)
- KDE Frameworks 6 (CoreAddons, I18n, Config, IconThemes, Kirigami, QQC2DesktopStyle, SyntaxHighlighting, Breeze Icons)
- Runtime tools: `maxima` and `gnuplot`

## Build & Run

```bash
cmake -B build -G Ninja -DBUILD_TESTING=ON
cmake --build build -j$(nproc)
ctest --test-dir build --output-on-failure
./build/smaxplus
```

## Install

### Quick Install (Latest GitHub Release)

**Linux (x86_64):**

```bash
curl -fsSL https://raw.githubusercontent.com/Psykoterapiforeningen/SMaxPlus/main/scripts/install.sh | bash -s --
```

Installs to `~/.local` by default. Pass options after `bash -s --` (for example, `... | bash -s -- --main`): `--system` for `/usr/local`, `--prerelease` to include prereleases, `--version <tag>` for a specific release, `--main` for the latest `main` branch build, `--commit <sha>` for a specific commit build, or `--uninstall` to remove (falls back to the latest prerelease with a warning if no stable release exists).

**Windows (x86_64, PowerShell):**

```powershell
irm https://raw.githubusercontent.com/Psykoterapiforeningen/SMaxPlus/main/scripts/install.ps1 | iex
```

Installs to `%LOCALAPPDATA%\SMaxPlus`, adds it to your user `PATH`, and creates a Start Menu shortcut. To pass parameters when running from the web, invoke the scriptblock directly (for example, `& ([scriptblock]::Create((irm https://raw.githubusercontent.com/Psykoterapiforeningen/SMaxPlus/main/scripts/install.ps1))) -Main`), or set environment variables such as `$env:SMAXPLUS_VERSION = "main"` or `$env:SMAXPLUS_PRERELEASE = "1"`: `-Prerelease` to include prereleases, `-Version <tag>` for a specific release, `-Main` for the latest `main` branch build, `-Commit <sha>` for a specific commit build, or `-Uninstall` to remove (falls back to the latest prerelease with a warning if no stable release exists).

> **Note:** Installing from `main` or a specific commit downloads GitHub Actions build artifacts, which requires GitHub authentication (either sign in with `gh auth login`, set `GITHUB_TOKEN`, or pass `--token` / `-Token`).

### From Source

```bash
cmake --install build --prefix /usr/local
```

## MCP Server

SMaxPlus includes an opt-in **Model Context Protocol (MCP)** server embedded in the running GUI application so AI clients can manage open notebooks live.

1. Open **Settings → AI / MCP Server** (`Ctrl+,`) and enable **Enable local MCP server** (off by default).
   - Optionally enable **Allow MCP clients to change preferences** if you want agents to adjust numeric precision, plot size, or editor options (Maxima/Gnuplot executable paths remain read-only).
2. Configure your MCP client (e.g. Antigravity, Claude Desktop, VS Code, Cursor) to launch the stdio bridge:

```json
{
  "mcpServers": {
    "smaxplus": {
      "command": "smaxplus",
      "args": ["--mcp"]
    }
  }
}
```

When invoked, `smaxplus --mcp` connects to the running SMaxPlus window over a per-user local socket (auto-launching the GUI if needed, while always respecting the Settings toggle). An MCP status indicator sits next to the Maxima status indicator in the tab bar (click it to open Settings).
