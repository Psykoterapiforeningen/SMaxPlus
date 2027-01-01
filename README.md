# SMaxPlus

[![standard-readme compliant](https://img.shields.io/badge/readme%20style-standard-brightgreen.svg?style=flat-square)](https://github.com/RichardLitt/standard-readme)

A mathematical notebook application powered by Maxima and Gnuplot.

**Website:** [smp.insanitysmp.dk](https://smp.insanitysmp.dk) (also at [smp.gameoggoon.org](https://smp.gameoggoon.org))

SMaxPlus is a desktop mathematical notebook application for symbolic math, formatted notes, and interactive 2D/3D plotting.

## Table of Contents

- [Install](#install)
- [Usage](#usage)
- [Features](#features)
- [AI Assistant Integration (MCP)](#ai-assistant-integration-mcp)
- [Contributing](#contributing)
- [License](#license)

## Install

### Requirements

SMaxPlus relies on the following tools being installed on your system:

- **Maxima** — for symbolic and numerical calculations
- **Gnuplot** — for 2D and 3D plotting
- **LaTeX** (`pdflatex` and `dvisvgm`, *optional*) — for full LaTeX cell rendering; SMaxPlus falls back to its built-in math renderer if not installed

If Maxima or Gnuplot is missing, choose **Install Maxima**, **Install Gnuplot** or **Install Maxima and Gnuplot** in the notebook or **Settings**. SMaxPlus uses WinGet on Windows or your Linux package manager (APT, DNF, Pacman or Zypper) with desktop authorization. If automatic installation is unavailable, the banner links to the downloads. You can also set existing executable paths in **Settings**.

### Linux (x86_64)

```bash
curl -fsSL https://raw.githubusercontent.com/Psykoterapiforeningen/SMaxPlus/main/scripts/install.sh | bash -s --
```

Installs SMaxPlus to `~/.local` by default. To uninstall, run the same command with `--uninstall` at the end.

### Windows (x86_64, PowerShell)

```powershell
irm https://raw.githubusercontent.com/Psykoterapiforeningen/SMaxPlus/main/scripts/install.ps1 | iex
```

Installs SMaxPlus to `%LOCALAPPDATA%\SMaxPlus`, adds it to your user `PATH`, and creates a Start Menu shortcut.

> Looking for system-wide installation, prereleases, branch builds, or building from source? See the [Building & Testing Guide](docs/developer/BUILDING.md).

## Usage

Launch SMaxPlus from your application menu or terminal:

```bash
smaxplus
```

Create or open a `.smax` notebook, add Math, Plot, Markdown, LaTeX, Lua, or Image cells, and evaluate calculations in a persistent Maxima session. Organize longer notebooks into named pages with the **Pages** panel, and evaluate a single page or every page in order. Use the **Palette**, **Outline**, **Pages**, **Inspector**, **Symbols**, and **Reference** panels to insert symbols, navigate, customize plots, or browse Maxima documentation, and export finished notebooks — or just the current page — to PDF, LaTeX (`.tex`), Markdown (`.md`), or Maxima scripts (`.mac`).

### Explore a graph with sliders

1. Choose **Cell → Add Slider…** and create sliders named `a`, `b`, and `c`. Start with the default range and step.
2. Enter `f(x) := a*sin(b*x) + c;` in a Math cell. Add a 2D Plot cell below it and enter `${f(x)}` in **Expressions**.
3. Choose **Evaluate All**. Move **a** to change the amplitude, **b** to change the frequency, or **c** to shift the curve vertically. Use **Play** and **Pause** to animate a value. Edit a slider to set its range, step, value, and steps per second.

Hover over a 2D Cartesian plot to trace the nearest curve. Move close to a marker to see an estimated root, intersection, minimum, or maximum. These estimates use the visible line segments. Zoom in or increase **Samples** to check a close crossing or a sharp turn.

**Auto-recalculate** reruns dependent cells in notebook order. Turn it off to keep previous results marked **Outdated** until you run the cells again. Sliders temporarily override Maxima variables of the same name. The notebook saves their settings and current values. Playback starts paused, and only cells you have run in the current session can update automatically. Run edited cells again to include them.

### Recover unsaved work

SMaxPlus keeps one local recovery copy per changed notebook, including notebooks you have never saved. The default interval is 30 seconds. Change it in **Settings → Notebook Recovery** or set it to **0** to stop new copies. Edits since the last completed autosave can still be lost. Use **Save** to update your original file.

After an unexpected exit, choose **Recover** to open an unsaved copy in a new tab. You can close the prompt and return through **File → Recover Notebooks…**. Calculations do not run automatically. Review the copy and use **Save As** to keep it. If the original file changed elsewhere, save to a different filename to preserve both versions.

## Features

- **Tabbed Notebooks**: Work on multiple notebooks at once. Each tab runs its own persistent **Maxima** session, keeping your variables, functions, assumptions, and calculation history as you work.
- **Notebook Pages**: Organize a long notebook into named pages that share one Maxima session, so definitions made on an earlier page are available later. Add, rename, reorder, duplicate, and delete pages from the **Pages** panel or the **Notebook** menu; the collapsible **Outline** shows every page with its cells; and **Evaluate Page** (`Ctrl+Alt+Return`) runs only the active page while **Evaluate All** runs all pages in order.
- **Readable 2D Math**: Automatically displays fractions, roots, integrals, sums, products, one-sided limits, binomial coefficients, matrices, and Greek letters in 2D math notation with aligned equations, stacked limits, and stretching delimiters. Switch between **2D Math**, **2D Text**, **Linear**, **LaTeX**, and **Maxima** views, or copy the active rendered result with one click.
- **LaTeX & Markdown Notes**: Combine formatted Markdown notes and dedicated **LaTeX cells** (`Ctrl+Shift+L`) alongside your calculations. Supports full LaTeX documents and per-notebook custom preambles (**Notebook → Notebook Settings…**) when LaTeX is installed, with an automatic built-in math renderer fallback otherwise. Notebooks opened from disk use the built-in renderer until you choose **Notebook → Trust Notebook LaTeX…** for that tab.
- **Image Cells**: Insert **Image cells** (`Ctrl+Shift+I`) from files, drag-and-drop, or the clipboard (PNG, JPEG, SVG, WebP, GIF, and BMP). Images are embedded inside your notebook by default for easy sharing—or can be linked to external files—with captions, width scaling, alignment, and storage controls in the **Inspector**, and full export to PDF, LaTeX, and Markdown.
- **Lua Cells & Shared Symbols**: Add **Lua cells** (`Ctrl+Shift+U`) with a bundled Lua 5.4 interpreter, syntax highlighting, plain-text output, and background execution that **Esc** can interrupt. Lua cells are checked for syntax errors as you type, before you evaluate them, and optional **luacheck** linting and an opt-in **lua-language-server** add unused-variable, undefined-global, and type findings to the same list; **Install Missing Tools** can install either, and a **Lua Tools** guide tab covers the details. Any cell can be handed to your own editor as a `.lua` file and reloaded from it. Globals, global functions, and `smax.set(...)` values are shared across the notebook, while `smax.get(...)` and `smax.origin(...)` read symbols from Lua or Maxima. Use `${name}` in Math and Plot expressions to insert a shared value, and call published Lua functions only as `${f(args)}`, which runs the call in Lua and substitutes its result; the **Symbols** view lists every shared symbol with its origin, and Plot placeholder chips jump to the defining cell.
- **Interactive 2D & 3D Plotting**:
  - Create dedicated **Plot cells** for 2D graphs, 3D surfaces, parametric curves, polar plots, or custom Gnuplot scripts.
  - Use Maxima values in standalone 2D, 3D, parametric and polar plots. Enter `${a}*sin(x)` or `${f(x)}` in **Expressions**, or use `${...}` in titles, axis labels and range bounds. Choose **Plot** or **Run All** to refresh the values.
  - Capture Maxima `plot2d` and `plot3d` outputs inline, export captured plots directly to SVG or PNG, or extract them into linked, editable Plot cells with one click.
  - Customize titles, axis labels, ranges, grid, legend, 3D viewing angles, zoom, and pan in the live **Inspector**, with separate light, dark, or classic themes for editing and exporting.
- **Customizable Workspace**: Reorder cells by dragging the grip in a cell's header (or with its up/down buttons), collapse cells or plot previews to stay focused, use full per-notebook **Undo/Redo** (`Ctrl+Z` / `Ctrl+Shift+Z`), and arrange the **Palette**, **Outline**, **Pages**, **Inspector**, **Symbols**, and **Reference** panels on either side of the window. Choose between **System**, **Light**, and **Dark** color schemes in Settings.
- **Save & Report Export**: Save notebooks as `.smax` files (including per-notebook export options) and export clean, document-ready reports to **PDF**, **LaTeX (`.tex`)** (with Markdown-to-TeX conversion), **Markdown (`.md`)**, or **Maxima scripts (`.mac`)** using each cell's selected output format. Lua code is syntax-highlighted in Markdown, LaTeX (via `minted`), and PDF reports. Notebook exports and plot exports or copies run in the background.
- **Compact Layout**: Plot controls stay vertically centered with consistent spacing. Navigation and linked-cell status stay grouped on the left while plot actions stay on the right; groups wrap onto separate lines as the pane narrows. Full-width images fit inside the notebook, and dock panel tabs and Reference filters scroll horizontally without covering their buttons.
- **Keyboard Navigation**: Leave an editor with **Ctrl+Tab** or **Shift+Tab**. The notebook tabs and MCP status button are keyboard accessible.
- **Built-in Guides**: Open the **Help** menu (**Alt+H** in English) for interactive SMaxPlus, Maxima, and Gnuplot guides with runnable examples.
- **Optional AI Assistant Integration**: Connect MCP-compatible AI assistants to inspect and edit open notebooks, evaluate expressions, and render plots (disabled by default).

## AI Assistant Integration (MCP)

SMaxPlus includes an optional **Model Context Protocol (MCP)** server so AI assistants can work directly with your open notebooks.

1. Open **Settings → AI / MCP Server** (`Ctrl+,`) and turn on **Enable local MCP server** (off by default).
   - Optionally enable **Allow MCP clients to change preferences** if you want your assistant to adjust settings like numeric precision or plot size.
2. Add SMaxPlus to your AI client's MCP configuration (for example, Antigravity, Claude Desktop, VS Code, or Cursor):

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

A status indicator next to the Maxima indicator in the tab bar shows when an assistant is connected; click it anytime to open MCP settings. Page-aware tools (`list_pages`, `add_page`, `rename_page`, `delete_page`, `move_page`, `select_page`, `move_cell_to_page`) let an assistant organize notebooks, and cell tools resolve IDs across pages.

## Contributing

Interested in building SMaxPlus from source or contributing to the project?

- [Building & Testing Guide](docs/developer/BUILDING.md) — dependencies, build commands, tests, and advanced installer options
- [Architecture Overview](docs/developer/ARCHITECTURE.md) — codebase layout, core subsystems, and CI/CD details
- [Contributing Guidelines](CONTRIBUTING.md) — contribution workflow and project guidelines

## License

[GPL-3.0](LICENSE.txt)
