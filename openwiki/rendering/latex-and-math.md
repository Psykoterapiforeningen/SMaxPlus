---
title: Math Parsing, Native Rendering, and LaTeX Cells
type: "Reference"
openwiki_generated: true
verified:
  - by: openwiki/0.9.0
    at: 2026-12-16T10:12:01.383Z
sources:
  - id: openwiki-source-421e7c030f5b9b5ab2a8ad30
    resource: repo://src/app/NotebookDocument.cpp
  - id: openwiki-source-00691355a7826b1aef571ba3
    resource: repo://src/engine/LatexEngine.cpp
  - id: openwiki-source-780bd7a7e67190292071f26e
    resource: repo://src/math/LatexParser.cpp
  - id: openwiki-source-0793c5af693950bb2cc78aa5
    resource: repo://src/math/MathAst.h
  - id: openwiki-source-e5e41fb70c244f1209e37b07
    resource: repo://src/math/MathFormulaItem.cpp
  - id: openwiki-source-d06fdaf4b8581640d26efa96
    resource: repo://src/math/MathFormulaRenderer.cpp
  - id: openwiki-source-ad02a7d5dd36e6f0676e8140
    resource: repo://src/math/MaximaSymbolFormatter.cpp
  - id: openwiki-source-b2193fdd8a1269e9ee133610
    resource: repo://src/qml/LatexCellCard.qml
  - id: openwiki-source-38af25effa1cea8600ff0f9a
    resource: repo://src/qml/Main.qml
  - id: openwiki-source-7c4bf204c26277221e847c44
    resource: repo://src/qml/MathCellCard.qml
  - id: openwiki-source-8d068e8e87620aeedddefa33
    resource: repo://tests/tst_latexengine.cpp
  - id: openwiki-source-e33207f737ba9124546b3b5a
    resource: repo://tests/tst_latexparser.cpp
  - id: openwiki-source-5aa14d409bf399efd0faa73d
    resource: repo://tests/tst_maximasymbolformatter.cpp
generated: { by: "pi", at: "2026-12-16T10:12:01.383Z" }
---

SMaxPlus renders mathematics through two independent paths: a built-in Qt parser/layout/painter pipeline that always works without external tools, and an optional external `pdflatex` + `dvisvgm` pipeline for LaTeX cells. The native path is also used for Maxima output in `math2d` view and for image/PDF export, while LaTeX cells fall back to it when external rendering is untrusted, disabled, missing, or failed.

## Native Pipeline Stages

1. **Preprocess** (`LatexParser::preprocessMaximaLatex`): strips LaTeX comments, trims, unwraps outer `$$...$$` (joining multiple display blocks with `\quad`), `\[...\]`, `\(...\)`, or a single `$...$` pair, normalizes Maxima's conditional `pmatrix` wrapper into `\begin{pmatrix}`/`\end{pmatrix}`, and collapses runs of whitespace.
2. **Parse** (`LatexParser::parse`): produces a `MathAst::ParseResult` containing a shared-pointer tree, `ok`, and `unknownCommandCount`. `ok` is false when the root is null or a malformed group/command was encountered; unknown commands still produce a text node and increment `unknownCommandCount`. Parsing enforces `MathAst::kMaxNestingDepth = 128`; exceeding it aborts with a null root.
3. **Layout** (`MathFormulaRenderer::prepareLayout` / `layoutSize` / `measure`): measures boxes and records drawing commands for text, rules, radical strokes, and delimiters. Layout depth is capped at `kMaxRenderDepth = 2 * kMaxNestingDepth`.
4. **Paint** (`MathFormulaItem::paint` on screen, `MathFormulaRenderer::paint` directly, or `renderToImage`/`renderToPngFile` for export): draws with QPainter, optionally rasterizing at a clamped scale factor 1–6 and cropping to non-transparent ink.

## AST and Supported Constructs

`MathAst::Node` represents rows, text (with italic/bold flags), spaced operators, fractions, roots, scripts, big operators, delimiters, matrices, and spaces. Children are stored in `children` (rows) and up to three semantic slots (`primary`, `secondary`, `tertiary`) for numerator/denominator, radicand/root index, base/subscript/superscript, body, and limits.

The parser handles:

- Groups `{...}`, numbers/decimals, single italic letters, styled words (`\mathrm`, `\operatorname`, `\mathbf`, `\boldsymbol`, `\mathit`, `\text`, `\mbox`, `\mathbb`), Greek letters, standard symbols/operators, and spacing commands (`\,`, `\;`, `\:`, `\!`, `\ `, `\quad`, `\qquad`).
- Fractions (`\frac`, `\dfrac`, `\tfrac`), binomials (`\binom`, `\dbinom`, `\tbinom`) as two-row parenthesized matrices, roots with optional index (`\sqrt[n]{x}`), and left/right delimiters (`\left...\right...`).
- Scripts `^` and `_`, including simultaneous sub/superscripts, combining accents (`\vec`, `\hat`, `\bar`, `\overline`, `\tilde`, `\dot`, `\ddot`), and named functions (`\sin`, `\cos`, `\log`, etc.).
- Matrix/alignment environments: `matrix`, `pmatrix`, `bmatrix`, `Bmatrix`, `vmatrix`, `Vmatrix`, `array`, `cases`, `align`/`align*`, `aligned`, `split`, `gather`/`gather*`, `gathered`; cells split on `&`, rows on `\\` or `\cr`. `cases` is left-aligned, align-like environments alternate right/left alignment, and other matrices center cells. `equation`/`equation*` unwrap their body.
- Big operators (`\int`, `\iint`, `\iiint`, `\oint`, `\sum`, `\prod`, `\lim`) with optional lower/upper limits.

Unrecognized commands are rendered as their command name (counting as unknown), and unclosed groups set malformed; either condition makes `MathFormulaItem::fallbackRecommended()` true. The parser does not execute arbitrary TeX macros or follow `\input`/`\include`.

## Layout, Painting, and Reuse

Layout scales fractions to `max(10px, 0.88 × base)`, scripts and limits to `max(10px, 0.72 × base)` or `0.65 ×`, gives fractions a horizontal bar and centered numerator/denominator, draws radicals as vector paths with optional index, stacks big-operator limits, and measures delimiters to the body height. Matrices compute per-column widths/heights, align cells according to `MatrixAlignment`, and stretch delimiters around the grid. Text uses font selection with italic/bold variants and special handling for π.

`MathFormulaItem` is a `QQuickPaintedItem` exposing `latex`, `textColor`, `accentColor`, and `fontSize` (clamped 10–42). Changing input re-parses and re-lays out; paint draws cached commands. `MathFormulaRenderer::renderToImage` parses/prepares the layout, rasterizes at a scale factor (1–6), computes the non-transparent bounding box, adds a small transparent/background margin, and returns an image with device pixel ratio set for crisp export. `renderToPngFile` saves the resulting image as PNG; the exporter uses these helpers for math formulas in PDF/PNG report output.

## Maxima Symbol Formatting

`MaximaSymbolFormatter` turns Maxima names into Unicode for display and Gnuplot labels:

- `formatInline` replaces symbolic constants (`%pi`, `%e`, `%i`, `%phi`, `%gamma`, `inf`, `minf`) and Greek names (`alpha..omega`, uppercase Greek) while respecting identifier boundaries and skipping function calls such as `gamma(x)`. It preserves trailing combining marks.
- `format2DText` formats single-line text compactly; for multi-line pretty-printed output it preserves column alignment by padding shorter replacements around the symbol so rows/fractions/matrices stay aligned.
- `formatGnuplotScriptStrings` and `formatGnuplotLineStrings` rewrite only quoted Gnuplot string literals (titles/labels), skipping comments, escaped quotes, line continuations, inline data, and non-string commands.

## External LaTeX Engine and Trust Boundary

`LatexEngine` runs external processes asynchronously (queued jobs, bounded concurrency) or synchronously for export/tests. `buildDocument` creates a standalone article document with `amsmath`, `amssymb`, `mathtools`, and `xcolor`, injects the notebook preamble, sets a foreground color, and wraps the cell body in display math only when `isLikelyBareMath` says it is bare math. Bare-math detection excludes explicit math delimiters, prose commands (`\section`, `\textbf`, `\emph`, `\item`, `\usepackage`, etc.), non-math outer environments, and multi-word prose without math signals; otherwise the cell source is embedded as document body.

Security and robustness:

- External LaTeX is opt-in per notebook document: `externalLatexAllowed` starts false; the user must choose **Notebook → Trust Notebook LaTeX…** and confirm the dialog warning that external LaTeX can read local files. Trust lasts until the notebook is closed. `requireLatexTrust()` resets it (used for recovery/adoption), cancels active renders, and emits a change; `trustExternalLatex()` enables it and re-renders all LaTeX cells.
- `pdflatex` is invoked with `-no-shell-escape`, `-no-parse-first-line`, `-interaction=nonstopmode`, `-halt-on-error`, `-output-format=dvi`, and a sanitized job name (ASCII alphanumerics/underscore/hyphen plus a SHA-256 suffix). Child environment sets `openin_any=p`, `openout_any=p`, and removes `TEXMFOUTPUT`.
- `dvisvgm` runs with `--no-fonts --no-specials=ps,dvisvgm,pdf,em,html,tpic --exact-bbox --bbox=2pt --scale=1.65` to produce a self-contained SVG.
- Each job has a private temporary working directory and unique job name; cancellation/timeout kills and reaps the process, removes intermediates (`.tex`, `.dvi`, `.aux`, `.log`, `.out`, temp SVG), and suppresses stale completion signals. Missing pdflatex/dvisvgm, directory/file failures, nonzero exit, timeout, missing DVI, or missing SVG produce a fallback state with an error message rather than crashing.
- Errors are extracted from combined stdout/stderr, preferring `! ...` error lines plus nearby `l.N` context, or the last few lines excluding “Transcript written on”.

`NotebookDocument` coordinates rendering per LaTeX cell: if external rendering is unavailable or untrusted it marks `latexFallback = true` and renders the source with the built-in `MathFormulaItem` (using `stripMathDelimitersForFallback`), showing a status note explaining whether trust, the setting, or missing tools caused fallback. If trusted and available it cancels any previous render, generates a fresh request token, sets `latexBusy`, runs `LatexEngine::buildDocument`, and renders asynchronously to a temporary SVG. Only the matching request token updates the cell; edits, page changes, notebook closure, or trust revocation cancel in-flight work. Recovery requires trust again.

## Tests

- `tests/tst_latexparser.cpp`: parser AST coverage for fractions, roots, big operators, Greek, accents, text/style commands, matrices/alignment, comments, display delimiters, nested-depth rejection, malformed/unknown commands, and preview-item fallback; renderer box metrics and matrix layout.
- `tests/tst_maximasymbolformatter.cpp`: inline/2D Unicode formatting, identifier boundaries, function-call exclusion, column alignment, and Gnuplot quoted-string-only formatting.
- `tests/tst_latexengine.cpp`: bare-math detection, document construction/preamble, job-name sanitization and secure arguments, error extraction, delimiter stripping, concurrent render limit and queued replacement, separate work directories, special paths/cleanup, cancellation/timeout/reap on POSIX, stale-callback cancellation on notebook edits/trust, availability and missing-tool errors.
- `tests/tst_interactivemath.cpp` exercises live document math evaluation/preview integration, including geometry/tangent updates, changes during evaluation, and live inline/linked plots.
