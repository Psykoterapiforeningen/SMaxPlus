# SMaxPlus Troubleshooting

This page helps you diagnose the most common SMaxPlus problems: missing or misconfigured external tools, Maxima session failures, plot and LaTeX rendering errors, notebook save/open problems, linked-image paths, MCP connections, and interface-style fallback.

For normal usage and task-oriented instructions, see the [SMaxPlus User Guide](USER_GUIDE.md). For the exact meaning of terms such as **Maxima session**, **captured plot**, **bound plot**, **trust state**, and **pdflatex active**, see the [Glossary](../GLOSSARY.md). Internal details are in the developer documentation linked throughout this page.

> Messages quoted in this page are the English source strings from the application code. Other locales may translate them. UI labels are shown in bold.

---

## 1. Purpose & responsibility

SMaxPlus combines a notebook UI with four external tools:

| Tool | Used for | Required? |
| --- | --- | --- |
| Maxima | Evaluating Math cells and producing LaTeX/linear/2D output | Yes |
| Gnuplot | Rendering Plot cells and capturing Maxima `plot2d`/`plot3d` output | Yes for graphics |
| `pdflatex` | Compiling LaTeX cells and LaTeX-based PDF export | Optional |
| `dvisvgm` | Converting the DVI produced by `pdflatex` into SVG | Optional, but required with `pdflatex` |

SMaxPlus does **not** bundle these tools. On Windows the installer adds the application to the user `PATH`; the Linux installer prints a note if `<prefix>/bin` is not already on `PATH`. Maxima, Gnuplot, and LaTeX are separate requirements ([README](../../README.md#requirements), [BUILDING.md](../developer/BUILDING.md#runtime-tools)). The application detects them at startup and again whenever tool settings change, then shows in-app guidance instead of failing silently.

The design principle behind every symptom below is the same:

- **Detection is non-blocking.** A missing tool produces an inline banner or a cell error; it does not prevent the rest of the notebook from opening.
- **Settings are the override.** If auto-detection cannot find a tool, point SMaxPlus at the executable in **SMaxPlus Settings**.
- **Errors are shown where they occur.** Maxima errors appear in the Math cell, Gnuplot errors in the Plot cell or captured-plot section, LaTeX errors in the LaTeX cell, and image errors in the Image cell. Notebook-wide problems appear in the banner area above the cells.

---

## 2. Public surfaces: settings, CLI options, and relevant methods

This section lists the exact settings keys, command-line options, and API surfaces that drive the behaviors described later. It is intentionally narrow: only troubleshooting-relevant surfaces are listed.

### 2.1 Settings storage

`AppSettings` stores preferences in KConfig through `KSharedConfig::openConfig()`. On Linux the file is `smaxplusrc` in the user's configuration directory (`$XDG_CONFIG_HOME`, normally `~/.config`) ([SETTINGS.md](../developer/SETTINGS.md#31-file-and-groups)). The relevant groups and keys are:

| Group / key | Default | Meaning |
| --- | --- | --- |
| `[Engines] MaximaPath` | empty | User-configured Maxima executable. Empty means auto-detect. |
| `[Engines] GnuplotPath` | empty | User-configured Gnuplot executable. Empty means auto-detect. |
| `[Engines] PdflatexPath` | empty | User-configured `pdflatex` executable. Empty means auto-detect. |
| `[Engines] DvisvgmPath` | empty | User-configured `dvisvgm` executable. Empty means auto-detect. |
| `[Engines] UsePdflatex` | `true` | Master switch for external LaTeX rendering. |
| `[Engines] NumericPrecision` | `16` (clamped `4..64`) | Maxima floating-point precision. |
| `[Engines] PreferFloatOutput` | `false` | Corresponds to Maxima `numer: true`. |
| `[Appearance] UiStyle` | `"breeze"` | `breeze` or `fusion`. |
| `[Appearance] ColorScheme` | `"system"` | `system`, `light`, or `dark`. |
| `[Appearance] DefaultOutputView` | `"math2d"` | `math2d`, `unicode2d`, `linear`, `latex`, or `maxima`. |
| `[Appearance] FormatMaximaSymbols` | `true` | Unicode formatting of Maxima symbols in 2D text and plots. |
| `[Plotting] PlotWidth` / `PlotHeight` | `760` / `440` | Default plot pixel size, clamped `320..2400` / `200..1600`. |
| `[Plotting] DefaultPlotStyle` | `"breeze"` | Editor plot style. |
| `[Plotting] DefaultExportPlotStyle` | `"gnuplot"` | Export plot style. |
| `[Plotting] PlotConfigAutoUpdate` | `true` | Re-render plots automatically when Inspector configuration changes. |
| `[MCP] Enabled` | `false` | Enables the local MCP server. |
| `[MCP] AllowSettingsChanges` | `false` | Allows MCP clients to change preferences (tool paths remain read-only). |

`AppSettings` writes a key immediately when its setter runs; there is no separate “Apply” step for settings storage. The Settings dialog calls those setters when a field is committed.

### 2.2 Tool resolution behavior

The relevant public members of `AppSettings` are:

```cpp
QString maximaPath() const;
void setMaximaPath(const QString &path);
QString gnuplotPath() const;
void setGnuplotPath(const QString &path);
QString pdflatexPath() const;
void setPdflatexPath(const QString &path);
QString dvisvgmPath() const;
void setDvisvgmPath(const QString &path);
bool usePdflatex() const;
void setUsePdflatex(bool enabled);

QString resolvedMaximaPath() const;
QString resolvedGnuplotPath() const;
QString resolvedPdflatexPath() const;
QString resolvedDvisvgmPath() const;
bool maximaAvailable() const;
bool gnuplotAvailable() const;
bool pdflatexAvailable() const;
bool dvisvgmAvailable() const;
bool latexAvailable() const;
bool latexPdflatexActive() const;

Q_INVOKABLE void refreshToolStatus();
Q_INVOKABLE void resetToDefaults();
```

All listed setters return `void`; getters return the type shown.

`refreshToolStatus()` recomputes the four resolved paths and emits `toolStatusChanged()` when any of them changes. `latexRendererChanged()` is emitted when the resolved `pdflatex` or `dvisvgm` path changes.

Resolution follows one rule (`AppSettings::resolveExecutable`):

1. If the configured value is non-empty:
   - If it names a file that exists and is executable, the absolute path is used.
   - Otherwise the configured value is passed to `QStandardPaths::findExecutable(...)`.
2. If the configured value is empty, SMaxPlus searches `PATH`. On Windows, it also checks registered Maxima and Gnuplot installations, including Gnuplot bundled with Maxima.

`*Available()` is simply “the resolved path is non-empty”. `latexAvailable()` requires both `pdflatex` and `dvisvgm`; `latexPdflatexActive()` is `usePdflatex && latexAvailable()`.

Consequences:

- A path to a file that exists but is **not executable** resolves to empty, so the tool still counts as missing.
- You may enter either a full executable path or a command name that is on `PATH`.
- **Re-check Tools** in Settings calls `refreshToolStatus()`; it does not install anything.
- The per-notebook engines receive the resolved paths through `NotebookDocument::syncToolPaths()` before evaluation or rendering.

`MaximaSession` and `GnuplotEngine` also initialize their executable from `QStandardPaths::findExecutable("maxima")` / `findExecutable("gnuplot")` when constructed, but the per-notebook `syncToolPaths()` is what applies the current Settings values.

### 2.3 Settings dialog controls

The **SMaxPlus Settings** dialog (`Ctrl+,`) contains these troubleshooting controls:

| Control | Behavior |
| --- | --- |
| **Maxima executable:** | Free-text path. Placeholder is the resolved path or **Auto-detect (maxima)**. Committing the field stores `MaximaPath`. Status icon: `data-success` when available, `data-error` otherwise. |
| **Gnuplot executable:** | Same pattern; placeholder **Auto-detect (gnuplot)**. Status icon: `data-success` / `data-warning`. |
| **LaTeX cells:** **Use pdflatex when installed** | Stores `UsePdflatex`. |
| **pdflatex executable:** | Same pattern; placeholder **Auto-detect (pdflatex)**. Disabled while `UsePdflatex` is off. |
| **dvisvgm executable:** | Same pattern; placeholder **Auto-detect (dvisvgm)**. Disabled while `UsePdflatex` is off. |
| **Interface style:** | **Breeze** or **Fusion**. |
| **Install Maxima** / **Install Gnuplot** / **Install Maxima and Gnuplot** | Starts the system installer and checks the tools again when it finishes. If you see **Use Auto-Detection**, a custom path is invalid. Choose it to clear only the missing paths. |
| **Re-check Tools** | Calls `AppSettings::refreshToolStatus()`. |
| **Reset Defaults** | Calls `AppSettings::resetToDefaults()` and writes the defaults back. |
| **Status:** (MCP section) | Shows `McpServer.statusText`. |
| **Client configuration:** | Shows the generated MCP client snippet. **Copy Client Config** copies it. |

### 2.4 Command-line options

| Command | Behavior | Source |
| --- | --- | --- |
| `smaxplus [files...]` | Launch the GUI. Each positional argument is opened as a `.smax` file. If none opens, the Welcome Notebook is created. | `src/main.cpp` |
| `smaxplus --mcp` | Run the stdio MCP bridge instead of the GUI. Exits with `0` on clean shutdown, `1` if the server cannot be reached. | `src/main.cpp`, `McpBridge::run()` |
| `--mcp-socket <name>` | Override the local socket name. Parsed before Qt starts; not listed in `--help`; rejected in a normal GUI launch. Default: `McpServer::defaultSocketName()`. | `src/main.cpp`, `src/mcp/McpBridge.cpp` |
| `--mcp-no-launch` | Do not auto-launch the GUI from the bridge. Sets the bridge launch timeout to `0`. Parsed before Qt starts; not listed in `--help`. | `src/main.cpp` |

The default bridge launch timeout is **15000 ms** (`McpBridge::DefaultLaunchTimeoutMs`). Without `--mcp-no-launch`, the bridge launches the GUI detached and retries every 150 ms.

### 2.5 Relevant runtime methods

`NotebookDocument` exposes the session and trust state to QML:

```cpp
Q_PROPERTY(bool externalLatexAllowed READ externalLatexAllowed NOTIFY externalLatexAllowedChanged)
Q_PROPERTY(bool maximaRunning READ maximaRunning NOTIFY sessionStateChanged)
Q_PROPERTY(bool maximaBusy READ maximaBusy NOTIFY sessionStateChanged)
Q_PROPERTY(QString sessionStatus READ sessionStatus NOTIFY sessionStateChanged)
Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)

bool externalLatexAllowed() const;
void requireLatexTrust();                 // marks the notebook untrusted
Q_INVOKABLE void trustExternalLatex();    // grants trust for this open tab
Q_INVOKABLE void renderAllLatexCells();
Q_INVOKABLE void refreshImageCell(int row);
Q_INVOKABLE void interruptMaxima();
Q_INVOKABLE void restartMaxima();
Q_INVOKABLE void clearLastError();
```

`LatexEngine` has two timeouts and an availability check:

```cpp
void setTimeouts(int pdflatexMs, int dvisvgmMs); // defaults: 20000 / 15000 ms
bool isAvailable() const;                        // both executable strings non-empty
```

`MaximaSession` uses a fixed **4000 ms** startup timer and a per-evaluation watchdog whose default is **30000 ms**:

```cpp
void setTimeoutMs(int timeoutMs);                // clamped to at least 100 ms
int timeoutMs() const;                           // default 30000
```

`McpServer` exposes its state and lifecycle:

```cpp
Q_PROPERTY(bool listening READ isListening NOTIFY statusChanged)
Q_PROPERTY(bool clientConnected READ isClientConnected NOTIFY statusChanged)
Q_PROPERTY(QString clientName READ clientName NOTIFY statusChanged)
Q_PROPERTY(QString socketName READ socketName CONSTANT)
Q_PROPERTY(QString statusText READ statusText NOTIFY statusChanged)
Q_PROPERTY(QString clientConfigSnippet READ clientConfigSnippet CONSTANT)

static QString defaultSocketName();
bool start();
void stop();
```

---

## 3. Key data flows & dependencies

```text
AppSettings::refreshToolStatus()
    → resolved{Maxima,Gnuplot,Pdflatex,Dvisvgm}Path
    → toolStatusChanged / latexRendererChanged
    → NotebookPage banners, Settings status icons
    → NotebookDocument::syncToolPaths()
        → MaximaSession / GnuplotEngine / LatexEngine

Math evaluation
    NotebookPage / MathCellCard
      → NotebookDocument::evaluateCellForRequest()
      → MaximaSession (maxima --very-quiet)
      → MaximaEvalResult (latex / linear / pretty2D / error / capturedPlotScript)
      → cell output fields, cell error banner, session status badge

Plot rendering
    PlotSpec + GnuplotTheme
      → GnuplotEngine::buildScript() or restyleMaximaPlotScript()
      → gnuplot -d
      → renderFinished(outputPath, errorMessage)
      → plotSvgPath / plotError (Plot cells) or capturedPlotSvgPath / capturedPlotError (Math cells)

LaTeX rendering
    LatexCellCard / Shift+Enter
      → NotebookDocument::renderLatexCell()
      → trust gate (externalLatexAllowed) + latexPdflatexActive()
      → LatexEngine (pdflatex → dvisvgm)
      → latexSvgPath or latexError / latexFallback

Save / open
    Main.qml file dialogs
      → WorkspaceManager::saveNotebook() / openNotebookFile()
      → NotebookSerializer (QSaveFile / loadFromFile)
      → workspace notification banner

MCP
    MCP client ↔ smaxplus --mcp (McpBridge)
      ↔ QLocalSocket ↔ McpServer ↔ McpProtocol ↔ McpTools
      → live WorkspaceManager / NotebookDocument / AppSettings
```

Dependency direction is one-way: QML → `src/app` → `src/engine` and `src/math`; `src/mcp` depends on `src/app` and `src/engine`; `src/main.cpp` wires everything. See [ARCHITECTURE.md](../developer/ARCHITECTURE.md) for the full diagram.

---

## 4. Symptoms, causes, and fixes

### 4.1 Maxima cannot be found or will not start

**What you see**

| Symptom | Exact source behavior |
| --- | --- |
| Banner above the cells | Offers to install Maxima and any missing Gnuplot package or **Open Settings**. |
| Red notebook-level banner after an evaluation attempt | `Maxima executable not found. Configure its path in Settings.` from `MaximaSession::start()` through `sessionError` → `NotebookDocument::lastError`. |
| Red banner inside the Math cell | `Maxima is not running. Check the Maxima path in Settings.` when `evaluate()` cannot start the session. |
| Startup timeout | `Maxima did not start in time.` (fixed 4000 ms startup timer). |
| Failed process start | Status becomes `Failed to start Maxima`; the error is `Could not start Maxima executable: <path>`. |
| Session badge | The badge tooltip reads `Maxima: <status>`. Negative colors are used when `maximaAvailable` is false or the status is `Maxima crashed`, `Failed to start Maxima`, or `Maxima not found`. |

**Likely causes**

- Maxima is not installed.
- Maxima is installed somewhere that is not on the `PATH` that SMaxPlus inherits (common with shell-only installs, MSYS2 environments, or custom prefixes).
- `MaximaPath` points at a file that is not executable, or at a directory.
- A sandbox/package wrapper changed the executable name (for example, a versioned binary only).

**Fix**

1. Select **Install Maxima** in the banner and approve any system prompts. If you see **Get Maxima…**, follow the download link and use **Re-check Tools** in **SMaxPlus Settings** after installing.
2. If auto-detection still fails, set **Maxima executable:** to the full path, then press Enter or leave the field. Watch the status icon turn to `data-success`.
3. Evaluate a simple cell such as `2 + 2`.
4. If the executable is found but cannot start, the notebook-level banner shows the startup diagnostic. Check that the binary runs from a terminal (`maxima --very-quiet`) and that its runtime dependencies are installed.

For the full status list, see [MAXIMA_ENGINE.md](../developer/MAXIMA_ENGINE.md#23-status-strings).

### 4.2 Maxima evaluation errors, interruption, restart, and timeouts

| Symptom / status | Cause | Fix |
| --- | --- | --- |
| Cell shows a red error banner with Maxima’s diagnostic | Maxima reported an evaluation error. The session remains usable; other cells are unaffected. | Read the error in the cell. Correct the expression. If the error is `Maxima evaluation error.`, Maxima returned no more specific text. |
| `Maxima needs an assumption to continue: <question>` | Maxima asked an interactive question (`asksign`, `askinteger`, or `askequal`). SMaxPlus converts the prompt into an error instead of waiting. | Add the suggested `assume(...)` or `declare(..., integer)` before the expression. The exact hint is one of: `Try adding declare(..., integer) before this expression.`, `Try adding assume(notequal(...)) or assume(equal(...)) before this expression.`, or `Try adding assume(...) (for example, assume(x > 0)) before this expression.` |
| Status `Timed out & restarted` | The evaluation exceeded the watchdog (default 30 s). The current request fails with `Evaluation timed out.`; queued requests fail with `Evaluation cancelled (previous evaluation timed out).` | Simplify the calculation, raise precision only if needed, or split the work. The session is restarted automatically and remains usable. |
| Status `Interrupted & restarted` | You pressed `Esc` or chose **Maxima → Interrupt Evaluation**. The current request fails with `Evaluation interrupted.`; queued requests fail with `Evaluation cancelled (Maxima was interrupted).` | The session is restarted automatically. Re-evaluate when ready. |
| Status `Output limit exceeded; restarted` | Maxima produced more than 16 MB of stdout. The request fails with `Maxima output exceeded the maximum size limit (16 MB) and was stopped.` | Avoid printing enormous structures. Narrow the expression or use `linel`/`display2d` carefully. The session is restarted automatically. |
| Status `Maxima crashed` | The process exited with `QProcess::CrashExit`. | Use **Maxima → Restart Maxima Kernel**. If it repeats, run Maxima outside SMaxPlus to check the installation. |
| Status `Stopped` | The process exited normally or was stopped. | The next evaluation starts a new process automatically. |
| Status `Maxima not found` / `Failed to start Maxima` | See §4.1. | Fix the executable path. |

**Interrupt versus restart**

- **Interrupt** (`Esc`, **Maxima → Interrupt Evaluation**, or the notebook toolbar’s **Interrupt** button) aborts the running evaluation. On Unix, SMaxPlus sends `SIGINT` to the Maxima process before restarting it. On Windows and other non-Unix platforms the `SIGINT` step is compiled out; the process is still restarted. `NotebookPage.qml` enables the **Interrupt** button only while `maximaBusy` is true.
- **Restart** (**Maxima → Restart Maxima Kernel**, or the toolbar’s **Restart Kernel**) replaces the session. Variables, user functions, assumptions, and `%` history are lost. The UI clears the cached **Variables & Symbols** lists.
- Restarting Maxima does **not** disturb completion calltips or reference lookups; those use short-lived helper processes, not the notebook session.

**Queued evaluations**

`Evaluate All` submits every non-empty Math cell through one FIFO queue. If the running request times out or is interrupted, queued requests fail with the messages above rather than hanging. Rows are resolved by stable cell ID, so deleting a queued cell cancels its waiting request.

### 4.3 Gnuplot cannot be found or will not render

**What you see**

| Symptom | Exact source behavior |
| --- | --- |
| Banner above the cells | Offers to install Gnuplot or **Open Settings**. You can dismiss this warning if Maxima is available. |
| Plot cell error banner | `Gnuplot is not installed or not configured. Install gnuplot or set its path in Settings.` (asynchronous preview path). |
| Plot cell placeholder | `Click Plot to render this Gnuplot chart` when there is no image and no error. |
| Inspector placeholder | `Gnuplot is not installed. Configure Gnuplot in Settings to render graphics.` when Gnuplot is unavailable; otherwise `Click Re-render to display the chart.` or `Click Apply & Plot to display the chart.` depending on **Auto-update**. |
| Input rejected | `This plot uses unsupported Gnuplot commands or expressions.` |
| Previous output cannot be removed | `Could not remove the previous Gnuplot output.` |
| Launch failure | `Failed to launch Gnuplot (<path>): <process error>` |
| Timeout | `Gnuplot timed out.` (default render timeout 15000 ms). |
| Non-zero exit | The stderr text when non-empty, otherwise `Gnuplot exited with code <n>.` |
| No output file | The stderr text when non-empty, otherwise `Gnuplot did not produce an output image.` |
| Export, executable missing | `Gnuplot executable is not available.` |
| Export, script invalid | `This plot uses unsupported Gnuplot commands or expressions.` |
| Export, other failure | The stderr text when non-empty, otherwise `Gnuplot failed.` |

Errors are stored in `NotebookCell::plotError` for Plot cells or `NotebookCell::capturedPlotError` for captured Maxima plots. `PlotCellCard.qml` shows `plotError` in an error `Kirigami.InlineMessage`; `MathCellCard.qml` shows `capturedPlotError` in the captured-plot section.

**Likely causes of “unsupported” input**

SMaxPlus validates every script before rendering, including raw scripts and scripts captured from Maxima or loaded from a notebook. The validator accepts numeric expressions, inline numeric data, and a whitelist of plot/styling commands. It rejects:

- `set terminal` / `set output` written by the user (SMaxPlus controls the terminal and output path);
- shell/file access such as `system`, `load`, `call`, `print`, and quoted data filenames;
- unknown `set`/`unset` settings;
- lines with backticks, control characters, trailing backslashes, or multiple `;`-separated commands;
- non-absolute output paths.

For the complete whitelist and token rules, see [GNUPLOT_ENGINE.md](../developer/GNUPLOT_ENGINE.md#6-validation-and-the-command-whitelist).

**Fix**

1. Select **Install Gnuplot** in the banner. If you see **Get Gnuplot…**, use the download link to install it separately.
2. For a separate installation, click **Re-check Tools** or set **Gnuplot executable:** in Settings.
3. For a raw script, check it against the supported command subset. Use `**` for powers in raw Gnuplot scripts; structured modes accept `^` and convert it.
4. For a captured Maxima plot, the captured `.gp` script is restyled, not edited. If validation fails, the captured-plot section shows the error; the original Math result may still be present.
5. For export failures, remember that export uses the notebook’s **export style**, not the editor style, and can fail independently of the preview.

**Maxima captured plots**

When a Math cell evaluates `plot2d`, `plot3d`, or `contour_plot`, Maxima writes `<temp>/maxima_plot.gp`, SMaxPlus reads it, and Gnuplot renders it inline. If Gnuplot is missing, the Math result itself can still succeed while the captured-plot area shows a render error. This is why the Gnuplot banner says symbolic math still works.

### 4.4 LaTeX: trust prompts, missing tools, and fallback

**What you see**

| Symptom | Exact source behavior |
| --- | --- |
| Fallback caption, opened notebook | `Built-in math renderer. To use external LaTeX, choose Notebook → Trust Notebook LaTeX.` |
| Fallback caption, disabled in Settings | `Built-in math renderer (pdflatex disabled in Settings)` |
| Fallback caption, tools missing | `Built-in math renderer (pdflatex or dvisvgm not found)` |
| Red banner in the LaTeX cell | `latexError`, for example `LaTeX compilation failed.`, `pdflatex timed out.`, `dvisvgm timed out.`, `pdflatex completed without producing a DVI file.`, or `dvisvgm produced an empty SVG.` |
| No external compilation at all | `externalLatexAllowed == false`, or `usePdflatex == false`, or either tool is unresolved. The cell sets `latexFallback = true` and does not start a process. |
| Trust prompt | **Notebook → Trust Notebook LaTeX…** is enabled only for the current notebook when it is untrusted. It opens a dialog titled **Trust Notebook LaTeX?** with the text: `External LaTeX can read local files. Trust this notebook only if you know its source. This choice applies until you close the notebook.` |

**Why opened notebooks are untrusted**

New notebooks start trusted. A notebook opened from disk is marked untrusted by `WorkspaceManager::openNotebookFile()` through `requireLatexTrust()`. This is a security decision: `pdflatex` can read local files through TeX’s file lookup even with shell escape disabled. Because TeX Live 2026 no longer enforces the read restriction, SMaxPlus requires an explicit per-tab trust choice. Trust lasts until the notebook is closed and is **not** saved in the `.smax` file.

**Fix**

1. If the notebook came from someone else, read it first. Only trust sources you understand.
2. Choose **Notebook → Trust Notebook LaTeX…**, confirm **Trust Notebook LaTeX?**, and wait for the cells to re-render.
3. If the fallback says pdflatex is disabled, enable **Settings → LaTeX cells → Use pdflatex when installed**.
4. If tools are missing, set **pdflatex executable:** and **dvisvgm executable:** in Settings. Both are required.
5. Choose **Notebook → Re-render LaTeX Cells** to retry after changing settings or trust.
6. If compilation fails, read the red banner. SMaxPlus extracts lines beginning with `! ` and the following `l.` line when available. It does **not** silently switch to the built-in renderer after a real compile failure; the error stays visible.

**Preamble problems**

The per-notebook **Custom LaTeX Preamble** is inserted verbatim. SMaxPlus does not validate it. A preamble that redefines `\documentclass`, opens an environment, or conflicts with the built-in packages can make every LaTeX cell fail. The built-in document already loads `amsmath`, `amssymb`, `mathtools`, and `xcolor`; `xcolor` is deferred when the preamble configures it itself. If all LaTeX cells suddenly fail after a preamble edit, remove the recent preamble lines and re-render.

**PDF export**

PDF export uses external LaTeX only for a trusted notebook with `latexPdflatexActive()`. Otherwise it falls back to runtime SVG or high-DPI PNG graphics. A failed PDF LaTeX render leaves that asset absent rather than aborting the whole export. See [LATEX_ENGINE.md](../developer/LATEX_ENGINE.md#84-export).

### 4.5 Notebook files that will not open, or save failures

SMaxPlus can only reject a file at the JSON root level. The loader is deliberately permissive inside the document.

**Hard errors (open fails, workspace notification with error style)**

| Exact message | Condition |
| --- | --- |
| `Could not open <path>: <reason>` | The file cannot be opened for reading. |
| `Could not read notebook file: <parser message>` | The bytes are not valid JSON. |
| `Invalid notebook file: root JSON value must be an object.` | The root is an array, string, number, etc. |
| `Invalid notebook file: missing "pages" or "cells" array.` | Neither a v2 `pages` array nor a legacy v1 `cells` array is present, or the present value is not an array. |

These are surfaced through `WorkspaceManager::showNotification(..., 3)` (error type). The notebook is not added as a tab.

**Soft degradation (the file opens, but content may look wrong)**

- `format` and `version` are **not** enforced. Any JSON object with a `pages` array (v2) or a legacy `cells` array (v1, loaded as one `"Page 1"`) is accepted, regardless of `format`/`version`.
- An unknown cell `type` becomes a Math cell (`math`).
- A missing or empty cell `id` gets a fresh UUID.
- Non-object entries in `cells` are skipped silently.
- Unknown `PlotSpec` `style` / `exportStyle` values are rewritten to `"auto"`.
- Invalid image `alignment` becomes `"center"`; out-of-range `widthPercent` is clamped.
- A missing `title` becomes the localized `Untitled Notebook`; a placeholder title is replaced by the filename stem on open.

If a notebook opens but some cell shows nothing, check whether the file was written by a newer/incompatible version or by another tool. `outputViewMode` is preserved on load rather than allow-list validated; an unknown value may render no output. [NEEDS REVIEW: confirm whether unknown `outputViewMode` values should be normalized; see PERSISTENCE.md §3.5.] The permissive loader behavior is documented in [PERSISTENCE.md](../developer/PERSISTENCE.md#6-validation--error-behavior).

**Save failures**

| Exact message | Condition |
| --- | --- |
| `Could not open <path> for writing: <reason>` | `QSaveFile` cannot create/open the temporary file (permissions, missing directory, read-only location). |
| `Failed writing notebook to <path>: <reason>` | A short write occurred. The temporary file is cancelled. |
| `Failed saving notebook to <path>: <reason>` | `commit()` failed, so the target was not replaced. |
| `The notebook has no file path yet; use Save As.` | `WorkspaceManager::saveNotebook()` was called with no target path. In the GUI, **File → Save** on an unsaved notebook opens the Save dialog instead. |
| `No notebook to save.` | API-level guard when no document is supplied. |

`saveToFile()` uses `QSaveFile`: it writes a temporary file and replaces the target atomically on `commit()`. A failed save leaves the original file and the in-memory document unchanged. Save errors are plain strings (not translated) and are shown in the workspace notification banner.

**What is not stored**

The `.smax` file does not store the runtime **Notebook ID**, file path, dirty flag, external-LaTeX **trust state**, Gnuplot theme, or preview SVG paths. Reopening a notebook therefore regenerates previews and resets trust to untrusted. Cached Math outputs and captured plot scripts are stored; the per-cell render error strings (`capturedPlotError`, `plotError`, `latexError`, `imageError`) are not, although a Math cell’s `errorMessage` is persisted. See [PERSISTENCE.md](../developer/PERSISTENCE.md#4-persisted-vs-runtime-only-state).

### 4.6 Linked images: moved files and broken paths

Linked images are stored as paths **relative to the `.smax` file** whenever the notebook has a path. When no notebook path is known, the absolute path is stored. `Save As` rebases existing links from the old notebook directory to the new one.

**Symptoms**

| Symptom | Exact source behavior |
| --- | --- |
| Image cell error banner | `Linked image file not found: <stored path>` |
| Image cell error banner | `Unsupported linked image format: <stored path>` |
| Image cell error banner | `Could not read image file: <stored path>` |
| Image cell error banner | `Invalid SVG image file: <stored path>` |
| Loading a new image fails | `Could not open image file: <path>`, `Image file is empty: <path>`, `Unsupported image format. Supported formats: PNG, JPEG, SVG, WebP, GIF, BMP.`, or `Could not decode image file: <path>` |
| Large embedded image | Warning: `This embedded image is <size>, which may make the notebook file large. Consider linking to an external file instead.` |

The Image cell shows **Locate File…** and **Retry** on a linked-file error. **Retry** calls `NotebookDocument::refreshImageCell(row)`. **Locate File…** opens the image picker in link mode and lets you re-point the cell.

**Causes and fixes**

- **Moved `.smax` without its images.** The stored relative path now resolves beside the new location. Move the images with the notebook, or use **Locate File…** to re-point each cell.
- **Moved or deleted image file.** Restore the file, or use **Locate File…**.
- **Renamed notebook via Save As.** SMaxPlus rebases paths automatically, but only for images that have a non-empty `image.filePath`. Images added before the notebook was ever saved may use absolute paths that no longer exist.
- **Unsupported format.** SMaxPlus supports PNG, JPEG, SVG, WebP, GIF, and BMP. Convert the file to a supported format.
- **Linked SVG invalid.** SMaxPlus validates linked SVGs with `QSvgRenderer`; a file that fails validation produces `Invalid SVG image file: <path>`.
- **Large notebook file.** Embedded images are stored as base64 inside the JSON. The warning appears above 10 MB; use **Link to File…** to keep the `.smax` file small.

Opening a notebook with a missing linked image still succeeds; the cell simply keeps an empty preview and an error until you fix the link.

### 4.7 MCP: bridge, server, opt-in, and socket problems

MCP is **off by default**. The GUI server only listens while `[MCP] Enabled` is true, and the bridge never bypasses that opt-in.

**Status strings**

| `McpServer.statusText` | Meaning |
| --- | --- |
| `Disabled` | Server is not running; MCP is off or stopped. |
| `Listening (no client connected)` | Server is listening on the per-user socket. |
| `Connected (MCP client)` | A client connected but has not identified itself through `initialize`. |
| `Connected (<name> <version>)` / `Connected (<name>)` | A client identified itself. |
| `MCP server already active in another window` | Another SMaxPlus window already serves this socket. |
| `Failed to listen: <error>` | The local server could not listen. |

The tab bar shows an MCP indicator only when MCP is enabled. Its tooltip is `MCP: <statusText> (open settings)`; the dot is positive when a client is connected, highlighted while listening, and negative otherwise. Clicking it opens Settings. The Settings **Status:** row shows the same text.

**“SMaxPlus MCP server is not running”**

If the bridge cannot connect, it writes this to **stderr** and exits with code `1`:

`SMaxPlus MCP server is not running. Enable the MCP server in SMaxPlus Settings (Settings -> AI / MCP) and try again.`

The bridge only auto-launches the GUI when `[MCP] Enabled` is true in `smaxplusrc`. If MCP is disabled, it does not launch and cannot connect. Fix:

1. Open **Settings → AI / MCP Server** (`Ctrl+,`).
2. Enable **Enable local MCP server (allows AI clients to manage open notebooks)**.
3. Check **Status:**. It should read `Listening (no client connected)`.
4. Re-run the MCP client. `smaxplus --mcp` will connect, or will launch the GUI and retry for up to 15 seconds.

**“MCP server already active in another window”**

The socket is per-user and allows only one server. If another SMaxPlus window is already listening, the new window refuses to start its own server and reports this status. The check runs when the server starts (settings change or process start), not on a timer; closing the other window is not automatically detected until the server is restarted or the setting is toggled. Use the existing window, close the other one and toggle MCP off/on, or restart SMaxPlus.

**Only one client**

`McpServer` accepts one active client. A second connection is rejected with JSON-RPC error code `-32000` and the message `Another MCP client is already connected to SMaxPlus.` Disconnect the first client or use a single assistant.

**Socket name and custom sockets**

The default socket is `dk.insanitysmp.smaxplus.mcp-<user>`; `<user>` is derived from `USER`, then `USERNAME`, then `default`, with unsafe characters replaced by `_` and the result truncated. On Linux/macOS this is a Unix domain socket; on Windows it is a named pipe. `QLocalServer::UserAccessOption` restricts access to the same user, and `start()` removes a stale socket before listening.

`--mcp-socket <name>` overrides the name only when the **same** name is used by both the bridge and the GUI. The production GUI always uses the per-user default, so a custom socket is mainly for tests/embedders. In a normal GUI launch, `--mcp-socket` and `--mcp-no-launch` are unknown options and are rejected.

**Authentication and artifacts**

There is no authentication beyond filesystem socket permissions: no network listener, no HTTP transport, and no token. The security boundary is the per-user socket plus the one-client limit and the settings opt-in. If an assistant cannot connect, check that it runs as the same OS user and that the socket/pipe is not held by another window.

The **Client configuration:** text is a generated artifact. It contains `command` (the absolute application path, or `smaxplus` if the path is empty) and `args: ["--mcp"]`. If you move the installation, regenerate it with **Copy Client Config** rather than reusing a stale absolute path.

**Settings access**

**Allow MCP clients to change preferences (tool paths remain read-only)** is disabled unless MCP is enabled. Even when enabled, executable paths and the two MCP toggles remain read-only to MCP. Clients attempting them get errors such as `Setting '<key>' is read-only to MCP.` See [MCP.md](../developer/MCP.md#39-update_settings-details).

### 4.8 Interface style: Breeze fallback to Fusion

SMaxPlus prefers the KDE Breeze desktop style (`org.kde.desktop`). If that QML module is not installed, it falls back to Qt’s **Fusion** style unless `QT_QUICK_CONTROLS_STYLE` is explicitly set.

| Symptom | Source behavior |
| --- | --- |
| Interface looks like plain Qt, not Breeze | `AppSettings::resolveQuickControlsStyle()` returns `Fusion` when `org.kde.desktop` is missing, and `main.cpp` applies that resolved style with `QQuickStyle::setStyle(...)`. |
| Terminal warning on Linux | `QML style 'org.kde.desktop' was not found; falling back to '%1'.` (the placeholder is the resolved style). |
| Settings note, requested style differs from active style | **Restart SMaxPlus to apply the new interface style.** This is the note shown in the common fallback case, because the requested style is Breeze while the active style is Fusion. |
| Settings note, requested and active style are both Breeze but the style is unavailable | **Breeze style is not installed on this system; using Fusion instead.** |

`AppSettings` exposes both the requested style (`uiStyle`) and the active style (`activeUiStyle`). The active style is set at startup from the actual resolved QML style. Changing **Interface style:** stores the preference immediately, but the QML style itself is applied at startup, hence the restart note.

If `QT_QUICK_CONTROLS_STYLE` is set, SMaxPlus does not call `QQuickStyle::setStyle()` at all; the environment wins. `activeUiStyle` is then `fusion` only when the environment value is `Fusion` (case-insensitive), otherwise `breeze`. If you set the variable for testing, unset it to let SMaxPlus choose again.

**Fix**

- On Linux, install the KDE Breeze QML style package (the `org.kde.desktop` import) and restart. Use **Re-check Tools** only for external executables; it does not install QML modules.
- If Breeze cannot be installed, choose **Fusion** explicitly in Settings and restart.

---

## 5. Verified diagnostic walkthrough: “Maxima not found” → settings → confirmation

> **Manual walkthrough, not an automated test.** This follows actual UI labels and source-backed state changes. It assumes you can launch SMaxPlus and reach its Settings dialog.

1. **Start SMaxPlus with Maxima undetected.**
   The notebook header offers to install Maxima. If you already have Maxima in a custom location, use **Open Settings** to point SMaxPlus to it.

2. **Open Settings.**
   Click **Open Settings**, or press `Ctrl+,`. The dialog title is **SMaxPlus Settings**. The first section is **Computer Algebra & Plotting Engines**.

3. **Inspect the Maxima row.**
   The field label is **Maxima executable:**. The placeholder is either the currently resolved path or **Auto-detect (maxima)**. The icon to the right is `data-error` while `AppSettings.maximaAvailable` is false.

4. **Enter the executable path.**
   Type the full path to the Maxima executable and press Enter or leave the field. The dialog’s `onEditingFinished` assigns `AppSettings.maximaPath = text`, which:
   - writes `[Engines] MaximaPath` to `smaxplusrc`,
   - emits `maximaPathChanged()`,
   - calls `refreshToolStatus()`,
   - re-runs `resolveExecutable(...)` and, on success, emits `toolStatusChanged()`.

   The status icon turns to `data-success`, and the notebook banner disappears because `AppSettings.maximaAvailable` is now true.

5. **Re-check if needed.**
   If the field was already correct but the state looks stale, click **Re-check Tools**. This calls `AppSettings::refreshToolStatus()` without changing the stored path.

6. **Evaluate a cell.**
   Return to the notebook, click a Math cell, and press `Shift+Enter` or **Evaluate**. `NotebookDocument::evaluateCellForRequest()` calls `syncToolPaths()`, which passes `resolvedMaximaPath()` to `MaximaSession::setMaximaExecutable()`. The session starts `maxima --very-quiet`; the status badge tooltip changes from `Maxima: Starting Maxima…` to `Maxima: Ready`. A simple expression such as `2 + 2` should produce output and an execution count.

7. **If it still fails.**
   - If the banner persists, the path resolved to empty. Confirm the file exists and is executable; a non-executable file or a directory is not accepted.
   - If the status becomes `Failed to start Maxima`, open the notebook-level red banner. The startup diagnostic is one of `Maxima did not start in time.` or `Could not start Maxima executable: <path>`.
   - If the status becomes `Maxima crashed`, use **Maxima → Restart Maxima Kernel** after checking the installation outside SMaxPlus.

For Gnuplot, use **Gnuplot executable:**, then confirm that the warning disappears and a Plot cell renders.

---

## 6. Where to look for errors

| Area | Where to look | What it reports |
| --- | --- | --- |
| Missing tools | Notebook header and **Settings** | Installation progress, errors and actions for missing tools. |
| Tool paths | **SMaxPlus Settings** status icons and placeholders | Resolved executable or auto-detect placeholder; `data-success` / `data-error` / `data-warning`. |
| Maxima session | Tab-bar status dot tooltip (`Maxima: <status>`) | `Idle`, `Starting Maxima…`, `Ready`, `Stopped`, `Maxima not found`, `Failed to start Maxima`, `Maxima crashed`, `Evaluating [N]...`, `Timed out & restarted`, `Interrupted & restarted`, `Output limit exceeded; restarted`. |
| Maxima startup or process errors | Notebook-level red banner (`NotebookDocument.lastError`) | Startup/process diagnostics emitted through `sessionError`. |
| Math evaluation errors | Red banner inside the Math cell (`errorMessage`) | Maxima error text, assumption hints, timeout/interrupt errors. |
| Gnuplot render errors | Warning/error banner inside the Plot cell (`plotError`) or the captured-plot section (`capturedPlotError`) | Validation, launch, timeout, exit-code, and missing-output messages. |
| Gnuplot missing | Inspector placeholder or Plot cell area | `Gnuplot is not installed. Configure Gnuplot in Settings to render graphics.` |
| LaTeX compile errors | Red banner inside the LaTeX cell (`latexError`) | `! …` TeX errors, `l. …` context, timeouts, missing DVI/SVG. |
| LaTeX fallback reason | Caption below the built-in preview | Trust, disabled `pdflatex`, or missing tools. |
| Notebook save/open/export | Workspace notification banner above the cells | Error text from `WorkspaceManager`/`NotebookSerializer`; success messages such as `Saved <file>` and `Opened <file>`. |
| Linked image problems | Error banner inside the Image cell (`imageError`) | Missing/unsupported/unreadable linked file, with **Locate File…** and **Retry**. |
| MCP | Tab-bar MCP indicator tooltip and **Settings → AI / MCP Server → Status:** | `Disabled`, `Listening (no client connected)`, `Connected (...)`, `MCP server already active in another window`, `Failed to listen: …`. |
| MCP bridge | The MCP client’s stderr / log | `SMaxPlus MCP server is not running. …`; exits with code `1`. |
| Interface style | Terminal warning (Linux) and Settings note | Fallback to Fusion or restart requirement. |

**Dismissing banners**

Workspace notifications and the notebook-level `lastError` banner have a close button; closing them clears the state (`Workspace.clearNotification()` and `NotebookDocument::clearLastError()`). Cell error banners disappear when the next successful evaluation or render replaces the error. The Maxima-missing banner has no close button; it disappears when Maxima becomes available.

**Exports and clipboard messages**

Exports and clipboard copies report through the same workspace notification banner. Examples include `Exporting <file>…`, `Exported <file>`, `Plot export failed.`, `Clipboard is unavailable.`, and `Copied to clipboard`. These are not separate error dialogs.

---

## 7. Platform-specific notes

### Windows

- Automatic installation requires WinGet. If the installation fails, check your connection and any Windows permission prompts. You can also install the tools yourself and choose **Re-check Tools**.
- **Executable paths.** Enter the full path to the `.exe` file. `QProcess` receives an argument list, not a shell command, so spaces in paths do not need quoting inside the field. `QStandardPaths::findExecutable()` searches the `PATH` inherited by the GUI.
- **MCP transport.** On Windows the MCP server uses a named pipe rather than a Unix domain socket (`McpServer.h` comment). The per-user name and one-client rules are the same. The bridge switches stdin/stdout to binary mode and writes connection diagnostics to stderr, which the MCP client can capture.
- **No console window.** The GUI target is built with `WIN32_EXECUTABLE TRUE`, which suppresses an extra console window. Startup and Qt/QML diagnostics are written to stderr when available and also appended to the per-user log `%LOCALAPPDATA%\smaxplus\logs\smaxplus.log` (the local app-data `logs/smaxplus.log` on other platforms; if that location is unusable, the runtime directory is tried before logging is disabled). Each line includes a UTC timestamp and process ID, and the log directory and file are private to the user. When `smaxplus.log` exceeds 1 MiB, the previous log is kept as `smaxplus.log.1`. If the main window does not appear, check the log for the failing QML module or plugin. Terminal warnings such as the Breeze→Fusion fallback message are still available there and in the log.
- **Interrupt.** The `SIGINT` path is compiled only under `#ifdef Q_OS_UNIX` in `MaximaSession.cpp`. On Windows, **Interrupt** and timeouts still restart the Maxima process, but without a graceful `SIGINT`.
- **Packaging.** The Windows CI build uses MSYS2 **UCRT64** ([ARCHITECTURE.md](../developer/ARCHITECTURE.md#7-build-system--cross-platform-details-cmakeliststxt)). The official installer places SMaxPlus in `%LOCALAPPDATA%\SMaxPlus` and adds that directory to the user `PATH` ([README](../../README.md#windows-x86_64-powershell)). Maxima and Gnuplot are separate installations. If they are available only inside an MSYS2 shell and their `bin` directory is not on the `PATH` seen by the GUI, auto-detection cannot find them; set the executable fields explicitly.
- **Local image/plot paths.** QML builds local `file:///` URLs for plot and LaTeX previews; on Windows a path such as `C:/...` becomes `file:///C:/...`. This is handled by the cell cards.

### Linux/Unix

- On Linux the install button uses `pkexec` and APT, DNF, Pacman or Zypper. If no authorization prompt appears, your desktop may lack an authentication agent. Use your software manager and choose **Re-check Tools**.
- **`SIGINT` interrupt.** On Unix, `MaximaSession::interrupt()` sends `SIGINT` to the Maxima process before restarting it. This is the graceful path; on other platforms the process is restarted without `SIGINT`.
- **Config location.** `smaxplusrc` lives under `$XDG_CONFIG_HOME` (normally `~/.config`). Deleting it resets all preferences, including tool paths and the MCP opt-in; use **Reset Defaults** in Settings for a less destructive reset.
- **Breeze QML module.** If `org.kde.desktop` is not in the QML import path, the app falls back to Fusion. Install the KDE Breeze QML style package if you want the Breeze look.
- **Installer.** `scripts/install.sh` supports `--prefix`, `--system`, `--prerelease`, `--version`, `--main`, `--commit`, and `--uninstall` ([BUILDING.md](../developer/BUILDING.md#linux-scriptsinstallsh)).

### All platforms: installing CI artifacts

Installing from `main` or a specific commit downloads GitHub Actions build artifacts. That requires GitHub authentication: sign in with `gh auth login`, set `GITHUB_TOKEN`, or pass `--token` / `-Token` ([BUILDING.md](../developer/BUILDING.md#advanced-installer-options)). A failed artifact download is an installer/authentication problem, not an SMaxPlus runtime error.

---

## 8. Related documents

- [SMaxPlus User Guide](USER_GUIDE.md) — normal usage, shortcuts, walkthroughs, and settings descriptions.
- [Glossary](../GLOSSARY.md) — canonical terms for sessions, plots, LaTeX trust, images, and MCP.
- [ARCHITECTURE.md](../developer/ARCHITECTURE.md) — subsystem overview and cross-platform build details.
- [BUILDING.md](../developer/BUILDING.md) — dependencies, build/test commands, and installer options.
- [SETTINGS.md](../developer/SETTINGS.md) — KConfig groups, tool resolution, UI-style and color-scheme logic.
- [MAXIMA_ENGINE.md](../developer/MAXIMA_ENGINE.md) — status strings, FIFO queue, timeouts, interrupt/restart, and error selection.
- [GNUPLOT_ENGINE.md](../developer/GNUPLOT_ENGINE.md) — script validation, render errors, and style resolution.
- [LATEX_ENGINE.md](../developer/LATEX_ENGINE.md) — trust gate, fallback rules, and LaTeX error extraction.
- [PERSISTENCE.md](../developer/PERSISTENCE.md) — `.smax` schema, validation, save errors, and linked-image path handling.
- [MCP.md](../developer/MCP.md) — bridge/server lifecycle, status strings, tool catalog, and guardrails.
- [README](../../README.md) — installation requirements and quick start.
