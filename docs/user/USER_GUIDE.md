# SMaxPlus User Guide

SMaxPlus is a desktop mathematical notebook. You write calculations in **Maxima**, graph them with **Gnuplot**, and mix in formatted notes, LaTeX, and images — all in one document that you save as a `.smax` file.

This guide is task-oriented: it explains what each part of the window does and how to get real work done. For build instructions, architecture, and internal details, follow the links to the developer documentation instead — those topics are not repeated here.

- New to the app? Start with [Install and launch](#2-install-and-launch), then the [walkthrough](#17-walkthrough-from-an-integral-to-a-linked-plot).
- Looking for a specific command? See [Keyboard shortcuts](#15-keyboard-shortcuts) and [Export formats](#13-export-formats).
- Want the exact meaning of a term such as *cell*, *bound plot*, or *output view*? See the [Glossary](../GLOSSARY.md).

---

## 1. What SMaxPlus does

A **notebook** is an ordered list of **cells**. Each notebook tab runs its own long-lived Maxima session, so variables, functions, assumptions, and `%` (the previous result) stay available from cell to cell until you restart Maxima or close the tab. A Lua cell can publish values and global functions to the same notebook-wide shared symbol registry, and Math or Plot cells can use values with `${name}`.

There are six cell types:

| Cell type | Shown as | Best for |
| --- | --- | --- |
| Math | **Maxima** | Maxima input and its evaluated result, including inline `plot2d`/`plot3d` output |
| Plot | **Gnuplot** | Standalone 2D/3D/parametric/polar graphs or raw Gnuplot scripts |
| Markdown | **Note** | Explanations, headings, bullet lists, links |
| LaTeX | **LaTeX** | Display math or full LaTeX prose, tables, and environments |
| Lua | **Lua** | Scripting, data preparation, and publishing shared symbols |
| Image | **Image** | Screenshots and figures, embedded in the notebook or linked from disk |

The built-in **Help** menu (**Alt+H** in English) opens the **SMaxPlus Guide**, **Maxima Guide**, **Gnuplot Guide**, and **Lua Tools Guide** right inside the app, with **Try in Notebook** and **Add Plot Cell** examples you can run immediately. The **Lua Tools** tab covers the Lua syntax check, luacheck linting, the optional language server, and how to install them.

---

## 2. Install and launch

SMaxPlus needs **Maxima** and **Gnuplot** installed on your system. **LaTeX** (`pdflatex` and `dvisvgm`) is optional: when it is missing or disabled, LaTeX cells fall back to the built-in math renderer.

| Tool | Required? | Used for |
| --- | --- | --- |
| `maxima` | Yes | All symbolic and numerical calculation |
| `gnuplot` | Yes | Plot cells and inline Maxima plots |
| `pdflatex` + `dvisvgm` | Optional | Full LaTeX cell rendering; without them the built-in math renderer is used |
| `minted` + Pygments (`pygmentize`) | Optional | Compiling exported `.tex` files that contain syntax-highlighted Lua code (`minted` requires `-shell-escape`) |

For installation commands, platform notes, and installer options, see [Install in the README](../../README.md#install) and [Building & Testing](../developer/BUILDING.md). This guide does not duplicate them.

Launch SMaxPlus from your application menu or a terminal:

```bash
smaxplus
```

You can also open one or more notebooks directly:

```bash
smaxplus notes.smax another.smax
```

If no notebook is given, SMaxPlus opens the **Welcome to SMaxPlus** notebook, which contains runnable examples (integration, equation solving, matrices, a LaTeX cell, an inline `plot2d`, and a ready-made Gnuplot cell).

### Command-line options

| Command | What it does |
| --- | --- |
| `smaxplus [files...]` | Opens the GUI. Each argument is a `.smax` file to open; with none, the Welcome Notebook is created. |
| `smaxplus --mcp` | Runs the stdio bridge for AI assistants instead of the GUI. See [Connect an AI assistant](#14-connect-an-ai-assistant-mcp). |

Two advanced flags (`--mcp-socket <name>` and `--mcp-no-launch`) exist only for troubleshooting `--mcp` connections; they are not listed in `--help` and are rejected in a normal GUI launch. Details: [MCP](../developer/MCP.md).

### If a tool is missing

Maxima evaluates math cells. Gnuplot renders plots. Without Gnuplot, you can still evaluate math and generate plot scripts.

1. In the notebook banner or **Settings**, choose **Install Maxima**, **Install Gnuplot** or **Install Maxima and Gnuplot**. SMaxPlus asks your system to install only the missing tools.
2. Approve any system prompts. You can keep editing while the installation runs. SMaxPlus checks for the tools again automatically and updates open notebooks.
3. If installation stops, check your connection and permissions and try again. If one tool installed successfully, the button offers the remaining tool.

Automatic installation uses WinGet on Windows or APT, DNF, Pacman or Zypper with desktop authorization on Linux. On other setups, use **Get Maxima…** or **Get Gnuplot…** to open the download page, then choose **Re-check Tools** in **Settings** after installation.

If you already installed a tool elsewhere, enter its path in **Settings**. **Use Auto-Detection** clears only paths that no longer work and checks for installed copies.

---

## 3. Notebooks: create, open, save

| Action | Where | Shortcut |
| --- | --- | --- |
| New notebook | **File → New Notebook**, or the **+** (new tab) button | `Ctrl+N` |
| Open notebook | **File → Open Notebook…** | `Ctrl+O` |
| Save | **File → Save** | `Ctrl+S` |
| Save As | **File → Save As…** | `Ctrl+Shift+S` |
| Close the current notebook | **File → Close Notebook** or the tab's close button | `Ctrl+W` |
| Quit | **File → Quit** | `Ctrl+Q` |

New notebooks are called **Notebook 1**, **Notebook 2**, and so on, and start with one empty Math cell. Each notebook is a tab in the second header row; the tab shows the notebook title and a **•** marker while it has unsaved changes. The window title shows the same marker.

**Saving.** A `.smax` file stores the notebook title, cell order and contents, custom cell titles, cached results, per-cell view and collapse settings, plot configurations, image data or links, custom LaTeX preamble, and the PDF/TeX export options. On the first save, the file dialog suggests a `.smax` filename derived from the notebook title; you can edit it. **Save As** on an already saved notebook starts with its current filename.

**Closing with unsaved changes.** SMaxPlus asks **Save changes to "<title>" before closing?** with **Save**, **Discard**, and **Cancel**. The same prompt appears when quitting with several modified tabs; each is handled in turn.

**Renaming.** Set the title in **Notebook → Notebook Settings…** (`Ctrl+Shift+,`); it changes the tab and window title, and seeds the filename for the next first save.

### Notebook pages

Long notebooks can be split into named pages. All pages in a notebook share one Maxima session and one shared symbol registry, so a variable or function defined on an earlier page remains available on later pages, and Lua or Math cells can use `${symbol}` values from any page. A new notebook starts with **Page 1**; a page always exists and the last remaining page cannot be deleted.

| Action | Where | Shortcut |
| --- | --- | --- |
| New page | **Notebook → New Page**, the **Pages** panel's **New Page** button, or the **Outline** panel's **New Page** button | `Ctrl+Shift+T` |
| Previous / next page | **Notebook → Previous Page** / **Next Page** | `Ctrl+Alt+PgUp` / `Ctrl+Alt+PgDown` |
| Duplicate the current page | **Notebook → Duplicate Current Page**, or a page's **Page actions** menu | — |
| Delete the current page | **Notebook → Delete Current Page**, or a page's **Page actions** menu | — |
| Rename a page | Double-click its title in the **Pages** or **Outline** panel, or choose **Rename Page** | — |
| Reorder pages | Drag the grip in the **Pages** panel, or use **Move Page Up** / **Move Page Down** | — |
| Move a cell to another page | The **Move cell to another page** button in any cell header, or **Move to Page** in the **Outline** cell menu | — |

When a notebook has more than one page, the notebook page title shows **<Notebook> — <Page>**; the tab and window title show the notebook title, and the active page is highlighted in the **Pages** panel and the **Outline**. Switching pages does not mark the notebook dirty or add an undo step. Page operations themselves are undoable with `Ctrl+Z`.

**Saving and recovery** store every page and the active page. **Export Current Page** (under **File → Export** and the notebook's **Export** menu) writes only the active page; the normal export commands write all pages in order.

---

## 4. The six cell types

Insert cells from the **Cell** menu, from the footer buttons at the end of the notebook, or with a shortcut. The footer buttons are labelled **Add Math Cell**, **Add Gnuplot Cell**, **Add Markdown Note**, **Add LaTeX Cell**, **Add Lua Cell**, and **Add Image Cell**.

| Cell | Menu item | Shortcut | Notes |
| --- | --- | --- | --- |
| Math | **Cell → Insert Math Cell** | `Ctrl+Shift+M` | Maxima input, evaluated result, inline plots |
| Plot | **Cell → Insert Gnuplot Cell** | `Ctrl+Shift+G` | A standalone Gnuplot graph |
| Markdown | **Cell → Insert Markdown Note** | `Ctrl+Shift+N` | Opens in edit mode when inserted |
| LaTeX | **Cell → Insert LaTeX Cell** | `Ctrl+Shift+L` | Uses `pdflatex` + `dvisvgm` when trusted and available |
| Lua | **Cell → Insert Lua Cell** | `Ctrl+Shift+U` | Lua 5.4 script; globals, global functions, and `smax.set` publish shared symbols |
| Image | **Cell → Insert Image Cell** | `Ctrl+Shift+I` | Choose, drop, or paste an image |

Every cell has a header with:

- a chevron on the left to **collapse** the whole cell down to its one-line summary (hover shows **Collapse cell** / **Expand cell**);
- a type label (**Maxima**, **Gnuplot**, **Note**, **LaTeX**, **Lua**, or **Image**);
- a rename button to give the cell a **custom title** (press `Enter` to save, `Escape` to cancel, or clear the field to restore the automatic summary); the title also appears in the **Outline** dock;
- the main action for that type (**Evaluate**, **Plot**, or **Render**, plus **Edit**/**Done** for notes);
- a drag grip to reorder the cell, plus **Move cell up** and **Move cell down** buttons;
- **Delete cell**;
- for Math and Lua cells, an extra insert button below the cell.

Plot cells and inline Maxima plots have a *second* chevron that collapses only the rendered image (**Collapse plot** / **Expand plot**) while leaving the inputs and controls visible. A collapsed cell still shows its title or summary — for example a custom title, a plot title, or the first line of input. Clearing a custom title makes the header and the **Outline** fall back to that summary automatically.

Reordering by drag or by the arrow buttons can be undone, like most edits.

### Lua cells and shared symbols

Lua cells run the bundled Lua 5.4 interpreter in a background worker. They do not need a separate Lua installation. Press `Shift+Enter` or click **Evaluate** to run the script; **Esc** interrupts a long-running script without closing the notebook.

- Assign a global (`radius = 2.5`) or call `smax.set("radius", 2.5)` to publish a shared symbol.
- Global functions (`function f(x) ... end` or `f = function(x) ... end`) are published too, with their Lua source as the symbol value; `smax.set("f", function(x) ... end)` does the same. `local` variables, tables, closures that capture local variables, and functions whose source line is ambiguous (for example two functions on one line) stay private.
- `smax.get("name")` reads a symbol defined by any Lua or Math cell in the notebook; published Lua functions are returned as callable Lua functions. `smax.origin("name")` returns `"lua"`, `"maxima"`, or `nil`.
- In Math and Plot cells, write `${radius}` to substitute the shared value. Use `\${radius}` for a literal placeholder. In Math cells, unknown or malformed placeholders stop the cell before Maxima is called; Plot cells resolve registry values first and evaluate the remaining `${...}` expressions in Maxima.
- Published Lua functions can be called only as `${f(args)}`, for example `${square(5)}`. Arguments are evaluated in the Lua runtime's environment, so identifiers must be Lua globals or Lua expressions; for a published symbol such as a Maxima value, use `smax.get("name")` inside the call (for example `${square(smax.get("a"))}`). The call's finite number, boolean, or string result is substituted into Maxima or Gnuplot. For plots, use the returned value in an expression such as `${scale(3)} * x`. The older `${f}(args)` form is rejected, and a call that errors or returns no finite scalar value stops the cell with a clear error.
- The **Symbols** dock has a **Shared Symbols** section, and the **Inspector** lists the symbols owned by the selected Lua or Math cell. Plot placeholder chips show whether a value came from Lua or Maxima and jump to its defining cell.

Lua output is plain text. Print with `print(...)`, `io.write(...)`, or return a value; tables are shown in a readable Lua form. `debug`, `os.exit`, `io.read`, and reading from `io.stdin` are disabled so a cell cannot hang or terminate SMaxPlus.

**Syntax errors before you evaluate.** A Lua cell is checked with the bundled Lua 5.4 parser shortly after you stop typing. A mistake is listed under the editor in the **Problems** block, the card shows an error icon, and the left accent rail turns red. Nothing is executed for this check, so it is safe for unfinished code, and evaluating the cell reports the same line and wording. Expression cells such as `2 + 2` and empty cells are never marked.

**Linting with luacheck.** With **Settings → Lua Tooling → Linting** enabled, every Lua cell that parses is also checked by luacheck shortly after you stop typing. It reports unused variables and arguments, unreachable code, shadowed locals, and comparisons that can never be true. Assigning a global is how a cell publishes a shared symbol, and a global may already exist from an earlier evaluation in the same notebook, so luacheck's warnings about non-standard globals — setting, mutating, and reading them — are turned off. Everything else stays checked, including unused locals, shadowed variables, unreachable or empty branches, and assignments to read-only globals such as `math`. Findings appear in the same **Problems** block under the editor, with a line and a column. The cell text is sent to luacheck over its standard input, so nothing is written to disk for it, and the `smax` table is declared to luacheck so a normal cell calling `smax.set` or `smax.get` stays clean. If luacheck is missing or fails, no findings are shown: a linter problem never appears as a problem in your code.

**Language server.** **Settings → Lua Tooling → Language server** is off by default. When you enable it, lua-language-server adds the checks luacheck does not make — undefined globals, unknown table fields, wrong argument counts, and type mismatches — with a line and a column. Each cell is sent to the server as an unsaved document, so no cell file is created for it, and a server that is missing, slow, or fails to start is ignored silently while the syntax check and luacheck keep working. Checks run in short-lived rounds, so turning the toggle off stops new checks; a round already running finishes and closes its server.

**Formatting warnings.** Formatting and style findings — trailing whitespace, long lines, mixed indentation, naming conventions such as lowercase globals, and similar style checks — are hidden by default because they do not affect how a notebook cell works. Uncheck **Settings → Lua Tooling → Formatting warnings** to show them from both luacheck and the language server. Syntax errors, unused locals, undefined names, and type mismatches are still reported either way.

**Installing the tools.** Leave a path in **Settings → Lua Tooling** empty to search your `PATH`; the icon beside each field shows whether the tool was found, and **Re-check Tools** in Settings searches again after you install something outside SMaxPlus. **Install Missing Tools** in **Settings → Lua Tooling** installs what your enabled features need (the notebook banner covers Maxima and Gnuplot only), and reports every tool on a line of its own: what is being installed, how far a download got, where the tool was placed, or why it failed. **Cancel** stops a running installation or download.

Package names differ per system, so SMaxPlus asks your package manager first: Debian and Ubuntu package luacheck as `lua-check` and carry no lua-language-server, Arch Linux has both in its official repositories, Fedora and openSUSE have neither there, and on Windows winget provides `LuaLS.lua-language-server` only.

When the package manager has no package, SMaxPlus offers a pinned download of the tool's own release instead — luacheck 1.2.0, or the lua-language-server build for your system. The offer names the version, the size, and the host, and **nothing is downloaded until you allow it**. What arrives is checked against a pinned SHA-256; a mismatch is reported on that tool's line and the download is rejected without installing anything. It is unpacked only after verification into a folder of its own below the SMaxPlus data directory (shown in Settings as **Download folder**), and a tool found there is used before one on `PATH`. If neither route can provide a tool, it is named in the message instead of being dropped quietly.

**Opening a cell in your own editor.** Two buttons in the Lua cell header work with files on disk:

- **Open in external editor** writes the cell to a `.lua` file and opens it. By default your system's handler for Lua files is used; set a command such as `code %f` or `kate %f` under **Settings → Open Lua files with** to use a specific editor. While the file stays open in this session, further edits to the cell are written to it automatically, unless the file was changed in the editor since the last write.
- **Reload from file** appears once the cell has a file and imports the file's text back into the cell. If you changed the cell in SMaxPlus after the file was written, SMaxPlus asks first; an accepted reload can be undone with `Ctrl+Z`.

**Where the files live.** Cell files are written to a per-notebook directory under your application data directory (`lua-cells`), shown in **Settings → Lua cell files**, where you can also choose another directory or clear leftovers. The directory survives restarts; the files do not. A notebook's files are removed when the notebook is closed, and files left behind by a crash are removed at the next start. Files belonging to another running SMaxPlus window are never touched. Nothing is written unless you press the button, so a cell you never open stays out of your home directory.

---

## 5. Evaluating

- **Evaluate one cell:** press `Shift+Enter` in a Math or Lua cell, or click **Evaluate**. Markdown notes use `Shift+Enter` to render, and LaTeX cells use `Shift+Enter` to render. Plot cells use **Plot**; pressing `Enter` in the expressions or title field also renders, and `Shift+Enter` in a range field commits the value and renders.
- **Evaluate All:** **Cell → Evaluate All** or `Ctrl+Shift+Enter`. SMaxPlus walks the notebook from top to bottom: it evaluates every non-empty Math and Lua cell on every page in page order, re-renders Plot cells and LaTeX cells, and leaves editing mode for Markdown notes. Because each tab has one Maxima session and one shared symbol registry, calculations and symbols carry over between pages.
- **Evaluate Page:** **Cell → Evaluate Page** or `Ctrl+Alt+Return`. Runs only the active page, in cell order.
- **Interrupt:** press `Esc` or choose **Maxima → Interrupt Evaluation** while a calculation or Lua script is running. The session remains usable.
- **Start over:** **Maxima → Restart Maxima Kernel** replaces the Maxima session and clears its variables, functions, history, and Maxima-origin shared symbols. Lua-origin symbols are preserved.

The **Maxima** status dot in the tab strip shows the state of the current notebook's session: it is positive while Maxima is running, neutral while a calculation is busy, and negative if Maxima is missing, failed to start, or crashed. Hover it for the status text.

Math errors appear in a red banner inside the cell that caused them; other cells and the session are unaffected. The session badge is per tab, so two tabs can compute independently.

Maxima's `%` refers to the previous result. Multiple statements in one cell can be separated with `;` or `$`.

---

## 6. Math cells and output views

Type Maxima directly into the editor (the placeholder reads **Enter Maxima expression… (Shift+Enter evaluate · Ctrl+Space complete · F1 docs)**). Syntax highlighting, inline ghost-text completion, and parameter hints are available as you type:

- `Tab` accepts an inline ghost-text suggestion.
- `Ctrl+Space` opens the completion list; `Up`/`Down` move, `Tab` or `Enter` accept, `Esc` closes.
- `F1` looks up the selected symbol in the **Reference** panel. Evaluating `? topic` or `?? topic` does the same from the cell itself.

The header shows an execution count such as `[3]` after evaluation. The output area then offers five view modes, controlled by buttons:

| View | What it shows | Good for |
| --- | --- | --- |
| **2D Math** | Typeset mathematics from Maxima's TeX output (fractions, roots, integrals, sums, matrices, aligned equations) | Reading results; the default |
| **2D Text** | Maxima's 2D Unicode pretty-print | Copying 2D output as text |
| **Linear** | Maxima's plain linear text | Pasting into other programs |
| **LaTeX** | The raw LaTeX source | Reusing the formula in a paper |
| **Maxima** | The cell's plain Maxima input | Keeping the code visible — and including it in exports |

Use **Copy** to copy the current form: rendered math as an image in **2D Math**, or text in the other modes. If **2D Math** cannot represent an expression, an explanation appears and the 2D text output is shown alongside it.

The default view for new Math cells is set by **Settings → Default math output**, and can be changed per cell at any time.

---

## 7. Inline Maxima plots and extracting to a Plot cell

When a Math cell evaluates `plot2d`, `plot3d`, or `contour_plot`, SMaxPlus captures the plot and renders it inline with Gnuplot. A **Captured Maxima Plot (Gnuplot)** section appears below the result with:

- a chevron to collapse just the image;
- **Extract to Plot Cell**;
- **Open in Inspector**;
- **SVG** and **PNG** export buttons.

Click **Extract to Plot Cell** to turn the captured plot into a real Gnuplot cell directly below the Math cell. The new cell is **bound** to that Math cell: it follows the captured plot and keeps your plot customizations. The Math cell then shows a compact badge — **Plot extracted to linked Gnuplot cell below** — with a **Focus Plot Cell** button.

A bound Plot cell displays **Bound to Maxima evaluation** and offers:

- **Focus Math Cell** — jump back to the source calculation;
- **Auto-update** — re-render this plot whenever the linked Math cell is evaluated (on by default);
- **Make Independent** — detach the plot from Maxima and unlock its **Expressions** field for standalone editing.

While a plot is bound, its **Expressions** field is read-only and explains: **Driven by linked Maxima evaluation (click Make Independent to edit)**.

The Inspector shows the same relationship as **Inline Maxima plot**, **Extracted to linked Gnuplot cell**, or **Bound to Maxima evaluation**, with **Extract to Plot Cell** / **Open Linked Plot Cell** as appropriate.

---

## 8. Plot cells

Insert a Plot cell (**Cell → Insert Gnuplot Cell**, `Ctrl+Shift+G`) and choose a mode from the selector in its header:

| Mode | Label | Input |
| --- | --- | --- |
| 2D function | **2D Function y = f(x)** | One or more comma-separated expressions, e.g. `sin(x), cos(x)` |
| 3D surface | **3D Surface z = f(x, y)** | One expression of `x` and `y`, e.g. `sin(sqrt(x^2+y^2))/sqrt(x^2+y^2)` |
| Parametric | **Parametric (x(t), y(t))** | Comma-separated `x(t), y(t)` pairs over the `t Range` |
| Polar | **Polar r = f(t)** | Radius expressions `r(t)` over the `t Range` |
| Raw script | **Raw Gnuplot Script** | Your own Gnuplot commands, one supported plot or styling command per line |

Structured modes accept `^` or `**` for exponents. Raw scripts must use `**` for powers, and SMaxPlus controls the output format and theme colors. A new Plot cell shows **Click Plot to render this Gnuplot chart** until you render it.

### Reuse a Maxima result in a plot

1. In a Math cell, evaluate `a: 3` followed by `f(x) := a*sin(x)`.
2. Add a standalone 2D Plot cell. Enter `${f(x)}, ${diff(f(x), x)}` in **Expressions** and `Amplitude = ${a}` in **Title**.
3. Enter `-${a}` and `${a}` in the two **X Range** fields. Press `Shift+Enter` in the last field to plot the function and its derivative.

Use `${...}` in standalone 2D, 3D, parametric and polar plots, including axis labels and active range fields. A backslash before the opening dollar sign displays literal text such as `\${a}` in a label. Raw Gnuplot scripts and plots linked to Math cells keep their existing syntax.

**Plot** and **Run All** evaluate these expressions in the notebook's Maxima session. Review expressions in shared notebooks before running them. After changing a Math cell, plot again to pick up the new values. Changes to appearance and image exports reuse the last evaluated values. After reopening a notebook, evaluate the definitions and plot again before exporting an image.

Zoom and pan replace expression bounds on the affected axes with numbers. **Undo** restores the expressions.

### Cell controls

Below the header you can edit **Expressions**, **Title**, **X Range** (or **t Range** for parametric/polar), and toggle **Grid**, **Legend**, and **Auto Y** (with **Y** min/max fields when Auto Y is off). `Shift+Enter` in a range field commits the value and renders the plot.

The action bar under the inputs provides:

- collapse/expand the plot image;
- **Zoom in**, **Zoom out**, **Pan left**, **Pan right**, **Reset plot view**;
- for 3D plots, **Rotate 3D view left** and **Rotate 3D view right**;
- **Script** to show the generated Gnuplot script;
- **SVG** and **PNG** export.

The same zoom, pan, rotation, and reset controls are in the Inspector.

### Styling and configuration

Open the Inspector (click **Inspector** in the Plot cell header, or select the cell and use the **Inspector** dock view) to configure:

- **Editor style** — **Follow Default (…)** (default **System Theme**), **System Theme**, **Light**, **Dark**, **Classic Gnuplot**;
- **Export style** — **Follow Default (…)** (default **Classic Gnuplot**), **Classic Gnuplot**, **System Theme**, **Light**, **Dark**;
- **Size** — **Use default (760 × 440)**, or explicit **Width (px)** and **Height (px)**;
- **Title**, **X Axis**, **Y Axis**, and (for 3D) **Z Axis**;
- **t Range**, **X Range**, **Y Range**, and **Auto Y**;
- **Grid** and **Legend**;
- **Samples** (standalone Plot cells; not applied in raw-script mode);
- **Elevation (X)** and **Azimuth (Z)** for 3D plots;
- a collapsible **Gnuplot Script** viewer showing the generated script.

With **Auto-update** on (the checkbox next to **Plot Configuration**), changes re-render automatically after a short pause. Turn it off to edit several fields at once and commit with **Apply & Plot**. The same setting lives in **Settings → Inspector** as **Automatically re-render plots when configuration changes**.

---

## 9. Markdown, LaTeX, and Image cells

### Markdown notes

Notes render as formatted Markdown. A rendered note can be edited by double-clicking it or clicking **Edit**; the button becomes **Done**. `Shift+Enter` in the editor also renders it. Headings, lists, emphasis, and links render in the note, and `$...$` / `$$...$$` math delimiters are preserved for LaTeX and Markdown export rather than typeset inside the note. Headings are useful for structuring a report: TeX export can turn them into numbered sections.

### LaTeX cells

Write bare display math (for example `\int_{-\infty}^{\infty} e^{-x^2}\,dx = \sqrt{\pi}`) or full LaTeX fragments and environments (`align`, tables, custom macros). `Shift+Enter` or **Render** compiles the cell.

- **Preamble** opens **Notebook Settings…** so you can add per-notebook packages and macros. `amsmath`, `amssymb`, `mathtools`, and `xcolor` are already loaded.
- Rendering uses `pdflatex` + `dvisvgm` when both are installed and enabled (**Settings → Use pdflatex when installed**).
- When external LaTeX is unavailable, disabled, or not yet trusted, the cell falls back to the built-in math renderer and says why below the result. **Notebook → Re-render LaTeX Cells** retries after you change settings or trust.

**Trust.** Notebooks you open from disk start *untrusted*: previews and PDF export use the built-in renderer instead of running external LaTeX, because LaTeX can read local files. Choose **Notebook → Trust Notebook LaTeX…** for the current tab, confirm **Trust Notebook LaTeX?**, and SMaxPlus enables external LaTeX until you close that notebook. Only trust notebooks whose source you know. New notebooks start trusted. The trust state is not saved in the `.smax` file. See [LaTeX trust](../GLOSSARY.md#8-latex-terms) for the exact semantics.

### Image cells

Add an image by:

- **Choose Image…** (embedded by default) or **Link File…** (keeps a link to an external file);
- dragging a file onto the cell;
- pasting from the clipboard with `Ctrl+V`, or **Paste from Clipboard**.

Supported formats are PNG, JPEG, SVG, WebP, GIF, and BMP. Pasted SVGs — including plots copied with **Copy SVG** — keep their vector form.

The cell header offers **Replace image…**, **Copy image to clipboard**, **Save image to file…**, **Inspector**, and **Delete cell**. The Inspector adds:

- **Display** — **Caption**, **Width** (**Auto** or 10–100 %), and **Alignment** (left, center, right);
- **Storage** — **Embedded in notebook (size)** or **Linked file: …**, with **Reload** / **Embed** and **Link to File…**;
- **Copy Image**, **Save Image…**, **Replace…**, and **Paste**.

A linked file that has moved or disappeared shows an error banner with **Locate File…** and **Retry**. Embedded images larger than 10 MB produce a warning and an offer to **Link to File…** to keep the notebook small.

Images are included in PDF, LaTeX, and Markdown exports.

---

## 10. The Inspector

The Inspector is context-sensitive. Select a Plot cell, an Image cell, or a Math cell with a rendered inline plot, then open the **Inspector** tab. Adding a Plot or Image cell opens it for you; **Open in Inspector** on a cell does the same.

With nothing selected it shows **No Cell Selected** and explains what can be inspected, with an **Add Gnuplot Cell** shortcut.

- **Plot / inline Maxima plot:** **Copy SVG**, **Copy PNG**, **Export SVG**, **Export PNG**, a live preview, zoom/pan/3D controls, the Maxima link controls described in [§7](#7-inline-maxima-plots-and-extracting-to-a-plot-cell), the collapsible **Plot Configuration** described in [§8](#8-plot-cells), and the **Gnuplot Script** viewer.
- **Image:** image actions, format/dimensions/size metadata, **Display** options, and **Storage** options described in [§9](#9-markdown-latex-and-image-cells).

The Inspector follows the cell you select; it is not the same as the keyboard-focused cell. Its preview shows the current editor style.

---

## 11. Dock views and layout

The window has two symmetric side panels — **Left** and **Right** — around the notebook. Each panel holds tabs for the tool views:

| View | What it is for |
| --- | --- |
| **Palette** | Quick-insert **Constants & Greek**, **Calculus**, and **Algebra & Matrices** snippets into the active Math cell |
| **Outline** | Collapsible page headers with numbered cell custom titles or summaries; click a cell to switch to its page and jump to it; **New Page** at the bottom |
| **Pages** | Page list with active-page highlighting, inline rename, duplicate/delete/move actions, and **New Page** at the bottom |
| **Inspector** | Plot and image configuration, preview, and export; owned shared symbols for the selected Lua or Math cell |
| **Symbols** | **Variables**, **Functions**, and **Shared Symbols** from the Maxima session and the notebook-wide symbol registry; click to insert a name, or use the help button to inspect it |
| **Reference** | Searchable Maxima reference with categories, signatures, examples, **See Also**, and the live **Maxima Manual**; **Insert** and **Try** |

By default the Left panel shows **Palette**, **Outline**, and **Pages**, and the Right panel shows **Inspector** and **Symbols**. **Reference** is docked on the right but hidden until you turn it on from **View → Maxima Reference** (or press `F1` in a Math cell, which opens it automatically). Existing configurations gain **Pages** as a visible left-panel tab.

You can rearrange everything:

- resize a panel by dragging the split handle next to it;
- hide a panel from **View → Show Left Panel** / **Show Right Panel** or its collapse button;
- drag a tab within its panel to reorder it, or drag it to the other panel (drop hints read **Drop tab to dock in Left Panel** / **… Right Panel**; when the target panel is hidden, drop on the **Dock Left** / **Dock Right** edge zone);
- right-click a tab for **Move Tab Left**, **Move Tab Right**, **Move to Right Panel** / **Move to Left Panel**, and **Hide <view>**;
- use **View → Move View to Panel** for the same moves from the menu;
- restore the original arrangement with **View → Reset Panel Layout**.

In narrow panels the tab strip and the Reference category filters scroll horizontally; the scrollbar appears below the buttons only while needed.

---

## 12. Notebook settings, preamble, and LaTeX trust

**Notebook → Notebook Settings…** (`Ctrl+Shift+,`) configures the current notebook. It is also reachable from the gear button in the tab bar and from a LaTeX cell's **Preamble** button.

| Setting | Effect |
| --- | --- |
| **Notebook title** | Renames the tab and window title, and seeds the first-save filename |
| **Export 2D Math results as LaTeX instead of graphics** | In PDF/TeX export, **2D Math** results become real LaTeX (`true` by default) rather than images |
| **Use numbered section headings when converting notes to TeX** | Markdown headings become numbered sections instead of unnumbered ones |
| **Include notebook cell frames and execution badges in PDF** | Adds notebook-style frames and `[N]` badges to the PDF (clean document by default) |
| **Custom LaTeX Preamble** | Optional `\usepackage` / `\newcommand` lines compiled with every LaTeX cell in this notebook |

The preamble is saved inside the `.smax` file, so the notebook travels with its packages and macros. Remember that anyone who trusts the notebook also runs this preamble. Press `Tab` from the preamble editor to reach the dialog buttons; `Ctrl+Tab` / `Shift+Tab` move focus in the other cell editors.

**Trust** is separate from the preamble: a notebook opened from disk stays untrusted until you choose **Notebook → Trust Notebook LaTeX…** for that tab. See [§9](#latex-cells) and [LaTeX terms](../GLOSSARY.md#8-latex-terms).

---

## 13. Export formats

Use **File → Export** (or the notebook page's **Export** menu) to produce a finished report. Exports run in the background; a message appears in the notebook when they finish. **File → Export → Export Current Page** (and **Export Current Page** in the notebook's **Export** menu) exports only the active page; when a notebook has two or more pages, full exports add page headings and page breaks in PDF, LaTeX, and Markdown, and page banners in Maxima scripts.

| Format | Menu item | Extension | What you get |
| --- | --- | --- | --- |
| PDF | **PDF Document (.pdf)…** | `.pdf` | A4 report; plots and LaTeX render as vector graphics; optional cell frames and badges |
| LaTeX | **LaTeX (.tex)…** | `.tex` | Standalone `article`; Markdown converted to TeX; companion PNGs in `<name>_assets/` when needed |
| Markdown | **Markdown (.md)…** | `.md` | Report Markdown; companion PNGs in `<name>_assets/` |
| Maxima script | **Maxima Script (.mac)…** | `.mac` | Runnable batch file; Markdown notes become comments; Plot cells become `plot2d`/`plot3d` calls |
| Notebook | **File → Save** / **Save As…** | `.smax` | The editable notebook, including settings |
| Plot image | **SVG** / **PNG** on a Plot cell, captured plot, or Inspector; **Copy SVG** / **Copy PNG** for the clipboard | `.svg` / `.png` | One plot, vector or high-resolution raster |
| Image | **Save image to file…**, **Save Image…**, or **Copy Image** | original type (`.png`, `.jpg`, `.svg`, …) | The exact image used in the notebook |

Export notes:

- Each Math cell is exported in *its currently selected output view*. Choose **Maxima** on a cell when you want its plain Maxima code included instead of only the result.
- Lua cells export their code as a `lua` code block in Markdown, as a `minted` `lua` block in LaTeX, and as syntax-highlighted code in PDF, together with their plain-text output when present. Compiling an exported `.tex` file with Lua cells requires the LaTeX `minted` package, Pygments (`pygmentize`), and `-shell-escape`. Maxima script (`.mac`) exports cannot run Lua, so Lua cells are omitted with a comment explaining why.
- With **2D Math** and **Export 2D Math results as LaTeX** enabled, results are emitted as proper LaTeX; otherwise they are rendered as high-DPI PNGs in the asset folder.
- Plot **export style** is used for exports, which is why a Breeze-themed preview can still produce a **Classic Gnuplot** figure in the report.
- PDF embeds graphics directly instead of creating an asset folder.
- Platform file names are completed with the correct extension if you omit it.

Full format-by-format details: [Multi-Format Notebook Export](../developer/EXPORT.md). Save-file details: [Persistence](../developer/PERSISTENCE.md).

---

## 14. Connect an AI assistant (MCP)

SMaxPlus includes an optional local **Model Context Protocol (MCP)** server that lets a compatible AI assistant read, edit, evaluate, plot, and export your **open** notebooks, including their pages. It is **off by default**.

1. Open **Settings → AI / MCP Server** (`Ctrl+,`) and enable **Enable local MCP server**.
2. Optionally enable **Allow MCP clients to change preferences**. Executable paths remain read-only.
3. Copy the client configuration shown under **Client configuration** with **Copy Client Config**, or add it to your assistant's MCP settings:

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

4. Watch the **Status** row in Settings: it reports whether the server is listening and whether a client is connected.

The MCP status dot sits next to the Maxima dot in the tab bar. It turns positive when an assistant is connected, highlighted when the server is listening, and negative otherwise; click it to open Settings. Only one client connects at a time. The assistant works on the live notebooks you already have open, so changes appear immediately in the UI. `smaxplus --mcp` starts the relay and can launch the GUI automatically (waiting up to 15 seconds) when the server is enabled.

For tool names, protocol details, and guard rails, see [Embedded MCP Server](../developer/MCP.md); for the user-facing summary, see [AI Assistant Integration](../../README.md#ai-assistant-integration-mcp).

---

## 15. Keyboard shortcuts

### Notebook and window

| Shortcut | Action |
| --- | --- |
| `Ctrl+N` | New notebook |
| `Ctrl+O` | Open notebook |
| `Ctrl+S` | Save |
| `Ctrl+Shift+S` | Save As |
| `Ctrl+W` | Close notebook |
| `Ctrl+Q` | Quit |
| `Ctrl+Z` | Undo |
| `Ctrl+Shift+Z` | Redo |
| `Ctrl+Shift+,` | Notebook Settings |
| `Ctrl+Shift+T` | New page |
| `Ctrl+Alt+PgUp` / `Ctrl+Alt+PgDown` | Previous / next page |
| `Ctrl+,` | Configure SMaxPlus (Settings) |
| `Alt` + underlined letter | Open a menu (for example `Alt+H` for Help in English) |

### Cells

| Shortcut | Action |
| --- | --- |
| `Shift+Enter` | Evaluate the active Math or Lua cell; render a Markdown note or LaTeX cell; commit a plot range field and render |
| `Ctrl+Shift+Enter` | Evaluate All pages (the **Cell** menu displays this as `Ctrl+Shift+Return` — the same key) |
| `Ctrl+Alt+Return` | Evaluate the active page |
| `Ctrl+Shift+M` | Insert Math cell |
| `Ctrl+Shift+G` | Insert Gnuplot cell |
| `Ctrl+Shift+N` | Insert Markdown note |
| `Ctrl+Shift+L` | Insert LaTeX cell |
| `Ctrl+Shift+U` | Insert Lua cell |
| `Ctrl+Shift+I` | Insert Image cell |
| `Esc` | Dismiss completion, or interrupt a running Maxima or Lua evaluation |
| `Ctrl+Tab` | Move focus out of a cell editor |
| `Shift+Tab` | Move focus backward |
| `Tab` | Accept inline ghost-text completion (and move forward in the preamble) |
| `Ctrl+Space` | Open the Maxima completion list |
| `F1` | Look up the symbol in the Reference panel (or evaluate `? topic` / `?? topic`) |
| `Ctrl+V` | Paste an image into an Image cell |

Drag a cell's grip (or use its up/down arrows) to reorder cells. Click a cell's left chevron to collapse it; use the second chevron on a plot to hide just the image.

---

## 16. Common workflows

- **Quick calculation.** `Ctrl+N`, type into the Math cell, `Shift+Enter`, then choose the output view and click **Copy**.
- **Explain a derivation.** Insert a Markdown note (`Ctrl+Shift+N`) above or below each Math cell, write the reasoning, and press `Shift+Enter` to render.
- **Graph a function without Maxima plotting syntax.** Add a Gnuplot cell (`Ctrl+Shift+G`), enter `sin(x), cos(x)`, press **Plot**, then refine ranges, title, and style in the Inspector.
- **Keep a plot beside its calculation.** Evaluate `plot2d(...)` in a Math cell, click **Extract to Plot Cell**, and leave **Auto-update** on so the graph follows later evaluations.
- **Include a screenshot.** Add an Image cell (`Ctrl+Shift+I`), paste with `Ctrl+V`, add a caption in the Inspector, and set a width or alignment.
- **Share a value between engines.** Add a Lua cell (`Ctrl+Shift+U`), write `radius = 2.5`, evaluate it, then use `${radius}` in a Math or Plot cell. The **Symbols** dock shows the value and its **Lua** origin.
- **Produce a report.** Write Markdown headings and notes, choose each Math cell's output view, then **File → Export → PDF Document (.pdf)…**. Enable cell frames in Notebook Settings if you want the notebook look.
- **Reuse a notebook as code.** Export **Maxima Script (.mac)** and run the file in Maxima; notes are preserved as comments.

---

## 17. Walkthrough: from an integral to a linked plot

> This is a **manual walkthrough** of the actual UI, not an automated test. It uses the default settings, with Maxima and Gnuplot installed.

1. **Create a notebook.** Choose **File → New Notebook** (`Ctrl+N`). A new tab such as **Notebook 1** opens with one empty Math cell. (You can also use the **Welcome to SMaxPlus** notebook and its integration cell.)
2. **Enter an integral.** Click the Math cell editor (placeholder **Enter Maxima expression…**) and type:

   ```maxima
   integrate(x^2 / (1 + x^2), x)
   ```

3. **Evaluate it.** Press `Shift+Enter` or click **Evaluate**. While it runs, the cell shows a busy indicator. When it finishes, the header shows an execution count like `[1]`, and the result appears in **2D Math**.
4. **Inspect the result.** In the output row, click **2D Math**, **2D Text**, **Linear**, **LaTeX**, and **Maxima** to compare the same result in different forms. Click **Copy** while **2D Math** is selected to copy the rendered formula.
5. **Add a second calculation for a plot.** Press `Ctrl+Shift+M` to insert another Math cell and type:

   ```maxima
   plot2d([sin(x), cos(x)], [x, -%pi, %pi])
   ```

   Press `Shift+Enter`. A **Captured Maxima Plot (Gnuplot)** section appears below the result, with **SVG** and **PNG** buttons and a chevron that collapses only the plot.
6. **Extract the plot.** Click **Extract to Plot Cell**. A **Gnuplot** cell is inserted directly below, the Inspector opens on it, and the notebook scrolls to it. The Math cell now shows **Plot extracted to linked Gnuplot cell below** with **Focus Plot Cell**.
7. **Confirm the link.** The new Gnuplot cell shows **Bound to Maxima evaluation**, **Focus Math Cell**, **Auto-update**, and **Make Independent**. Its **Expressions** field is locked and reads **Driven by linked Maxima evaluation (click Make Independent to edit)**.
8. **Adjust the appearance.** In the Inspector, leave **Auto-update** on next to **Plot Configuration**, change **Editor style** to **Dark**, and watch the preview re-render. Set a **Title** and axis labels if you like. Use **Export SVG** or **Export PNG** (or **Copy SVG** / **Copy PNG**) for a standalone figure.
9. **Save the notebook.** Press `Ctrl+S`. The save dialog suggests a `.smax` filename based on the notebook title; accept or edit it. The **•** marker disappears from the tab.
10. **Export a report.** Choose **File → Export → PDF Document (.pdf)…**, pick a location, and wait for the completion message. The integral appears as typeset math and the extracted plot as a graphic in the PDF.

Later, if you edit the original Math cell and press `Shift+Enter`, the bound Plot cell re-renders automatically as long as **Auto-update** is on. Choose **Make Independent** when you want to edit the plot's expressions by hand.

---

## 18. Where to learn more

- [SMaxPlus Glossary](../GLOSSARY.md) — precise meanings of notebook, cell, bound plot, output view, trust state, and export terms.
- [Building & Testing](../developer/BUILDING.md) — dependencies, building from source, tests, and advanced installer options.
- [Architecture](../developer/ARCHITECTURE.md) — subsystems, data flow, and CI.
- [Multi-Format Notebook Export](../developer/EXPORT.md) — exactly what each export format contains.
- [Persistence](../developer/PERSISTENCE.md) — what a `.smax` file stores.
- [Embedded MCP Server](../developer/MCP.md) — AI assistant setup and tools.
- [Settings](../developer/SETTINGS.md) and [Gnuplot Engine](../developer/GNUPLOT_ENGINE.md) — defaults, styles, and plot internals.
- [README](../../README.md) — feature overview, installation, and a quick start.

UI labels and shortcut strings in this guide come from `src/qml/Main.qml`, `src/qml/GuidePage.qml`, `src/qml/NotebookPage.qml`, and the six cell cards (`MathCellCard.qml`, `LuaCellCard.qml`, `PlotCellCard.qml`, `MarkdownCellCard.qml`, `LatexCellCard.qml`, `ImageCellCard.qml`), plus the dock views and dialogs. Where the UI and code vocabulary differ, the [Glossary](../GLOSSARY.md) records both.
