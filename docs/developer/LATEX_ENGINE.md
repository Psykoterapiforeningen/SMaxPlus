# LaTeX Rendering Engine (`LatexEngine`)

This document describes the LaTeX subsystem in `src/engine/`: the `LatexEngine` class, its
pure source-classification and document-assembly helpers, the `pdflatex` → `dvisvgm`
pipeline and its exact command-line arguments, the asynchronous job queue and cancellation
model, and how `NotebookDocument`, the notebook trust gate, the QML cards, and report export
use all of it.

For term definitions — **LaTeX cell**, **LaTeX preamble**, **LaTeX fallback**, **trust
state**, **untrusted notebook**, **pdflatex active** — see the
[Glossary](../GLOSSARY.md). For the `NotebookCell` fields that hold render state
(`latexSvgPath`, `latexError`, `latexBusy`, `latexRevision`, `latexFallback`) see
[DATA_MODEL.md](DATA_MODEL.md#25-notebookcell); this document only repeats the ones the
engine's callers write. For how LaTeX cells appear in `.md`/`.tex`/`.pdf` output see
[EXPORT.md](EXPORT.md). For the subsystem overview, build layout, and CI see
[ARCHITECTURE.md](ARCHITECTURE.md) and [BUILDING.md](BUILDING.md).

Authoritative sources:

- [`src/engine/LatexEngine.h`](../../src/engine/LatexEngine.h) — the class, its private job
  structs, timeouts, and the `renderFinished` signal.
- [`src/engine/LatexEngine.cpp`](../../src/engine/LatexEngine.cpp) — classification,
  document assembly, argument lists, job queue, process handling, cleanup, and errors.
- [`src/app/NotebookDocument.h`](../../src/app/NotebookDocument.h) /
  [`src/app/NotebookDocument.cpp`](../../src/app/NotebookDocument.cpp) — the owning engine,
  `renderLatexCell()`, trust state, result handling, and temp SVG paths.
- [`src/app/WorkspaceManager.cpp`](../../src/app/WorkspaceManager.cpp) — `requireLatexTrust()`
  on open and PDF-export pre-rendering.
- [`src/app/AppSettings.h`](../../src/app/AppSettings.h) /
  [`src/app/AppSettings.cpp`](../../src/app/AppSettings.cpp) — executable resolution,
  `usePdflatex`, `latexAvailable()`, `latexPdflatexActive()`.
- [`src/qml/LatexCellCard.qml`](../../src/qml/LatexCellCard.qml) — editor, busy/error state,
  SVG preview, built-in fallback preview, and the "Render"/"Preamble" actions.
- [`src/qml/NotebookConfigDialog.qml`](../../src/qml/NotebookConfigDialog.qml) — the
  per-notebook preamble editor.
- [`src/qml/Main.qml`](../../src/qml/Main.qml) — **Trust Notebook LaTeX…**, the trust
  dialog, **Re-render LaTeX Cells**, and wiring of the settings dialog.
- [`tests/tst_latexengine.cpp`](../../tests/tst_latexengine.cpp) and
  [`tests/tst_notebookio.cpp`](../../tests/tst_notebookio.cpp) — verified behavior for every
  helper, cancellation, the concurrency cap, and the per-notebook trust rule.

`LatexEngine` and its callers compile into the `smaxplus_core` static library
([`../../CMakeLists.txt`](../../CMakeLists.txt), `add_library(smaxplus_core ...)`), which is
linked by the `smaxplus` executable and the QtTest targets. The class is **not** registered
with QML and has **no** command-line options or config keys of its own; executable paths and
timeouts are set from `AppSettings`/`NotebookDocument`.

---

## 1. Purpose & Responsibility

`LatexEngine` is the only class that runs a TeX toolchain. It is a `QObject` because it owns
asynchronous `QProcess` jobs, but it owns no notebook data, no model, and no temporary
directory.

Its responsibilities are:

1. **Classify cell source.** Decide whether a LaTeX cell is *bare display math* (compiled
   inside `\[ … \]`) or a *document body/snippet* (prose, inline math, and environments
   compiled as-is).
2. **Assemble a complete document.** Wrap the source in a fixed `article` preamble, merge the
   per-notebook custom preamble, and define the foreground color used for the rendered
   glyphs.
3. **Run `pdflatex` then `dvisvgm`.** Write a temporary `.tex` file, compile to DVI with shell
   escape and first-line parsing disabled, then convert DVI to a self-contained SVG.
4. **Schedule and cancel jobs.** Queue render requests, run at most two at a time, replace a
   queued/active request with the same request ID, and clean up intermediates on completion,
   cancellation, timeout, or destruction.
5. **Report results.** Emit `renderFinished(requestId, outputSvgPath, errorMessage)` — the
   SVG path on success, an empty path plus a human-readable message on failure.
6. **Provide pure, testable helpers.** `isLikelyBareMath()`, `buildDocument()`,
   `extractLatexError()`, `stripMathDelimitersForFallback()`, `sanitizeJobName()`, and
   `pdflatexArguments()` are all `static` and spawn no process.

What it does **not** do:

- It does not decide *whether* external LaTeX may run. The per-notebook trust gate and the
  global `usePdflatex` switch are enforced by `NotebookDocument` before it calls the engine
  ([§6](#6-the-per-notebook-trust-gate)).
- It does not create or own the working directory. `NotebookDocument` passes its shared
  `QTemporaryDir` path (`m_plotTempDir`) and the output SVG path.
- It does not render the built-in fallback; that is `MathFormulaItem` /
  `MathFormulaRenderer` in `src/math/` driven by `LatexCellCard.qml`.
- It does not persist anything. Render state is runtime-only and never written to `.smax`
  (see [DATA_MODEL.md](DATA_MODEL.md#25-notebookcell)).
- It does not compile report exports itself; export paths construct their own `LatexEngine`
  or call `renderSync()` directly ([§8.4](#84-export)).

---

## 2. Public API

### 2.1 Class declaration

Declared in [`src/engine/LatexEngine.h`](../../src/engine/LatexEngine.h). Exact public
surface:

```cpp
class LatexEngine : public QObject
{
    Q_OBJECT

public:
    explicit LatexEngine(QObject *parent = nullptr);
    ~LatexEngine() override;

    void setPdflatexExecutable(const QString &path);
    QString pdflatexExecutable() const;

    void setDvisvgmExecutable(const QString &path);
    QString dvisvgmExecutable() const;

    void setTimeouts(int pdflatexMs, int dvisvgmMs);

    bool isAvailable() const;

    // Pure helpers (unit-testable without spawning processes)
    static bool isLikelyBareMath(const QString &source);
    static QString buildDocument(const QString &cellSource,
                                 const QString &notebookPreamble,
                                 const QColor &foregroundColor,
                                 bool wrapBareMath = true);
    static QString extractLatexError(const QString &stdoutText, const QString &stderrText);
    static QString stripMathDelimitersForFallback(const QString &source);
    static QString sanitizeJobName(const QString &requestId);
    static QStringList pdflatexArguments(const QString &jobName);

    void renderAsync(const QString &requestId,
                     const QString &texDocument,
                     const QString &workDir,
                     const QString &outputSvgPath);

    bool renderSync(const QString &texDocument,
                    const QString &workDir,
                    const QString &outputSvgPath,
                    QString *errorOut = nullptr) const;

    void cancelJob(const QString &requestId);
    void cancelRender(const QString &requestId);
    void cancelAll();

Q_SIGNALS:
    void renderFinished(const QString &requestId,
                        const QString &outputSvgPath,
                        const QString &errorMessage);
};
```

### 2.2 Method reference

| Member | Parameters / defaults | Returns | Behavior |
| --- | --- | --- | --- |
| `LatexEngine` | `QObject *parent = nullptr` | — | Constructs an idle engine with empty executable paths and default timeouts. |
| `~LatexEngine` | — | — | Marks every active job cancelled, stops its timer, synchronously kills and waits (1 s) for its `QProcess`, deletes the job, then reaps any remaining child `QProcess` objects. Pending jobs are discarded. |
| `setPdflatexExecutable` | `const QString &path` | — | Stores the path verbatim; no validation and no `findExecutable()` call. |
| `pdflatexExecutable` | — | `QString` | The stored path (empty when unset). |
| `setDvisvgmExecutable` | `const QString &path` | — | Same as above for `dvisvgm`. |
| `dvisvgmExecutable` | — | `QString` | The stored path. |
| `setTimeouts` | `int pdflatexMs`, `int dvisvgmMs` | — | Sets the per-stage watchdog. Each value is clamped with `qMax(50, value)`; there is no upper clamp and no signal. Defaults: `20000` / `15000`. |
| `isAvailable` | — | `bool` | `true` only when **both** executable strings are non-empty after `trimmed()`. It does not check that the files exist. |
| `renderAsync` | `requestId`, `texDocument`, `workDir`, `outputSvgPath` | — | Coalesces on `requestId`: cancels an active job with that ID, removes a queued one, enqueues the new job, then tries to start jobs. Returns immediately; completion is reported by `renderFinished`. See [§5.5](#55-queue-concurrency-and-coalescing). |
| `renderSync` | `texDocument`, `workDir`, `outputSvgPath`, `QString *errorOut = nullptr` | `bool` | Blocking compile using the same arguments, fixed job name `latex_sync`, and `waitForFinished()` for each stage. `const`; creates no member state. Returns `true` only after the SVG was moved into place. |
| `cancelJob` | `requestId` | — | Cancels an **active** job only: erases it, stops/deletes its timer, asynchronously reaps and kills the process, removes intermediates, deletes the job. Emits nothing. |
| `cancelRender` | `requestId` | — | Removes a matching **pending** job, then calls `cancelJob()`, then starts any remaining pending work. |
| `cancelAll` | — | — | Clears the pending queue and cancels every active job. |

`renderAsync()` may emit `renderFinished()` **before it returns** when a job slot is free and
an executable is missing or the work directory/file cannot be created, because
`startPendingJobs()` runs synchronously inside `renderAsync()`. Connect the signal before submitting the first job.

### 2.3 The result signal

| Signal | Arguments | When |
| --- | --- | --- |
| `renderFinished` | `requestId`: the ID passed to `renderAsync`; `outputSvgPath`: the caller-supplied path on success, empty on failure; `errorMessage`: empty on success, diagnostic text on failure | Once per started job that is not cancelled. Emitted on success, on any process/timeout error, and immediately for setup failures. **Not** emitted for jobs cancelled via `cancelJob()`, `cancelRender()`, `cancelAll()`, or destruction. |

### 2.4 Defaults and internal constants

| Constant | Value | Where |
| --- | --- | --- |
| `m_pdflatexTimeoutMs` | `20000` ms | [`src/engine/LatexEngine.h`](../../src/engine/LatexEngine.h) |
| `m_dvisvgmTimeoutMs` | `15000` ms | same |
| `kMaxActiveJobs` | `2` | [`src/engine/LatexEngine.cpp`](../../src/engine/LatexEngine.cpp) (anonymous namespace) |
| Document class size | `12pt`, `article` | `buildDocument()` |
| Document text width | `42em`, `\parindent` `0pt`, `\pagestyle{empty}` | `buildDocument()` |
| Fallback foreground | `#232629` when the provided `QColor` is invalid | `buildDocument()` |
| dvisvgm scale / bbox | `--scale=1.65`, `--bbox=2pt` | `startRenderJob()`, `renderSync()` |
| Sync job name | `latex_sync` | `renderSync()` |

### 2.5 Private job structs (for reference)

These are implementation details; they are listed because they explain the lifecycle.

```cpp
struct PendingJob {
    QString requestId;
    QString texDocument;
    QString workDir;
    QString outputSvgPath;
};

struct ActiveJob {
    QProcess *process = nullptr;
    QTimer *timer = nullptr;
    QString workDir;
    QString jobName;
    QString dviFileName;
    QString dviPath;
    QString tempSvgFileName;
    QString tempSvgPath;
    QString svgPath;       // caller-supplied output path, reported on success
    QString absSvgPath;    // absolute form used for the final move
    int stage = 0;         // 0 = pdflatex, 1 = dvisvgm
    bool cancelled = false;
};
```

Active jobs live in `QHash<QString, ActiveJob *> m_activeJobs` (keyed by request ID), pending
jobs in `QQueue<PendingJob> m_pendingJobs`. Neither is exposed.

---

## 3. Source Classification (`isLikelyBareMath`)

`LatexEngine::isLikelyBareMath(const QString &source)` decides whether the cell body is
compiled inside display math. It is pure and used by `buildDocument()` (when
`wrapBareMath == true`), by `NotebookExporter` for `.md`/`.tex` cell rendering, and by the
PDF fallback rule in [EXPORT.md](EXPORT.md).

### 3.1 Rules, in evaluation order

The source is first passed through `stripLatexComments()`, which removes everything from an
**unescaped** `%` to end of line (a `%` preceded by an odd number of backslashes is kept),
then trimmed.

| # | Check | Result |
| --- | --- | --- |
| 1 | Empty after comment stripping/trim | `false` |
| 2 | Contains an unescaped `$` (`$$`, `$…$`) or an unescaped `\[` / `\(` | `false` — explicit delimiters mean the author already chose body mode |
| 3 | Contains a prose command: `\section`, `\subsection`, `\subsubsection`, `\paragraph`, `\subparagraph`, `\part`, `\chapter`, `\textbf`, `\textit`, `\texttt`, `\textsf`, `\textrm`, `\textsc`, `\textup`, `\textmd`, `\textsl`, `\textnormal`, `\underline`, `\emph`, `\item`, `\noindent`, `\par`, `\documentclass`, `\usepackage`, `\title`, `\author`, `\maketitle`, `\centering`, `\caption`, `\label`, `\ref`, `\cite`, `\footnote`, `\href`, `\url` | `false` |
| 4 | Any `\begin{env}` whose `env` is **not** a math-inner environment (`matrix`, `pmatrix`, `bmatrix`, `Bmatrix`, `vmatrix`, `Vmatrix`, `smallmatrix`, `cases`, `dcases`, `rcases`, `aligned`, `alignedat`, `gathered`, `split`, `array`, `subarray`) | `false` — top-level environments such as `align`, `equation`, `tabular`, `tikzpicture`, `itemize` stay in body mode |
| 5 | After removing escaped punctuation (`\$ \% \& \# \_ \{ \}`), the text has **no** math signal: no `\`, `^`, `_`, `=`, `+`, `*`, `<`, `>`, and no `)/`- or `/(`-style slash pattern, **and** it contains at least two words of two or more ASCII letters | `false` — natural-language prose |
| 6 | Otherwise | `true` |

Consequences worth noting:

- `1/2`, `x/y`, and `sin(x)/cos(x)` are math (§5's `kParenSlashRe` covers `)/` / `/(`;
  single-slash fractions pass the no-signal test but contain fewer than two words).
- Escaped currency/percent (`\$5`, `50\%`) and prose slashes (`input/output`, `true/false`,
  dates, URLs) do **not** by themselves force body mode.
- A pure comment (`% just a comment`) is empty after stripping and is not math.
- `\begin{cases} … \end{cases}` is math; `\begin{align} … \end{align}` is a body environment.
- A bare command such as `\frac{1}{2}` is math because no prose command matches.

### 3.2 Verified cases

From [`tests/tst_latexengine.cpp`](../../tests/tst_latexengine.cpp)
(`testBareMathDetection`):

| Source | Expected |
| --- | --- |
| `\int_0^{\infty} e^{-x^2}\,dx = \frac{\sqrt{\pi}}{2}` | bare math |
| `a^2 + b^2 = c^2` | bare math |
| `\begin{pmatrix} 1 & 2 \\ 3 & 4 \end{pmatrix}` | bare math |
| `\begin{cases} x & x > 0 \\ 0 & x \le 0 \end{cases}` (also with `\\[6pt]`) | bare math |
| `1/2`, `x/y`, `sin(x)/cos(x)` | bare math |
| `x = \text{cost in \$} + 1` | bare math |
| `% \section{Heading} with $x$` + newline + `x^2 + 1` (comment stripped) | bare math |
| empty string, `% just a comment` | not bare math |
| `For any $x \in \mathbb{R}$, we have $x^2 \ge 0$.` | not bare math (delimiters) |
| `\[ x^2 + 1 \]` | not bare math (delimiters) |
| `\begin{align} a &= b \\ c &= d \end{align}` | not bare math (top-level env) |
| `\textbf{Theorem.} …`, `\texttt{my_func} …`, `\underline{Important} …` | not bare math (prose command) |
| `This is a plain prose sentence.` (also with a `% a + b = c` comment) | not bare math |
| `The price is \$5 today.`, `Save 50\% on all items.` | not bare math |
| `Input/output handling in this notebook.`, `Use true/false values here.` | not bare math |
| `See https://example.com/docs for details.`, `Date 2026/04/10 is the deadline.` | not bare math |

---

## 4. Document Assembly and Preamble Handling

### 4.1 `buildDocument(cellSource, notebookPreamble, foregroundColor, wrapBareMath = true)`

Emits the following standalone document (blank lines shown only where the code adds them):

```latex
\documentclass[12pt]{article}
\usepackage[utf8]{inputenc}
\usepackage{amsmath,amssymb,mathtools}
\usepackage{xcolor}                % omitted/deferred when the notebook preamble configures xcolor
\pagestyle{empty}
\setlength{\textwidth}{42em}
\setlength{\parindent}{0pt}
% Notebook LaTeX preamble      % only when notebookPreamble is non-empty
<trimmed notebookPreamble>
\usepackage{xcolor}             % only when xcolor was deferred
\definecolor{smaxfg}{HTML}{<RRGGBB>}
\begin{document}
\color{smaxfg}
<body>
\end{document}
```

Details:

- **Body mode.** `cellSource` is trimmed. If `wrapBareMath && isLikelyBareMath(trimmedBody)`,
  the body is `\[\n<body>\n\]`; otherwise it is emitted verbatim as the document body. Passing
  `wrapBareMath = false` forces body mode — PDF export does this after wrapping preprocessed
  Maxima LaTeX in explicit `\[\n…\n\]` itself
  ([`src/app/WorkspaceManager.cpp`](../../src/app/WorkspaceManager.cpp)).
- **Foreground color.** `foregroundColor` is converted with `QColor::name(QColor::HexRgb)`:
  the leading `#` is dropped and the six hex digits are upper-cased, e.g. `#eff0f1` →
  `\definecolor{smaxfg}{HTML}{EFF0F1}`. An invalid color falls back to `#232629`
  (`232629`). `NotebookDocument` supplies `m_theme.foreground`, the current Breeze theme
  text color.
- **Preamble position.** The trimmed preamble is inserted after the fixed package block and
  layout lengths, preceded by the literal comment line `% Notebook LaTeX preamble`. It is
  omitted entirely when empty.
- **Preamble is not validated.** It is inserted verbatim; a preamble that redefines
  `\documentclass` or opens environments will fail in `pdflatex` and surface through
  `extractLatexError()`.

### 4.2 `xcolor` deferral

If the notebook preamble already configures `xcolor`, the engine does **not** emit its own
`\usepackage{xcolor}` before the preamble. Instead it emits it immediately *after* the
preamble, so the user's options (`\usepackage[dvipsnames]{xcolor}` or
`\PassOptionsToPackage{svgnames}{xcolor}`) are not followed by a conflicting
`\usepackage{xcolor}` (option clash).

Detection (`preambleConfiguresXcolor`) strips comments, then matches the following C++
regex against the result:

```text
\\(?:usepackage|RequirePackage|PassOptionsToPackage)\b[^\n]*\{[^}]*\bxcolor\b[^}]*\}
```

The `[^\n]*` and `[^}]*` classes keep the match on one line and inside one brace group.
[NEEDS REVIEW: the single-line regex is the only guard; a multi-line `\usepackage` block
(e.g. the command on one line and `{xcolor}` on the next) would still receive the engine's
`\usepackage{xcolor}` and can hit an option clash.]

Verified by `testBuildDocument`: with `\newcommand{\R}{…}`, `\usepackage{xcolor}` appears
*before* the preamble; with `\usepackage[dvipsnames]{xcolor}` or
`\PassOptionsToPackage{svgnames}{xcolor}`, it appears *after*.

---

## 5. Process Invocation, Job Lifecycle, and Concurrency

Both stages run inside `workDir`, which the engine creates when missing
(`QDir::mkpath(".")`; failure → `"Could not create temporary LaTeX working directory."`).

### 5.1 `pdflatex` arguments

`LatexEngine::pdflatexArguments(jobName)` returns exactly:

```text
-no-shell-escape
-no-parse-first-line
-interaction=nonstopmode
-halt-on-error
-output-format=dvi
-jobname=<jobName>
-output-directory=.
<jobName>.tex
```

| Flag | Effect |
| --- | --- |
| `-no-shell-escape` | Disables `\write18`; no shell commands from cell source or preamble. |
| `-no-parse-first-line` | Ignores a `%&format` first line, so a cell cannot switch engines/formats. |
| `-interaction=nonstopmode` | Never waits for terminal input; errors go to stdout/stderr and the `.log`. |
| `-halt-on-error` | Stops at the first error so the result is deterministic. |
| `-output-format=dvi` | Produces DVI (not PDF) for `dvisvgm`. |
| `-jobname=<jobName>` | ASCII-sanitized, collision-resistant name ([§5.3](#53-file-names-and-temporary-directories)). |
| `-output-directory=.` | Writes next to the source inside the isolated working directory. |

The `.tex` file is written as UTF-8 with `QIODevice::WriteOnly | Truncate | Text`; a write
failure reports `"Failed to write temporary LaTeX file: <errorString>"`.

Flag semantics in the table are the TeX/dvisvgm engines' documented meanings; SMaxPlus only
passes them through.

### 5.2 `dvisvgm` arguments

Both the async and sync paths invoke exactly:

```text
--no-fonts
--no-specials=ps,dvisvgm,pdf,em,html,tpic
--exact-bbox
--bbox=2pt
--scale=1.65
-o <jobName>_tmp.svg
<jobName>.dvi
```

| Flag | Effect |
| --- | --- |
| `--no-fonts` | Converts glyphs to vector paths instead of embedding font files; the SVG is self-contained. (The PDF exporter relies on this when it detects `dvisvgm` output; see [EXPORT.md](EXPORT.md).) |
| `--no-specials=…` | Disables PS/PDF/HTML/Tpic specials that could embed external resources or raw SVG. |
| `--exact-bbox` | Uses the exact ink bounding box. |
| `--bbox=2pt` | Adds a 2 pt margin around the content. |
| `--scale=1.65` | Enlarges for on-screen legibility. |
| `-o <temp>` | Writes to `<job>_tmp.svg`; the engine moves it to the caller's path only after validating it. |

Arguments are passed as a `QStringList` to `QProcess`, so paths with spaces, `~1`, `%`, `#`,
or `$` need no shell quoting. `testLiveRenderSyncSpecialPathAndCleanup` and
`testLiveRenderAsyncCancelAndCleanup` exercise a directory named
`JOHNDO~1 space % # $ dir` / `USER~1 async dir`.

As with `pdflatex`, the flag meanings are dvisvgm's; the engine only supplies the values.

### 5.3 File names and temporary directories

`sanitizeJobName(requestId)` builds a TeX-safe job name:

1. Take at most 32 characters of `requestId`. Keep ASCII letters/digits, `_`, and `-`;
   replace every other character with `_`.
2. Append the first 12 hex characters of the SHA-256 of the full UTF-8 `requestId`.
3. Return `latex_<prefix>_<hash>`, or `latex_<hash>` when the prefix is empty.

The hash keeps names distinct after sanitization (`cell:1`, `cell/1`, `cell#1`, `cell 1`,
`cell.1` all map to different names; verified by `testSanitizeJobNameAndPdflatexArgs`, which
also asserts `^[A-Za-z0-9_-]+$`).

Per-job files inside `workDir`:

| File | Purpose |
| --- | --- |
| `<job>.tex` | Written document. |
| `<job>.dvi` | `pdflatex` output; existence is checked after exit. |
| `<job>.aux`, `<job>.log`, `<job>.out` | TeX by-products; removed during cleanup. |
| `<job>_tmp.svg` | `dvisvgm` output, then moved onto `outputSvgPath`. |

`cleanupIntermediateFiles(workDir, jobName)` removes exactly `.tex`, `.dvi`, `.aux`, `.log`,
`.out`, and `_tmp.svg` for that job name. It runs before a job starts, after a job finishes,
on cancellation, and (in `renderSync()`) through a scope guard.

The engine does **not** own the directory. `NotebookDocument` passes
`m_plotTempDir->path()` — the same per-notebook `QTemporaryDir` used for plot previews and
image previews — and names the SVG `latex_<cellId>_<token>.svg`
([`src/app/NotebookDocument.cpp`](../../src/app/NotebookDocument.cpp)). Because the same
directory is shared, `renderSync()`'s fixed job name `latex_sync` means a given directory can
only host one *synchronous* render at a time; `WorkspaceManager` calls it sequentially in a
loop over the export snapshot.

### 5.4 Process environment and restrictions

For **both** stages the async path sets the process environment to the system environment with:

| Variable / action | Value |
| --- | --- |
| `openin_any` | `p` |
| `openout_any` | `p` |
| `TEXMFOUTPUT` | removed |

`renderSync()` applies the same three changes to its `pdflatex` process. For `dvisvgm` the
sync path uses the inherited environment; the argv flags above (`--no-specials`) are the
restriction there.

These are TeX Live's kpathsea file-access modes; together with `-no-shell-escape` they are the
engine's "restrictive file access, no shell escape" contract described in
[ARCHITECTURE.md](ARCHITECTURE.md) §4.4. That section also records why they are not relied on
alone for opened notebooks: TeX Live 2026 no longer enforces the read restriction, so the
application adds the per-notebook trust gate ([§6](#6-the-per-notebook-trust-gate)).

### 5.5 Queue, concurrency, and coalescing

- **Cap.** At most `kMaxActiveJobs = 2` jobs run concurrently. `startPendingJobs()` dequeues
  FIFO while a slot is free. A `QScopedValueRollback` guard (`m_startingJobs`) prevents
  re-entrancy when a job emits immediately.
- **Coalescing is by `requestId`, not by cell.** `renderAsync()` first calls
  `cancelJob(requestId)` and removes any queued job with the same ID, then enqueues the new
  request. A replaced job emits nothing and leaves no files.
- **Per-cell coalescing is done by the owner.** `NotebookDocument::renderLatexCell()` calls
  `cancelLatexRender(cellId)` before submitting, appends a monotonically increasing token to
  the request ID (`<cellId>#<token>`), and `handleLatexFinished()` ignores any
  `renderFinished` whose request ID does not match the currently pending one. Two *different*
  cells may occupy the two engine slots.
- **Completion order is not submission order** once more than two jobs are queued; match
  results by `requestId`, never by index.

Verified by `testConcurrentRenderLimitAndQueuedReplacement` (three IDs submitted, a fourth
request replaces `third`; exactly two child processes exist; the replacement SVG is written,
`third.svg` is never created) and `testConcurrentJobsUseSeparateDirectories` (two jobs, two
`latex_*.tex` files, two SVGs, no subdirectories left behind).

### 5.6 Cancellation and destruction

| Path | Behavior |
| --- | --- |
| `cancelJob(id)` | Active job only. Removes it from the map, sets `cancelled`, stops/deletes the timer, asynchronously kills and reaps the process (`reapProcessAsync`), deletes intermediates, deletes the job. No signal. |
| `cancelRender(id)` | Removes a queued job with that ID, then `cancelJob(id)`, then `startPendingJobs()` to fill the freed slot. |
| `cancelAll()` | Clears the queue and cancels every active job. Used by `~NotebookDocument` and when trust is revoked. |
| `~LatexEngine` | Moves active jobs out, marks them cancelled, stops timers, synchronously kills/waits (`reapProcessSync`, 1 s), deletes them; then reaps any remaining child processes. Never blocks on more than 1 s per process. |

The finished/error callbacks check `cancelled` and process identity (`it.value()->process !=
proc`) before acting, so a late signal from a killed process is ignored. The timeout handler
also looks the job up by ID first, so a killed job's timer cannot report a second result.

`testTimeoutAndCancelProcessCleanup` (Unix-only) verifies:

1. Async timeout emits `renderFinished` with `"pdflatex timed out."` and returns promptly.
2. `renderSync()` returns `false` with `"pdflatex timed out."` and reaps the killed process.
3. `cancelAll()` and destruction with running jobs finish promptly and emit nothing.

### 5.7 Error reporting

`renderFinished`'s third argument is one of the following. `outputSvgPath` is empty for all
of them.

| Condition | Message |
| --- | --- |
| `pdflatex` not configured (async) | `pdflatex executable is not configured or not found.` |
| `dvisvgm` not configured (async) | `dvisvgm executable is not configured or not found.` |
| Either missing (sync, via `isAvailable()`) | `pdflatex or dvisvgm is not available.` |
| Work directory cannot be created | async: `Could not create temporary LaTeX working directory.` / sync: `Could not create working directory.` |
| `.tex` cannot be written | `Failed to write temporary LaTeX file: <errorString>` (sync: the bare `errorString()`) |
| `pdflatex` exits non-zero or is killed | `extractLatexError(stdout, stderr)` |
| `pdflatex` exit 0 but no `.dvi` | `pdflatex completed without producing a DVI file.` |
| `pdflatex` failed to start | `Failed to run pdflatex: <process error string>` |
| `pdflatex` watchdog (default 20 s) | `pdflatex timed out.` |
| `dvisvgm` exits non-zero | its trimmed stderr, else `dvisvgm failed to convert DVI to SVG.` |
| `dvisvgm` produced nothing/empty | `dvisvgm produced an empty SVG.` |
| `dvisvgm` failed to start | `Failed to run dvisvgm: <process error string>` |
| `dvisvgm` watchdog (default 15 s) | `dvisvgm timed out.` |
| Final move fails | `Failed to move rendered SVG to output path.` |

`extractLatexError(stdoutText, stderrText)` concatenates both streams and then:

1. Collects each line starting with `! ` (dropping the marker) and, if one appears within the
   next four lines, the first line starting with `l.` (TeX's line-number context). Stops after
   four collected entries.
2. If none matched, takes up to the last four non-empty lines, skipping
   `Transcript written on …`.
3. Falls back to the literal `LaTeX compilation failed.`

The result is joined with newlines and shown verbatim in `LatexCellCard`'s error banner.
`testExtractLatexError` verifies `! Undefined control sequence.` plus `l.9 \badcommand`.

### 5.8 Success path

A job is only reported successful after all of the following:

1. `pdflatex` exited normally with code `0` and the `.dvi` exists.
2. `dvisvgm` exited normally with code `0`.
3. `<job>_tmp.svg` exists and has non-zero size.
4. `moveFileOverwrite(tempSvgPath, absSvgPath)` succeeded. It removes the destination,
   tries `QFile::rename()`, and falls back to copy-then-remove-source. The absolute path is
   computed with `QFileInfo(outputSvgPath).absoluteFilePath()`, while the *original*
   `outputSvgPath` string is what the signal returns.

`renderSync()` returns `true` only after the same checks; it has no signal.

---

## 6. The Per-Notebook Trust Gate

Running external LaTeX can read local files (through TeX's file lookup) even with shell escape
disabled. SMaxPlus therefore separates "external LaTeX is installed and enabled" from "this
notebook may use it".

### 6.1 State and API

Declared in [`src/app/NotebookDocument.h`](../../src/app/NotebookDocument.h):

```cpp
Q_PROPERTY(bool externalLatexAllowed READ externalLatexAllowed NOTIFY externalLatexAllowedChanged)

bool externalLatexAllowed() const;
void requireLatexTrust();               // mark untrusted
Q_INVOKABLE void trustExternalLatex();  // grant trust for this open tab
```

| State | Meaning | Entered by |
| --- | --- | --- |
| `externalLatexAllowed == true` (default) | Previews and PDF export may run `pdflatex` + `dvisvgm`. New notebooks start here. | Construction of `NotebookDocument` (`m_externalLatexAllowed = true`), `trustExternalLatex()` |
| `externalLatexAllowed == false` ("untrusted notebook") | Previews and PDF export use the built-in 2D math renderer instead. | `requireLatexTrust()`, called by `WorkspaceManager::openNotebookFile()` for every notebook loaded from disk |

Behavior:

- `requireLatexTrust()` sets the flag to `false` only if it was `true`, then calls
  `m_latex.cancelAll()` and emits `externalLatexAllowedChanged()`. It does not clear per-cell
  state; the subsequent `renderAllLatexCells()` writes the fallback state.
- `trustExternalLatex()` sets the flag to `true` only if it was `false`, emits the change, and
  calls `renderAllLatexCells()` to recompile every LaTeX cell externally.
- The flag is **runtime-only**: it is not written by `NotebookSerializer`, so reopening a file
  is untrusted again. It lasts until the tab is closed.
- Changing the flag does not touch the `.smax` dirty/undo state; it is a security decision,
  not document content.

### 6.2 Where the gate is enforced

| Caller | Enforcement |
| --- | --- |
| `NotebookDocument::renderLatexCell()` | `useExternal = externalLatexAllowed() && (settings ? settings->latexPdflatexActive() : m_latex.isAvailable())`. When false, it sets `latexFallback = true` and returns without submitting a job. |
| `WorkspaceManager::snapshotForExport()` | Copies `pdflatex`/`dvisvgm` into the PDF snapshot only when `format == "pdf" && doc.externalLatexAllowed() && settings->latexPdflatexActive()`. Otherwise the PDF exporter falls back to runtime SVG or high-DPI PNG. |
| `.tex` / `.md` export | Not gated: these formats emit LaTeX source or fenced code and never execute a TeX toolchain ([EXPORT.md](EXPORT.md)). |

### 6.3 UI

- **Notebook → Trust Notebook LaTeX…** ([`src/qml/Main.qml`](../../src/qml/Main.qml)) is
  enabled only when a current document exists and `!currentDocument.externalLatexAllowed`.
  It opens a modal dialog titled **Trust Notebook LaTeX?** whose text reads: “External LaTeX
  can read local files. Trust this notebook only if you know its source. This choice applies
  until you close the notebook.” Accepting calls `document.trustExternalLatex()`.
- **Notebook → Re-render LaTeX Cells** calls `renderAllLatexCells()` and is always available
  while notebook shortcuts are enabled.
- `LatexCellCard`'s fallback caption distinguishes the three reasons:
  - untrusted: “Built-in math renderer. To use external LaTeX, choose Notebook → Trust
    Notebook LaTeX.”
  - `usePdflatex == false`: “Built-in math renderer (pdflatex disabled in Settings)”
  - either tool missing: “Built-in math renderer (pdflatex or dvisvgm not found)”
- `GuidePage.qml` repeats the rule for users: opened notebooks use the built-in renderer
  until the tab is trusted.

Verified by `testLatexTrustIsPerOpenNotebook` in
[`tests/tst_notebookio.cpp`](../../tests/tst_notebookio.cpp): a newly created notebook allows
external LaTeX; after `saveNotebook()` + `openNotebookFile()` the reopened document is
untrusted and its LaTeX cell has `latexFallback == true`; `trustExternalLatex()` flips it
back; reopening again is untrusted again.

### 6.4 Why this exists (TeX Live 2026)

From [ARCHITECTURE.md](ARCHITECTURE.md) §4.4: the TeX process requests restrictive file
access and disables shell escape. Because **TeX Live 2026 no longer enforces the read
restriction**, previews and PDF export use the built-in renderer for notebooks opened from
disk until the user grants per-tab permission. The change record is
<https://tug.tug.org/pipermail/tex-live-commits/2026-January/035883.html>. SVG conversion
additionally disables specials that can embed external resources or raw SVG (`--no-specials`
above).

---

## 7. Fallback to the Built-in Renderer

The fallback is not a second renderer inside `LatexEngine`; it is the native 2D math path
(`LatexParser` + `MathFormulaRenderer` / `MathFormulaItem`) already used for Math cells'
**2D Math** view (see [ARCHITECTURE.md](ARCHITECTURE.md) and the
[Glossary](../GLOSSARY.md)).

### 7.1 When fallback is chosen

| Trigger | Result |
| --- | --- |
| `externalLatexAllowed == false` | `latexFallback = true`; no process is started. |
| `usePdflatex == false` | Same. |
| `pdflatex` or `dvisvgm` not resolved by `AppSettings` | Same. |
| Cell input empty (and external rendering otherwise allowed) | Nothing is rendered: `latexFallback = false`, `latexSvgPath` cleared, error cleared. |
| `pdflatex`/`dvisvgm` fails or times out | `latexFallback` stays `false`, `latexError` is set, and the card shows the error banner (it does **not** silently switch to the native renderer). |
| Re-enabling external LaTeX (`trustExternalLatex()`, `usePdflatex`, tool paths) | `renderAllLatexCells()` recompiles; the fallback flag is cleared on success. |

`NotebookDocument::renderLatexCell()` writes the fallback state and notifies
`LatexFallbackRole`, `LatexBusyRole`, `LatexErrorRole`, `LatexSvgPathRole`,
`LatexRevisionRole`, and `EditingRole`, then emits `latexUpdated(cellId, true)`.

### 7.2 `stripMathDelimitersForFallback(source)`

Exposed to QML as `NotebookDocument::latexFallbackText(source)` and used directly by
`NotebookExporter` when generating PDF fallback graphics for LaTeX cells. It trims the source
and removes a surrounding math delimiter pair so the native parser receives inner math:

| Input | Output |
| --- | --- |
| `$$x^2 + 1$$` | `x^2 + 1` |
| `\[x^2 + 1\]` | `x^2 + 1` |
| `\(x^2 + 1\)` | `x^2 + 1` |
| `$x^2 + 1$` | `x^2 + 1` |

Rules: `$$…$$`, `\[…\]`, and `\(…\)` require the matching suffix and length ≥ 4. A single
`$…$` requires length ≥ 2 **and** the only other `$` to be the final character, so
`$a$ and $b$` is not stripped. Anything else is returned trimmed but otherwise unchanged.
Verified by `testStripMathDelimiters`.

`LatexCellCard` renders the result with `MathFormulaItem` at
`AppSettings.editorFontSize + 5`, using `Kirigami.Theme.textColor`. If the native parser
cannot handle the source (prose, unsupported environments), the card shows the fallback label
and the formula item's own parse-failure behavior applies; the text is not shown as a raw
error.

---

## 8. Integration

### 8.1 `NotebookDocument`

`NotebookDocument` owns one `LatexEngine` by value (`m_latex`), wired in its constructor:

- `LatexEngine::renderFinished` → `NotebookDocument::handleLatexFinished()`.
- `AppSettings::latexRendererChanged` → `syncToolPaths()` + `renderAllLatexCells()`.
- `CellModel::rowsAboutToBeRemoved` → `cancelLatexRender(cellId)` for LaTeX cells;
  `removeCellDirect()` also cancels before removing.
- Destructor → `m_pendingLatexRenders.clear()` + `m_latex.cancelAll()`.

Render entry points:

| Member | Behavior |
| --- | --- |
| `Q_INVOKABLE void renderLatexCell(int row, bool closeEditorOnSuccess = true)` | The main path described in [§6.2](#62-where-the-gate-is-enforced) and [§5.5](#55-queue-concurrency-and-coalescing). Cancels the cell's previous request, calls `syncToolPaths()`, chooses external vs fallback, and — when `closeEditorOnSuccess` is set — closes the editor immediately on fallback, or after a successful external render. Builds the document with `LatexEngine::buildDocument(cell->input, m_latexPreamble, m_theme.foreground)` and submits `renderAsync("<cellId>#<token>", texDoc, m_plotTempDir->path(), "latex_<cellId>_<token>.svg")`. |
| `Q_INVOKABLE void renderAllLatexCells()` | Calls `renderLatexCell(i, false)` for every LaTeX row, leaving editors open. |
| `Q_INVOKABLE QString latexFallbackText(const QString &source) const` | `LatexEngine::stripMathDelimitersForFallback(source)`. |
| `QString latexPreamble() const` / `void setLatexPreamble(const QString &)` | The preamble passed to `buildDocument()`. The setter marks the document dirty and calls `renderAllLatexCells()`. `loadLatexPreamble()` (used by open/save) does not. |
| `void requireLatexTrust()` / `Q_INVOKABLE void trustExternalLatex()` | Trust state ([§6](#6-the-per-notebook-trust-gate)). |
| `latexUpdated(const QString &cellId, bool success)` signal | Emitted after each render completes (fallback counts as success). |

`handleLatexFinished(requestId, outputSvgPath, errorMessage)`:

1. Splits the cell ID at the **last** `#`; requires a pending record with the exact request
   ID, otherwise drops the result (stale/cancelled).
2. Resolves the cell across every page with `findCellById(cellId)`; drops the result if the
   cell is gone or is no longer a LaTeX cell.
3. Clears `latexBusy`, sets `latexError = errorMessage`. On success sets
   `latexSvgPath = outputSvgPath`, increments `latexRevision`, and closes the editor when the
   pending record asked for it; on failure leaves the editor open.
4. Removes the previous SVG only if it lives directly in the notebook temp directory
   (`removeTempFileIfOwned()` compares the cleaned parent directory).
5. Notifies the Latex roles and emits `latexUpdated(cellId, ok)`.

Stale-callback protection is verified by `testNotebookDocumentCancelsStaleLatexCallbacks`
(clearing input, switching `usePdflatex` off, and deleting the cell all leave no busy flag,
no error, no SVG, and no `latexUpdated` for a deleted cell).

### 8.2 `AppSettings` and Settings dialog

| Property | Default | Meaning |
| --- | --- | --- |
| `pdflatexPath` | empty | User-configured path (`[Engines] PdflatexPath`). |
| `dvisvgmPath` | empty | User-configured path (`[Engines] DvisvgmPath`). |
| `usePdflatex` | `true` | Master switch (`[Engines] UsePdflatex`). |
| `resolvedPdflatexPath` / `resolvedDvisvgmPath` | resolved | Absolute path or `QStandardPaths::findExecutable()` result. |
| `pdflatexAvailable` / `dvisvgmAvailable` | — | Non-empty resolved path. |
| `latexAvailable` | — | `pdflatexAvailable() && dvisvgmAvailable()`. |
| `latexPdflatexActive` | — | `usePdflatex && latexAvailable()`; the gate `NotebookDocument` checks. |

`resolveExecutable(configuredPath, defaultName)`: a non-empty configured value is used if it
is an executable file, otherwise passed to `findExecutable()`; an empty value resolves the
bare tool name from `PATH`. Changing either resolved path or `usePdflatex` emits
`latexRendererChanged`, which makes every open notebook re-sync paths and re-render.
`SettingsDialog.qml` exposes the switch plus path fields and status icons; the fields are
disabled when `usePdflatex` is off.

`LatexEngine` itself receives only the resolved paths (`syncToolPaths()`), so it does not
consult `AppSettings` and is safe to use from exporter workers with a local instance.

### 8.3 QML: `LatexCellCard.qml` and `NotebookConfigDialog.qml`

`LatexCellCard` requires the roles `cellInput`, `cellEditing`, `cellCollapsed`,
`cellSummary`, `latexSvgPath`, `latexError`, `latexBusy`, `latexRevision`, and
`latexFallback`, plus the `NotebookDocument` and `cellRow`.

| UI element | Behavior |
| --- | --- |
| Header | LaTeX icon/label, busy indicator bound to `latexBusy`, collapse chevron, collapsed summary. |
| **Preamble** button | Calls `requestOpenNotebookConfig()`; `Main.qml` opens `NotebookConfigDialog` for the current document. |
| **Render** button | `document.renderLatexCell(cellRow, false)`; disabled while `latexBusy`. |
| Editor | `Controls.TextArea` with the `"LaTeX"` `SyntaxHighlighter`; writes with `document.cells.updateInput(cellRow, text)`; `Shift+Enter` renders; `Ctrl+Tab`/`Shift+Tab` move focus; Undo/Redo route to the document. |
| Error banner | `Kirigami.InlineMessage` (Error) shown while `latexError.length > 0`. |
| SVG preview | `Image` with `source = "file://" + latexSvgPath + "?v=" + latexRevision`, so each revision busts Qt's image cache; horizontal `Flickable` for wide formulas. |
| Fallback preview | `MathFormulaItem { latex: document.latexFallbackText(cellInput) }` with the reason caption ([§6.3](#63-ui)). |

`NotebookConfigDialog.qml` is a plain `Kirigami.Dialog` (**Notebook Settings**). On show it
seeds `preambleEditor.text = document.latexPreamble`; on accept it writes back only when the
text differs (`document.latexPreamble = preambleEditor.text`). Its help text states that
`amsmath`, `amssymb`, `mathtools`, and `xcolor` are already loaded, matching
`buildDocument()`'s fixed package block. The editor uses the `"LaTeX"` highlighter and plain
**Tab** to move focus ([BUILDING.md](BUILDING.md)).

### 8.4 Export

| Format | LaTeX involvement |
| --- | --- |
| `.pdf` | `WorkspaceManager::writeNotebookExport()` creates a **local** `LatexEngine`, sets the snapshot's resolved paths, and for every non-empty LaTeX cell calls `LatexEngine::buildDocument(cell.input, snapshot.latexPreamble, QColor("#232629"))` then `renderSync(texDoc, pdfAssetDir.path(), "pdf_latex_<row>.svg")`; on success the SVG is registered as `latexGraphics`. With `math2dAsLatex`, `math2d` Math output is preprocessed with `LatexParser::preprocessMaximaLatex()`, wrapped in `\[\n…\n\]`, built with `wrapBareMath = false`, and rendered to `pdf_math_latex_<row>.svg` as `mathGraphics`. Both happen only when the snapshot carries `pdflatex`/`dvisvgm`, i.e. only for trusted notebooks with `latexPdflatexActive()`; a failed render simply leaves that asset absent. |
| `.tex` | Emits LaTeX **source**; never compiles. A LaTeX cell is `\[\n…\n\]` when `isLikelyBareMath(input)`, otherwise raw source. The notebook preamble is inserted into the report preamble. See [EXPORT.md](EXPORT.md). |
| `.md` | `$$…$$` for bare math, a fenced `latex` block otherwise. |
| `.mac` | Emits the cell source as a `/* … */` comment; no LaTeX execution. |
| Single-cell copy | `copyCellOutput()` for Math cells uses `MathFormulaRenderer`, not `LatexEngine`. |

`NotebookExporter` also calls `isLikelyBareMath()` and `stripMathDelimitersForFallback()` for
its own fallbacks; the full matrix is in [EXPORT.md](EXPORT.md).

The PDF export worker's `renderSync()` calls share one temporary directory. Because
`renderSync()` uses the fixed job name `latex_sync` and cleans that name at entry, it must run
sequentially per directory — which the loop does.

### 8.5 Persistence

Nothing in this subsystem is persisted except the notebook preamble:

- `latexPreamble` is stored at the `.smax` root (only when non-empty) and restored by
  `WorkspaceManager::openNotebookFile()` via `loadLatexPreamble()`.
- `latexSvgPath`, `latexError`, `latexBusy`, `latexRevision`, and `latexFallback` are
  runtime-only; a loaded notebook re-renders every LaTeX cell
  (`renderAllLatexCells()`), which is also what applies the untrusted fallback.
- Trust state is not persisted. See [DATA_MODEL.md](DATA_MODEL.md) and
  [PERSISTENCE.md](PERSISTENCE.md).

---

## 9. Platform Assumptions

| Assumption | Detail |
| --- | --- |
| External programs on `PATH` (or configured) | `pdflatex` and `dvisvgm` must be installed; the engine never bundles TeX. Missing tools produce the fallback state, not a crash. |
| `QProcess` argument passing | Arguments are a `QStringList`; no shell is involved, so spaces and TeX-active characters in paths are safe. `testLiveRenderSyncSpecialPathAndCleanup` and `testLiveRenderAsyncCancelAndCleanup` cover `~1`, spaces, `%`, `#`, `$`. |
| TeX Live / kpathsea | The engine sets `openin_any` / `openout_any` to `p` and removes `TEXMFOUTPUT` for TeX Live's file lookup; per [ARCHITECTURE.md](ARCHITECTURE.md) §4.4, TeX Live 2026 stopped enforcing the read restriction, which is why the per-notebook trust gate exists on top of these settings. |
| ASCII job names | The sanitizer keeps only ASCII letters/digits/`_`/`-` plus a SHA-256 suffix, avoiding non-ASCII and TeX-special characters in file names. |
| Case-sensitive FS not required | The job-name hash makes sanitized collisions improbable; the engine does not rely on case folding. |
| Windows | No shell scripts or POSIX signals are used by the engine. `testTimeoutAndCancelProcessCleanup` uses a `/bin/sh` hang script and is guarded by `#ifdef Q_OS_WIN` → `QSKIP("POSIX shell helper script test is Unix-only")`. `rename()` failure falls back to copy + remove-source. `WorkspaceManager` case-folds export reservation keys on Windows, not in this engine. |
| Unix | Nothing Unix-specific in `LatexEngine`; process reaping uses `QProcess::kill()`/`waitForFinished()` on all platforms. |
| Maxima/Gnuplot not required | The LaTeX path is independent; tests skip only when `pdflatex`/`dvisvgm` are missing. |

---

## 10. Key Data Flows & Dependencies

```mermaid
flowchart TD
    CARD["LatexCellCard.qml\nRender / Shift+Enter"]
    DOC["NotebookDocument\nrenderLatexCell(row, closeEditor)"]
    TRUST["Trust gate\nexternalLatexAllowed()"]
    SET["AppSettings\nlatexPdflatexActive()\nresolvedPdflatexPath / resolvedDvisvgmPath"]
    BUILD["LatexEngine::buildDocument()\nisLikelyBareMath()"]
    ENG["LatexEngine\nqueue (max 2) + QProcess"]
    PDF["pdflatex -output-format=dvi"]
    SVG["dvisvgm --no-fonts --no-specials ..."]
    CELL["NotebookCell\nlatexSvgPath / latexError / latexBusy /\nlatexRevision / latexFallback"]
    EXP["WorkspaceManager / NotebookExporter\nPDF pre-render, .tex/.md output"]

    CARD --> DOC
    DOC --> TRUST
    DOC --> SET
    DOC --> BUILD
    DOC --> ENG
    ENG --> PDF --> SVG
    ENG -- "renderFinished" --> DOC
    DOC --> CELL
    CELL --> CARD
    DOC --> EXP
    SET --> EXP
```

### 10.1 Dependency direction

- `LatexEngine` depends only on Qt Core/Gui (`QProcess`, `QTimer`, `QDir`, `QFile`,
  `QCryptographicHash`, `QColor`, `QRegularExpression`) and includes no QML, no `src/app`,
  and no settings object.
- `NotebookDocument` depends on `LatexEngine`, `AppSettings`, `CellModel`, and the shared
  `QTemporaryDir`. It owns exactly one engine and translates results into cell roles.
- `WorkspaceManager` depends on `LatexEngine` for PDF pre-rendering only, plus
  `NotebookExporter` for the report writers.
- `NotebookExporter` calls the two static helpers directly and never starts a process.
- QML depends on `NotebookDocument` and `AppSettings`; it never includes `LatexEngine`.

### 10.2 Who calls what

| Caller | Call |
| --- | --- |
| `LatexCellCard.qml` | `document.renderLatexCell(row, false)`, `document.latexFallbackText(input)`, `document.cells.updateInput(row, text)` |
| `Main.qml` | `currentDocument.trustExternalLatex()`, `renderAllLatexCells()`, opens `NotebookConfigDialog` |
| `NotebookConfigDialog.qml` | `document.latexPreamble` get/set |
| `NotebookDocument` | `LatexEngine::buildDocument`, `LatexEngine::stripMathDelimitersForFallback`, `renderAsync`, `cancelJob`, `cancelAll`, `setPdflatexExecutable`, `setDvisvgmExecutable`, `isAvailable` |
| `WorkspaceManager` | `LatexEngine::buildDocument`, `renderSync`, `setPdflatexExecutable`, `setDvisvgmExecutable` |
| `NotebookExporter` | `LatexEngine::isLikelyBareMath`, `LatexEngine::stripMathDelimitersForFallback` |
| Tests | Every public helper plus live `renderAsync`/`renderSync`, cancellation, timeouts, trust |

---

## 11. Verified Usage Example

### 11.1 Pure helpers (no binaries required)

> **Adapted from the API; assertions match
> [`tests/tst_latexengine.cpp`](../../tests/tst_latexengine.cpp)**
> (`testBareMathDetection`, `testBuildDocument`, `testSanitizeJobNameAndPdflatexArgs`,
> `testExtractLatexError`, `testStripMathDelimiters`) but this snippet is standalone.

```cpp
#include "engine/LatexEngine.h"

#include <QColor>

int main()
{
    if (!LatexEngine::isLikelyBareMath(QStringLiteral("a^2 + b^2 = c^2"))) {
        return 1;
    }
    if (LatexEngine::isLikelyBareMath(QStringLiteral("This is a plain prose sentence."))) {
        return 1;
    }

    const QString doc = LatexEngine::buildDocument(
        QStringLiteral("x^2 + 1"),
        QStringLiteral("\\newcommand{\\R}{\\mathbb{R}}"),
        QColor(QStringLiteral("#232629")));
    if (!doc.contains(QStringLiteral("\\[\nx^2 + 1\n\\]"))
        || !doc.contains(QStringLiteral("\\definecolor{smaxfg}{HTML}{232629}"))) {
        return 1;
    }

    const QString job = LatexEngine::sanitizeJobName(QStringLiteral("cell#1"));
    if (!LatexEngine::pdflatexArguments(job).contains(QStringLiteral("-no-shell-escape"))) {
        return 1;
    }

    const QString err = LatexEngine::extractLatexError(
        QStringLiteral("! Undefined control sequence.\nl.9 \\badcommand\n"), QString());
    if (!err.contains(QStringLiteral("Undefined control sequence."))) {
        return 1;
    }

    return LatexEngine::stripMathDelimitersForFallback(QStringLiteral("$$x^2$$"))
                   == QStringLiteral("x^2")
               ? 0
               : 1;
}
```

### 11.2 Synchronous render (adapted from `testLiveRenderSyncSpecialPathAndCleanup`)

> **Adapted from the existing test, not a verbatim test.** The test uses `QVERIFY`/`QSKIP`;
> this standalone program returns non-zero instead.

```cpp
#include "engine/LatexEngine.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTemporaryDir>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    const QString pdflatex = QStandardPaths::findExecutable(QStringLiteral("pdflatex"));
    const QString dvisvgm  = QStandardPaths::findExecutable(QStringLiteral("dvisvgm"));
    if (pdflatex.isEmpty() || dvisvgm.isEmpty()) {
        return 1; // the test suite QSKIPs instead
    }

    LatexEngine engine;
    engine.setPdflatexExecutable(pdflatex);
    engine.setDvisvgmExecutable(dvisvgm);
    if (!engine.isAvailable()) {
        return 1;
    }

    QTemporaryDir work;                 // engine requires an existing or creatable workDir
    if (!work.isValid()) {
        return 1;
    }
    const QString svgPath = QDir(work.path()).filePath(QStringLiteral("out.svg"));

    const QString doc = LatexEngine::buildDocument(
        QStringLiteral("\\textcolor{RoyalBlue}{\\int_0^{\\infty} e^{-x^2}\\,dx = "
                       "\\frac{\\sqrt{\\pi}}{2}}"),
        QStringLiteral("\\usepackage[dvipsnames]{xcolor}"),  // defers the engine's xcolor
        QColor(QStringLiteral("#232629")));

    QString error;
    if (!engine.renderSync(doc, work.path(), svgPath, &error)) {
        return 1; // error holds the extracted LaTeX diagnostic
    }
    return QFileInfo(svgPath).size() > 100 ? 0 : 1;  // test asserts > 100 bytes
}
```

Observable results (matching the test): `renderSync()` returns `true`, `out.svg` exists with
more than 100 bytes, and no `.tex`/`.dvi`/`.aux`/`.log` files remain in `work.path()`.

### 11.3 Asynchronous render with coalescing (adapted from the async tests)

> **Adapted from the API and the async tests, not a verbatim test.** The shape mirrors
> `testConcurrentRenderLimitAndQueuedReplacement` and `testLiveRenderAsyncCancelAndCleanup`.

```cpp
#include "engine/LatexEngine.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    const QString pdflatex = QStandardPaths::findExecutable(QStringLiteral("pdflatex"));
    const QString dvisvgm  = QStandardPaths::findExecutable(QStringLiteral("dvisvgm"));
    if (pdflatex.isEmpty() || dvisvgm.isEmpty()) {
        return 1;
    }

    LatexEngine engine;
    engine.setPdflatexExecutable(pdflatex);
    engine.setDvisvgmExecutable(dvisvgm);

    QTemporaryDir work;
    if (!work.isValid()) {
        return 1;
    }
    const QString tex = LatexEngine::buildDocument(QStringLiteral("x^2"), {}, Qt::black);

    QSignalSpy finished(&engine, &LatexEngine::renderFinished);

    // Three submissions, two slots. The second "third" request replaces the first.
    engine.renderAsync(QStringLiteral("first"),  tex, work.path(),
                       work.filePath(QStringLiteral("first.svg")));
    engine.renderAsync(QStringLiteral("second"), tex, work.path(),
                       work.filePath(QStringLiteral("second.svg")));
    engine.renderAsync(QStringLiteral("third"),  tex, work.path(),
                       work.filePath(QStringLiteral("third.svg")));
    engine.renderAsync(QStringLiteral("third"),  tex, work.path(),
                       work.filePath(QStringLiteral("replacement.svg")));

    if (!finished.wait(30000)) {   // first completion
        return 1;
    }
    // Wait until every started job has reported (the replaced "third" never reports).
    while (finished.count() < 3 && finished.wait(30000)) {
    }

    for (const QList<QVariant> &args : finished) {
        if (!args.at(2).toString().isEmpty()) {
            return 1;
        }
    }
    return QFileInfo(work.filePath(QStringLiteral("replacement.svg"))).size() > 0
                   && !QFileInfo::exists(work.filePath(QStringLiteral("third.svg")))
               ? 0
               : 1;
}
```

Notes:

- `QSignalSpy` requires the Qt Test module (`Qt6::Test`), as the test target links it.
- `QSignalSpy::wait()` consumes one event-loop turn per completion; call it in a loop rather
  than `QTest::qWait()` to avoid an unconditional sleep.
- The replaced request produces **no** signal, so three completions (not four) are expected.
- Connect `renderFinished` before the first `renderAsync()`: a missing executable can emit
  synchronously from inside that call.

---

## 12. Tests

| Test | Verifies |
| --- | --- |
| `testBareMathDetection` | Every classification rule in [§3](#3-source-classification-islikelybaremath). |
| `testBuildDocument` | Fixed package block, preamble insertion, foreground color, bare-math wrapping, and `xcolor` deferral (including `\PassOptionsToPackage`). |
| `testSanitizeJobNameAndPdflatexArgs` | Job names are ASCII-safe and collision-free; `pdflatexArguments()` contains `-output-directory=.` and ends with `<job>.tex`. |
| `testExtractLatexError` | `! …` plus `l.N …` extraction. |
| `testStripMathDelimiters` | `$$`/`\[\]`/`$`/`\(\)` stripping. |
| `testConcurrentRenderLimitAndQueuedReplacement` | Two concurrent child processes, per-request-ID replacement, no output for the replaced request. |
| `testConcurrentJobsUseSeparateDirectories` | Per-job `.tex` files, both SVGs written, no leftover subdirectories. |
| `testLiveRenderSyncSpecialPathAndCleanup` | Sync render in a `~1`/space/`%`/`#`/`$` path; intermediates cleaned; SVG > 100 bytes. |
| `testLiveRenderAsyncCancelAndCleanup` | Async success reports the exact request ID and empty error; `cancelJob()` emits nothing and leaves no intermediates. |
| `testNotebookDocumentCancelsStaleLatexCallbacks` | Empty input, `usePdflatex` off, and cell deletion all cancel stale callbacks (no busy flag, no SVG, no `latexUpdated` for a deleted cell). |
| `testTimeoutAndCancelProcessCleanup` (Unix-only) | Watchdog messages, prompt `renderSync()` failure, `cancelAll()`/destruction without signals. |
| `testLatexTrustIsPerOpenNotebook` (`tst_notebookio.cpp`) | Opened notebooks are untrusted and fall back; trust is per open tab and not persisted. |

Live tests use `QStandardPaths::findExecutable("pdflatex")` / `("dvisvgm")` and `QSKIP` when
either is absent, so the suite passes without TeX installed. Run them with
`QT_QPA_PLATFORM=offscreen ctest --test-dir build -R tst_latexengine --output-on-failure`
(see [BUILDING.md](BUILDING.md)).

---

## 13. Source Index

| Area | Files |
| --- | --- |
| Engine API and implementation | [`src/engine/LatexEngine.h`](../../src/engine/LatexEngine.h), [`src/engine/LatexEngine.cpp`](../../src/engine/LatexEngine.cpp) |
| Owner, trust gate, render orchestration, temp SVG paths | [`src/app/NotebookDocument.h`](../../src/app/NotebookDocument.h), [`src/app/NotebookDocument.cpp`](../../src/app/NotebookDocument.cpp) |
| Open-time untrusting, PDF pre-render | [`src/app/WorkspaceManager.cpp`](../../src/app/WorkspaceManager.cpp) |
| Executable resolution and renderer switches | [`src/app/AppSettings.h`](../../src/app/AppSettings.h), [`src/app/AppSettings.cpp`](../../src/app/AppSettings.cpp) |
| Cell render state and roles | [`src/app/CellModel.h`](../../src/app/CellModel.h) |
| UI: card, preamble editor, menu/dialog | [`src/qml/LatexCellCard.qml`](../../src/qml/LatexCellCard.qml), [`src/qml/NotebookConfigDialog.qml`](../../src/qml/NotebookConfigDialog.qml), [`src/qml/Main.qml`](../../src/qml/Main.qml), [`src/qml/GuidePage.qml`](../../src/qml/GuidePage.qml) |
| Export consumers | [`src/app/NotebookExporter.cpp`](../../src/app/NotebookExporter.cpp), [`src/app/WorkspaceManager.cpp`](../../src/app/WorkspaceManager.cpp) |
| Tests | [`tests/tst_latexengine.cpp`](../../tests/tst_latexengine.cpp), [`tests/tst_notebookio.cpp`](../../tests/tst_notebookio.cpp) |

Related documents:

- [ARCHITECTURE.md](ARCHITECTURE.md) — subsystem overview, diagram, and the TeX Live 2026
  note (§4.4).
- [BUILDING.md](BUILDING.md) — tool dependencies, build/test commands, offscreen smoke test.
- [DATA_MODEL.md](DATA_MODEL.md) — `NotebookCell` LaTeX fields and the notebook data model.
- [EXPORT.md](EXPORT.md) — how LaTeX cells and rendered SVGs reach `.pdf`, `.tex`, and `.md`.
- [PERSISTENCE.md](PERSISTENCE.md) — `.smax` keys, including `latexPreamble`.
- [GNUPLOT_ENGINE.md](GNUPLOT_ENGINE.md) and [MAXIMA_ENGINE.md](MAXIMA_ENGINE.md) — the sibling
  engines with the same ownership and queueing conventions.
- [Glossary](../GLOSSARY.md) — canonical LaTeX vocabulary and exact declarations.
