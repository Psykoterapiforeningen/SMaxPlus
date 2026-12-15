# Multi-Format Notebook Export

This document describes SMaxPlus report export: the stateless `NotebookExporter` class, the
four output formats (Markdown, LaTeX, Maxima script, PDF), the asset directories and graphics
they produce, how each Math cell's output view mode is applied, and how `WorkspaceManager`
and `NotebookDocument` prepare and run exports.

For term definitions (**notebook**, **cell**, **captured plot**, **bound plot**, **output view
mode**, **export options**, **export asset**) see the [Glossary](../GLOSSARY.md). For the
in-memory cell/plot/image structures and the `NotebookExportOptions` struct see
[DATA_MODEL.md](DATA_MODEL.md); this document does not repeat those tables. For how export
options are stored inside a `.smax` file see [PERSISTENCE.md](PERSISTENCE.md). For the
subsystem overview and build layout see [ARCHITECTURE.md](ARCHITECTURE.md) and
[BUILDING.md](BUILDING.md).

Authoritative sources:

- [`src/app/NotebookExporter.h`](../../src/app/NotebookExporter.h) — static exporter API,
  `ExportAssetRef`, `NotebookExportAssets`.
- [`src/app/NotebookExporter.cpp`](../../src/app/NotebookExporter.cpp) — all four writers,
  Markdown-to-LaTeX conversion, PDF HTML and PDF painting.
- [`src/app/CellModel.h`](../../src/app/CellModel.h) — `NotebookCell`, `NotebookExportOptions`,
  `PlotSpec`, `ImageSpec`.
- [`src/app/WorkspaceManager.h`](../../src/app/WorkspaceManager.h) and
  [`src/app/WorkspaceManager.cpp`](../../src/app/WorkspaceManager.cpp) — snapshotting,
  `QtConcurrent` exports, path reservation, notifications, UI-facing export methods.
- [`src/app/NotebookDocument.h`](../../src/app/NotebookDocument.h) and
  [`src/app/NotebookDocument.cpp`](../../src/app/NotebookDocument.cpp) — `PlotExport`,
  `plotExport()`, `exportPlotImage()`, image export/clipboard helpers, export option
  properties.
- [`src/math/MathFormulaRenderer.h`](../../src/math/MathFormulaRenderer.h) and
  [`src/math/MathFormulaRenderer.cpp`](../../src/math/MathFormulaRenderer.cpp) —
  offscreen high-DPI PNG rendering of `math2d` results.
- [`tests/tst_notebookio.cpp`](../../tests/tst_notebookio.cpp) — verified exporter, asset,
  escaping, image, and asynchronous-snapshot behavior.

---

## 1. Purpose & Responsibility

`NotebookExporter` converts an ordered `QVector<NotebookCell>` snapshot plus notebook metadata
into a finished report artifact. It is a **stateless, UI-independent, non-`QObject` class**:
every method is `static`, and it owns no model, no settings, no Maxima session, and no
temporary preview directory.

Its responsibilities are:

1. **Render report text** for Markdown (`.md`), LaTeX (`.tex`), a runnable Maxima batch file
   (`.mac`), and a PDF report (`.pdf`).
2. **Apply each Math cell's selected output view mode** (`math2d`, `unicode2d`, `linear`,
   `latex`, `maxima`) consistently per format, including the `math2dAsLatex` choice.
3. **Reference or embed graphics**: companion files in `<name>_assets/` for Markdown and
   LaTeX (PNG for plots and generated math, original or LaTeX-compatible formats for Image
   cells), vector SVG / high-DPI PNG embedding for PDF, and image-cell assets in the format
   each report can consume.
4. **Write files atomically** for text formats (`QSaveFile`) and paint PDF pages through
   `QTextDocument` with a custom `QTextObjectInterface`.

What it does **not** do:

- It does not read or mutate `CellModel`; callers pass a snapshot
  ([`src/app/NotebookExporter.h`](../../src/app/NotebookExporter.h)).
- It does not run Maxima or Gnuplot. Plot rendering and per-plot snapshots live in
  `NotebookDocument::plotExport()` / `PlotExport::render()` and `GnuplotEngine`
  ([`src/app/NotebookDocument.cpp`](../../src/app/NotebookDocument.cpp)).
- It does not run `pdflatex` or `dvisvgm`. PDF pre-rendering of LaTeX and `math2d` as SVG is
  orchestrated by `WorkspaceManager::writeNotebookExport()` through `LatexEngine`
  ([`src/app/WorkspaceManager.cpp`](../../src/app/WorkspaceManager.cpp)).
- It does not save `.smax` files; that is `NotebookSerializer` and is documented in
  [PERSISTENCE.md](PERSISTENCE.md).

`NotebookExporter.cpp` does call several pure/offscreen helpers:
`LatexParser::preprocessMaximaLatex()`, `MathFormulaRenderer::renderToPngFile()`, and
`LatexEngine`'s `isLikelyBareMath()` / `stripMathDelimitersForFallback()`.

---

## 2. Public API

### 2.1 `ExportAssetRef` and `NotebookExportAssets`

Declared in [`src/app/NotebookExporter.h`](../../src/app/NotebookExporter.h):

```cpp
struct ExportAssetRef {
    QString path;            // Relative path for TeX \includegraphics, or absolute file path for PDF <img>
    qreal logicalWidth = 0.0; // Logical width (pt for TeX, px for PDF); 0 = use default layout sizing
    qreal logicalHeight = 0.0;
};

struct NotebookExportAssets {
    QHash<int, ExportAssetRef> mathGraphics;
    QHash<int, ExportAssetRef> latexGraphics;
    QHash<int, ExportAssetRef> plotGraphics;
    QHash<int, ExportAssetRef> capturedPlotGraphics;
    QHash<int, ExportAssetRef> imageGraphics;
};
```

| Member | Meaning | Default |
| --- | --- | --- |
| `path` | Relative path (Markdown/LaTeX) or absolute path (PDF) to the rendered graphic. | empty |
| `logicalWidth` / `logicalHeight` | Layout size in points for TeX, pixels for PDF. `0` means the exporter falls back to the image's intrinsic size and then a format default. | `0.0` |
| `mathGraphics` | `math2d` Math results rendered as PNG or pre-rendered LaTeX SVG. | empty |
| `latexGraphics` | LaTeX-cell graphics (normally `pdflatex` + `dvisvgm` SVG). | empty |
| `plotGraphics` | Rendered Plot-cell graphics. | empty |
| `capturedPlotGraphics` | Rendered captured Maxima plots that were not extracted into a Plot cell. | empty |
| `imageGraphics` | Image-cell files written or staged for the report. | empty |

The maps are keyed by the **row index into the supplied `cells` vector**, not by cell ID. If
the vector changes between asset generation and export, graphics misalign. This is the same
invariant described in [DATA_MODEL.md §2.12](DATA_MODEL.md#212-notebookexporter-consumption).

### 2.2 Static functions (exact signatures)

From [`src/app/NotebookExporter.h`](../../src/app/NotebookExporter.h):

```cpp
class NotebookExporter
{
public:
    static bool isCapturedPlotArtifactOutput(const NotebookCell &cell);
    static int countUnevaluatedMathCells(const QVector<NotebookCell> &cells);
    static QString latexAssetDirName(const QString &filePath);
    static QString markdownToLatex(const QString &markdown, bool numberedHeadings = true);

    static QString toMarkdown(const QString &title,
                              const QVector<NotebookCell> &cells,
                              const NotebookExportOptions &options = {},
                              const NotebookExportAssets &assets = {});
    static QString toLatex(const QString &title,
                           const QVector<NotebookCell> &cells,
                           const QString &latexPreamble = QString(),
                           const NotebookExportOptions &options = {},
                           const NotebookExportAssets &assets = {});
    static QString toMaximaScript(const QString &title, const QVector<NotebookCell> &cells);
    static QString buildPdfHtml(const QString &title,
                                const QVector<NotebookCell> &cells,
                                const NotebookExportOptions &options = {},
                                const NotebookExportAssets &assets = {});

    static bool exportMarkdown(const QString &filePath,
                               const QString &title,
                               const QVector<NotebookCell> &cells,
                               QString *errorOut = nullptr,
                               const NotebookExportOptions &options = {},
                               const NotebookExportAssets *preRenderedAssets = nullptr);

    static bool exportLatex(const QString &filePath,
                            const QString &title,
                            const QVector<NotebookCell> &cells,
                            QString *errorOut = nullptr,
                            const QString &latexPreamble = QString(),
                            const NotebookExportOptions &options = {},
                            const NotebookExportAssets *preRenderedAssets = nullptr);

    static bool exportMaximaScript(const QString &filePath,
                                   const QString &title,
                                   const QVector<NotebookCell> &cells,
                                   QString *errorOut = nullptr);

    static bool exportPdf(const QString &filePath,
                          const QString &title,
                          const QVector<NotebookCell> &cells,
                          QString *errorOut = nullptr,
                          const NotebookExportOptions &options = {},
                          const NotebookExportAssets *preRenderedAssets = nullptr);
};
```

| Function | Parameters and defaults | Returns | Behavior |
| --- | --- | --- | --- |
| `isCapturedPlotArtifactOutput` | `cell`: a cell to test | `bool` | `true` when the cell is a Math cell with a non-empty `capturedPlotScript` **and** any of `outputLinear`, `outputLatex`, or `output2D` contains `maxima_plot.gp` / `maxima\_plot.gp`. Used to suppress Maxima's temporary `.gp` return value from reports. |
| `countUnevaluatedMathCells` | `cells`: snapshot | `int` | Counts Math cells with non-empty trimmed `input`, an output view mode other than `maxima`, and no cached output (`outputLatex`, `outputLinear`, `output2D`, `errorMessage`, or `capturedPlotScript`). |
| `latexAssetDirName` | `filePath`: report path | `QString` | Returns the sanitized `<base>_assets` directory name for LaTeX output. See §7.2. |
| `markdownToLatex` | `markdown`: source text; `numberedHeadings = true` | `QString` | Converts a Markdown fragment to a TeX fragment. `true` emits `\section`, `false` emits `\section*`. Does not add a document preamble. |
| `toMarkdown` | `title`, `cells`, `options = {}`, `assets = {}` | `QString` | Builds the complete Markdown report text; writes nothing. |
| `toLatex` | `title`, `cells`, `latexPreamble = QString()`, `options = {}`, `assets = {}` | `QString` | Builds a complete standalone `article` document; writes nothing. |
| `toMaximaScript` | `title`, `cells` | `QString` | Builds a runnable Maxima batch file; writes nothing. |
| `buildPdfHtml` | `title`, `cells`, `options = {}`, `assets = {}` | `QString` | Builds the HTML body used as `QTextDocument` input for PDF. Not a PDF file. |
| `exportMarkdown` | `filePath`, `title`, `cells`, `errorOut = nullptr`, `options = {}`, `preRenderedAssets = nullptr` | `bool` | When `math2dAsLatex == false`, renders missing `math2d` PNGs; writes Image-cell assets; then writes the `.md` through `QSaveFile`. |
| `exportLatex` | `filePath`, `title`, `cells`, `errorOut = nullptr`, `latexPreamble = QString()`, `options = {}`, `preRenderedAssets = nullptr` | `bool` | When `math2dAsLatex == false`, renders missing `math2d` PNGs; writes LaTeX-compatible Image assets; then writes the `.tex`. |
| `exportMaximaScript` | `filePath`, `title`, `cells`, `errorOut = nullptr` | `bool` | Writes the `.mac` through `QSaveFile`; no assets. |
| `exportPdf` | `filePath`, `title`, `cells`, `errorOut = nullptr`, `options = {}`, `preRenderedAssets = nullptr` | `bool` | Generates fallback graphics in a temporary directory, builds the HTML, and paints the PDF through `QPdfWriter` + `QTextDocument`. |

`exportMarkdown`, `exportLatex`, and `exportPdf` copy `*preRenderedAssets` when the pointer is
non-null, then fill in any graphics they can produce themselves. Asset-generation failures are
silent: the main report can still be written successfully and simply omit the graphic. Only
main-file write failures set `*errorOut` and return `false`.

**Page-aware overloads.** Every builder and writer above also has an overload taking
`const QVector<ExportPage> &pages` (where `ExportPage` is `{ QString title; QVector<NotebookCell> cells; }`)
instead of a flat `cells` vector. The flat overloads wrap their cells in a single
`ExportPage{{}, cells}`, so single-page output is unchanged. Asset maps are keyed by the
flattened global cell index: page 0's cells first, then page 1's, and so on.

### 2.3 `NotebookExportOptions`

Declared in [`src/app/CellModel.h`](../../src/app/CellModel.h) and stored per notebook:

```cpp
struct NotebookExportOptions {
    bool math2dAsLatex = true;
    bool pdfCellFrames = false;
    bool texNumberedHeadings = true;
    bool operator==(const NotebookExportOptions &) const = default;
};
```

| Field | Default | Meaning | Applies to |
| --- | --- | ---: | --- |
| `math2dAsLatex` | `true` | Export `math2d` Math results as real LaTeX rather than a generated graphic. | Markdown, LaTeX; PDF indirectly through `WorkspaceManager` pre-rendering |
| `pdfCellFrames` | `false` | Draw notebook-style cell containers and execution badges in PDF. | PDF (`buildPdfHtml` / `exportPdf`) |
| `texNumberedHeadings` | `true` | Use numbered `\section` instead of `\section*` when converting Markdown headings. | LaTeX only |

In `NotebookDocument`, these are exposed as the QML properties `exportMath2dAsLatex`,
`exportPdfCellFrames`, and `exportTexNumberedHeadings`
([`src/app/NotebookDocument.h`](../../src/app/NotebookDocument.h)). Each setter marks the
document dirty. The options are written to `.smax` only when they differ from the defaults
(see [PERSISTENCE.md](PERSISTENCE.md)).

### 2.4 `WorkspaceManager` export entry points

From [`src/app/WorkspaceManager.h`](../../src/app/WorkspaceManager.h):

```cpp
bool exportNotebook(NotebookDocument *doc, const QString &path, const QString &format,
                    QString *errorOut = nullptr);
using ExportDone = std::function<void(const QString &error)>;
bool exportNotebookAsync(NotebookDocument *doc, const QString &path, const QString &format,
                         ExportDone done = {});
bool exportPlotAsync(NotebookDocument *doc, int row, const QString &path, const QString &format,
                     ExportDone done = {});

Q_INVOKABLE bool exportCurrentNotebook(const QUrl &fileUrl, const QString &format);
Q_INVOKABLE bool exportCellPlotUrl(int row, const QUrl &fileUrl, const QString &format);
Q_INVOKABLE bool copyCellPlot(int row, const QString &format);
Q_INVOKABLE bool exportCellImageUrl(int row, const QUrl &fileUrl);
Q_INVOKABLE bool copyCellImage(int row);

static QString pathWithExtension(const QString &path, const QString &format);
static QStringList notebookExportFormats();
```

| Member | Returns | Behavior |
| --- | --- | --- |
| `exportNotebook` | `bool` | Synchronous export. Appends the format extension when missing, reserves the destination and (for `md`/`tex`) the asset directory, snapshots the document, calls `writeNotebookExport()`, shows the result notification, and sets `*errorOut` to `ExportResult::error`. Returns `result.error.isEmpty()`. |
| `exportNotebookAsync` | `bool` | Starts a `QtConcurrent::run()` export on a snapshot. Returns `true` when the job was started; returns `false` and invokes `done(error)` when the document/path is missing or the path is already being exported. `done` runs on the GUI thread when the `QFutureWatcher` finishes. |
| `exportPlotAsync` | `bool` | Same pattern for one Plot cell or captured Maxima plot. Only `svg` and `png` are accepted. |
| `exportCurrentNotebook` | `bool` | `exportNotebookAsync(currentDocument(), localPathFromUrl(fileUrl), format)`. |
| `exportCellPlotUrl` | `bool` | `exportPlotAsync(currentDocument(), row, localPathFromUrl(fileUrl), format)`. |
| `copyCellPlot` | `bool` | Renders the current document's plot asynchronously into a temporary directory and copies SVG (`image/svg+xml` MIME plus text) or a PNG image to the clipboard. |
| `exportCellImageUrl` | `bool` | Writes one Image cell through `NotebookDocument::exportImageCell()`. If the chosen path has no suffix, an extension is derived from `image.mimeType`. |
| `copyCellImage` | `bool` | Delegates to `NotebookDocument::copyImageCellToClipboard()`. |
| `pathWithExtension` | `QString` | Appends `.<format>` unless the path already ends with it (case-insensitive). Empty path/format is returned unchanged. |
| `notebookExportFormats` | `QStringList` | `{"pdf", "tex", "md", "mac"}` in that order. Used by UI/MCP validation. |

`WorkspaceManager` does **not** check whether the destination exists and does not ask for
confirmation; the direct export path overwrites an existing report. The MCP `export_notebook`
tool adds its own `overwrite` guard
([`src/mcp/McpTools.cpp`](../../src/mcp/McpTools.cpp)).

### 2.5 `NotebookDocument` export entry points and `PlotExport`

From [`src/app/NotebookDocument.h`](../../src/app/NotebookDocument.h):

```cpp
struct PlotExport {
    PlotSpec spec;
    QString maximaScript;
    GnuplotTheme theme;
    QSize baseSize;
    QHash<QString, QString> resolvedPlaceholders;

    bool render(GnuplotEngine &engine, const QString &path, const QString &format,
                QString *errorOut) const;
};

NotebookExportOptions exportOptions() const;
void loadExportOptions(const NotebookExportOptions &options);
bool exportMath2dAsLatex() const;
void setExportMath2dAsLatex(bool enabled);
bool exportPdfCellFrames() const;
void setExportPdfCellFrames(bool enabled);
bool exportTexNumberedHeadings() const;
void setExportTexNumberedHeadings(bool enabled);

Q_INVOKABLE bool exportPlotImage(int row, const QString &filePath, const QString &format);
std::optional<PlotExport> plotExport(int row) const;
std::shared_ptr<const QTemporaryDir> temporaryAssets() const;

Q_INVOKABLE bool exportImageCell(int row, const QString &filePath);
Q_INVOKABLE bool copyImageCellToClipboard(int row);
```

| Member | Returns | Behavior |
| --- | --- | --- |
| `plotExport` | `std::optional<PlotExport>` | Returns `std::nullopt` unless the row is a Plot cell, or a Math cell with a non-empty `capturedPlotScript`. For a Plot cell the script is `boundPlotScript` when bound, otherwise empty. Theme is `resolvedThemeForPlotExport()` (export style), size is `resolvedSizeForPlot()`. |
| `PlotExport::render` | `bool` | `format == "png"` uses a 2× pixel scale; every other format uses 1×. Calls `GnuplotEngine::buildScript()` when `maximaScript` is empty, otherwise `restyleMaximaPlotScript()`, then `renderScriptSync()`. |
| `exportPlotImage` | `bool` | Synchronous single-plot export through `plotExport()` + `PlotExport::render()`. On failure sets `lastError` ("This cell does not contain a plot to export." or the Gnuplot error). It does not validate `format` itself. |
| `temporaryAssets` | `std::shared_ptr<const QTemporaryDir>` | The notebook's shared preview directory. Export snapshots hold this pointer so preview files referenced by fallback paths stay alive if the tab closes mid-export. |
| `exportImageCell` | `bool` | Writes embedded bytes or the resolved linked file to `filePath`. On failure sets `lastError` with one of the export messages. |
| `copyImageCellToClipboard` | `bool` | Copies the image bytes. SVG is rasterized at 2× the SVG default size and the MIME data also carries `image/svg+xml`; other formats are loaded as a `QImage`. |

The QML export option properties are backed by `m_exportOptions`; changing one calls
`m_undoStack.resetClean()` and marks the document dirty, and emits `exportOptionsChanged()`.

### 2.6 UI entry points

- **File → Export** in [`src/qml/Main.qml`](../../src/qml/Main.qml) has four actions:
  `PDF Document (.pdf)…`, `LaTeX (.tex)…`, `Markdown (.md)…`, and `Maxima Script (.mac)…`.
  `triggerExport(fmt)` sets the matching `FileDialog` filter/suffix; on acceptance the dialog
  calls `Workspace.exportCurrentNotebook(selectedFile, pendingExportFormat)`.
- **Inspector plot actions** in [`src/qml/InspectorView.qml`](../../src/qml/InspectorView.qml)
  expose **Copy SVG**, **Copy PNG**, **Export SVG**, and **Export PNG**; the buttons are
  disabled when `AppSettings.gnuplotAvailable` is false. Export opens the `exportPlotDialog`
  in `Main.qml`, which calls
  `Workspace.exportCellPlotUrl(row, selectedFile, format)`.
- **Image cells** use `Workspace.exportCellImageUrl()` from the shared save dialog in
  [`src/qml/NotebookPage.qml`](../../src/qml/NotebookPage.qml) and
  `Workspace.copyCellImage()` from the Inspector and Image cell card.
- **Notebook Settings** ([`src/qml/NotebookConfigDialog.qml`](../../src/qml/NotebookConfigDialog.qml))
  exposes the three export options as checkboxes:
  - “Export 2D Math results as LaTeX instead of graphics” → `exportMath2dAsLatex`
  - “Use numbered section headings when converting notes to TeX” → `exportTexNumberedHeadings`
  - “Include notebook cell frames and execution badges in PDF” → `exportPdfCellFrames`

The dialog writes only checkboxes that differ from the current document properties.

---

## 3. Key Data Flows & Dependencies

### 3.1 Export flow

```mermaid
flowchart TD
    UI["UI<br/>File → Export · Inspector Export · Image Save"]
    WS["WorkspaceManager<br/>exportCurrentNotebook / exportCellPlotUrl / exportCellImageUrl"]
    SNAP["ExportSnapshot<br/>cells copy · options · title · preamble<br/>shared temp dir · per-row PlotExport"]
    WORKER["QtConcurrent::run<br/>writeNotebookExport(snapshot, path, format)"]
    PLOT["PlotExport::render<br/>GnuplotEngine"]
    LATEX["LatexEngine::renderSync<br/>pdflatex + dvisvgm (PDF only)"]
    MATH["MathFormulaRenderer::renderToPngFile<br/>high-DPI math PNG"]
    EXP["NotebookExporter<br/>toMarkdown · toLatex · toMaximaScript<br/>buildPdfHtml · export*"]
    OUT["Artifacts<br/>.md + assets · .tex + assets · .mac · .pdf"]
    NOTIFY["QFutureWatcher finished<br/>notification + callback on GUI thread"]

    UI --> WS
    WS --> SNAP
    SNAP --> WORKER
    WORKER --> PLOT
    WORKER --> LATEX
    WORKER --> MATH
    WORKER --> EXP
    EXP --> OUT
    WORKER --> NOTIFY
```

1. `WorkspaceManager::snapshotForExport()` copies `cellModel()->cells()`, the notebook's
   `NotebookExportOptions`, title, `latexPreamble`, the shared temporary asset directory,
   the resolved Gnuplot executable, and (for PDF only) `pdflatex` / `dvisvgm` paths when the
   notebook is trusted and external LaTeX is active.
2. For every non-`mac` format it also stores `doc.plotExport(row)` for each row. This freezes
   the plot spec, bound/captured Maxima script, **export** style, and base size.
3. `exportNotebookAsync()` captures that snapshot by value in a `QtConcurrent::run()` lambda,
   so later edits and tab closure cannot change the report content. Holding
   `snapshot.temporaryAssets` keeps preview SVG/PNG files alive while the worker runs.
4. `writeNotebookExport()` selects the format, pre-renders graphics when possible, and calls
   the matching `NotebookExporter` writer.
5. On the GUI thread, `QFutureWatcher::finished` releases the reserved paths, shows the
   notification, and invokes the optional `ExportDone` callback with the error string.

### 3.2 Dependencies

| Component | Depends on | Notes |
| --- | --- | --- |
| `NotebookExporter` | `CellModel` types/options; `NotebookDocument` static MIME/extension helpers; `LatexParser::preprocessMaximaLatex`; `LatexEngine::isLikelyBareMath` / `stripMathDelimitersForFallback`; `MathFormulaRenderer::renderToPngFile`; Qt Gui (`QTextDocument`, `QPdfWriter`, `QSvgRenderer`, `QImage`); KSyntaxHighlighting (`Repository`, `AbstractHighlighter`) for PDF Lua code highlighting | No QML, no settings object, no engine processes. |
| `WorkspaceManager` | `NotebookExporter`; `NotebookDocument::plotExport`; `GnuplotEngine`; `LatexEngine`; `AppSettings`; `QtConcurrent` | Runs report generation off the GUI thread; clipboard/notifications on the GUI thread. |
| `NotebookDocument` | `AppSettings` for export style/size and tool paths; `GnuplotTheme` for export colors; its shared `QTemporaryDir` | Owns the model and produces `PlotExport` snapshots. |
| `McpTools` | `WorkspaceManager::exportNotebookAsync` / `exportPlotAsync` | Adds absolute-path and overwrite validation. |

`NotebookExporter` includes `NotebookDocument.h` only for the static image MIME and extension
helpers; it never reads live document state. This is an application-layer dependency, not a
model dependency.

`NotebookExporter.{h,cpp}` compile into the `smaxplus_core` static library, which both the
`smaxplus` executable and the test targets link. The build links `Qt6::Concurrent`,
`Qt6::Svg`, and `Qt6::PrintSupport` in addition to Qt Gui/Widgets
([`CMakeLists.txt`](../../CMakeLists.txt)). `Qt6::Svg` backs `QSvgRenderer`; the exporter
itself uses `QPdfWriter`, as noted in §4.5.

---

## 4. Output Formats & Artifacts

### 4.1 Format/artifact matrix

| Format | Builder / writer | Main artifact | Companion assets | Graphics source |
| --- | --- | --- | --- | --- |
| Markdown | `toMarkdown` / `exportMarkdown` | UTF-8 `.md` | `<completeBaseName>_assets/` beside the report | `math_<n>.png` for `math2d` when `math2dAsLatex == false`; `image_<n>.<ext>`; `plot_<n>.png` and `captured_plot_<n>.png` only when pre-rendered by `WorkspaceManager` |
| LaTeX | `toLatex` / `exportLatex` | UTF-8 `.tex` | `latexAssetDirName(filePath)` directory beside the report | `math_<n>.png`; `image_<n>.png` / `.jpg`; pre-rendered `plot_<n>.png` and `captured_plot_<n>.png` |
| Maxima script | `toMaximaScript` / `exportMaximaScript` | UTF-8 `.mac` | none | no graphics |
| PDF | `buildPdfHtml` / `exportPdf` | `.pdf` | none permanent; temporary `QTemporaryDir` only | embedded SVG and/or high-DPI PNG; vector SVGs are drawn by `PdfVectorImageHandler` |
| Single plot | `PlotExport::render` via `NotebookDocument::exportPlotImage` / `WorkspaceManager::exportPlotAsync` | `.svg` or `.png` | none | Gnuplot SVG (1×) or PNG (2×) |
| Single image | `NotebookDocument::exportImageCell` | original image extension | none | copies embedded/linked bytes |

Text files are written with `QSaveFile`, so a failed write does not truncate an existing
report.

When a notebook has two or more pages, exports add page structure: PDF emits an
`<h2 class="page-heading">` (with `page-break-before: always` before pages after the first),
LaTeX emits `\clearpage` plus `\section{…}`/`\section*{…}`, Markdown emits `---` plus
`## <Page Title>`, and Maxima scripts emit `/* ===== Page: <title> ===== */` banners. A
single-page export (or **Export Current Page**) omits all page headings and breaks.

### 4.1a Multi-page exports

`snapshotForExport(doc, format, currentPageOnly)` copies all pages in order, or only the active
page when `currentPageOnly` is true. `exportNotebook`, `exportNotebookAsync`, and
`exportCurrentNotebook` expose the same flag. The UI reaches it through **File → Export →
Export Current Page** and the notebook's **Export Current Page** submenu. `WorkspaceManager`
generates plot assets using the flattened global index, so a Plot cell on page 2 receives the
correct asset slot. `countUnevaluatedMathCells(pages)` sums across pages.

### 4.2 Markdown (`.md`)

`toMarkdown()` always begins with `# <title>` followed by a blank line, then iterates cells in
vector order. It does not render Plot images unless `assets.plotGraphics` already contains the
row; without an asset it emits the textual fallback described below. `WorkspaceManager` is
responsible for producing those PNGs.

| Cell type | Markdown output |
| --- | --- |
| Markdown | Trimmed `input` appended verbatim, followed by a blank line. |
| LaTeX | If `LatexEngine::isLikelyBareMath(input)`, a `$$\n…\n$$` block; otherwise a fenced ` ```latex ` block containing the source. |
| Math | Per output view mode; see §5. Input is hidden unless the mode is `maxima`. |
| Lua | Trimmed input in a ` ```lua ` block. When `luaHasValue && !luaOutput.isEmpty()`, the trimmed output in a ` ```text ` block. A non-empty `errorMessage` becomes `> **Error:** \`…\``. |
| Plot | If `assets.plotGraphics` has the row: `![alt](path)`, where `alt` is the plot title (or `Plot`) with `[`/`]` escaped. Otherwise a `###` heading (title or `Gnuplot (<mode>)`), a fenced `gnuplot` block for `mode == "script"`, or a bullet list with `Mode`, `Expressions`, and `X Range`. |
| Image | If `assets.imageGraphics` has the row: `![caption-or-Image](path)`. Nothing is emitted when the asset is missing. |

`exportMarkdown()` augments the supplied assets:

- When `options.math2dAsLatex == false`, it renders each `math2d` Math cell that has a
  non-empty `outputLatex` and is not a captured-plot artifact into
  `<base>_assets/math_<row+1>.png` using `MathFormulaRenderer::renderToPngFile()` at font size
  18, color `#232629`, and scale 5×. The `ExportAssetRef` logical size is the renderer's
  returned logical size in CSS pixels.
- It writes embedded or linked Image-cell bytes into
  `<base>_assets/image_<row+1>.<ext>`, using `NotebookDocument::extensionForMimeType()`.
  The original bytes are preserved, so an SVG Image cell stays `.svg` in Markdown.

Markdown destinations containing spaces, parentheses, `<`, `>`, or `\` are wrapped in
`<…>` by `formatMarkdownDestination()`; `\`, `<`, and `>` are percent-encoded. Verified by
`tests/tst_notebookio.cpp::testExportPathsAndEscaping()`.

### 4.3 LaTeX (`.tex`)

`toLatex()` emits a standalone `article` document:

```latex
\documentclass[11pt,a4paper]{article}
\usepackage[utf8]{inputenc}
\usepackage{amsmath,amssymb,mathtools,xcolor}
\usepackage{graphicx}
\usepackage[hidelinks]{hyperref}
\usepackage{geometry}
\geometry{margin=2.2cm}
```

If `latexPreamble` is non-empty, it is inserted after the package block with a
`% Notebook LaTeX preamble` comment. When the report contains a Lua cell or a Markdown
fenced `lua` block, `\usepackage{minted}` is added after the preamble unless the preamble
already loads `minted` (with or without options). The title is escaped prose in `\title{…}`,
followed by `\date{\today}`, `\begin{document}`, and `\maketitle`.

| Cell type | LaTeX output |
| --- | --- |
| Markdown | `markdownToLatex(input, options.texNumberedHeadings)` (§6). Fenced `lua` blocks use `minted`; other fenced blocks stay `verbatim`. |
| LaTeX | Bare math (`isLikelyBareMath`) becomes `\[\n…\n\]`; a full fragment/environment is emitted as raw LaTeX. |
| Math | Per output view mode; see §5. Input is hidden unless the mode is `maxima`. |
| Lua | Trimmed input in a `minted` `lua` block (`\\begin{minted}{lua}`); trimmed `luaOutput` in a `verbatim` block when present; a non-empty error as `\noindent\textcolor{red}{\texttt{…}}`. |
| Plot | With `assets.plotGraphics`: a `figure` with `\caption{title}` when a title exists, otherwise a centered `\includegraphics[width=0.85\linewidth]{…}`. Without an asset: `\paragraph*{title-or-Plot}` followed by a `verbatim` block containing `plotGeneratedScript`, or the raw script/expressions. |
| Image | With `assets.imageGraphics`: `\includegraphics` with width `widthPercent` of `\linewidth` (10–100), otherwise `0.85\linewidth`. Captions use `figure` plus `\raggedright` / `\centering` / `\raggedleft`; without captions the exporter uses `flushleft` / `center` / `flushright`. |

`exportLatex()` augments the supplied assets:

- Same `math2d` PNG generation as Markdown when `math2dAsLatex == false`, but the
  `ExportAssetRef` logical size is converted from CSS pixels to TeX points by multiplying by
  `0.75`.
- Image bytes are written by `writeLatexCompatibleImageFile()`:
  - `image/png` is written as `.png`; `image/jpeg` as `.jpg` with the original bytes.
  - SVG, WebP, GIF, and BMP are converted to PNG. SVG is rasterized at 3× its default size
    (or an `800×600` fallback) before saving.

`WorkspaceManager` pre-renders Plot and captured-plot PNGs into `latexAssetDirName(filePath)`
so the `.tex` file is self-contained for `pdflatex` (subject to the usual `graphicx` rules).
The LaTeX exporter itself does **not** compile the document.

### 4.4 Maxima script (`.mac`)

`toMaximaScript()` writes:

- A header comment: `/* SMaxPlus Maxima Export: <title> */`.
- Markdown and LaTeX cells as `/* … */` block comments. `sanitizeMaximaComment()` replaces
  `/*` with `/ *` and `*/` with `* /`.
- Math cells as trimmed input, appending `;` only when the input does not already end in `;`
  or `$`. Math cells with empty input are skipped. Output view mode is irrelevant.
- Plot cells:
  - `mode == "plot2d"`: a comment plus `plot2d([expressions], [x, xMin, xMax]);`
  - `mode == "plot3d"`: a comment plus
    `plot3d(expressions, [x, xMin, xMax], [y, yMin, yMax]);`
  - `parametric` and `polar`: only the comment; no runnable call is generated.
  - `script`: no output at all (the branch requires `mode != "script"`).
- Image cells: `/* Image: <caption-or-filename> */` when a label is available.
- Lua cells are **not emitted**. `toMaximaScript()` counts them and, when any exist, adds a
  comment immediately after the header: `/* Note: 1 Lua cell omitted (Maxima scripts cannot
  execute Lua code). */` or the plural form for more than one. The exported script remains
  runnable Maxima.

For 2D and 3D calls the exporter removes `${...}` delimiters from expressions and bounds,
grouping compound expressions to preserve precedence. The script uses the original
Maxima source. Image exports use the values cached by the last plot evaluation and
report missing values before running Gnuplot.

### 4.5 PDF (`.pdf`)

PDF export is a two-stage process:

1. `buildPdfHtml()` creates an HTML document with embedded CSS.
2. `exportPdf()` paints that HTML through `QPdfWriter` + `QTextDocument`.

`buildPdfHtml()` styling:

- Body font is `'Noto Sans', 'DejaVu Sans', sans-serif`, color `#232629`, `10.5pt`, line
  height `1.45`.
- The document title is `<h1 class='doc-title'>` with color `#1d6fa5` and a `#3daee9`
  bottom border.
- `options.pdfCellFrames == false`: each cell is wrapped in `<div class='block'>`.
- `options.pdfCellFrames == true`: each cell is wrapped in `<div class='cell'>` (border,
  rounded corners, light background). Math cells gain a badge `[N] Maxima`; Lua cells gain
  `[N] Lua`; Plot cells gain a badge `Gnuplot (<mode>) — <title-or-expressions>`. Markdown,
  LaTeX, and Image cells use the same container but no badge.

| Cell type | PDF HTML |
| --- | --- |
| Markdown | `QTextDocument::setMarkdown(input)` → `toHtml()` → body extracted with a `<body>…</body>` regex, then wrapped in the cell/block container. This is Qt's Markdown-to-HTML path, not `markdownToLatex`. |
| LaTeX | `assets.latexGraphics` if the file exists, else the runtime `latexSvgPath` if it exists, else the input in `<pre class='code-out'>`. |
| Lua | Trimmed input in `<pre class='code-out lua-out'>` with KSyntaxHighlighting-colored `<span>` runs for Lua code; trimmed output in plain `<pre class='code-out lua-out'>`; a non-empty error in `<div class='err'>`. Wrapped in the cell/block container and an `[N] Lua` badge when framed. |
| Math | Per output view mode; see §5. Errors become `<div class='err'>`; captured plots use `capturedPlotGraphics` or `capturedPlotSvgPath`. |
| Plot | `assets.plotGraphics` or the runtime `plotSvgPath` in a centered `plot-block`; otherwise a `<pre>` with the raw script/expressions. |
| Image | `assets.imageGraphics` or the runtime `imagePreviewPath`. Width follows `widthPercent` (10–100) and is capped at 560 px; captions use the cell's alignment. |

`exportPdf()` fills missing graphics in a temporary `QTemporaryDir`:

- A Math `math2d` cell with non-empty `outputLatex`, no supplied asset, and no captured-plot
  artifact is rendered to `math_<row>.png` with `MathFormulaRenderer` at 18 px, `#232629`,
  5×.
- A LaTeX cell without a supplied asset and without an existing `latexSvgPath` gets a
  fallback PNG only when `stripMathDelimitersForFallback(input)` is `isLikelyBareMath`;
  the file is `latex_fallback_<row>.png`.
- An Image cell without a supplied asset has its bytes written to
  `image_<row>.<extensionForMimeType(mime)>`.

Then:

```cpp
QPdfWriter pdfWriter(filePath);
pdfWriter.setPageSize(QPageSize(QPageSize::A4));
pdfWriter.setPageMargins(QMarginsF(14.0, 14.0, 14.0, 14.0), QPageLayout::Millimeter);
pdfWriter.setResolution(600);
pdfWriter.setTitle(title);
```

The painter scale is `resolution() / 96.0`. The logical page size is derived from
`pageLayout().paintRectPixels(resolution()) / scale`. A `QTextDocument` is given that page size,
populated with the HTML, and painted page by page with a translated clip rectangle. A
`PdfVectorImageHandler` is registered for `QTextFormat::ImageObject` before `setHtml()`.

The PDF path uses **`QPdfWriter`**, not `QPrinter`. `Qt6::PrintSupport` is still linked by the
build (`CMakeLists.txt`), but the exporter itself does not construct a `QPrinter`.

---

## 5. Output-View-Mode and Option Semantics

`normalizeOutputViewMode()` treats anything other than `unicode2d`, `linear`, `latex`, or
`maxima` as `math2d`, including an empty string. This mirrors the per-cell `outputViewMode`
default documented in [DATA_MODEL.md §2.5](DATA_MODEL.md#25-notebookcell).

### 5.1 Math cell output by mode

`latexOut` below means `LatexParser::preprocessMaximaLatex(outputLatex).trimmed()`. In all
formats, a cell with no usable output, no error, and no non-extracted captured plot is
skipped entirely. Error text is still appended when present.

| `outputViewMode` | Markdown | LaTeX | PDF |
| --- | --- | --- | --- |
| `math2d` | `math2dAsLatex == true`: `$$\n<latexOut>\n$$`; if `latexOut` is empty, the linear text as a plain paragraph. `math2dAsLatex == false`: `mathGraphics` PNG if supplied, else the LaTeX block, else linear text. | `math2dAsLatex == true`: `\[\n<latexOut>\n\]`; if empty, escaped linear prose. `math2dAsLatex == false`: `\includegraphics` from `mathGraphics` with `width=<pt>` when ≤ 430 pt, else `width=\linewidth`; fallback LaTeX then linear. | A `mathGraphics` image in `math-graphic`; if absent, `<pre>` `output2D` (trimmed, indentation preserved), then `<p>` `outputLinear`. PDF never emits raw LaTeX for `math2d`. |
| `unicode2d` | Fenced code block (no language) with `output2D`, or `outputLinear` when `output2D` is empty. | `verbatim` with `output2D` or `outputLinear`. | `<pre class='code-out'>` with `output2D` or `outputLinear`. |
| `linear` | Plain paragraph with `outputLinear`, or `output2D` when linear is empty. | Escaped prose with `outputLinear`, or `output2D`. | `<p class='linear-out'>` with `outputLinear`, or `output2D`. |
| `latex` | Fenced ` ```latex ` block with **raw** `outputLatex`. | `verbatim` with **raw** `outputLatex`. | `<pre class='code-out'>` with **raw** `outputLatex`. |
| `maxima` | Fenced ` ```maxima ` block with the trimmed cell input. | `verbatim` with the trimmed cell input. | `<pre class='code-out'>` with the trimmed cell input. |

Additional rules:

- `output2D` is normalized by `trimBlankLinesPreserveIndent()`: leading/trailing blank lines
  are removed and trailing spaces are stripped, but **leading indentation on the first and
  subsequent lines is preserved** so 2D ASCII/Unicode alignment survives.
- For `math2d` in Markdown/LaTeX, `math2dAsLatex == true` wins even if a `mathGraphics` asset
  is present. For `math2dAsLatex == false`, an asset wins over the LaTeX fallback.
- `math2dAsLatex` is not read by `buildPdfHtml()` or `exportPdf()`. `WorkspaceManager`
  decides whether to pre-render `math2d` as `pdflatex` SVG; otherwise `exportPdf` supplies a
  high-DPI PNG. [NEEDS REVIEW: whether direct `exportPdf` callers should be able to request
  LaTeX text instead of a graphic; the current source always uses a graphic.]
- Maxima's temporary `maxima_plot.gp` return value is suppressed in Markdown, LaTeX, and PDF
  by `isCapturedPlotArtifactOutput()`. A captured plot that has **not** been extracted into a
  bound Plot cell is emitted as a separate image when an asset (or runtime SVG path for PDF)
  is available. Once extracted, the bound Plot cell supplies the image and the Math cell's
  captured plot is suppressed via `collectExtractedMathCellIds()`.
- Errors are rendered as:
  - Markdown: `> **Error:** \`…\``
  - LaTeX: `\noindent\textcolor{red}{\texttt{…}}`
  - PDF: `<div class='err'>…</div>`

### 5.2 Option effects

| Option | Markdown | LaTeX | PDF | Maxima script |
| --- | --- | --- | --- | --- |
| `math2dAsLatex` | `$$` LaTeX or `math_<n>.png` | `\[` LaTeX or `\includegraphics` PNG | Indirect: controls `WorkspaceManager`'s `pdflatex` SVG pre-render; `exportPdf` fallback is PNG | ignored |
| `pdfCellFrames` | not used | not used | `.block` vs `.cell` containers and Math/Plot badges | not used |
| `texNumberedHeadings` | not used | `\section` vs `\section*` for all Markdown heading levels | not used | not used |

`math2dAsLatex` defaults to `true`; `pdfCellFrames` defaults to `false`; and
`texNumberedHeadings` defaults to `true` (`NotebookExportOptions` in
[`src/app/CellModel.h`](../../src/app/CellModel.h)).

---

## 6. Markdown-to-LaTeX Conversion

`NotebookExporter::markdownToLatex(const QString &markdown, bool numberedHeadings = true)` is
public and is used for every Markdown cell in the LaTeX report. It is a line-oriented
converter with inline formatting, not a full CommonMark implementation.

| Markdown construct | TeX output |
| --- | --- |
| ATX headings `#`…`######` | `\section`, `\subsection`, `\subsubsection`, then `\paragraph` for levels 4–6. A `*` is appended when `numberedHeadings == false`. |
| Blank line | Flushes the current paragraph. Paragraph lines are joined with single spaces. |
| Fenced code opened by three backticks or three tildes | `verbatim` environment; a `lua` info string instead emits a `minted` `lua` block. `\end{verbatim}` / `\end{minted}` in the body are rewritten with a space before the closing brace. |
| Display math `$$…$$` (single- or multi-line) | `\[…\]`. A single-line `$$…$$` followed by text is kept as paragraph content and converted inline, so following lines are not swallowed. |
| Inline math `$…$` | Preserved unchanged. |
| Inline code spans with one or more backticks | `\texttt{…}` with prose escaping. |
| Bold `**…**` / `__…__` | `\textbf{…}`. |
| Italic `*…*` / `_…_` | `\textit{…}`. |
| Bold+italic `***…***` | `\textbf{\textit{…}}`. |
| Link `[label](url)` | `\href{url}{label}`; URL escaping applies to `%` and `#`. |
| Unordered list `-`, `*`, `+` | `itemize`. |
| Ordered list `1.`, `1)` | `enumerate`. |
| Blockquote `>` | `quote`; inner content is converted recursively. |
| Horizontal rule of 3+ `-`, `*`, or `_` | `\noindent\rule{\linewidth}{0.4pt}`. |
| Other text | `escapeLatexChar()` escapes `\ & % $ # _ { } ~ ^`; other characters pass through. |

Verified cases are in `tests/tst_notebookio.cpp::testMarkdownToLatexConversion()` and
`testExportPathsAndEscaping()` (single-line `$$…$$` followed by text).

---

## 7. Graphics, SVG vs High-DPI PNG, and PDF Object Rendering

### 7.1 Graphics by format

| Graphic | Markdown | LaTeX | PDF |
| --- | --- | --- | --- |
| Plot cell | `plot_<n>.png` pre-rendered by `WorkspaceManager` (Gnuplot PNG, 2× pixel size) | same PNG, included via `\includegraphics` | `pdf_plot_<n>.svg` pre-rendered by `WorkspaceManager` (Gnuplot SVG, 1×) embedded as vector |
| Captured Maxima plot | `captured_plot_<n>.png` | same | `pdf_cap_<n>.svg` |
| `math2d` Math result | `math_<n>.png` (5×) when `math2dAsLatex == false` | `math_<n>.png` (5×, logical size ×0.75) when `math2dAsLatex == false` | `pdflatex` + `dvisvgm` SVG when trusted/active and `math2dAsLatex == true`; otherwise `MathFormulaRenderer` PNG at 5× |
| LaTeX cell | fenced source or `$$` | raw/`\[` source | `pdflatex` + `dvisvgm` SVG when trusted/active; otherwise runtime `latexSvgPath`; otherwise code |
| Image cell | original bytes with original extension (SVG stays SVG) | PNG/JPEG; SVG/WebP/GIF/BMP converted to PNG | original bytes in a temp file; SVG drawn as vector, other formats as images |

The 2× plot PNG scale comes from `PlotExport::render()`:

```cpp
const int scale = format == QStringLiteral("png") ? 2 : 1;
const int width = baseSize.width() * scale;
const int height = baseSize.height() * scale;
```

`baseSize` is `PlotSpec::width`/`height` when non-zero, otherwise
`AppSettings::plotWidth()` / `plotHeight()` (defaults 760×440). The export style comes from
`resolvedThemeForPlotExport()`, which resolves `PlotSpec::exportStyle` against
`AppSettings::defaultExportPlotStyle()` (default `gnuplot`). The editor style is not used for
report graphics.

### 7.2 Asset directory naming

| Format | Directory rule |
| --- | --- |
| Markdown | `QFileInfo(filePath).completeBaseName() + "_assets"`, created lazily beside the report. |
| LaTeX | `NotebookExporter::latexAssetDirName(filePath)`: take `completeBaseName()`, keep ASCII letters/digits/`-`/`_`, replace a non-kept run between kept characters with one `_`, drop a leading non-kept run, trim trailing `_`, fall back to `notebook` when nothing remains, then append `_assets`. |
| PDF | No persistent directory; assets live in a `QTemporaryDir` owned by the export call, and `exportPdf()` may create a second temp directory for fallback math/LaTeX/image files. |

Examples verified by `testExportPathsAndEscaping()`:

```text
/tmp/report.tex                         -> report_assets
/tmp/50% Lab #1 & {Notes} ~v2.tex       -> 50_Lab_1_Notes_v2_assets
/tmp/%%%###.tex                         -> notebook_assets
```

When `WorkspaceManager` creates a companion asset directory for `md`/`tex` but no plot
graphics were exported, it removes the directory it created again
(`dirCreatedByUs && !dirExistedBefore && exportedPlots == 0`).

`WorkspaceManager::reserveNotebookExportPaths()` reserves
`<completeBaseName>_assets` for both `md` and `tex` to prevent two concurrent exports from
targeting the same directory. For LaTeX filenames containing TeX-special characters this
reservation name differs from the sanitized directory actually written by `exportLatex()`.
[NEEDS REVIEW: the reservation key and the real LaTeX asset directory disagree for such
filenames; whether this is intentional is not stated in the source.]

### 7.3 `math2d` high-DPI PNG rendering

`MathFormulaRenderer::renderToImage()` and `renderToPngFile()` are declared in
[`src/math/MathFormulaRenderer.h`](../../src/math/MathFormulaRenderer.h):

```cpp
static QImage renderToImage(const QString &latex,
                            qreal fontSize = 18.0,
                            const QColor &textColor = QColor(QStringLiteral("#232629")),
                            qreal scaleFactor = 3.0,
                            QSizeF *logicalSizeOut = nullptr,
                            const QColor &backgroundColor = Qt::transparent);

static bool renderToPngFile(const QString &latex,
                            const QString &filePath,
                            qreal fontSize = 18.0,
                            const QColor &textColor = QColor(QStringLiteral("#232629")),
                            qreal scaleFactor = 3.0,
                            QSizeF *logicalSizeOut = nullptr);
```

The renderer:

- Parses with `LatexParser::parse()` and returns a null image when parsing fails.
- Clamps font size to `10..42` and scale factor to `1..6`.
- Renders at `logicalSize × scaleFactor`, then tight-crops to the non-transparent ink bounds
  with symmetric padding of `max(2, round(6 × scale))`.
- Returns `logicalSizeOut` as `cropped pixel size / scale` (CSS pixels at 96 DPI).
- Sets the image's `devicePixelRatio` to the scale factor; `renderToPngFile()` saves the
  resulting image as PNG.

Report export uses newline-safe 18 px text with color `#232629` and `kMathExportScale = 5.0`.
`copyCellOutput()` uses the same renderer with scale 3 and a white background for the
clipboard.

### 7.4 PDF `QTextObjectInterface` rendering

`PdfVectorImageHandler` in
[`src/app/NotebookExporter.cpp`](../../src/app/NotebookExporter.cpp) implements
`QTextObjectInterface` and is registered for `QTextFormat::ImageObject`:

- `intrinsicSize()` uses `QTextImageFormat` width/height when both are present, otherwise the
  image's intrinsic size (`QSvgRenderer` viewBox/default size or `QImageReader::size()`),
  preserving the aspect ratio when only one dimension is set.
- `drawObject()` resolves `file://` URLs to local paths with `QUrl::toLocalFile()`.
  - For SVG, it loads the bytes and uses `QSvgRenderer`.
  - If the SVG bytes contain the string `dvisvgm`, it rasterizes at 6× the target rectangle
    (576 DPI at 96 DPI) to avoid Qt's PDF paint engine inflating default strokes on
    `dvisvgm`'s filled glyph paths. This keeps Computer Modern math glyphs thin.
  - Other SVGs (such as Gnuplot plots) are drawn directly as vector paths with no pen/brush.
  - Non-SVG images are loaded with `QImage` and drawn into the rectangle.

`buildImageTag()` prepares `<img>` tags from `ExportAssetRef`:

- `path` is converted to a fully encoded `file://` URL if it is not already one.
- Width/height come from `logicalWidth`/`logicalHeight`, then the image's intrinsic size,
  then an optional default width (500 px for plots, 650 px for images).
- Width is capped at `kPdfMaxImageWidthPx = 560` for normal graphics; Image cells with an
  explicit `widthPercent` use that percentage of 560 as their cap.
- The generated tag contains width/height attributes when known, width alone when only width
  is known, or just `src`.

Verified by `testExportPathsAndEscaping()`: paths with spaces, `#`, `?`, `&`, and `%` survive
as `%20`, `%23`, `%3F`, `%25` in the HTML.

---

## 8. Asynchronous Export Snapshots & Concurrency

### 8.1 `ExportSnapshot`

`WorkspaceManager::snapshotForExport()` builds a private snapshot:

```cpp
struct WorkspaceManager::ExportSnapshot
{
    QVector<ExportPage> pages;                 // all pages, or just the active page
    std::shared_ptr<const QTemporaryDir> temporaryAssets;
    QVector<std::optional<PlotExport>> plots;  // flattened global cell index
    NotebookExportOptions options;
    QString title;
    QString latexPreamble;
    QString gnuplot;
    QString pdflatex;
    QString dvisvgm;
};
```

| Field | Source | Why it is copied |
| --- | --- | --- |
| `cells` | `doc.cellModel()->cells()` | The worker must not read a model that the user can edit. |
| `temporaryAssets` | `doc.temporaryAssets()` | Keeps preview SVG/PNG files alive if the tab closes mid-export; PDF fallbacks may reference `plotSvgPath` / `capturedPlotSvgPath` / `latexSvgPath` / `imagePreviewPath`. |
| `plots` | `doc.plotExport(row)` for every row | Freezes export style, size, spec, and bound/captured Maxima script. Skipped for `mac`. |
| `options` | `doc.exportOptions()` | Per-notebook export flags. |
| `title`, `latexPreamble` | document getters | Metadata. |
| `gnuplot` | `AppSettings::resolvedGnuplotPath()`; when settings are null and the format is `pdf`, `QStandardPaths::findExecutable("gnuplot")` | Worker-side plot rendering. |
| `pdflatex`, `dvisvgm` | Only for `pdf` when `externalLatexAllowed()` and `latexPdflatexActive()` | PDF-only pre-rendering of LaTeX and `math2d`. |

### 8.2 Concurrency behavior

- `exportNotebookAsync()` starts `QtConcurrent::run([snapshot, path, format] { return
  writeNotebookExport(snapshot, path, format); })` and returns `true` immediately.
- A `QFutureWatcher<ExportResult>` is parented to the workspace. Its `finished` handler runs
  on the GUI thread, removes the reserved path keys, calls `showExportResult()`, invokes the
  optional callback, and deletes the watcher.
- The UI shows `Exporting <file>…` before the job and a success/error/warning notification
  afterwards.
- `snapshotForExport()` runs synchronously in the caller before the future is submitted; in
  the UI/MCP path that is the GUI thread. The worker therefore never calls back into
  `CellModel`.
- `exportPlotAsync()` follows the same pattern with `QFutureWatcher<QString>` and a
  `PlotExport` value captured by the lambda; it renders through a fresh `GnuplotEngine` in
  the worker.
- `copyCellPlot()` renders into a `QTemporaryDir` in the worker, then updates the clipboard
  and notifications on the GUI thread. It increments `m_plotCopyRevision`; a stale result is
  discarded if a newer copy was requested.
- `m_pendingExportPaths` prevents two exports from using the same destination at the same
  time. Keys are canonical paths when possible, otherwise parent-canonical + filename, and
  are case-folded on Windows. `md`/`tex` exports reserve both the report path and an asset
  directory key.

`writeNotebookExport()` is also reachable synchronously through `exportNotebook()` for tests
and non-UI callers. It uses the same snapshot and writer sequence but runs on the caller's
thread.

### 8.3 Format-specific pre-rendering in `writeNotebookExport()`

| Format | Pre-rendering step |
| --- | --- |
| `md` | Renders each Plot cell and each non-extracted captured Math plot to `plot_<row+1>.png` / `captured_plot_<row+1>.png` in `<base>_assets/` when the Gnuplot path is non-empty. Then calls `exportMarkdown()`, which adds `math2d` PNGs and Image assets. |
| `tex` | Same plot PNG rendering into `latexAssetDirName()`; calls `exportLatex()`, which adds math/images. |
| `mac` | No plot snapshot or pre-rendering; calls `exportMaximaScript()`. |
| `pdf` | Renders Plot cells to `pdf_plot_<row>.svg` and captured plots to `pdf_cap_<row>.svg` in a temporary directory. When `pdflatex`/`dvisvgm` are active, it renders LaTeX cells to `pdf_latex_<row>.svg`; it additionally renders `math2d` LaTeX to `pdf_math_latex_<row>.svg` when `math2dAsLatex` is true. Then calls `exportPdf()`. |

If the plot renderer fails, the asset is simply absent; the report still exports and may fall
back to text for Markdown/LaTeX or omit the graphic for PDF. `writeNotebookExport()` passes
`nullptr` for the `PlotExport::render()` error output in its helper, so those errors are not
included in the final `ExportResult`.

---

## 9. Error Reporting

### 9.1 Return conventions

- All `NotebookExporter::export*` methods return `true` when the main file was written. For
  PDF, the final check is that the output file exists after painting. They do not clear
  `*errorOut` on success; callers should treat the value as meaningful only when the method
  returns `false`.
- `NotebookExporter::to*()` methods return text and never fail; malformed input simply
  produces whatever the corresponding converter can emit.
- `WorkspaceManager::exportNotebook()` returns `ExportResult::error.isEmpty()`. A successful
  export with skipped unevaluated Math cells returns `true` with an empty error.
- `WorkspaceManager::exportNotebookAsync()` returns `true` when the job starts. The
  `ExportDone` callback receives the final error string (empty on success) on the GUI thread.
- `NotebookDocument::exportPlotImage()` and `exportImageCell()` return `false` and set
  `lastError()`. `WorkspaceManager::exportCellImageUrl()` surfaces `lastError()` as an error
  notification.

### 9.2 Error messages and sources

| Situation | Source | Message / result |
| --- | --- | --- |
| Cannot open the target for writing | `writeUtf8File()` | `Could not write to <path>: <QFile::errorString()>`; returns `false`. |
| Short write | `writeUtf8File()` | `Failed writing to <path>: <errorString>`; cancels the `QSaveFile`. |
| Commit fails | `writeUtf8File()` | `Failed saving <path>: <errorString>`; returns `false`. |
| PDF painter cannot initialize | `NotebookExporter::exportPdf()` | `Failed to initialize PDF writer for <path>.`; returns `false`. |
| PDF file absent after painting | `NotebookExporter::exportPdf()` | `Failed to write PDF file <path>.`; returns `false`. |
| Unsupported notebook format | `WorkspaceManager::writeNotebookExport()` | `Unsupported export format: <format>`. |
| No document / no path | `WorkspaceManager::exportNotebook*()` | `No notebook to export.` / `No file path given.` |
| Same destination already exporting | `WorkspaceManager::exportNotebook*()` | `An export to this path is already running.` |
| Unsupported plot format | `WorkspaceManager::exportPlotAsync()` | `Unsupported plot format: <format>` (only `svg`/`png`). |
| Cell has no plot | `NotebookDocument::exportPlotImage()` | `This cell does not contain a plot to export.` |
| Cell has no plot to copy | `WorkspaceManager::copyCellPlot()` | `This cell does not contain a plot to copy.` |
| Image has no bytes | `NotebookDocument::exportImageCell()` | `No image data available to export.` |
| Image target cannot be written | `NotebookDocument::exportImageCell()` | `Could not write image file: <path>` or `Failed to write image file: <path>`. |
| Clipboard unavailable | `WorkspaceManager` | `Clipboard is unavailable.` |
| Asset generation fails | `exportMarkdown` / `exportLatex` / `exportPdf` | Silent: the graphic is omitted; the main report may still return `true`. |
| Plot render fails during notebook export | `writeNotebookExport()` | Silent: asset omitted; the report continues. |
| Gnuplot render fails for a single-plot export | `PlotExport::render()` / `WorkspaceManager::exportPlotAsync()` | Error string from `renderScriptSync()`; if empty, `Plot export failed.` |

### 9.3 Unevaluated Math and Lua warnings

`WorkspaceManager::showExportResult()` distinguishes these outcomes:

- Error string non-empty → error notification (type `3`).
- Both `ExportResult::skippedMath > 0` and `skippedLua > 0` → one warning (type `2`) naming
  both counts, e.g. “Exported <file> — 2 unevaluated Math cells and 1 unevaluated Lua cell
  were skipped. Evaluate all cells (Ctrl+Shift+Enter) to include them.”
- Only `skippedMath > 0` → the pluralized Math warning (type `2`).
- Only `skippedLua > 0` → the pluralized Lua warning (type `2`).
- Otherwise → positive notification (type `1`) “Exported <file>”.

Only report formats (`pdf`, `tex`, `md`) set these counts, through
`NotebookExporter::countUnevaluatedMathCells()` and
`NotebookExporter::countUnevaluatedLuaCells()`. A Lua cell counts when its input is non-empty
and it has no execution count, no `luaHasValue`, no `luaOutput`, and no error. The Maxima
script export is not warned about because it emits Math input regardless of cached output
and omits Lua cells with a note.

`tests/tst_notebookio.cpp::testExportUnevaluatedMathWarning()` and
`testLuaCellExports()` verify the counts and notifications.

### 9.4 Overwrite, path, and format notes

- `WorkspaceManager` appends the extension through `pathWithExtension()` before writing. A
  path that already ends in the target extension (case-insensitive) is not doubled.
- `WorkspaceManager` does not create missing parent directories. `exportMarkdown()` into a
  non-existent directory returns `false` with a non-empty error; this is verified by
  `testFromJsonValidationAndExportWriteErrors()`.
- The direct UI/API export path overwrites an existing report. MCP’s `export_notebook` and
  `export_plot` tools require `overwrite: true` before replacing a file
  ([`src/mcp/McpTools.cpp`](../../src/mcp/McpTools.cpp)).
- `NotebookDocument::exportPlotImage()` does not validate `format`; callers should pass
  `svg` or `png`. `WorkspaceManager::exportPlotAsync()` performs that validation.
  [NEEDS REVIEW: whether `exportPlotImage` should reject unsupported formats at the document
  layer.]

---

## 10. Verified Usage Example

The following snippets use actual public APIs and mirror verified test code. They are
**adapted from existing tests**, not presented as tests that already exist in this form.

### 10.1 Direct static exporter (from `testExports()`)

`tests/tst_notebookio.cpp::testExports()` builds this exact Math cell and calls
`NotebookExporter::toMarkdown()`, asserting that the result contains `# Export Test` and
`$$\n\cos x\n$$`.

```cpp
#include "app/CellModel.h"
#include "app/NotebookExporter.h"

NotebookCell math;
math.id = QStringLiteral("m1");
math.type = CellType::Math;
math.input = QStringLiteral("diff(sin(x), x)");
math.outputLatex = QStringLiteral("\\cos x");
math.outputLinear = QStringLiteral("cos(x)");
math.outputViewMode = QStringLiteral("math2d");

QVector<NotebookCell> cells;
cells.append(math);

const QString markdown =
    NotebookExporter::toMarkdown(QStringLiteral("Export Test"), cells);

// Verified by testExports():
//   markdown.contains("# Export Test") == true
//   markdown.contains("$$\n\\cos x\n$$") == true
```

To write that report to disk, use the file-writing overload; this sequence is adapted from
`testReportExportsByOutputViewMode()` and `testExportPathsAndEscaping()`, which call
`NotebookExporter::exportMarkdown()` with equivalent cells:

```cpp
QString error;
const bool ok = NotebookExporter::exportMarkdown(
    QStringLiteral("/tmp/export-test.md"),
    QStringLiteral("Export Test"),
    cells,
    &error);

if (!ok) {
    // error contains a write error such as
    // "Could not write to /tmp/export-test.md: <reason>".
}
```

With the default `NotebookExportOptions{}`, `math2dAsLatex` is `true`, so no
`/tmp/export-test_assets/` directory is created for this cell.

### 10.2 Workspace async export (from `testBackgroundExportUsesNotebookSnapshot()`)

`tests/tst_notebookio.cpp::testBackgroundExportUsesNotebookSnapshot()` starts two
`exportNotebookAsync()` jobs, edits the document while they run, closes the tab, and then
verifies that the exported Markdown contains the *original* text.

```cpp
#include "app/AppSettings.h"
#include "app/WorkspaceManager.h"

// In tests, isolate KConfig first:
// QStandardPaths::setTestModeEnabled(true);
AppSettings settings;
WorkspaceManager workspace(&settings);

NotebookDocument *doc = workspace.createNotebook();
doc->setTitle(QStringLiteral("Background snapshot"));
const int row = doc->cellModel()->indexOfId(doc->addMarkdownCell());
doc->cellModel()->updateInput(row, QStringLiteral("Original paragraph."));

const QString markdownPath = QStringLiteral("/tmp/background-export.md");
QString exportError;
workspace.exportNotebookAsync(doc, markdownPath, QStringLiteral("md"),
    [&](const QString &error) {
        exportError = error;
    });

// The callback runs on the GUI thread when the QFutureWatcher finishes,
// so this example requires a running Qt event loop.
```

The same API is used by MCP’s `export_notebook`, with the addition of an `overwrite` check.

### 10.3 Single-plot export (from `testWorkspaceExportsCapturedPlotAsPng()`)

`tests/tst_notebookio.cpp::testWorkspaceExportsCapturedPlotAsPng()` sets a captured Maxima
plot script on a Math cell and exports it through
`Workspace.exportCellPlotUrl(row, QUrl::fromLocalFile(pngPath), "png")`, then verifies the PNG
signature.

```cpp
const QString pngPath = QStringLiteral("/tmp/captured.png");
workspace.exportCellPlotUrl(
    row,
    QUrl::fromLocalFile(pngPath),
    QStringLiteral("png"));
```

For a synchronous single-plot export, `NotebookDocument::exportPlotImage(row, path, format)`
is used directly by `testExportPlotUsesExportStyle()`:

```cpp
QVERIFY(doc.exportPlotImage(0, outSvgPath, QStringLiteral("svg")));
```

---

## 11. Source Map

| File | Symbols relevant to export |
| --- | --- |
| [`src/app/NotebookExporter.h`](../../src/app/NotebookExporter.h) | `ExportAssetRef`, `NotebookExportAssets`, all static exporter declarations |
| [`src/app/NotebookExporter.cpp`](../../src/app/NotebookExporter.cpp) | `isCapturedPlotArtifactOutput`, `countUnevaluatedMathCells`, `latexAssetDirName`, `markdownToLatex`, `toMarkdown`, `toLatex`, `toMaximaScript`, `buildPdfHtml`, `exportMarkdown`, `exportLatex`, `exportMaximaScript`, `exportPdf`, `PdfVectorImageHandler`, `buildImageTag`, `writeUtf8File`, `writeLatexCompatibleImageFile`, `readImageCellBytes` |
| [`src/app/CellModel.h`](../../src/app/CellModel.h) | `NotebookCell`, `PlotSpec`, `ImageSpec`, `NotebookExportOptions` |
| [`src/app/NotebookDocument.h`](../../src/app/NotebookDocument.h) | `PlotExport`, export-option properties/getters/setters, `plotExport`, `temporaryAssets`, `exportPlotImage`, `exportImageCell`, `copyImageCellToClipboard` |
| [`src/app/NotebookDocument.cpp`](../../src/app/NotebookDocument.cpp) | `resolvedThemeForPlotExport`, `resolvedSizeForPlot`, `PlotExport::render`, `plotExport`, `exportPlotImage`, `exportImageCell`, `copyImageCellToClipboard`, image MIME/extension helpers |
| [`src/app/WorkspaceManager.h`](../../src/app/WorkspaceManager.h) / [`.cpp`](../../src/app/WorkspaceManager.cpp) | `exportNotebook`, `exportNotebookAsync`, `exportPlotAsync`, `exportCurrentNotebook`, `exportCellPlotUrl`, `copyCellPlot`, `exportCellImageUrl`, `copyCellImage`, `snapshotForExport`, `writeNotebookExport`, `showExportResult`, path reservation, `QtConcurrent` workers |
| [`src/math/MathFormulaRenderer.h`](../../src/math/MathFormulaRenderer.h) / [`.cpp`](../../src/math/MathFormulaRenderer.cpp) | `renderToImage`, `renderToPngFile`, layout/crop/scale behavior |
| [`src/engine/LatexEngine.h`](../../src/engine/LatexEngine.h) | `isLikelyBareMath`, `stripMathDelimitersForFallback`, `buildDocument`, `renderSync` (used by WorkspaceManager PDF pre-rendering) |
| [`src/engine/GnuplotEngine.h`](../../src/engine/GnuplotEngine.h) | `buildScript`, `restyleMaximaPlotScript`, `renderScriptSync` (used by `PlotExport::render`) |
| [`src/qml/Main.qml`](../../src/qml/Main.qml) | Export menu, `triggerExport`, `triggerExportPlot`, export/plot file dialogs |
| [`src/qml/NotebookConfigDialog.qml`](../../src/qml/NotebookConfigDialog.qml) | Export option checkboxes |
| [`src/qml/InspectorView.qml`](../../src/qml/InspectorView.qml) | Copy SVG/PNG and Export SVG/PNG actions |
| [`src/qml/NotebookPage.qml`](../../src/qml/NotebookPage.qml) | Image “Save Image As” workflow |
| [`tests/tst_notebookio.cpp`](../../tests/tst_notebookio.cpp) | `testExports`, `testMarkdownToLatexConversion`, `testReportExportsByOutputViewMode`, `testExportPathsAndEscaping`, `testImageCellSerializationAndExports`, `testBackgroundExportUsesNotebookSnapshot`, `testBackgroundPdfWithRenderedPlot`, `testExportPlotUsesExportStyle`, `testWorkspaceExportsCapturedPlotAsPng`, `testExportUnevaluatedMathWarning` |

Related documents:

- [ARCHITECTURE.md](ARCHITECTURE.md) — subsystem diagram and export overview (§4.7).
- [DATA_MODEL.md](DATA_MODEL.md) — `NotebookCell`, `PlotSpec`, `ImageSpec`,
  `NotebookExportOptions`, and `NotebookExporter` consumption.
- [PERSISTENCE.md](PERSISTENCE.md) — how export options and cell state are stored in `.smax`.
- [../GLOSSARY.md](../GLOSSARY.md) — canonical export and view-mode vocabulary.
