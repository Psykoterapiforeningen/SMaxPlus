import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Kirigami.ScrollablePage {
    id: guidePage

    property int initialTab: 0 // 0 = SMaxPlus, 1 = Maxima, 2 = Gnuplot, 3 = Lua Tools
    signal tryExample(string maximaExpr)
    signal tryPlotExample(string mode, string title, string expressions)

    title: i18n("Guides & Documentation")
    padding: Kirigami.Units.largeSpacing

    header: Controls.ToolBar {
        contentItem: RowLayout {
            spacing: Kirigami.Units.smallSpacing

            Controls.TabBar {
                id: guideTabs
                Layout.fillWidth: true
                currentIndex: guidePage.initialTab

                Controls.TabButton {
                    text: i18n("SMaxPlus Guide")
                    icon.name: "dk.insanitysmp.smaxplus"
                }
                Controls.TabButton {
                    text: i18n("Maxima Guide")
                    icon.name: "accessories-calculator"
                }
                Controls.TabButton {
                    text: i18n("Gnuplot Guide")
                    icon.name: "office-chart-line"
                }
                Controls.TabButton {
                    text: i18n("Lua Tools")
                    icon.name: "text-x-script"
                }
            }
        }
    }

    ColumnLayout {
        width: Math.min(guidePage.width - Kirigami.Units.largeSpacing * 2, Kirigami.Units.gridUnit * 54)
        anchors.horizontalCenter: parent ? parent.horizontalCenter : undefined
        spacing: Kirigami.Units.largeSpacing

        // TAB 0: SMaxPlus Guide
        ColumnLayout {
            Layout.fillWidth: true
            visible: guideTabs.currentIndex === 0
            spacing: Kirigami.Units.mediumSpacing

            Kirigami.Heading {
                level: 2
                text: i18n("Getting Started with SMaxPlus")
            }

            Controls.Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                textFormat: Text.MarkdownText
                text: i18n(
                    "SMaxPlus is a mathematical notebook combining persistent **Maxima** computer algebra sessions with 2D mathematical typesetting and integrated **Gnuplot** plotting.\n\n" +
                    "If Maxima or Gnuplot is missing, choose **Install** in the notebook banner or **Settings** and approve any system prompts. If you install a tool separately, choose **Re-check Tools** in **Settings**.\n\n" +
                    "### Notebook Cells\n" +
                    "- **Math Cells**: Write Maxima expressions with syntax highlighting and press **Shift+Enter** to evaluate. Switch output display between **2D Math**, **2D Text**, **Linear**, **LaTeX**, and **Maxima**, or copy results with one click. The **2D Math** view typesets binomial coefficients, one-sided limits, and matrix powers, with stretching delimiters and non-overlapping integral limits. PDF and TeX exports follow each cell's selected format so exported files read like a clean report (select **Maxima** on a cell when you want its plain Maxima code included).\n" +
                    "- **Gnuplot Cells**: Graph 2D functions, 3D surfaces, parametric curves, polar plots, or custom Gnuplot scripts with zoom, pan, 3D rotation, full Inspector configuration, and SVG/PNG export. Captured inline Maxima plots can also be exported directly as SVG or PNG. Plot navigation and linked-cell status stay grouped on the left, with export and link actions on the right; groups move onto separate lines in narrow panes.\n" +
                    "- **Markdown Notes**: Document derivations and explanations; double-click to edit and press **Shift+Enter** to render.\n" +
                    "- **LaTeX Cells**: Write bare display math or full LaTeX prose and environments (`align`, tables, custom macros). Uses `pdflatex` + `dvisvgm` when installed (configurable in Settings) and falls back automatically to the built-in math renderer. Customize per-notebook packages and macros via **Notebook → Notebook Settings…** or the **Preamble** button. Opened notebooks use the built-in renderer until you choose **Notebook → Trust Notebook LaTeX…** for the current tab. Only trust notebooks from a source you know.\n" +
                    "- **Image Cells**: Add images (PNG, JPEG, SVG, WebP, GIF, or BMP) by choosing a file, dragging and dropping onto the cell, or pasting from the clipboard (`Ctrl+V`). Pasted SVGs, including copied plots, keep their vector format. Images are embedded in your `.smax` file by default or can be linked to external files, with captions, width scaling, alignment, and storage options in the **Inspector**, and full export to PDF, LaTeX, and Markdown.\n" +
                    "- **Lua Cells**: Write Lua 5.4 scripts with syntax highlighting and press **Shift+Enter** to run them. Lua runs on a background worker, so long loops keep the window responsive and **Esc** interrupts them. Assigning a global (for example `a = 42`), defining a global function (`function f(x) return x^2 end`), or calling `smax.set(\"a\", 42)` publishes a shared symbol; use `smax.get(\"name\")` and `smax.origin(\"name\")` to read symbols defined by Lua or Maxima, including callable published Lua functions. Local variables (`local x = 1`), tables, and closures that capture locals stay private; keep each published function on its own line. Call a published function from Math or Plot cells only as `${f(args)}` (for example `${square(5)}`): arguments are evaluated in Lua, so identifiers must be Lua globals or Lua expressions (use `smax.get(\"name\")` for a published symbol such as a Maxima value). The call runs in Lua and its finite number, boolean, or string result is returned to Maxima or Gnuplot. The older `${f}(args)` form is not supported. Lua cells are also checked for syntax errors before you evaluate them: a problem is listed under the editor as a line number and message, and evaluating reports the same line. Use **Open in external editor** to edit the cell as a `.lua` file in your own editor, and **Reload from file** to bring the file's text back; the file directory survives restarts but the files do not.\n" +
                    "- **Reorder Cells**: Drag the grip at the right of a cell's header to move it elsewhere in the notebook, or use its up and down arrows. Moves can be undone.\n\n" +
                    "- **Collapsible Cells & Plots**: Collapse any cell down to a summary header using its left chevron; Plot cells and inline Maxima plots also include a separate chevron to collapse only the plot image while keeping controls visible.\n\n" +
                    "- **Cell Titles & Outline**: Click the rename button in any cell header (or its header text) to set a custom title. Press **Enter** to save, **Escape** to cancel, or clear the field to return to the automatic summary. Custom titles appear in both the cell header and the **Outline** dock, and title edits can be undone.\n\n" +
                    "### Shared Symbols and `${...}` Placeholders\n" +
                    "Math and Lua cells share one symbol registry per notebook, across all pages. Evaluate `a = 3` in a Lua cell (or `a : 3` in a Math cell), then write `${a} * sin(x)` in a Math or Plot expression. `${...}` is replaced before Maxima or Gnuplot sees the text. Use `\\${...}` when you need the literal placeholder, for example inside a Maxima string. In Math cells, unknown or malformed placeholders fail fast with a clear error instead of being sent to Maxima; Plot cells resolve registry values first and use Maxima only for the remaining expressions. The **Symbols** dock lists shared symbols with their **Lua** or **Maxima** origin, and Plot placeholder chips let you jump to the cell that defined a symbol. Restarting Maxima clears Maxima-origin symbols but keeps Lua-origin symbols. Markdown, LaTeX, and PDF exports include Lua code with syntax highlighting and its plain-text output; LaTeX uses the `minted` package for Lua code, so compile exported `.tex` files with `-shell-escape` when `minted` and Pygments are installed. Maxima script (`.mac`) exports omit Lua cells and add a note explaining why.\n\n" +
                    "### Notebook Pages\n" +
                    "- Split a long notebook into named pages that share one Maxima session and one shared symbol registry. Add a page with **Notebook → New Page** (`Ctrl+Shift+T`) or the **New Page** button in the **Pages** and **Outline** panels. Rename by double-clicking a page title, reorder by dragging its grip, and duplicate or delete from the page's **Page actions** menu.\n" +
                    "- Switch pages from the **Pages** panel, the collapsible **Outline**, or **Notebook → Previous Page / Next Page** (`Ctrl+Alt+PgUp` / `Ctrl+Alt+PgDown`). Switching pages does not mark the notebook dirty.\n" +
                    "- **Cell → Evaluate Page** (`Ctrl+Alt+Return`) runs only the active page; **Evaluate All** (`Ctrl+Shift+Enter`) runs every page in order. Export only the active page with **File → Export → Export Current Page**.\n\n" +
                    "### Interactive variables\n" +
                    "Choose **Cell → Add Slider…** to control a variable across Math and Plot cells. See **Sliders and tracing** in the Gnuplot Guide for an example.\n\n" +
                    "### Recovering Unsaved Work\n" +
                    "Every 30 seconds, SMaxPlus saves a local recovery copy of changed notebooks, including new ones. Adjust the interval in **Settings → Notebook Recovery** or set it to 0 to turn autosave off. Use **Save** to update your original file.\n\n" +
                    "After an unexpected exit, choose **Recover** to open a copy in a new tab. You can also return to **File → Recover Notebooks…** later. Review the copy and use **Save As** to keep it. If the original file changed elsewhere, choose a different filename to preserve both versions.\n\n" +
                    "### Dockable Panels & Views\n" +
                    "- Both the **Left** and **Right** panels can be resized using the vertical split handles or hidden from the **View** menu or each panel's collapse button.\n" +
                    "- Reorder tool views (**Palette**, **Outline**, **Pages**, **Inspector**, **Symbols**, **Reference**) within a panel or move them between the Left and Right panels by **dragging a tab**, right-clicking a tab, clicking the arrow button in the panel header, or via **View → Move View to Panel**.\n\n" +
                    "In narrow panels, dock tabs and Reference category filters scroll horizontally, with their scrollbar below the buttons. In narrow notebook panes, insertion buttons wrap onto additional lines and plot action groups move to separate lines while keeping their controls together. Plot controls stay vertically centered with consistent spacing. Completion can open above the cursor when there is little room below. On the first save, the filename is suggested from the notebook title and can be edited in the dialog. Notebook exports and plot exports or copies run in the background. The notebook shows a message when they finish.\n\n" +
                    "### Keyboard Shortcuts\n" +
                    "- **Ctrl+Tab** moves focus out of a cell editor. **Shift+Tab** moves focus backward. In Notebook Settings, **Tab** leaves the LaTeX preamble editor.\n" +
                    "- **Alt** and the underlined menu letter open a menu. Press an underlined letter in the open menu to run its action.\n" +
                    "- `Ctrl+Z` / `Ctrl+Shift+Z` — Undo / Redo notebook edits (typing, adding/deleting/moving cells, plot changes, clearing outputs)\n" +
                    "- `Shift+Enter` — Evaluate active cell; in a Plot X/t or Y range field, commit the value and render the plot\n" +
                    "- `Ctrl+Shift+Enter` — Evaluate all cells on all pages\n" +
                    "- `Ctrl+Alt+Return` — Evaluate the active page\n" +
                    "- `Ctrl+Shift+T` — New page; `Ctrl+Alt+PgUp` / `Ctrl+Alt+PgDown` — Previous / next page\n" +
                    "- `Ctrl+Shift+M` / `Ctrl+Shift+G` / `Ctrl+Shift+N` / `Ctrl+Shift+L` / `Ctrl+Shift+I` / `Ctrl+Shift+U` — Insert Math cell / Gnuplot cell / Markdown note / LaTeX cell / Image cell / Lua cell\n" +
                    "- `Ctrl+Shift+,` — Notebook Settings (title, PDF/TeX export options, and custom LaTeX preamble)\n" +
                    "- `Tab` / `Ctrl+Space` — Accept inline ghost-text completion / open Maxima completion list\n" +
                    "- `F1` (or evaluate `? topic` / `?? topic`) — Look up symbol in the dockable Maxima Reference panel\n" +
                    "- `Esc` — Dismiss completion or interrupt running Maxima or Lua evaluation\n" +
                    "- `Ctrl+N` / `Ctrl+O` / `Ctrl+S` — New / Open / Save `.smax` notebook\n" +
                    "- `Ctrl+,` — Configure SMaxPlus (Maxima/Gnuplot paths, precision, Breeze/Fusion theme & Light/Dark mode, completion insertion mode, font, plot defaults, AI / MCP server)\n\n" +
                    "### AI Assistant Integration (MCP)\n" +
                    "- Open **Settings → AI / MCP Server** (`Ctrl+,`) and enable **Enable local MCP server** to let compatible AI assistants read, edit, evaluate, plot, and export your open notebooks live.\n" +
                    "- Use **Copy Client Config** in Settings to configure your AI client, and click the MCP status dot next to the Maxima status dot in the tab bar at any time to check connection status or open Settings.")
            }

            Kirigami.Separator { Layout.fillWidth: true }

            Kirigami.Heading {
                level: 3
                text: i18n("Official Documentation Links")
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing

                Controls.Button {
                    text: i18n("Maxima Documentation")
                    icon.name: "globe"
                    onClicked: Qt.openUrlExternally("https://maxima.sourceforge.io/documentation.html")
                }
                Controls.Button {
                    text: i18n("Gnuplot Documentation")
                    icon.name: "globe"
                    onClicked: Qt.openUrlExternally("http://www.gnuplot.info/documentation.html")
                }
            }
        }

        // TAB 1: Maxima Guide
        ColumnLayout {
            Layout.fillWidth: true
            visible: guideTabs.currentIndex === 1
            spacing: Kirigami.Units.mediumSpacing

            RowLayout {
                Layout.fillWidth: true
                Kirigami.Heading {
                    Layout.fillWidth: true
                    level: 2
                    text: i18n("Maxima Quick Reference")
                }
                Controls.Button {
                    text: i18n("Official Maxima Manual")
                    icon.name: "globe"
                    onClicked: Qt.openUrlExternally("https://maxima.sourceforge.io/docs/manual/maxima_toc.html")
                }
            }

            Controls.Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                textFormat: Text.MarkdownText
                text: i18n(
                    "Each notebook tab runs its own persistent Maxima session, so variables, functions, and assumptions remain available across cells.\n\n" +
                    "- **Assign a variable**: `a : 42` (note the colon `:`, not `=`)\n" +
                    "- **Define a function**: `f(x) := x^3 - 3*x`\n" +
                    "- **Constants**: `%pi` (π), `%e` (e), `%i` (imaginary unit), `inf` (∞)\n" +
                    "- **Previous result**: `%` refers to the result of the previous evaluation\n" +
                    "- **Multiple statements**: Separate statements in one cell with `;` or `$`\n" +
                    "- **Inline plotting**: `plot2d(...)` and `plot3d(...)` automatically render inline via Gnuplot and can be extracted into a linked Gnuplot cell (**Extract to Plot Cell**) with optional **Auto-update** and **Make Independent** to detach for standalone editing")
            }

            Kirigami.Heading {
                level: 3
                text: i18n("Interactive Examples")
            }

            Repeater {
                model: [
                    { title: i18n("Symbolic Integration"), code: "integrate(x^2 / (1 + x^2), x)" },
                    { title: i18n("Definite Integral"), code: "integrate(exp(-x^2), x, 0, inf)" },
                    { title: i18n("Derivatives & Simplification"), code: "ratsimp(diff(sin(x) / (1 + cos(x)), x))" },
                    { title: i18n("Solving Equations"), code: "solve(a*x^2 + b*x + c = 0, x)" },
                    { title: i18n("Taylor Series Expansion"), code: "taylor(sin(x)/x, x, 0, 8)" },
                    { title: i18n("Matrices & Linear Algebra"), code: "A : matrix([2, 1], [1, 3]); invert(A)" },
                    { title: i18n("Limits & Infinite Sums"), code: "limit((1 + 1/n)^n, n, inf)" },
                    { title: i18n("Inline Maxima Plot (captured via Gnuplot)"), code: "plot2d([sin(x), cos(x)], [x, -%pi, %pi])" }
                ]
                delegate: Kirigami.AbstractCard {
                    required property var modelData
                    Layout.fillWidth: true
                    showClickFeedback: false
                    contentItem: RowLayout {
                        spacing: Kirigami.Units.mediumSpacing
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Controls.Label {
                                text: modelData.title
                                font.bold: true
                            }
                            Controls.Label {
                                text: modelData.code
                                font.family: Kirigami.Theme.fixedWidthFont.family
                                color: Kirigami.Theme.highlightColor
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                        }
                        Controls.Button {
                            text: i18n("Try in Notebook")
                            icon.name: "media-playback-start"
                            onClicked: {
                                guidePage.tryExample(modelData.code)
                                guidePage.applicationWindow().pageStack.layers.pop()
                            }
                        }
                    }
                }
            }
        }

        // TAB 2: Gnuplot Guide
        ColumnLayout {
            Layout.fillWidth: true
            visible: guideTabs.currentIndex === 2
            spacing: Kirigami.Units.mediumSpacing

            RowLayout {
                Layout.fillWidth: true
                Kirigami.Heading {
                    Layout.fillWidth: true
                    level: 2
                    text: i18n("Gnuplot Quick Reference")
                }
                Controls.Button {
                    text: i18n("Official Gnuplot Docs")
                    icon.name: "globe"
                    onClicked: Qt.openUrlExternally("http://www.gnuplot.info/documentation.html")
                }
            }

            Controls.Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                textFormat: Text.MarkdownText
                text: i18n(
                    "SMaxPlus renders plots with **Gnuplot** as crisp vector SVGs (and copies or exports high-resolution SVG/PNG). Use the **Inspector** to configure per-plot size, title, X/Y/Z axis titles, ranges, grid, legend, samples, 3D angles, and separate **Editor** (default: System Theme) and **Export** (default: Classic Gnuplot) styles across **System Theme**, **Light**, **Dark**, and **Classic Gnuplot**. Toggle **Auto-update** in the Inspector for live updates or explicit **Apply & Plot**.\n\n" +
                    "### Supported Plot Cell Modes\n" +
                    "- **2D Function `y = f(x)`**: Enter one or more comma-separated expressions (e.g. `sin(x), cos(x)`). Both `^` and `**` work for exponents in structured mode.\n" +
                    "- **3D Surface `z = f(x, y)`**: Plots smooth `pm3d` surfaces with adjustable 3D rotation.\n" +
                    "- **Parametric `(x(t), y(t))`**: Enter comma-separated `x(t), y(t)` pairs over `[tMin, tMax]`.\n" +
                    "- **Polar `r = f(t)`**: Enter polar radius expressions `r(t)` over `[tMin, tMax]`.\n" +
                    "- **Raw Gnuplot Script**: Use one supported plot or styling command per line, with numeric expressions or inline data. SMaxPlus controls the output format and theme colors. Use `**` for powers in scripts.\n\n" +
                    "Structured expression fields accept a single line of comma-separated math expressions.\n\n" +
                    "### Using Maxima Variables & Functions in Plots\n" +
                    "In a Math cell, evaluate `a: 3`. In a standalone 2D Plot cell, enter `${a}*sin(x)` in **Expressions**, `Amplitude = ${a}` in **Title**, and `-${a}` and `${a}` in **X Range**. Press **Shift+Enter** in a range field to plot. You can also use `${f(x)}` or `${diff(f(x), x)}` after defining `f`.\n\n" +
                    "The same syntax works in 3D, parametric and polar plots, including axis labels and active range fields. **Plot** and **Run All** evaluate the expressions in Maxima. Appearance changes and image exports reuse the last values. After reopening a notebook, run the definitions and plot again before exporting. Symbols defined by Lua cells are resolved directly from the shared registry, without starting Maxima; Math expressions and active Maxima sliders still use the Maxima path.\n\n" +
                    "### Sliders and tracing\n" +
                    "Use **Cell → Add Slider…** to create sliders named `a`, `b`, and `c`. Enter `f(x) := a*sin(b*x) + c;` in a Math cell and `${f(x)}` in the next 2D Plot cell. Choose **Evaluate All** and drag a slider or press **Play**. Edit a slider to change its range, step, value, or steps per second.\n\n" +
                    "Turn off **Auto-recalculate** to keep earlier results marked **Outdated**. Sliders temporarily override variables with the same name. Each notebook saves its slider settings. After opening a notebook or editing cells, run the cells once to enable live updates.\n\n" +
                    "Hover over a 2D Cartesian graph to trace a curve. Move near a marker to read a root, intersection, minimum, or maximum. The values are estimates from the drawn lines. Increase **Samples** or zoom in to check the result.\n\n" +
                    "### Built-in Gnuplot Math Functions\n" +
                    "`sin(x)`, `cos(x)`, `tan(x)`, `asin(x)`, `acos(x)`, `atan(x)`, `sinh(x)`, `cosh(x)`, `tanh(x)`, `exp(x)`, `log(x)`, `log10(x)`, `sqrt(x)`, `abs(x)`, `besj0(x)`, `erf(x)`, `gamma(x)`, `pi`")
            }

            Kirigami.Heading {
                level: 3
                text: i18n("Plot Cell Presets")
            }

            Repeater {
                model: [
                    { title: i18n("2D Sinc & Envelope"), mode: "plot2d", modeLabel: i18n("2D Plot"), expr: "sin(x)/x, 1/x, -1/x" },
                    { title: i18n("3D Ripple Surface"), mode: "plot3d", modeLabel: i18n("3D Surface"), expr: "sin(sqrt(x^2 + y^2)) / sqrt(x^2 + y^2 + 0.01)" },
                    { title: i18n("Parametric Lissajous Curve"), mode: "parametric", modeLabel: i18n("Parametric"), expr: "sin(3*t), sin(2*t)" },
                    { title: i18n("Polar Rose Curve"), mode: "polar", modeLabel: i18n("Polar"), expr: "cos(4*t)" }
                ]
                delegate: Kirigami.AbstractCard {
                    required property var modelData
                    Layout.fillWidth: true
                    showClickFeedback: false
                    contentItem: RowLayout {
                        spacing: Kirigami.Units.mediumSpacing
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Controls.Label {
                                text: i18n("%1 (%2)", modelData.title, modelData.modeLabel)
                                font.bold: true
                            }
                            Controls.Label {
                                text: modelData.expr
                                font.family: Kirigami.Theme.fixedWidthFont.family
                                color: Kirigami.Theme.highlightColor
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                        }
                        Controls.Button {
                            text: i18n("Add Plot Cell")
                            icon.name: "office-chart-line"
                            onClicked: {
                                guidePage.tryPlotExample(modelData.mode, modelData.title, modelData.expr)
                                guidePage.applicationWindow().pageStack.layers.pop()
                            }
                        }
                    }
                }
            }
        }

        // TAB 3: Lua Tools
        ColumnLayout {
            Layout.fillWidth: true
            visible: guideTabs.currentIndex === 3
            spacing: Kirigami.Units.mediumSpacing

            Kirigami.Heading {
                level: 2
                text: i18n("Lua Tools")
            }

            // The documentation links get their own row: next to the heading they
            // pushed the row wider than the page at common window widths.
            RowLayout {
                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing
                Controls.Button {
                    text: i18n("luacheck")
                    icon.name: "globe"
                    Controls.ToolTip.visible: hovered
                    Controls.ToolTip.text: i18n("Open the luacheck documentation")
                    onClicked: Qt.openUrlExternally("https://luacheck.readthedocs.io/")
                }
                Controls.Button {
                    text: i18n("lua-language-server")
                    icon.name: "globe"
                    Controls.ToolTip.visible: hovered
                    Controls.ToolTip.text: i18n("Open the lua-language-server documentation")
                    onClicked: Qt.openUrlExternally("https://luals.github.io/")
                }
                Item { Layout.fillWidth: true }
            }

            Controls.Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                textFormat: Text.MarkdownText
                text: i18n(
                    "Lua cells are checked in three layers. Each layer is independent, and none of them can block typing or evaluation.\n\n" +
                    "### Syntax Check (always on)\n" +
                    "Every Lua cell is compiled by the bundled Lua 5.4 parser before you evaluate it, so this layer needs nothing installed. A problem appears under the editor as a line number and a message, and evaluating reports the same line. This check also decides whether the other two layers run: only a cell without syntax errors is handed to them.\n\n" +
                    "### Linting with luacheck\n" +
                    "With **Linting** enabled in Settings, every valid Lua cell is also checked by **luacheck**. It reports unused variables and arguments, unreachable code, shadowed locals, and comparisons that can never be true, each with a line and a column. The cell text is sent to luacheck over its standard input, so nothing is written to disk for it, and your own .luacheckrc is never read.\n\n" +
                    "The sandbox table **smax** that SMaxPlus injects into every cell is declared to luacheck, so a normal cell calling smax.set or smax.get stays clean. Assigning a global is how a cell publishes a shared symbol, and a global may already exist from an earlier evaluation in the same notebook, so luacheck's warnings about non-standard globals - setting, mutating, and reading them - are switched off. Unused locals, shadowed variables, unreachable or empty branches, and assignments to read-only globals are still reported. If luacheck is missing or fails, the layer reports nothing at all rather than a warning you would have to guess about.\n\n" +
                    "### Language Server (opt-in)\n" +
                    "**Use lua-language-server for extra checks** adds the lua-language-server, which contributes checks luacheck does not make: undefined globals, unknown fields, wrong argument counts, and type mismatches. It is off by default because it starts a background process for each check round; turn the toggle on only if you want it.\n\n" +
                    "Each cell is sent to the server as an unsaved document, so no cell file is created for it. A server that is missing, slow, or refuses to start is ignored silently and the other layers still report their findings. Turning the toggle off stops new checks; a round already running finishes and closes its server.\n\n" +
                    "### Formatting Warnings (hidden by default)\n" +
                    "Formatting and style findings - trailing whitespace, long lines, mixed indentation, naming conventions such as lowercase global variables, and similar style checks - do not matter inside notebook cells, so they are hidden by default in both luacheck and lua-language-server. Turn off **Hide formatting and style warnings in Lua cells** under **Settings → Lua Tooling** to see them. Syntax errors, unused locals, undefined names, and type mismatches stay reported either way.\n\n" +
                    "### Installing the Tools\n" +
                    "Set the executables in **Settings → Lua Tooling**, or leave a field empty to search your PATH. The icon next to each field shows whether the tool was found, and **Re-check Tools** in Settings searches again after you install something outside SMaxPlus.\n\n" +
                    "**Install Missing Tools** installs what your enabled features need: luacheck when **Linting** is on, and lua-language-server when the language server is on. Every tool gets a line of its own with its state, so a partly finished install shows which tool is still pending, where it was placed, or why it failed.\n\n" +
                    "It asks your package manager first, because package names differ per system:\n" +
                    "- **Debian and Ubuntu**: luacheck is packaged as **lua-check**; lua-language-server is not packaged.\n" +
                    "- **Arch Linux**: **luacheck** and **lua-language-server** are both in the official repositories.\n" +
                    "- **Fedora and openSUSE**: neither tool is in the repositories.\n" +
                    "- **Windows**: winget provides **LuaLS.lua-language-server** only.\n\n" +
                    "When the package manager has no package, SMaxPlus offers a pinned download of the tool's own release: luacheck 1.2.0, or the lua-language-server build for your system. The offer names the version, the size, and the host before anything is fetched, and nothing is downloaded until you allow it. What arrives is checked against a pinned SHA-256: a mismatch is reported in that tool's line and the download is rejected instead of installing an unverified file. It is unpacked only after verification into a folder of its own below the SMaxPlus data directory, shown in Settings as **Download folder**, and a tool found there is used before one on PATH.\n\n" +
                    "If neither route can provide a tool, it is named in the message instead of being dropped quietly.\n\n" +
                    "### What Each Layer Reports\n" +
                    "- **Syntax check**: an unfinished string, a missing end, an incomplete assignment, an expression that is not valid Lua. Shown as a line number with the parser's wording.\n" +
                    "- **luacheck**: unused variables and arguments, redefined locals, unreachable code, impossible comparisons. Shown with a line, a column, and the luacheck code, for example (W211). Formatting codes (whitespace, indentation, line length) are hidden by default.\n" +
                    "- **lua-language-server**: undefined globals, unknown table fields, wrong argument counts, and type mismatches against the Lua 5.4 standard library. Shown with a line and a column. Style findings such as lowercase globals and trailing whitespace are hidden by default.\n\n" +
                    "Up to three findings are listed under a Lua cell, and the cell header marks it as having a problem. Editing the cell clears the list until the next check finishes.\n\n" +
                    "Helper downloads are refused if their pinned SHA-256 does not match, and archives are checked before unpacking so links, outside paths, and oversized contents are rejected.\n\n" +
                    "### Privacy\n" +
                    "Checking never writes your cell text to a file, and no cell text leaves your machine: the tools run locally. The only network access in Lua tooling is a tool download you allowed yourself. The files under **Lua cell files** are written only when you choose **Open in external editor**.")
            }
        }
    }
}
