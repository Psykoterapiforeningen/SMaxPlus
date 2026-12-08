# SMaxPlus (`dk.insanitysmp.smaxplus`)

A KDE Kirigami mathematical notebook application written in C++20 and QML, adhering to the [KDE Human Interface Guidelines](https://develop.kde.org/hig/) and styled with **KDE Breeze** (`org.kde.desktop` / `KF6QQC2DesktopStyle`).

## Features

- **Tabbed Notebook Workspace**: Open multiple notebooks simultaneously in a Breeze tabbed interface, each backed by its own persistent **Maxima** computer algebra session (`%iN`/`%oN` state, variables, functions, assumptions).
- **Native 2D Math Renderer**: Parses Maxima's `tex1()` output into a native Qt/QPainter 2D mathematical layout (fractions, radicals, integrals, sums, products, limits, matrices, stretching delimiters, superscripts/subscripts, Greek letters) styled with `Kirigami.Theme` Breeze colors, with automatic fallback to Maxima's 2D Unicode pretty-print plus Linear/LaTeX views and one-click Copy as LaTeX or Maxima.
- **Integrated Gnuplot Plotting**:
  - Dedicated **Plot cells** supporting 2D Cartesian (`y = f(x)`), 3D Surfaces (`z = f(x, y)`), Parametric, Polar, and raw syntax-highlighted Gnuplot scripts.
  - Automatic **inline capture** of Maxima `plot2d`/`plot3d` calls restyled to match KDE Breeze Light/Dark themes.
  - Persistent collapsible **Plot Workbench & Symbols Inspector** on the right edge for zooming, panning, 3D rotation, live Maxima Variables/Functions browsing, and SVG/PNG export.
- **KDE HIG Navigation & Palettes**: Left collapsible `Kirigami.GlobalDrawer` with quick-insert Math Palettes (Constants/Greek, Calculus, Algebra & Matrices) and Document Cell Outline, `Kirigami.InlineMessage` tool status banners, `Kirigami.FormLayout` Settings dialog backed by `KConfig`, and `Kirigami.AboutPage`.
- **Persistence & Export**: Save/load native JSON `.smax` notebooks and export to **PDF**, **LaTeX (`.tex`)**, **Markdown (`.md`)**, and **Maxima scripts (`.mac`)**.

## Dependencies

- CMake ≥ 3.24, Ninja (optional), C++20 compiler
- Qt 6 (Core, Gui, Widgets, Qml, Quick, QuickControls2, QuickDialogs2, Svg, PrintSupport, Test)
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
curl -fsSL https://raw.githubusercontent.com/Psykoterapiforeningen/SMaxPlus/main/scripts/install.sh | bash
```

Installs to `~/.local` by default (pass `--system` for `/usr/local`, `--prerelease` to include prereleases, `--version <tag>` for a specific release, or `--uninstall` to remove; falls back to the latest prerelease with a warning if no stable release exists).

**Windows (x86_64, PowerShell):**

```powershell
irm https://raw.githubusercontent.com/Psykoterapiforeningen/SMaxPlus/main/scripts/install.ps1 | iex
```

Installs to `%LOCALAPPDATA%\SMaxPlus`, adds it to your user `PATH`, and creates a Start Menu shortcut (pass `-Prerelease` or set `$env:SMAXPLUS_PRERELEASE = "1"` to include prereleases, `-Version <tag>` for a specific release, or `-Uninstall` to remove; falls back to the latest prerelease with a warning if no stable release exists).

### From Source

```bash
cmake --install build --prefix /usr/local
```
