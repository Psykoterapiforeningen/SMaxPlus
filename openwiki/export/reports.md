---
type: architecture
title: Notebook Export Pipeline
description: Conversion of whole notebooks or single pages to PDF, LaTeX, Markdown, and Maxima scripts, including format-specific cell rendering, asset generation, background execution, path reservations, and error/warning behavior.
tags: [export, pdf, latex, markdown, maxima, assets]
verified:
  - by: openwiki/0.9.0
    at: 2026-12-16T10:12:01.383Z
sources:
  - id: openwiki-source-65e5ef343b84132880698fa3
    resource: repo://src/app/CellModel.h
  - id: openwiki-source-ac85a67dcd53cdbef9af42e3
    resource: repo://src/app/NotebookExporter.cpp
  - id: openwiki-source-2d44dd4f884a0d5a1d80d0c2
    resource: repo://src/app/NotebookExporter.h
  - id: openwiki-source-eadc21ac16c630d1d1e28fae
    resource: repo://src/app/WorkspaceManager.cpp
  - id: openwiki-source-38af25effa1cea8600ff0f9a
    resource: repo://src/qml/Main.qml
  - id: openwiki-source-16f68e2c1366e512ef1515d6
    resource: repo://src/qml/NotebookConfigDialog.qml
  - id: openwiki-source-0aa96b7a250cc64f0b15b86f
    resource: repo://src/qml/NotebookPage.qml
  - id: openwiki-source-7882d7ba9329fda84c991a16
    resource: repo://tests/tst_notebookio.cpp
generated: { by: "pi", at: "2026-12-16T10:12:01.383Z" }
---

# Notebook Export Pipeline

## Entry points and export model

Notebook exports are produced by static functions in `NotebookExporter` (`src/app/NotebookExporter.h`). Each format has a flat cell-vector overload and a page-aware `QVector<ExportPage>` overload; the flat overload wraps cells in a single unnamed `ExportPage`, and a single page produces the same output as the flat API except that per-page headings are omitted when `pages.size() <= 1`.

`ExportPage` carries a page title and its cells. `NotebookExportAssets` maps global cell indices (across all pages in order) to `ExportAssetRef { path, logicalWidth, logicalHeight }` entries for math, LaTeX, plot, captured-plot and image graphics. `NotebookExportOptions` (`src/app/CellModel.h`) controls `math2dAsLatex` (default true), `pdfCellFrames` (default false), and `texNumberedHeadings` (default true). Notebook preamble, options, title, and pages are persisted with the notebook; `NotebookConfigDialog.qml` edits title, preamble and all three options.

`WorkspaceManager` owns orchestration:

- `notebookExportFormats()` returns `pdf`, `tex`, `md`, `mac`; `pathWithExtension` appends `.format` when missing (case-insensitive check).
- `snapshotForExport(doc, format, currentPageOnly)` runs on the GUI thread and copies either the active page or every page, plus temporary assets, options, title, preamble, resolved gnuplot path, resolved `pdflatex`/`dvisvgm` when PDF is allowed to use external LaTeX, and `PlotExport` snapshots for all cells except `.mac`.
- `exportNotebook` is synchronous; `exportNotebookAsync` runs `writeNotebookExport` through `QtConcurrent::run` and reports completion via a `QFutureWatcher<ExportResult>`. Both show a notification; async first shows "Exporting <file>…". Plot-cell SVG/PNG export and image-cell export use separate async/sync paths.
- `reserveExportPath` canonicalizes the target path (case-folding on Windows for keys), rejects concurrent exports to the same target with "An export to this path is already running.", and reserves both the document and its companion asset directory for Markdown/TeX until completion. `QSaveFile` is used for UTF-8 document writes.

`renderCompanionPlotAssets` runs inside the background export: for Markdown/TeX it scans cells, renders Plot cells to `plot_<n>.png` and unlinked captured Math plots to `captured_plot_<n>.png` into `<base>_assets` (or the sanitized LaTeX asset directory) using `PlotExport::render`; captured plots whose Math cell has a linked Plot cell are not rendered twice. The asset directory is only created on demand and removed again if it was newly created but no plot was written. PDF uses a temporary directory and renders plots as SVG, math2d TeX as SVG via `dvisvgm`, and LaTeX cells as SVG via `pdflatex`/`dvisvgm`.

## Shared cell-output decisions and assets

All report renderers normalize the output view mode (empty defaults to `math2d`) and suppress the raw Maxima plot artifact message (`maxima_plot.gp`) when a captured plot exists. If a captured Math plot is not represented by a linked Plot cell, it is emitted as an image (Markdown/TeX include a PNG asset; PDF prefers a rendered SVG then the cell's captured SVG preview).

- **Markdown cells** are passed through in Markdown, converted to LaTeX for TeX/PDF, and embedded as plain text in PDF through `QTextDocument::setMarkdown`.
- **LaTeX cells** are wrapped as display math if bare math (`LatexEngine::isLikelyBareMath`), otherwise emitted as raw LaTeX in TeX/PDF; Markdown emits fenced `latex` or `$$...$$`, and PDF falls back to rendered SVG/PNG or a `<pre>` code block.
- **Math cells** follow their selected output mode: `math2d` uses preprocessed `outputLatex` or a graphics asset when `math2dAsLatex` is disabled; `unicode2d` emits the preserved 2D text block; `linear` emits the linear output; `latex` emits the raw LaTeX; `maxima` emits the input as code. Errors are included as error blocks/messages in every format.
- **Lua cells** emit fenced `lua`/`minted` code and, when `luaHasValue`, their output as text/verbatim. PDF highlights Lua with KSyntaxHighlighting.
- **Plot cells** use the rendered asset when available, otherwise a text/script fallback. **Image cells** use generated assets or preview paths, preserving alignment, percentage width, captions and intrinsic aspect ratio.

Image asset preparation reads embedded bytes or linked/preview files (`readImageCellBytes`). Markdown and PDF preserve the original format/extension; TeX uses `writeLatexCompatibleImageFile`, writing PNG/JPEG unchanged and converting SVG (rasterized at 3× via `QSvgRenderer`, transparent background) and other bitmap formats to PNG for `pdflatex` compatibility. Image-dependent paths are resolved relative to the notebook file where applicable; PDF fallback assets live in a temporary directory for the duration of the export.

## Format transforms

### Markdown

`exportMarkdown`/`toMarkdown` writes `# <title>`, and for multi-page notebooks adds `## <page title>` with `---` separators. Markdown cells pass through; LaTeX cells become display math or fenced `latex`; Math cells follow `outputViewMode` as above. With `math2dAsLatex` false, math2d results are rasterized by `MathFormulaRenderer` (font size 18, scale 5) into `math_<n>.png` and referenced as images; otherwise `outputLatex` is emitted as `$$...$$`. Plot assets become `![Plot](...)`; absent plots become a `###` heading plus mode/expressions/range metadata or a `gnuplot` code block for script mode. Images become `![caption](...)`. Markdown destinations with spaces, parentheses, angle brackets or backslashes are wrapped/enough-escaped by `formatMarkdownDestination`. Errors are blockquote error lines.

### LaTeX

`exportLatex`/`toLatex` writes an `article` class (11pt, A4), loads inputenc, amsmath/amssymb/mathtools/xcolor, graphicx, hyperref and geometry (2.2 cm margins), includes the notebook's custom preamble, loads `minted` when Lua cells or Lua-fenced Markdown blocks exist (unless the preamble already loads it), and emits `\maketitle`. Multi-page notebooks use `\clearpage` and `\section`/`\section*` per page according to `texNumberedHeadings`. `markdownToLatex` converts Markdown headings, paragraphs (joined), inline emphasis/links/code/math, fenced code (Lua becomes `minted`, others `verbatim`), display math (`$$...$$`), rules, blockquotes, and ordered/unordered lists.

Math2d outputs are emitted as `\[...\]` when `math2dAsLatex` is true; otherwise raster PNGs are generated at scale 5 and referenced with `width=<pt>` (converted 96→72 pt/in) capped at 430 pt, or `width=\linewidth`. Captured plots use `\includegraphics[width=0.85\linewidth]`. Image cells use `width=<fraction>\linewidth`, figure/flush environments for captions/alignment. Raw latex/mode output is emitted with `verbatim` where needed; error text is red `\texttt`. Plot fallback emits a title paragraph and `verbatim` script/expressions. Document ends with `\end{document}`.

### PDF

`buildPdfHtml` constructs one styled HTML document (A4-compatible body typography, `.cell` frames enabled by `pdfCellFrames` with execution badges, page headings and `.page-break` for multi-page). Markdown is converted through Qt's Markdown importer; math/LaTeX/plot/image cells use the resolved assets or previews, with `buildImageTag` mapping local paths to `file://` URLs and constraining width to 560 px max; images compute aspect-preserving height and honor percentage width/alignment/caption. `exportPdf` renders the HTML into a `QPdfWriter` at A4, 14 mm margins, 600 dpi, using a `PdfVectorImageHandler` for `QTextDocument` image objects. SVG assets are drawn directly as vector paths except `dvisvgm`-produced SVGs, which are rasterized at 6× because Qt's PDF paint engine otherwise inflates glyph strokes; raster images are drawn through `QPainter`. Pages are manually painted with a vertical offset/clip per document page. Missing assets fall back to cached previews or code blocks; a failure to initialize the writer or produce the file returns false with an error.

When external LaTeX is enabled and active, the workspace snapshot resolves `pdflatex`/`dvisvgm`; `writeNotebookExport` uses them for PDF math2d/latex SVG rendering (with color `#232629`) and otherwise falls back to Qt MathFormulaRenderer PNGs/previews. `PdfVectorImageHandler` also implements intrinsic sizing from image properties or native SVG/image size.

### Maxima script

`exportMaximaScript`/`toMaximaScript` writes a header comment plus one Maxima input stream. Lua cells are omitted with a comment stating the count; Markdown and LaTeX cells become block comments; Math inputs get a trailing `;` if missing; Plot cells other than script mode become `plot2d`/`plot3d` calls with stripped placeholder delimiters and symbolic or numeric ranges; images become a filename/caption comment. Multi-page notebooks emit page marker comments. Only plotting modes with direct Maxima equivalents are emitted; script-mode plots are omitted from executable output.

## Errors, warnings, and scope behavior

Unsupported formats fail with "Unsupported export format: ..." in `writeNotebookExport`; empty document/path and missing plot/format errors are reported through notifications and optional callbacks. Report exports (PDF, TeX, Markdown) count unevaluated non-empty Math cells (blank, `maxima` mode, and cells with any output/error/captured plot are excluded) and Lua cells (`executionCount == 0` with no value/output/error) and show an "Exported … — N unevaluated … skipped" warning; Maxima-script exports do not report skipped-cell warnings. Individual asset render failures do not abort the document export; formats fall back to source text/code where possible.

`currentPageOnly` snapshots only `activePageIndex` (title and cells) for any format, while whole-notebook export includes all pages in order. Interactive export UI (`Main.qml`, `NotebookPage.qml`) offers PDF/TeX/Markdown/Maxima-script and "Export Current Page" variants; the `FileDialog` passes the selected local URL, format, and scope to `Workspace.exportCurrentNotebook`.

## Tests

`tests/tst_notebookio.cpp` covers JSON round-trip of export options/preamble, plot export style (`testExportPlotUsesExportStyle`), captured-plot PNG export, `testExports`, multi-page Markdown/LaTeX/Maxima/PDF parity and file writes, option-sensitive TeX/Markdown/PDF output by view mode (`testReportExportsByOutputViewMode`, including captured plot artifact suppression and companion assets), and unevaluated-cell warning behavior. `tests/tst_latexengine.cpp` covers LaTeX build/preprocess/concurrency/cancellation/timeout/tool-availability used by PDF asset preparation, though it does not test `NotebookExporter` directly.
