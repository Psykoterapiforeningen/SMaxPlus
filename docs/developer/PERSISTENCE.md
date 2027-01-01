# Native `.smax` Persistence

This document describes the native SMaxPlus notebook file format (`.smax`), the
`NotebookSerializer` read/write API, the complete JSON v1 schema, path resolution for linked
images, temporary preview assets, validation/error behavior, and versioning.

For term definitions (**notebook**, **cell**, **cell ID**, **captured plot**, **bound plot**,
**embedded/linked image**) see the [Glossary](../GLOSSARY.md). For the in-memory
`NotebookCell`/`CellModel` layout and undirected undo behavior see
[DATA_MODEL.md](DATA_MODEL.md); this document does not repeat those tables except where a
field is part of the on-disk contract. For the subsystem overview and build layout see
[ARCHITECTURE.md](ARCHITECTURE.md) and [BUILDING.md](BUILDING.md).

Authoritative sources:

- [`src/app/NotebookSerializer.h`](../../src/app/NotebookSerializer.h) — API and
  `SerializedNotebook`.
- [`src/app/NotebookSerializer.cpp`](../../src/app/NotebookSerializer.cpp) — JSON mapping,
  defaults, validation.
- [`src/app/CellModel.h`](../../src/app/CellModel.h) — `NotebookCell`, `PlotSpec`,
  `ImageSpec`, `NotebookExportOptions`.
- [`src/app/NotebookDocument.{h,cpp}`](../../src/app/NotebookDocument.h) — save/open
  orchestration, title derivation, image path resolution, preview regeneration.
- [`src/app/WorkspaceManager.{h,cpp}`](../../src/app/WorkspaceManager.h) — File → Save/Open
  actions, `QSaveFile` writes, notifications.
- [`tests/tst_notebookio.cpp`](../../tests/tst_notebookio.cpp) — round-trip, image, atomic
  save, and validation tests.

---

## 1. Purpose & Responsibility

`NotebookSerializer` is a **stateless, UI-independent** class (all methods `static`). It has
exactly one job: convert between a `QVector<NotebookCell>` snapshot plus notebook metadata
and the bytes of a `.smax` file.

- It writes indented JSON with root `format` `"dk.insanitysmp.smaxplus.notebook"` and
  `version` `2`, with an ordered `pages` array and `activePageId`.
- It never sees `CellModel` directly, never starts an engine, and never allocates preview
  files. Callers hand it a copy of `cellModel()->cells()`.
- It does not own the current notebook path. Path rebasing of linked images is performed by
  `WorkspaceManager::saveNotebook()` and `NotebookDocument::setFilePath()` before/after the
  serializer call (see §5).
- Runtime render state (busy flags, SVG paths, revisions, error strings, preview paths) is
  **not** written; it is rebuilt by `NotebookDocument` after load.

The file is registered as MIME type `application/x-smaxplus-notebook`, a subclass of
`application/json` with glob `*.smax`
([`dk.insanitysmp.smaxplus.xml`](../../dk.insanitysmp.smaxplus.xml)).

---

## 2. Public API

### 2.1 `SerializedNotebook`

```cpp
struct SerializedPage {
    QString id;
    QString title;
    QVector<NotebookCell> cells;
};

struct SerializedNotebook {
    QString title;
    QString latexPreamble;
    NotebookExportOptions exportOptions;
    QString activePageId;
    QVector<SerializedPage> pages;

    QVector<NotebookCell> allCells() const;
};
```

Declared in [`src/app/NotebookSerializer.h`](../../src/app/NotebookSerializer.h). It is the
in-memory result of `fromJson()` / `loadFromFile()`. Fields default to empty
`title`/`latexPreamble`/`activePageId`, default-constructed `NotebookExportOptions`, and an
empty `pages` vector. `allCells()` flattens every page in order.

### 2.2 Read/write functions (exact signatures)

```cpp
static QByteArray NotebookSerializer::toJson(const SerializedNotebook &notebook);
static bool NotebookSerializer::saveToFile(
    const QString &filePath,
    const SerializedNotebook &notebook,
    QString *errorOut = nullptr,
    QByteArray *fileHash = nullptr);

// Convenience single-page overloads (deterministic page ID "page-1", title "Page 1").
static QByteArray NotebookSerializer::toJson(
    const QString &title,
    const QVector<NotebookCell> &cells,
    const QString &latexPreamble = QString(),
    const NotebookExportOptions &exportOptions = {});
static bool NotebookSerializer::saveToFile(
    const QString &filePath,
    const QString &title,
    const QVector<NotebookCell> &cells,
    QString *errorOut = nullptr,
    const QString &latexPreamble = QString(),
    const NotebookExportOptions &exportOptions = {},
    QByteArray *fileHash = nullptr);

static bool NotebookSerializer::fromJson(
    const QByteArray &data,
    SerializedNotebook *out,
    QString *errorOut = nullptr);

static bool NotebookSerializer::loadFromFile(
    const QString &filePath,
    SerializedNotebook *out,
    QString *errorOut = nullptr,
    QByteArray *fileHash = nullptr);

static bool NotebookSerializer::saveRecovery(
    const QString &path, const SerializedNotebook &notebook,
    const QString &source, QString *errorOut);

static QVariantMap NotebookSerializer::recoveryPreview(const QString &path);
```

| Function | Parameters | Returns | Behavior |
| --- | --- | --- | --- |
| `toJson` | `SerializedNotebook` (or the single-page convenience `title`/`cells`/preamble/options) | Pretty-printed UTF-8 JSON (`QJsonDocument::Indented`) | Writes `format`, `version: 2`, `title`, `pages`, and `activePageId`; writes `latexPreamble` only when non-empty and `exportOptions` only when non-default. The convenience overload writes one `"Page 1"` with page ID `page-1`. |
| `fromJson` | raw bytes, non-null `out`, optional error sink | `true` on success | Parses a v2 `pages` array, or a legacy v1 top-level `cells` array into one `"Page 1"`; on failure returns `false` and (if non-null) sets `*errorOut`; returns `false` immediately if `out == nullptr` |
| `saveToFile` | target path, title, cells, optional error sink + preamble + options | `true` on commit | Streams JSON to `QSaveFile` and checks an optional file hash before commit |
| `loadFromFile` | path, non-null `out`, optional error sink | `true` on success | Opens the file read-only, then delegates to `fromJson(file.readAll(), out, errorOut)` |

`toJson()` does **not** mutate its arguments. `fromJson()` clears `out->cells` before
appending.

### 2.3 `NotebookExportOptions`

Defined in [`src/app/CellModel.h`](../../src/app/CellModel.h). Defaulted `operator==` is why
`toJson()` can omit the object entirely when it equals the defaults.

```cpp
struct NotebookExportOptions {
    bool math2dAsLatex = true;
    bool pdfCellFrames = false;
    bool texNumberedHeadings = true;
    bool operator==(const NotebookExportOptions &) const = default;
};
```

| Field | Type | Default | Effect |
| --- | --- | --- | --- |
| `math2dAsLatex` | `bool` | `true` | Export `math2d` results as LaTeX rather than a generated PNG |
| `pdfCellFrames` | `bool` | `false` | Draw cell frames and execution badges in PDF export |
| `texNumberedHeadings` | `bool` | `true` | Use `\section` (numbered) instead of `\section*` in TeX export |

### 2.4 Save/open helpers in `WorkspaceManager`

The serializer is normally reached through these methods, declared in
[`src/app/WorkspaceManager.h`](../../src/app/WorkspaceManager.h):

```cpp
NotebookDocument *openNotebookFile(const QString &path, QString *errorOut = nullptr);
bool saveNotebook(NotebookDocument *doc, const QString &path = QString(),
                  QString *errorOut = nullptr);
Q_INVOKABLE bool saveDocument(NotebookDocument *doc);
Q_INVOKABLE bool saveDocumentAs(NotebookDocument *doc, const QUrl &fileUrl);
Q_INVOKABLE bool saveCurrentNotebook();
Q_INVOKABLE bool saveCurrentNotebookAs(const QUrl &fileUrl);
Q_INVOKABLE bool openNotebookUrl(const QUrl &fileUrl);
static QString pathWithExtension(const QString &path, const QString &format);
```

| Method | Behavior relevant to `.smax` |
| --- | --- |
| `openNotebookFile(path, errorOut)` | Loads via `loadFromFile()`, creates a tab, marks it untrusted (`requireLatexTrust()`), sets the path, applies title/preamble/export options/theme, `setCells()`, clears undo, `setDirty(false)`, then `refreshAllImageCells()` and `renderAllLatexCells()`. Returns `nullptr` and notifies on failure. |
| `saveNotebook(doc, path, errorOut)` | `path` empty = save in place (fails if the document has no path). Non-empty and different = **Save As**. Rebases linked image paths, calls `saveToFile()`, then re-targets the document and clears dirty. On failure nothing is mutated. |
| `openNotebookUrl(url)` | Converts a local-file URL to a path and delegates to `openNotebookFile()`. |
| `saveDocumentAs(doc, url)` | Appends `.smax` when missing via `pathWithExtension()`, then delegates to `saveNotebook(doc, path)`. |
| `pathWithExtension(path, format)` | Returns `path` unchanged if already ending in `.<format>` (case-insensitive), otherwise appends `.<format>`. Empty path/format is returned as-is. |

### 2.5 Path, title, and image helpers in `NotebookDocument`

```cpp
QString filePath() const;
void setFilePath(const QString &path);
Q_INVOKABLE QUrl suggestedSaveUrl(const QUrl &currentFolder) const;
static bool isPlaceholderTitle(const QString &title);

static QString resolveImagePath(const QString &storedPath, const QString &notebookFilePath);
static QString makeStoredImagePath(const QString &absolutePath, const QString &notebookFilePath);
std::shared_ptr<const QTemporaryDir> temporaryAssets() const;
```

| Helper | Contract |
| --- | --- |
| `setFilePath(path)` | Stores the path, derives a title from the filename stem **only when the current title is a placeholder**, and rebases every non-empty `image.filePath` from the old notebook directory to the new one. Emits `filePathChanged`. |
| `suggestedSaveUrl(folder)` | If the document already has a path, returns that absolute path. Otherwise sanitizes the title (`<>:"/\|?*` and control characters → `_`, trims trailing `.`/spaces), falls back to `Untitled Notebook`, appends `.smax` when missing, and joins it to `folder` (or the process CWD). |
| `isPlaceholderTitle(t)` | `true` for empty, `"Untitled Notebook"`, or `"Notebook N"` (all trailing characters digits). Used so loaded/derived titles do not overwrite user titles. |
| `resolveImagePath(stored, nbPath)` | Absolute stored path → cleaned absolute path. Relative → resolved against `nbPath`'s directory, or against the process CWD when `nbPath` is empty. |
| `makeStoredImagePath(abs, nbPath)` | Empty notebook path → cleaned absolute path. Otherwise the relative path from the notebook directory (`../x.png` is valid). |
| `temporaryAssets()` | Shared, const `QTemporaryDir` holding plot/LaTeX/embedded-image previews; export snapshots retain it so an in-flight export survives tab closure. |

---

## 3. JSON v2 Schema (current)

Everything below is produced by [`src/app/NotebookSerializer.cpp`](../../src/app/NotebookSerializer.cpp).
Output is indented JSON. Unknown keys in an existing file are ignored on load; absent keys
take the documented defaults.

### 3.0 v2 root object and pages

| Key | Type | Written | Load default | Notes |
| --- | --- | --- | --- | --- |
| `format` | `string` | always | not read | Always `"dk.insanitysmp.smaxplus.notebook"` |
| `version` | `int` | always | not read | Always `2` |
| `title` | `string` | always (may be `""`) | localized `"Untitled Notebook"` | User-visible notebook title |
| `latexPreamble` | `string` | only when non-empty | `""` | Per-notebook packages/macros |
| `exportOptions` | `object` | only when non-default | all defaults | See §3.2 |
| `activePageId` | `string` | when non-empty | first page ID | Page selected when the notebook opens |
| `pages` | `array` | always | required for v2 | Ordered pages |

Each page object has keys `cells` (array, always written), `id` (string), and `title` (string).
A missing/empty/duplicate page ID gets a fresh UUID; an empty title falls back to
`"Page <index+1>"`. An empty `pages` array loads as one empty `"Page 1"`. `fromJson()` still
accepts the legacy v1 layout with a top-level `cells` array and loads it as one `"Page 1"`.

`toJson()` and the streamed `saveToFile()` produce byte-identical output, including embedded
base64 images written in 48 KiB chunks and the exact indentation of empty arrays.

### 3.1 Legacy v1 root object

| Key | Type | Written | Load default | Notes |
| --- | --- | --- | --- | --- |
| `format` | `string` | always | not read | Always `"dk.insanitysmp.smaxplus.notebook"` |
| `version` | `int` | always | not read | Always `1` |
| `title` | `string` | always (may be `""`) | localized `"Untitled Notebook"` | User-visible notebook title |
| `latexPreamble` | `string` | only when non-empty | `""` | Per-notebook packages/macros for LaTeX cells and TeX export |
| `exportOptions` | `object` | only when `!= NotebookExportOptions{}` | all defaults | See §3.2 |
| `cells` | `array` | always | required | Ordered cells; vector order is notebook order |

The root object has no `notebookId`, `filePath`, `dirty`, trust state, theme, or panel
layout. Those are runtime-only or belong to `AppSettings` (see §4).

### 3.2 `exportOptions`

| Key | Type | Default on load | Meaning |
| --- | --- | --- | --- |
| `math2dAsLatex` | `bool` | `true` | See §2.3 |
| `pdfCellFrames` | `bool` | `false` | See §2.3 |
| `texNumberedHeadings` | `bool` | `true` | See §2.3 |

Each key is read independently with its own default, so a partial `exportOptions` object is
accepted.

### 3.3 Common cell keys

Every cell object, regardless of type:

| Key | Type | Written | Load default | Notes |
| --- | --- | --- | --- | --- |
| `id` | `string` | always (may be `""`) | fresh UUID without braces | Stable cell ID; an empty value is replaced with a new UUID on load |
| `type` | `string` | always | `math` | Exactly `math`, `plot`, `markdown`, `latex`, `image`, `lua`; unknown → `math` |
| `title` | `string` | only when non-empty | `""` | Optional user-set cell title shown in the header and Document Outline; empty falls back to the derived summary |
| `input` | `string` | always | `""` | Source text (Math/Markdown/LaTeX/Lua) |
| `collapsed` | `bool` | only when `true` | `false` | Whole-cell collapse |

If a `cells` element is not a JSON object it is skipped silently.

`saveToFile()` and `saveRecovery()` stream each cell through the same `cellToJson()`
writer used by `toJson()`, so cell titles are preserved identically in saved notebooks and
recovery drafts.

### 3.4 `math` cells

| Key | Type | Written | Load default | Notes |
| --- | --- | --- | --- | --- |
| `executionCount` | `int` | always | `0` | Displayed `[N]` |
| `outputLatex` | `string` | always | `""` | Cached Maxima `tex1()` output |
| `outputLinear` | `string` | always | `""` | Cached linear output |
| `output2D` | `string` | always | `""` | Cached 2D Unicode output |
| `errorMessage` | `string` | always | `""` | Last Maxima error for the cell |
| `outputViewMode` | `string` | always | `"math2d"` | See §3.5 |
| `capturedPlotScript` | `string` | when non-empty | `""` | Maxima-generated `.gp` captured inline; **gates the next three keys** |
| `capturedPlotConfig` | `object` | alongside `capturedPlotScript` | `PlotSpec` defaults | Full `PlotSpec` override object (§3.7) |
| `plotCollapsed` | `bool` | only when `true` | `false` | Hide the captured plot image only |
| `plotCustomFields` | `array<string>` | when non-empty **and** a captured plot exists | `[]` | User-edited fields preserved during metadata sync |

The captured-plot block is written only if `capturedPlotScript` is non-empty. In that case
`capturedPlotConfig` is always written even if it equals `PlotSpec` defaults.

### 3.5 `outputViewMode` values

| Value | UI label | Meaning |
| --- | --- | --- |
| `math2d` | 2D Math | Native renderer from Maxima `tex1()` (default) |
| `unicode2d` | 2D Text | Maxima 2D Unicode pretty-print |
| `linear` | Linear | Maxima linear text |
| `latex` | LaTeX | Raw LaTeX source view |
| `maxima` | Maxima | The cell's Maxima input; exports emit Maxima code |

On load this string is **not** allow-list validated: any stored string is preserved.
[NEEDS REVIEW: confirm whether unknown `outputViewMode` strings should be normalized to
`math2d`; export/UI code branches on these literals, so an unknown value may render nothing.]

### 3.6 `plot` cells and binding

| Key | Type | Written | Load default | Notes |
| --- | --- | --- | --- | --- |
| `plot` | `object` | always | `PlotSpec` defaults | Full plot configuration (§3.7) |
| `plotCollapsed` | `bool` | only when `true` | `false` | Hide rendered image, keep controls |
| `boundMathCellId` | `string` | when bound | `""` | Math cell this Plot cell follows |
| `boundAutoUpdate` | `bool` | when bound (even if `true`) | `true` | Re-render on Math evaluation |
| `boundPlotScript` | `string` | when bound **and** non-empty | `""` | Last captured Maxima plot script |
| `plotCustomFields` | `array<string>` | when bound **and** non-empty | `[]` | Preserved user overrides |

The binding block (`boundMathCellId` + `boundAutoUpdate` + optional script/custom fields) is
written only when `boundMathCellId` is non-empty. `plotCustomFields` on an unbound Plot cell
is **not** persisted by the serializer.

### 3.7 `PlotSpec` object (all keys)

Produced by `plotSpecToJson()`, parsed by `plotSpecFromJson()`
([`src/app/NotebookSerializer.cpp`](../../src/app/NotebookSerializer.cpp)).

| Key | Type | Struct default | Load default when absent | Meaning |
| --- | --- | --- | --- | --- |
| `mode` | `string` | `"plot2d"` | `"plot2d"` | `plot2d`, `plot3d`, `parametric`, `polar`, `script` |
| `expressions` | `string` | `"sin(x), cos(x)"` | `""` | Expressions or inline data (note the as-load default differs) |
| `title` | `string` | `""` | `""` | Plot title |
| `xLabel` | `string` | `"x"` | `"x"` | X axis label |
| `yLabel` | `string` | `"y"` | `"y"` | Y axis label |
| `zLabel` | `string` | `"z"` | `"z"` | Z axis label |
| `xMin` / `xMax` | `double` | `-10.0` / `10.0` | same | X range |
| `yMin` / `yMax` | `double` | `-2.0` / `2.0` | same | Y range |
| `tMin` / `tMax` | `double` | `0.0` / `6.28318530718` | same | Parameter range |
| `xMinExpr` / `xMaxExpr`, `yMinExpr` / `yMaxExpr`, `tMinExpr` / `tMaxExpr` | `string` | empty | omitted when empty | Source expression for a range bound. Takes precedence over its numeric fallback. |
| `autoX` / `autoY` | `bool` | `false` / `true` | same | Automatic range flags |
| `showGrid` / `showLegend` | `bool` | `true` / `true` | same | Grid/legend toggles |
| `samples` | `int` | `1000` | `1000` | Sampling count |
| `viewRotX` / `viewRotZ` | `double` | `60.0` / `30.0` | same | 3D view angles |
| `width` / `height` | `int` | `0` / `0` | `0` | Per-plot pixels; `0` = use `AppSettings` defaults |
| `style` | `string` | `"auto"` | `"auto"` | Editor style (allow-list validated) |
| `exportStyle` | `string` | `"auto"` | `"auto"` | Export style (allow-list validated) |
| `rawScript` | `string` | `""` | `""` | Raw Gnuplot script |

`style` and `exportStyle` accept exactly `auto`, `breeze`, `breeze_light`, `breeze_dark`,
`gnuplot`. Any other value is **rewritten to `"auto"` on load** (unlike `outputViewMode`).

### 3.8 `image` cells

The cell's runtime fields are not stored; only the `image` object is:

| Key | Type | Written | Load default | Meaning |
| --- | --- | --- | --- | --- |
| `embedded` | `bool` | always | `true` | `true` = bytes in file; `false` = external link |
| `mimeType` | `string` | when non-empty | `""` | `image/png`, `image/jpeg`, `image/svg+xml`, `image/webp`, `image/gif`, `image/bmp` |
| `dataBase64` | `string` | when embedded **and** data non-empty | `""` | Base64 of the raw encoded bytes |
| `filePath` | `string` | when non-empty | `""` | Stored path; relative to the notebook when possible. Also kept for embedded images as the original source path |
| `caption` | `string` | when non-empty | `""` | Optional caption |
| `widthPercent` | `int` | when `> 0` | `0` | `0` = auto/fit; load clamps non-zero to `10..100` |
| `alignment` | `string` | when non-empty and `!= "center"` | `"center"` | `left`, `center`, `right`; anything else loads as `center` |

`dataBase64` is decoded only when `embedded == true`. A base64 payload on a linked image is
ignored.

### 3.8a `lua` cells

| Key | Type | Written | Load default | Notes |
| --- | --- | --- | --- | --- |
| `executionCount` | `int` | always | `0` | Displayed `[LN]` |
| `luaOutput` | `string` | always | `""` | Last plain-text output |
| `luaHasValue` | `bool` | always | `false` | Whether the last evaluation printed or returned something |
| `errorMessage` | `string` | always | `""` | Last Lua error (`line N: …`) |

Older builds that do not recognize `"type": "lua"` load it as a Math cell and preserve the
common keys (`id`, `title`, `input`, `collapsed`) plus `executionCount` and `errorMessage`.

### 3.9 `markdown` and `latex` cells

Only the common keys (`id`, `type`, `input`, optional `collapsed`) are written. `editing` is
never persisted; loaded Markdown/LaTeX cells are explicitly set to `editing = false`.

### 3.10 Minimal valid file

```json
{
    "format": "dk.insanitysmp.smaxplus.notebook",
    "version": 2,
    "title": "",
    "pages": [
        {
            "id": "<uuid>",
            "title": "Page 1",
            "cells": []
        }
    ]
}
```

Current saves always write `version: 2` with a `pages` array. `format`/`version` are optional
to the loader; an object root with a `pages` array (v2) or a `cells` array (legacy v1) is
required (§6). `testFromJsonValidationAndExportWriteErrors` accepts `{"title":"Empty","cells":[]}`
and loads it as one `"Page 1"`.

---

## 4. Persisted vs Runtime-Only State

`NotebookCell` mixes on-disk state and render state. Only the fields below survive a
save/load round-trip; everything else is reset to its C++ default and, for images and LaTeX,
recomputed after load.

| Group | Persisted | Runtime-only (rebuilt/reset) |
| --- | --- | --- |
| Identity | `id`, `type`, `input` | — |
| Collapse | `collapsed`, `plotCollapsed` | — |
| Math | `executionCount`, `outputLatex`, `outputLinear`, `output2D`, `errorMessage`, `outputViewMode`, `capturedPlotScript`, captured `PlotSpec`, `plotCustomFields` | `busy`, `capturedPlotGeneratedScript`, `capturedPlotSvgPath`, `capturedPlotError`, `capturedPlotRevision` |
| Lua | `executionCount`, `luaOutput`, `luaHasValue`, `errorMessage` | `busy` |
| Plot | `plot` (`PlotSpec`), `boundMathCellId`, `boundAutoUpdate`, `boundPlotScript`, `plotCustomFields` | `plotSvgPath`, `plotGeneratedScript`, `plotError`, `plotBusy`, `plotRevision`, `plotResolvedPlaceholders`, `plotRenderedBounds` |
| Markdown/LaTeX | `input` | `editing`, `latexSvgPath`, `latexError`, `latexBusy`, `latexRevision`, `latexFallback` |
| Image | `image` (`ImageSpec`) | `imagePreviewPath`, `imageError`, `imageRevision`, `imageNaturalWidth`, `imageNaturalHeight` |
| Notebook | `title`, `latexPreamble`, `exportOptions` | Notebook ID (UUID per tab), `filePath`, `dirty`, external-LaTeX trust state, Gnuplot theme |

Consequences:

- **Notebook ID** is generated in the `NotebookDocument` constructor and is not in the file,
  so it changes on reopen (glossary: *Notebook ID*).
- **Trust state** always resets to untrusted after `openNotebookFile()`; it is not stored
  (glossary: *Trust state*).
- **LaTeX preview/fallback**: `latexFallback` is not stored. `openNotebookFile()` calls
  `renderAllLatexCells()`. For an untrusted notebook `renderLatexCell()` takes the
  non-external branch, clears the SVG path, sets `latexFallback = true`, and emits
  `latexUpdated(id, true)`. After the user grants trust, cells are re-rendered and
  `latexFallback` becomes `false` unless `pdflatex`/`dvisvgm` fail.
  `testLatexTrustIsPerOpenNotebook` verifies `latexFallback == true` after each open.
- **Image previews**: embedded images are re-written to the document's temporary directory;
  linked images are re-resolved from the notebook path. Invalid or missing sources set
  `imageError` without failing the load.

---

## 5. Save / Open Paths

### 5.1 Save

```mermaid
flowchart TD
    UI["QML: File → Save / Save As"] --> WS["WorkspaceManager::saveNotebook"]
    WS --> COPY["Copy cellModel()->cells()"]
    COPY --> REBASE["If path changes: rebase ImageSpec::filePath"]
    REBASE --> SER["NotebookSerializer::saveToFile"]
    SER --> QSF["QSaveFile: write temp, then rename"]
    QSF --> OK{"commit OK?"}
    OK -- yes --> RETARGET["setFilePath(newPath); setDirty(false)"]
    OK -- no --> KEEP["Show error; document untouched"]
```

1. `saveNotebook()` determines the target path: the supplied `path` for Save As, otherwise
   `doc->filePath()`. An empty target is an error (“The notebook has no file path yet; use
   Save As.”).
2. When the path changes and the document has a placeholder title, the saved **title** is
   derived from the target filename stem; a user-set title is preserved.
3. When the path changes, every linked/remembered `image.filePath` is resolved against the
   old path and re-expressed relative to the target path (both in the copy written to disk
   and, after success, in the live model via `setFilePath()`).
4. `QSaveFile` writes a temporary file and atomically replaces the target on `commit()`.
   A failed open/short write/commit returns `false`, calls `cancelWriting()` where applicable,
   and leaves the original file and the in-memory document unchanged
   (`testRollbackSafeSaveAsAndAtomicSave`).
5. Success calls `setFilePath()` (if changed) and `setDirty(false)`.

The workspace keeps a SHA-256 digest per saved tab. Loading hashes the input bytes. Saving updates the hash as it streams the new JSON, including base64 image blocks. Immediately before replacing the same file, the serializer reads the on-disk version and compares it with the tab's previous digest. A changed, missing or unreadable file blocks replacement. Save As to a different file starts a new baseline. This check also applies to MCP saves and does not lock out other writers.

### 5.2 Open

`openNotebookFile()` performs, in order:

1. `NotebookSerializer::loadFromFile(path, &loaded, &err)`.
2. `new NotebookDocument`, `requireLatexTrust()`, `setFilePath(path)`.
3. If `loaded.title` is **not** a placeholder, `loadTitle(loaded.title)`; otherwise the
   filename-derived title from step 2 stays.
4. `loadLatexPreamble`, `loadExportOptions`, `applyTheme`.
5. `cellModel()->setCells(std::move(loaded.cells))` (assigns UUIDs to empty IDs).
6. `clearUndoStack()`, `setDirty(false)`.
7. `refreshAllImageCells()`, `renderAllLatexCells()` (runtime previews).
8. Append the tab, select it, notify “Opened \<file\>”.

Because `setCells()` emits `countChanged()` but not `cellsModified()`, the explicit
`setDirty(false)` is required. `testCustomTitlePreservationAndDirty` verifies a file with
`{"title":"","cells":[]}` opens as `homework_03` (filename stem) and is not dirty.

### 5.3 Entry points

| Entry point | Source | Behavior |
| --- | --- | --- |
| **File → Open** dialog | [`src/qml/Main.qml`](../../src/qml/Main.qml) (`openDialog`) | `*.smax` filter; `Workspace.openNotebookUrl(selectedFile)` |
| **File → Save** | `Main.qml` (`saveDialog`) | `defaultSuffix: "smax"`; calls `Workspace.saveDocumentAs(target, selectedFile)`; first-save seed from `doc.suggestedSaveUrl(saveDialog.currentFolder)` |
| Command line | [`src/main.cpp`](../../src/main.cpp) | Each positional argument is opened with `Workspace.openNotebookUrl(QUrl::fromLocalFile(arg))`; if none opened, a Welcome Notebook is created |
| Close/quit prompt | `Main.qml` | Unsaved tabs route through the same save dialog or `Workspace.saveDocument(doc)` |
| MCP | `src/mcp/McpTools.cpp` | Uses the same `WorkspaceManager` save/open helpers |

### 5.4 Relative-path handling for linked images

The invariant is: **the stored `image.filePath` is relative to the directory of the `.smax`
file that contains it, whenever a notebook path is known.**

- `makeStoredImagePath(abs, nbPath)` is used when an image is added
  (`loadImageSpecFromFile`) and when paths are rebased on Save As. Example verified in
  `testImageCellSerializationAndExports`: a link to `<dir>/diagram.svg` in `<dir>/report.smax`
  is stored as `diagram.svg`; after Save As to `<dir>/sub/moved.smax` it becomes
  `../linked_copy.svg`.
- `resolveImagePath(stored, nbPath)` is used when rendering previews and when converting
  between embedded and linked. Absolute stored paths are preserved as-is.
- Saving to a path-less context (`nbPath` empty) stores absolute paths.
- If a linked file is missing at open/refresh time, `refreshImageCell()` sets
  `imageError = "Linked image file not found: <stored path>"` and leaves `imagePreviewPath`
  empty; loading still succeeds.
- Embedded images keep `filePath` as the original source path, but it has no effect on
  reading the bytes.

### 5.5 Temporary preview assets

- A per-document `std::shared_ptr<QTemporaryDir>` (`m_plotTempDir`) hosts plot SVGs, LaTeX
  SVGs (`latex_<cellId>_<token>.svg`), and embedded-image previews
  (`img_<cellId>_<revision>.<ext>`).
- These paths are **not** written to `.smax`.
- `removeTempFileIfOwned()` deletes a file only when its directory equals the temp root, so
  user files are never removed.
- `temporaryAssets()` returns the shared directory so a background export snapshot keeps the
  files alive even if the tab closes mid-export.

### 5.6 Autosave and recovery

The GUI starts `NotebookRecovery` under `QStandardPaths::AppLocalDataLocation/recovery`. Each changed tab gets one `draft-<uuid>.smax` with a separate `QLockFile`. A running instance holds the lock for each active or offered copy. Startup skips live locks, reads only a bounded preview and lists copies newest first. Unix copies have owner-only read and write permissions. Copies contain ordinary notebook data in plain JSON.

Every 30 seconds by default, the timer queues changed tabs. The worker takes one value snapshot at a time, resolves linked image paths to absolute paths and streams a replacement through `QSaveFile`. The extra `recovery` field near the start contains the title, source path and cell count. The original notebook, undo history and dirty flag stay unchanged. Write errors trigger a notification and a retry on a later tick.

**Recover** opens an unsaved tab with external LaTeX disabled and no automatic calculations. The tab keeps the same recovery file across another crash. Saving, undoing to a clean state or explicitly discarding a tab retires the copy after any active write finishes. Closing the recovery dialog, cancelling quit and failed reads or saves preserve pending copies. Confirming quit removes active copies and leaves undecided ones for the next launch.

---

## 6. Validation & Error Behavior

### 6.1 `fromJson()` rejections

`fromJson()` fails (returns `false`, sets `*errorOut` when non-null) for:

| Condition | Error text | Localized? |
| --- | --- | --- |
| `out == nullptr` | (none) | — |
| JSON parse error | `Could not read notebook file: <parser message>` | yes (`i18n`) |
| Root value is not an object | `Invalid notebook file: root JSON value must be an object.` | no |
| Missing or non-array `cells` | `Invalid notebook file: missing "cells" array.` | no |

Verified by `testFromJsonValidationAndExportWriteErrors`: `{"name":"my-app",...}`, `{}`,
`{"cells":"not-an-array"}`, `{"cells":null}`, and `[]` are all rejected, while
`{"title":"Empty","cells":[]}` is accepted.

Accepted without error:

- Any `format`/`version` values (not read).
- Non-object array elements (skipped).
- Missing `title` (→ localized `Untitled Notebook`), missing or empty cell `id` (→ new UUID),
  missing/unknown `type` (→ `math`), missing `outputViewMode` (→ `math2d`).
- Invalid `style`/`exportStyle` (→ `auto`), invalid image `alignment` (→ `center`), and
  out-of-range `widthPercent` (clamped to `10..100`, or kept `0`).

### 6.2 `saveToFile()` errors

All three save errors are plain `QStringLiteral` strings (not translated):

| Condition | Error text |
| --- | --- |
| `QSaveFile::open()` fails | `Could not open <path> for writing: <reason>` |
| Short write | `Failed writing notebook to <path>: <reason>` (with `cancelWriting()`) |
| `commit()` fails | `Failed saving notebook to <path>: <reason>` |

### 6.3 Workspace-level handling

`WorkspaceManager::saveNotebook()` and `openNotebookFile()` surface failures through
`showNotification(text, 3)` (error style) and return `false`/`nullptr`. `saveNotebook()`
mutates the document only after the serializer succeeds, which is what makes failed Save As
rollback-safe.

[NEEDS REVIEW: `toJson()` writes an empty `title` verbatim (`"title": ""`) and an empty cell
`id` verbatim (`"id": ""`). The loader repairs both, but external consumers of the file see
an empty title/ID. Confirm whether the writer should substitute a default.]

---

## 7. Compatibility & Versioning

- **Version constant:** `version: 2`, written on every save. There is no explicit migration
  version key.
- **Backward compatibility:** `fromJson()` accepts both v2 (`pages` array) and legacy v1
  (top-level `cells` array). v1 files load as a single `"Page 1"` with a generated page ID and
  `activePageId` set to it. Absent keys take documented defaults, and unknown keys are ignored.
- **Type compatibility:** `type` is the only enum-like string with a fallback (`math`), so a
  future cell type in an older build would degrade to an empty Math cell rather than fail.
- **No format/version enforcement:** the loader accepts any JSON object with a `pages` or
  `cells` array, regardless of `format`/`version`. This makes the loader permissive but means
  a foreign JSON document with one of those arrays is accepted as a notebook.
- **Future changes:** bump `version` when a change is not purely additive, keep reading both
  v1 and v2, and add an explicit `format` check at that point.

---

## 8. Key Data Flows & Dependencies

```mermaid
flowchart LR
    QML["Main.qml\nFile dialogs"] --> WS["WorkspaceManager"]
    CLI["main.cpp\npositional args"] --> WS
    MCP["McpTools\nsave/open"] --> WS
    WS --> DOC["NotebookDocument\nsnapshot + path rebase"]
    DOC --> SER["NotebookSerializer\n.smax JSON v1"]
    SER --> DISK[(".smax file")]
    DOC --> IMG["Image path helpers\nresolveImagePath / makeStoredImagePath"]
    DOC --> PREV["QTemporaryDir\npreview assets"]
    DOC --> LATEX["renderAllLatexCells\n(trust-gated)"]
```

- **Dependency direction:** `WorkspaceManager` → `NotebookDocument` → `NotebookSerializer` →
  Qt JSON/file APIs. The serializer depends only on `CellModel.h` value types; it does not
  include QML, engines, or `AppSettings`.
- **Build target:** `NotebookSerializer.cpp` is part of the `smaxplus_core` static library,
  linked by both the `smaxplus` executable and the tests (`tests/CMakeLists.txt`,
  `smax_add_test`). See [BUILDING.md](BUILDING.md).
- **Snapshot semantics:** save/export read `cellModel()->cells()` by value. The live model is
  never mutated by serialization; only path rebasing is applied back to it after a successful
  Save As.
- **Runtime state rebuild:** image previews and LaTeX SVGs are regenerated after load, so the
  file remains purely declarative (no absolute temp paths, no rendered graphics).

---

## 9. Verified Usage Example

> **Adapted from the API and existing tests, not a verbatim existing test.** The sequence
> follows `WorkspaceManager::saveNotebook`/`openNotebookFile` as exercised by
> `testCustomTitlePreservationAndDirty` and `testLatexTrustIsPerOpenNotebook` in
> [`tests/tst_notebookio.cpp`](../../tests/tst_notebookio.cpp). It is standalone and needs an
> `AppSettings`/KConfig environment, so isolate it with
> `QStandardPaths::setTestModeEnabled(true)` in tests. No Maxima/Gnuplot is required for the
> save/open path.

```cpp
#include "app/AppSettings.h"
#include "app/NotebookDocument.h"
#include "app/WorkspaceManager.h"

#include <QStandardPaths>
#include <QTemporaryDir>

bool roundTripExample(QString *errorOut)
{
    QStandardPaths::setTestModeEnabled(true);   // isolate KConfig in tests
    QTemporaryDir dir;
    if (!dir.isValid()) {
        return false;
    }

    AppSettings settings;
    WorkspaceManager workspace(&settings);

    // 1. Create a notebook and give it a non-placeholder title.
    NotebookDocument *doc = workspace.createNotebook();
    doc->setTitle(QStringLiteral("Physics Lab"));

    // 2. Save. A non-empty path that differs from filePath() is a "Save As".
    const QString path = dir.filePath(QStringLiteral("physics.smax"));
    if (!workspace.saveNotebook(doc, path, errorOut)) {
        return false;                            // document unchanged on failure
    }

    // 3. Open the file as a new tab.
    NotebookDocument *opened = workspace.openNotebookFile(path, errorOut);
    if (!opened) {
        return false;
    }

    // 4. Verify the persisted contract.
    const bool ok = opened->title() == QStringLiteral("Physics Lab")
        && opened->filePath() == path
        && !opened->isDirty()
        && !opened->externalLatexAllowed();       // trust is never persisted
    return ok;
}
```

Notes:

- `saveNotebook()` writes through `QSaveFile`, so a failed write leaves any previous file
  intact.
- The notebook title round-trips. A placeholder title (empty, `Untitled Notebook`,
  `Notebook N`) would instead be replaced by the filename stem on save **and** on open.
- `externalLatexAllowed()` is expected to be `false` after `openNotebookFile()`; call
  `trustExternalLatex()` to re-enable external LaTeX for that tab.
- To exercise the JSON layer without files, use
  `NotebookSerializer::toJson(title, cells, preamble, exportOpts)` followed by
  `NotebookSerializer::fromJson(bytes, &loaded, &err)`, as `testJsonRoundTrip` does.

---

## 10. Related Documents

- [DATA_MODEL.md](DATA_MODEL.md) — `NotebookCell` field semantics, `CellModel` roles, undo.
- [ARCHITECTURE.md](ARCHITECTURE.md) — subsystem overview and §4.7 persistence/export.
- [BUILDING.md](BUILDING.md) — build targets and test commands.
- [Glossary](../GLOSSARY.md) — canonical terms for cells, plots, bindings, and images.
- [`src/qml/Main.qml`](../../src/qml/Main.qml) — Open/Save dialogs and first-save seeding.
