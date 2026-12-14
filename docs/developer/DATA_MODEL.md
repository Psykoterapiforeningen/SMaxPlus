# SMaxPlus Core Data Model

This document describes the in-memory notebook data model in `src/app/`: how a notebook is
represented as an ordered list of cells, how that list is exposed to QML, how edits become
undoable commands, and how the model is loaded, saved, and exported. For term definitions
(**cell**, **cell ID**, **cell row**, **captured plot**, **bound plot**, and so on) see the
[Glossary](../GLOSSARY.md); this document does not repeat those definitions. For the
subsystem overview and build layout see [ARCHITECTURE.md](ARCHITECTURE.md) and
[BUILDING.md](BUILDING.md).

The authoritative headers are [`../../src/app/CellModel.h`](../../src/app/CellModel.h),
[`../../src/app/UndoCommands.h`](../../src/app/UndoCommands.h),
[`../../src/app/NotebookDocument.h`](../../src/app/NotebookDocument.h),
[`../../src/app/NotebookSerializer.h`](../../src/app/NotebookSerializer.h), and
[`../../src/app/NotebookExporter.h`](../../src/app/NotebookExporter.h). All of these
sources compile into the `smaxplus_core` static library, which is linked by both the
`smaxplus` executable and the test targets (`../../CMakeLists.txt`, `add_library(smaxplus_core ...)`).

---

## 1. Purpose & Responsibility

The core data model is a small, UI-independent layer with four jobs:

1. **Represent a notebook as ordered data.** `CellModel` owns a `QVector<NotebookCell>`.
   Vector order *is* notebook order and is also the order written to the `.smax` `cells`
   array. There is no separate ordering field.
2. **Give every cell a stable identity.** Each `NotebookCell` carries a UUID string `id`.
   Row indices shift when cells are inserted, removed, or moved; IDs do not. The model
   maintains an ID→row index (`m_idToRow`) so asynchronous engine results and undo commands
   can re-resolve a cell after the list has changed.
3. **Expose cells to QML.** `CellModel` is a `QAbstractListModel` with 71 custom roles
   (`Qt::UserRole + 1` through `+ 71`) plus the `count` property. QML cell cards bind to
   these role names directly; QML never includes or manipulates `NotebookCell` C++ objects.
4. **Provide the edit surface.** The model implements structural mutations
   (add/insert/remove/move) and direct field application. `NotebookDocument` wraps user
   edits in `QUndoCommand`s; `NotebookSerializer` and `NotebookExporter` consume the model
   only through `QVector<NotebookCell>` snapshots.

What the model does **not** do: it does not run Maxima, Gnuplot, or LaTeX, does not
allocate temporary preview files, does not decide plot themes or sizes, and does not write
files. Those responsibilities belong to `NotebookDocument` and `src/engine/`.

---

## 2. Value Types & Public API

### 2.1 `CellType`

Defined in [`../../src/app/CellModel.h`](../../src/app/CellModel.h). The numeric values are
part of the QML contract (`cellType` role, compared against literals such as `0` and `1` in
`../../src/qml/NotebookPage.qml`).

| Enumerator | Value | `.smax` `type` string | `cellTypeName` role | QML card |
| --- | ---: | --- | --- | --- |
| `CellType::Math` | `0` | `math` | `math` | `MathCellCard.qml` |
| `CellType::Plot` | `1` | `plot` | `plot` | `PlotCellCard.qml` |
| `CellType::Markdown` | `2` | `markdown` | `markdown` | `MarkdownCellCard.qml` |
| `CellType::Latex` | `3` | `latex` | `latex` | `LatexCellCard.qml` |
| `CellType::Image` | `4` | `image` | `image` | `ImageCellCard.qml` |
| `CellType::Lua` | `5` | `lua` | `lua` | `LuaCellCard.qml` |

`CellType::Lua = 5` was appended so the existing `0..4` values remain stable. Older builds
that do not recognize `"type": "lua"` load it as `CellType::Math` while preserving `id`,
`title`, `input`, `executionCount`, `errorMessage`, and `collapsed`.

`CellModel::cellTypeToString()` is the single mapping to the role/QML string;
`NotebookSerializer.cpp` has its own identical `typeToJsonString()` /
`typeFromJsonString()` pair. Unknown or missing JSON type strings load as `CellType::Math`.

```cpp
enum class CellType {
    Math = 0,
    Plot = 1,
    Markdown = 2,
    Latex = 3,
    Image = 4,
    Lua = 5,
};
```

### 2.2 `NotebookExportOptions`

Not per-cell, but stored in the same header and persisted with the notebook.

| Field | Type | Default | Meaning |
| --- | --- | --- | --- |
| `math2dAsLatex` | `bool` | `true` | Export `math2d` results as LaTeX rather than a generated graphic |
| `pdfCellFrames` | `bool` | `false` | Draw notebook-style cell frames and badges in PDF export |
| `texNumberedHeadings` | `bool` | `true` | Use `\section` (numbered) rather than `\section*` in TeX export |

`operator==` is defaulted, which is why `NotebookSerializer::toJson()` can omit the
`exportOptions` object when it equals the defaults.

### 2.3 `ImageSpec`

Plain value struct with a defaulted `operator==` (used by `EditImageStateCommand` merging).

| Field | Type | Default | Meaning and constraints |
| --- | --- | --- | --- |
| `embedded` | `bool` | `true` | `true`: bytes live in `data` and are base64-encoded in `.smax`; `false`: `filePath` links an external file |
| `data` | `QByteArray` | empty | Encoded image bytes when embedded |
| `mimeType` | `QString` | empty | Expected `image/png`, `image/jpeg`, `image/svg+xml`, `image/webp`, `image/gif`, or `image/bmp`; resolved on load/refresh when empty |
| `filePath` | `QString` | empty | Stored path when linked (relative to the notebook when possible); also remembers the original source path for embedded images |
| `caption` | `QString` | empty | Optional caption shown below the image and used in summaries/exports |
| `widthPercent` | `int` | `0` | `0` = auto/fit; deserialization clamps non-zero values to `10..100` |
| `alignment` | `QString` | `"center"` | `"left"`, `"center"`, or `"right"`; any other value deserializes as `"center"` |

`ImageSpec` contains **no** preview path or natural size. Those live in the owning
`NotebookCell` and are runtime-only (see §2.5).

### 2.4 `PlotSpec`

Plain value struct with a defaulted `operator==`. Used by Plot cells and as the override
configuration for captured plots inside Math cells.

| Field | Type | Default | Meaning |
| --- | --- | --- | --- |
| `mode` | `QString` | `"plot2d"` | `plot2d`, `plot3d`, `parametric`, `polar`, `script` |
| `expressions` | `QString` | `"sin(x), cos(x)"` | Comma-separated expressions or data |
| `title` | `QString` | empty | Plot title |
| `xLabel` / `yLabel` / `zLabel` | `QString` | `"x"` / `"y"` / `"z"` | Axis labels |
| `xMin` / `xMax` | `double` | `-10.0` / `10.0` | X range |
| `yMin` / `yMax` | `double` | `-2.0` / `2.0` | Y range |
| `tMin` / `tMax` | `double` | `0.0` / `6.28318530718` | Parameter range (parametric/polar) |
| `autoX` / `autoY` | `bool` | `false` / `true` | Whether the corresponding range is automatic |
| `showGrid` / `showLegend` | `bool` | `true` / `true` | Grid and legend flags |
| `samples` | `int` | `1000` | Sampling count; live edits clamp to `30..20000` |
| `viewRotX` / `viewRotZ` | `double` | `60.0` / `30.0` | 3D view angles; live `viewRotX` edits clamp to `0..180` |
| `width` / `height` | `int` | `0` / `0` | Per-plot pixel size; `0` means use the `AppSettings` default. Live edits clamp to `200..3000` / `160..2400` |
| `style` | `QString` | `"auto"` | Editor style: `auto`, `breeze`, `breeze_light`, `breeze_dark`, `gnuplot` |
| `exportStyle` | `QString` | `"auto"` | Export style: `auto`, `gnuplot`, `breeze`, `breeze_light`, `breeze_dark` |
| `rawScript` | `QString` | empty | Raw Gnuplot script, primarily for `mode == "script"` |

Style strings are validated by allow-list both on live edit
(`CellModel::applyPlotFieldToCell`) and on deserialization (`plotSpecFromJson`); an
unrecognized style becomes `"auto"`, which defers to `AppSettings`.

### 2.5 `NotebookCell`

The unit of notebook state. Fields are grouped by purpose. "Persisted" means the field is
written by `NotebookSerializer::toJson()`; runtime-only fields are reset to their defaults
when a notebook is loaded.

**Identity and common fields**

| Field | Type | Default | Persisted | Notes |
| --- | --- | --- | --- | --- |
| `id` | `QString` | empty | yes | UUID without braces; generated on creation/insert if empty |
| `type` | `CellType` | `CellType::Math` | yes | Determines which other fields are meaningful |
| `title` | `QString` | empty | only when non-empty | Optional user-set cell title shown in the header and Document Outline; empty falls back to the derived summary |
| `input` | `QString` | empty | yes | Source text for Math/Markdown/LaTeX/Lua; unused by Plot/Image |
| `collapsed` | `bool` | `false` | only when `true` | Whole-cell collapse |

**Math and Lua cell state**

| Field | Type | Default | Persisted |
| --- | --- | --- | --- |
| `executionCount` | `int` | `0` | yes |
| `busy` | `bool` | `false` | no (runtime) |
| `outputLatex` / `outputLinear` / `output2D` | `QString` | empty | yes (Math only) |
| `errorMessage` | `QString` | empty | yes |
| `outputViewMode` | `QString` | `"math2d"` | yes (Math only) |
| `luaOutput` | `QString` | empty | yes (Lua only) |
| `luaHasValue` | `bool` | `false` | yes (Lua only) |

**Captured Maxima plot (inside a Math cell)**

| Field | Type | Default | Persisted |
| --- | --- | --- | --- |
| `capturedPlotScript` | `QString` | empty | yes (presence gates the captured-plot fields below) |
| `capturedPlotGeneratedScript` | `QString` | empty | no |
| `capturedPlotSvgPath` | `QString` | empty | no |
| `capturedPlotError` | `QString` | empty | no |
| `capturedPlotRevision` | `int` | `0` | no |

**Plot cell state (also holds captured-plot overrides in Math cells)**

| Field | Type | Default | Persisted |
| --- | --- | --- | --- |
| `plot` | `PlotSpec` | see §2.4 | yes (`plot` on Plot cells, `capturedPlotConfig` on captured Math cells) |
| `plotSvgPath` | `QString` | empty | no |
| `plotGeneratedScript` | `QString` | empty | no |
| `plotError` | `QString` | empty | no |
| `plotBusy` | `bool` | `false` | no |
| `plotRevision` | `int` | `0` | no |
| `plotCollapsed` | `bool` | `false` | only when `true` |

**Maxima-bound Plot cell state**

| Field | Type | Default | Persisted |
| --- | --- | --- | --- |
| `boundMathCellId` | `QString` | empty | yes (non-empty means bound) |
| `boundAutoUpdate` | `bool` | `true` | yes, when bound |
| `boundPlotScript` | `QString` | empty | yes, when bound and non-empty |
| `plotCustomFields` | `QStringList` | empty | yes, when non-empty |

**Markdown / LaTeX state**

| Field | Type | Default | Persisted |
| --- | --- | --- | --- |
| `editing` | `bool` | `false` | no (loaded Markdown/LaTeX cells explicitly reset it to `false`) |
| `latexSvgPath` | `QString` | empty | no |
| `latexError` | `QString` | empty | no |
| `latexBusy` | `bool` | `false` | no |
| `latexRevision` | `int` | `0` | no |
| `latexFallback` | `bool` | `false` | no |

**Image cell state**

| Field | Type | Default | Persisted |
| --- | --- | --- | --- |
| `image` | `ImageSpec` | see §2.3 | yes |
| `imagePreviewPath` | `QString` | empty | no |
| `imageError` | `QString` | empty | no |
| `imageRevision` | `int` | `0` | no |
| `imageNaturalWidth` / `imageNaturalHeight` | `int` | `0` | no |

### 2.6 `CellModel`

Declared in [`../../src/app/CellModel.h`](../../src/app/CellModel.h), implemented in
[`../../src/app/CellModel.cpp`](../../src/app/CellModel.cpp). It is a
`QAbstractListModel` subclass with `Q_OBJECT`.

```cpp
Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

explicit CellModel(QObject *parent = nullptr);
```

#### Structural and lookup API (exact signatures)

| Signature | Returns | Behavior |
| --- | --- | --- |
| `int rowCount(const QModelIndex &parent = QModelIndex()) const override` | `int` | Number of cells; `0` for a valid parent |
| `QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override` | `QVariant` | Role value; invalid index yields an invalid `QVariant` |
| `bool setData(const QModelIndex &index, const QVariant &value, int role) override` | `bool` | Writable only for `InputRole`, `OutputViewModeRole`, `EditingRole`, `CollapsedRole`; `false` if invalid, unsupported, or unchanged |
| `QHash<int, QByteArray> roleNames() const override` | `QHash<int, QByteArray>` | The 71 roles in §2.7 |
| `const QVector<NotebookCell> &cells() const` | const reference | Internal vector; invalidated by structural changes |
| `void setCells(QVector<NotebookCell> cells)` | — | Model reset; fills empty IDs with new UUIDs and rebuilds indices |
| `int indexOfId(const QString &id) const` | row or `-1` | ID→row lookup (empty ID → `-1`) |
| `Q_INVOKABLE int rowOfId(const QString &id) const` | row or `-1` | Same as `indexOfId`; QML name |
| `int findBoundPlotRow(const QString &mathCellId) const` | row or `-1` | First Plot cell whose `boundMathCellId` equals the argument |
| `const NotebookCell *cellAt(int row) const` | pointer or `nullptr` | Pointer into the internal vector |
| `NotebookCell *mutableCellAt(int row)` | pointer or `nullptr` | Non-const access; caller must emit notification (see §4) |
| `QString addCell(CellType type, int insertRow = -1, const QString &defaultOutputView = QStringLiteral("math2d"))` | new cell ID | Builds `createDefaultCell()` then calls `insertCell()` |
| `static NotebookCell createDefaultCell(CellType type, const QString &defaultOutputView = QStringLiteral("math2d"))` | by value | New UUID plus type-specific seed content (below) |
| `QString insertCell(NotebookCell cell, int insertRow = -1)` | inserted ID | Clamps an out-of-range row to the end; generates an ID if empty |
| `bool removeCell(int row)` | `bool` | `beginRemoveRows`/`endRemoveRows`; auto-detaches bound Plot cells on Math removal |
| `bool moveCell(int fromRow, int toRow)` | `bool` | `beginMoveRows`/`endMoveRows`; rejects out-of-range rows and `fromRow == toRow` |
| `void notifyCellChanged(int row, const QVector<int> &roles = {})` | — | Emits `dataChanged`; rebuilds indices when `roles` is empty or contains `IdRole`/`BoundMathCellIdRole` |

`createDefaultCell()` seeds new cells as follows:

| Type | Seeded state |
| --- | --- |
| `Math` | `outputViewMode = defaultOutputView`; empty input; no plot |
| `Plot` | `plot.mode = "plot2d"`, `plot.expressions = "sin(x), cos(x)"`, `plot.title = "Trigonometric Waves"`, and a sample `plot.rawScript` (`set title "Custom Gnuplot" …`) |
| `Markdown` | `editing = true`; input `### Section Notes\nWrite your derivations or commentary here.` |
| `Latex` | `editing = true`; input `\int_0^{\infty} e^{-x^2}\,dx = \frac{\sqrt{\pi}}{2}` |
| `Image` | Empty `ImageSpec` (`embedded = true`, `alignment = "center"`) |

Note the difference between a *struct* default and a *new cell*: `PlotSpec::title` is empty
and `PlotSpec::rawScript` is empty by default, but a newly added Plot cell receives the seed
values above. A Plot cell loaded from JSON uses the `PlotSpec` defaults (plus whatever the
file specifies), so its `expressions` is empty if the file omits the key.

#### Direct-apply and undo-handler API

| Signature | Returns | Behavior |
| --- | --- | --- |
| `using InputEditHandler = std::function<void(int row, const QString &oldText, const QString &newText)>` | — | Type alias |
| `using PlotFieldEditHandler = std::function<void(int row, const QString &field, const QVariant &value)>` | — | Type alias |
| `using TitleEditHandler = std::function<void(int row, const QString &oldTitle, const QString &newTitle)>` | — | Type alias |
| `void setUndoHandlers(InputEditHandler onInputEdit, PlotFieldEditHandler onPlotFieldEdit, TitleEditHandler onTitleEdit = {})` | — | Installed by `NotebookDocument` |
| `void applyInputDirect(int row, const QString &text)` | — | Writes `input`, emits `InputRole`/`SummaryRole` and `cellsModified` |
| `void applyTitleDirect(int row, const QString &title)` | — | Writes `title`, emits `TitleRole`/`SummaryRole` and `cellsModified` |
| `bool applyPlotFieldDirect(int row, const QString &field, const QVariant &value)` | `bool` changed | Applies one plot field and notifies |
| `static bool applyPlotFieldToCell(NotebookCell &cell, const QString &field, const QVariant &value, QVector<int> *rolesOut = nullptr)` | `bool` changed | Pure field application used both directly and to build undo previews |
| `void restorePlotState(int row, const PlotSpec &spec, const QStringList &customFields, bool boundAutoUpdate)` | — | Whole-plot state restore used by undo/redo |
| `void restoreImageState(int row, const ImageSpec &spec)` | — | Whole-image state restore |
| `void restoreImageMetadata(int row, const QString &caption, int widthPercent, const QString &alignment)` | — | Caption/width/alignment restore |

Plot field names accepted by `applyPlotFieldToCell()` are exactly: `mode`, `expressions`,
`title`, `xLabel`, `yLabel`, `zLabel`, `xMin`, `xMax`, `yMin`, `yMax`, `tMin`, `tMax`,
`autoX`, `autoY`, `showGrid`, `showLegend`, `samples`, `viewRotX`, `viewRotZ`, `width`,
`height`, `style`, `exportStyle`, `rawScript`, `boundAutoUpdate`, `collapsed`.
Accepted plot fields are recorded in `plotCustomFields` (grouped names such as `xRange`,
`viewRot`, and `size`), which is what lets Maxima metadata sync preserve user overrides.
Setting `xMin` or `xMax` also sets `autoX = false`.

#### QML-facing helpers (all `Q_INVOKABLE`)

| Signature | Returns | Behavior |
| --- | --- | --- |
| `QVariantMap getCellMap(int row) const` | map of role name → value | Snapshot of every role for one row |
| `int rowOfId(const QString &id) const` | row or `-1` | ID lookup |
| `int findInspectableRow(int preferredRow) const` | row or `-1` | Inspector fallback: preferred row if it is a Plot/Image cell or a Math cell with a captured plot; else the first Plot/Image cell; else an unbound captured Math cell; else an earlier bound one |
| `void updateInput(int row, const QString &text)` | — | `setData(InputRole)` |
| `void updateTitle(int row, const QString &title)` | — | `setData(TitleRole)`; routes through `m_titleEditHandler` when installed |
| `void updateOutputViewMode(int row, const QString &mode)` | — | `setData(OutputViewModeRole)` |
| `void setEditing(int row, bool editing)` | — | `setData(EditingRole)` |
| `void setCollapsed(int row, bool collapsed)` | — | `setData(CollapsedRole)` |
| `void updatePlotField(int row, const QString &field, const QVariant &value)` | — | Routes through `m_plotFieldEditHandler` except `collapsed`, which applies directly |

#### Signals

| Signal | Emitted when |
| --- | --- |
| `countChanged()` | After `setCells`, `insertCell`, and `removeCell` |
| `cellsModified()` | After any content or structural change that should mark the notebook dirty |
| `nonUndoableStateChanged()` | After `outputViewMode`, `collapsed`, or `plotCollapsed` changes; `NotebookDocument` treats this as a dirtying change that cannot be undone |

`setData()` also emits the inherited `dataChanged`. `applyInputDirect()` notifies
`InputRole` and `SummaryRole`; plot/image restores notify their field roles plus
`SummaryRole` where the summary depends on them.

### 2.7 QML Roles and Role Names

`roleNames()` returns the complete set below. IDs are contiguous starting at
`Qt::UserRole + 1` (`257`), in header declaration order. Types are the C++ types returned by
`data()`; QML sees `double`/`qint64` values as `real`.

**Common and Math roles**

| ID | Enum | QML role | Type | Backing value |
| ---: | --- | --- | --- | --- |
| 257 | `IdRole` | `cellId` | `QString` | `NotebookCell::id` |
| 258 | `TypeRole` | `cellType` | `int` | `static_cast<int>(type)` |
| 259 | `TypeNameRole` | `cellTypeName` | `QString` | `cellTypeToString(type)` |
| 260 | `InputRole` | `cellInput` | `QString` | `input` (writable via `setData`) |
| 261 | `ExecutionCountRole` | `executionCount` | `int` | `executionCount` |
| 262 | `BusyRole` | `cellBusy` | `bool` | `busy` |
| 263 | `OutputLatexRole` | `outputLatex` | `QString` | `outputLatex` |
| 264 | `OutputLinearRole` | `outputLinear` | `QString` | `outputLinear` |
| 265 | `Output2DRole` | `output2D` | `QString` | `output2D` |
| 266 | `ErrorMessageRole` | `errorMessage` | `QString` | `errorMessage` |
| 267 | `OutputViewModeRole` | `outputViewMode` | `QString` | `outputViewMode` (writable via `setData`) |
| 268 | `CapturedPlotScriptRole` | `capturedPlotScript` | `QString` | `capturedPlotScript` |
| 269 | `CapturedPlotGeneratedScriptRole` | `capturedPlotGeneratedScript` | `QString` | `capturedPlotGeneratedScript` |
| 270 | `CapturedPlotSvgPathRole` | `capturedPlotSvgPath` | `QString` | `capturedPlotSvgPath` |
| 271 | `CapturedPlotErrorRole` | `capturedPlotError` | `QString` | `capturedPlotError` |
| 272 | `CapturedPlotRevisionRole` | `capturedPlotRevision` | `int` | `capturedPlotRevision` |

**Plot roles**

| ID | Enum | QML role | Type | Backing value |
| ---: | --- | --- | --- | --- |
| 273 | `PlotModeRole` | `plotMode` | `QString` | `plot.mode` |
| 274 | `PlotExpressionsRole` | `plotExpressions` | `QString` | `plot.expressions` |
| 275 | `PlotTitleRole` | `plotTitle` | `QString` | `plot.title` |
| 276 | `PlotXLabelRole` | `plotXLabel` | `QString` | `plot.xLabel` |
| 277 | `PlotYLabelRole` | `plotYLabel` | `QString` | `plot.yLabel` |
| 278 | `PlotZLabelRole` | `plotZLabel` | `QString` | `plot.zLabel` |
| 279 | `PlotXMinRole` | `plotXMin` | `double` | `plot.xMin` |
| 280 | `PlotXMaxRole` | `plotXMax` | `double` | `plot.xMax` |
| 281 | `PlotYMinRole` | `plotYMin` | `double` | `plot.yMin` |
| 282 | `PlotYMaxRole` | `plotYMax` | `double` | `plot.yMax` |
| 283 | `PlotTMinRole` | `plotTMin` | `double` | `plot.tMin` |
| 284 | `PlotTMaxRole` | `plotTMax` | `double` | `plot.tMax` |
| 285 | `PlotAutoXRole` | `plotAutoX` | `bool` | `plot.autoX` |
| 286 | `PlotAutoYRole` | `plotAutoY` | `bool` | `plot.autoY` |
| 287 | `PlotShowGridRole` | `plotShowGrid` | `bool` | `plot.showGrid` |
| 288 | `PlotShowLegendRole` | `plotShowLegend` | `bool` | `plot.showLegend` |
| 289 | `PlotSamplesRole` | `plotSamples` | `int` | `plot.samples` |
| 290 | `PlotViewRotXRole` | `plotViewRotX` | `double` | `plot.viewRotX` |
| 291 | `PlotViewRotZRole` | `plotViewRotZ` | `double` | `plot.viewRotZ` |
| 292 | `PlotWidthRole` | `plotWidth` | `int` | `plot.width` |
| 293 | `PlotHeightRole` | `plotHeight` | `int` | `plot.height` |
| 294 | `PlotStyleRole` | `plotStyle` | `QString` | `plot.style` |
| 295 | `PlotExportStyleRole` | `plotExportStyle` | `QString` | `plot.exportStyle` |
| 296 | `PlotRawScriptRole` | `plotRawScript` | `QString` | `plot.rawScript` |
| 297 | `PlotSvgPathRole` | `plotSvgPath` | `QString` | `plotSvgPath` |
| 298 | `PlotGeneratedScriptRole` | `plotGeneratedScript` | `QString` | `plotGeneratedScript` |
| 299 | `PlotErrorRole` | `plotError` | `QString` | `plotError` |
| 300 | `PlotBusyRole` | `plotBusy` | `bool` | `plotBusy` |
| 301 | `PlotRevisionRole` | `plotRevision` | `int` | `plotRevision` |
| 302 | `PlotCollapsedRole` | `plotCollapsed` | `bool` | `plotCollapsed` |

**Binding roles**

| ID | Enum | QML role | Type | Backing value |
| ---: | --- | --- | --- | --- |
| 303 | `BoundMathCellIdRole` | `boundMathCellId` | `QString` | `boundMathCellId` |
| 304 | `BoundAutoUpdateRole` | `boundAutoUpdate` | `bool` | `boundAutoUpdate` |
| 305 | `BoundPlotScriptRole` | `boundPlotScript` | `QString` | `boundPlotScript` |
| 306 | `LinkedPlotCellIdRole` | `linkedPlotCellId` | `QString` | Derived: for a Math cell, the ID of the first bound Plot cell, else empty; always empty for non-Math cells |

**Markdown / LaTeX, Image, and summary roles**

| ID | Enum | QML role | Type | Backing value |
| ---: | --- | --- | --- | --- |
| 307 | `EditingRole` | `cellEditing` | `bool` | `editing` (writable via `setData`) |
| 308 | `LatexSvgPathRole` | `latexSvgPath` | `QString` | `latexSvgPath` |
| 309 | `LatexErrorRole` | `latexError` | `QString` | `latexError` |
| 310 | `LatexBusyRole` | `latexBusy` | `bool` | `latexBusy` |
| 311 | `LatexRevisionRole` | `latexRevision` | `int` | `latexRevision` |
| 312 | `LatexFallbackRole` | `latexFallback` | `bool` | `latexFallback` |
| 313 | `ImageEmbeddedRole` | `imageEmbedded` | `bool` | `image.embedded` |
| 314 | `ImageMimeTypeRole` | `imageMimeType` | `QString` | `image.mimeType` |
| 315 | `ImageFilePathRole` | `imageFilePath` | `QString` | `image.filePath` |
| 316 | `ImageCaptionRole` | `imageCaption` | `QString` | `image.caption` |
| 317 | `ImageWidthPercentRole` | `imageWidthPercent` | `int` | `image.widthPercent` |
| 318 | `ImageAlignmentRole` | `imageAlignment` | `QString` | `image.alignment` |
| 319 | `ImagePreviewPathRole` | `imagePreviewPath` | `QString` | `imagePreviewPath` |
| 320 | `ImageErrorRole` | `imageError` | `QString` | `imageError` |
| 321 | `ImageRevisionRole` | `imageRevision` | `int` | `imageRevision` |
| 322 | `ImageNaturalWidthRole` | `imageNaturalWidth` | `int` | `imageNaturalWidth` |
| 323 | `ImageNaturalHeightRole` | `imageNaturalHeight` | `int` | `imageNaturalHeight` |
| 324 | `ImageByteSizeRole` | `imageByteSize` | `qint64` (QML `real`) | `image.data.size()` |
| 325 | `ImageHasContentRole` | `imageHasContent` | `bool` | Embedded: non-empty `data`; linked: non-empty trimmed `filePath` |
| 326 | `CollapsedRole` | `cellCollapsed` | `bool` | `collapsed` (writable via `setData`) |
| 327 | `TitleRole` | `cellTitle` | `QString` | `title` (writable via `setData`) |
| 328 | `SummaryRole` | `cellSummary` | `QString` | Derived summary (§2.8) |
| 329 | `OutdatedRole` | `outdated` | `bool` | `outdated` |
| 330 | `LuaOutputRole` | `luaOutput` | `QString` | `luaOutput` |
| 331 | `LuaHasValueRole` | `luaHasValue` | `bool` | `luaHasValue` |

Only five roles are writable through `setData()`: `cellInput`, `cellTitle`,
`outputViewMode`, `cellEditing`, and `cellCollapsed`. Plot fields are written through
`updatePlotField()`; everything else is written by `NotebookDocument` (engine results,
image operations) or by undo commands through the model's restore/direct APIs.

### 2.8 Summary Generation (`SummaryRole`)

`SummaryRole` is computed on demand in `CellModel::data()`; it is not stored in
`NotebookCell`.

A non-empty custom `NotebookCell::title` takes precedence for every cell type. Only its
first line is used (trimmed), so multiline titles never break single-line headers or the
Outline. When the title is empty or whitespace-only, the type-specific source below is used.

| Cell type | Summary source | Fallback when source is empty |
| --- | --- | --- |
| all | Custom cell `title` (first line) | falls through to the type-specific source |
| `Plot` | Trimmed `plot.title`; if empty and `mode == "script"`, the localized `Custom Gnuplot`; otherwise trimmed `plot.expressions` | `Plot Cell` |
| `Image` | First line of `image.caption`; if empty, the filename part of `image.filePath` | `Image Cell` |
| `Math` | First line of trimmed `input` | `Empty Math Cell` |
| `Markdown` | First line of trimmed `input`, with leading `#` characters stripped and re-trimmed | `Markdown Note` |
| `Latex` | First line of trimmed `input` | `LaTeX Cell` |
| `Lua` | First line of trimmed `input` | `Empty Lua Cell` |

Every non-empty summary is truncated with `QString::left(42)`. Changes that affect the
summary emit `SummaryRole` together with the underlying role, which is why
`NotebookPage.qml` can bind a single `cellSummary` property.

### 2.9 Undo Commands (`UndoCommands.h` / `UndoCommands.cpp`)

`NotebookDocument` owns one `QUndoStack` with `setUndoLimit(200)`. All commands hold a raw
`NotebookDocument *` (never ownership) and resolve cells by stable ID at undo/redo time
(except `MoveCellCommand`, which stores rows and is only meaningful while the stack entry is
current).

**Merge IDs** (`enum UndoCommandId`): `EditInputCommandId = 1001`,
`EditPlotStateCommandId = 1002`, `EditImageStateCommandId = 1003`,
`EditImageMetadataCommandId = 1004`, `EditCellTitleCommandId = 1005`.
The merge window is `kMergeWindowMs = 1000` ms.

| Command | Constructor signature | Undo / redo behavior |
| --- | --- | --- |
| `InsertCellCommand` | `(NotebookDocument *doc, NotebookCell cell, int row, bool renderPlotAfterInsert, const QString &text, QUndoCommand *parent = nullptr)` | Redo inserts at a clamped row; renders the plot or refreshes the image cell when requested; restores the cell's symbol snapshot after an undo. Undo re-snapshots the live cell and its symbols, then `removeCellDirect(row)`. Busy flags are cleared on construction and before each undo/redo. |
| `RemoveCellCommand` | `(NotebookDocument *doc, int row, const QString &text, QUndoCommand *parent = nullptr)` | Constructor snapshots the cell and any bound Plot cells (`DetachedPlotState`). Redo re-snapshots the current cell and its symbols and removes it. Undo reinserts, restores symbols, and restores each detached Plot cell's `boundMathCellId`, `boundPlotScript`, `plot.mode`, and `plot.rawScript`, notifying the relevant roles. |
| `MoveCellCommand` | `(NotebookDocument *doc, int fromRow, int toRow, const QString &text, QUndoCommand *parent = nullptr)` | Redo `moveCell(fromRow, toRow)`; undo `moveCell(toRow, fromRow)`. No-op moves are rejected by `NotebookDocument::moveCell()` before the command is pushed. |
| `EditCellInputCommand` | `(NotebookDocument *doc, QString cellId, QString oldText, QString newText, const QString &text, QUndoCommand *parent = nullptr)` | Resolves the row by ID and calls `applyInputDirect()`. Merges single-character typing (size delta 1 and unchanged newline count) for the same cell within the window; becomes obsolete if the merged text returns to the original. |
| `EditCellTitleCommand` | `(NotebookDocument *doc, QString cellId, QString oldTitle, QString newTitle, const QString &text, QUndoCommand *parent = nullptr)` | Resolves the row by ID and calls `applyTitleDirect()`, which updates `TitleRole` and `SummaryRole`. Merges single-character title typing for the same cell within the window; becomes obsolete if the merged title returns to the original. Pushed by `NotebookDocument::handleCellTitleEdit()` with the label `Edit Cell Title`. |
| `EditPlotStateCommand` | `(NotebookDocument *doc, QString cellId, QString mergeKey, PlotSpec beforePlot, QStringList beforeCustomFields, bool beforeBoundAutoUpdate, PlotSpec afterPlot, QStringList afterCustomFields, bool afterBoundAutoUpdate, bool renderOnInitialRedo, const QString &text, QUndoCommand *parent = nullptr)` | Restores the whole plot state. Undo always triggers a render when appropriate; the first redo renders according to `renderOnInitialRedo`, later redos render if the cell already had a rendered plot. Merges by `(cellId, mergeKey)` within the window and becomes obsolete if it returns to the before state. |
| `UnbindPlotCellCommand` | `(NotebookDocument *doc, int row, const QString &text, QUndoCommand *parent = nullptr)` | Redo clears `boundMathCellId`/`boundPlotScript` and installs the cleaned Maxima script (when a bound script exists) as `plot.rawScript`, switching to `script` mode when expressions are empty; undo restores the previous binding and modes. Re-renders the affected Math/Plot cells. |
| `ClearOutputsCommand` | `(NotebookDocument *doc, QVector<CellOutputSnapshot> snapshots, const QString &text, QUndoCommand *parent = nullptr)` | Redo zeroes `executionCount` and clears the cached math/plot output fields per snapshot; undo restores them. |
| `EditImageStateCommand` | `(NotebookDocument *doc, QString cellId, QString mergeKey, ImageSpec beforeImage, ImageSpec afterImage, const QString &text, QUndoCommand *parent = nullptr)` | Resolves the row by ID, resolves stored paths against the notebook path, restores the `ImageSpec`, and refreshes the preview when the image source changed. Merges by `(cellId, mergeKey)` and becomes obsolete when the image and absolute path return to the before state. |
| `EditImageMetadataCommand` | `(NotebookDocument *doc, QString cellId, QString mergeKey, ImageMetadata beforeMetadata, ImageMetadata afterMetadata, const QString &text, QUndoCommand *parent = nullptr)` | Restores caption/width/alignment via `restoreImageMetadata()`. Merges by `(cellId, mergeKey)` and becomes obsolete when it returns to the before metadata. |
| `AddPageCommand` | `(NotebookDocument *doc, int pageIndex, QString pageId, QString title, QVector<NotebookCell> initialCells, bool outlineCollapsed, bool switchToNew, const QString &text, QUndoCommand *parent = nullptr)` | Redo inserts the page (activating it when `switchToNew`) and restores the page's symbol snapshots after an undo; undo snapshots the page's current cells/title/collapse state and symbols so redo restores edits, removes the page, and restores the previously active page. |
| `RemovePageCommand` | `(NotebookDocument *doc, int pageIndex, const QString &text, QUndoCommand *parent = nullptr)` | Redo snapshots the page, its cell symbols, and `DetachedPlotState` for Plot cells on other pages bound to Math cells on this page, then removes it. Undo reinserts the page, restores symbols and cross-page bindings, refreshes images/LaTeX, and activates the restored page. |
| `RenamePageCommand` | `(NotebookDocument *doc, QString pageId, QString oldTitle, QString newTitle, const QString &text, QUndoCommand *parent = nullptr)` | `renamePageDirect()` with the new/old title. |
| `MovePageCommand` | `(NotebookDocument *doc, int fromIndex, int toIndex, const QString &text, QUndoCommand *parent = nullptr)` | `movePageDirect()`; undo reverses the indices. Keeps the active page ID stable. |
| `MoveCellToPageCommand` | `(NotebookDocument *doc, QString cellId, QString sourcePageId, int sourceRow, QString targetPageId, int targetRow, const QString &text, QUndoCommand *parent = nullptr)` | Redo `moveCellToPageDirect()`; undo moves back and activates the source page. Bound-plot IDs survive the move. |

Snapshot structs:

```cpp
struct RemoveCellCommand::DetachedPlotState {
    QString plotCellId;
    QString boundMathCellId;
    QString boundPlotScript;
    QString plotMode;
    QString plotRawScript;
};

struct ClearOutputsCommand::CellOutputSnapshot {
    QString cellId;
    int executionCount = 0;
    QString outputLatex;
    QString outputLinear;
    QString output2D;
    QString errorMessage;
    QString capturedPlotScript;
    QString capturedPlotGeneratedScript;
    QString capturedPlotSvgPath;
    QString capturedPlotError;
    QString plotSvgPath;
    QString plotError;
    QString luaOutput;
    bool luaHasValue = false;
};

struct EditImageMetadataCommand::ImageMetadata {
    QString caption;
    int widthPercent = 0;
    QString alignment = QStringLiteral("center");
    bool operator==(const ImageMetadata &) const = default;
};
```

Command labels are localized in `NotebookDocument`: `Add Math Cell`, `Add Plot Cell`,
`Add Note`, `Add LaTeX Cell`, `Add Image Cell`, `Delete Math Cell`, `Delete Plot Cell`,
`Delete Note`, `Delete LaTeX Cell`, `Delete Image Cell`, `Delete Cell`, `Move Cell`,
`Move Cell Up`, `Move Cell Down`, `Edit Math Cell` / `Edit Note` / `Edit LaTeX Cell`,
`Edit Plot` / `Edit Plot Script`, `Extract Plot Cell`, `Make Plot Independent`, and
`Clear Outputs`.

### 2.10 `NotebookDocument` Model-Facing API

`NotebookDocument` owns the model and is the only class that pushes commands for normal UI
edits. Exact declarations from
[`../../src/app/NotebookDocument.h`](../../src/app/NotebookDocument.h):

```cpp
Q_PROPERTY(CellModel *cells READ cellModel NOTIFY activePageChanged)
Q_PROPERTY(PageModel *pages READ pageModel CONSTANT)
Q_PROPERTY(OutlineModel *outline READ outlineModel CONSTANT)
Q_PROPERTY(int pageCount READ pageCount NOTIFY pagesChanged)
Q_PROPERTY(int activePageIndex READ activePageIndex WRITE setActivePageIndex NOTIFY activePageChanged)
Q_PROPERTY(QString activePageId READ activePageId NOTIFY activePageChanged)
Q_PROPERTY(QString activePageTitle READ activePageTitle NOTIFY activePageChanged)
Q_PROPERTY(bool dirty READ isDirty NOTIFY dirtyChanged)
Q_PROPERTY(bool canUndo READ canUndo NOTIFY undoStateChanged)
Q_PROPERTY(bool canRedo READ canRedo NOTIFY undoStateChanged)
Q_PROPERTY(QString undoText READ undoText NOTIFY undoStateChanged)
Q_PROPERTY(QString redoText READ redoText NOTIFY undoStateChanged)

struct NotebookPage {
    QString id;
    QString title;
    bool outlineCollapsed = false;
    std::unique_ptr<CellModel> cells;
};

struct CellLocation {
    int pageIndex = -1;
    int row = -1;
    QString pageId;
    CellModel *model = nullptr;
    NotebookCell *cell = nullptr;
    explicit operator bool() const;
};

explicit NotebookDocument(AppSettings *settings, QObject *parent = nullptr);

CellModel *cellModel();
const CellModel *cellModel() const;
CellModel *cellModelForPage(int pageIndex);
CellModel *cellModelForPageId(const QString &pageId);

Q_INVOKABLE QString addPage(const QString &title = QString(), int insertIndex = -1,
                            bool addInitialMathCell = true, bool switchToNew = true);
Q_INVOKABLE bool renamePage(int index, const QString &newTitle);
Q_INVOKABLE bool renamePageById(const QString &pageId, const QString &newTitle);
Q_INVOKABLE bool removePage(int index);
Q_INVOKABLE bool removePageById(const QString &pageId);
Q_INVOKABLE bool movePage(int fromIndex, int toIndex);
Q_INVOKABLE QString duplicatePage(int index);
Q_INVOKABLE bool moveCellToPage(const QString &cellId, const QString &targetPageId, int targetRow = -1);
Q_INVOKABLE void setActivePageIndex(int index);
Q_INVOKABLE bool setActivePageById(const QString &pageId);
Q_INVOKABLE void evaluatePage(int pageIndex = -1);
CellLocation findCellById(const QString &cellId);
QString findLinkedPlotCellId(const QString &mathCellId) const;
int totalCellCount() const;
QVector<SerializedPage> snapshotPages() const;
void loadPages(QVector<SerializedPage> pages, const QString &activePageId);

Q_INVOKABLE QString addMathCell(int insertRow = -1);
Q_INVOKABLE QString addPlotCell(int insertRow = -1);
Q_INVOKABLE QString addMarkdownCell(int insertRow = -1);
Q_INVOKABLE QString addLatexCell(int insertRow = -1);
Q_INVOKABLE QString addImageCell(int insertRow = -1);
QString addImageCell(int insertRow, ImageSpec image);          // non-invokable overload

Q_INVOKABLE void removeCell(int row);                         // pushes RemoveCellCommand
void removeCellDirect(int row);                               // removals performed by commands
Q_INVOKABLE void moveCellUp(int row);
Q_INVOKABLE void moveCellDown(int row);
Q_INVOKABLE void moveCellTo(int fromRow, int toRow);          // pushes MoveCellCommand
void moveCell(int fromRow, int toRow);                        // validation + command

Q_INVOKABLE void undo();
Q_INVOKABLE void redo();
Q_INVOKABLE void clearUndoStack();
Q_INVOKABLE void beginUndoMacro(const QString &text);
Q_INVOKABLE void endUndoMacro();

bool isDirty() const;
void setDirty(bool dirty);
bool canUndo() const;
bool canRedo() const;
QString undoText() const;
QString redoText() const;
```

Image edits are also undoable and therefore mutate `ImageSpec` through commands:
`setImageFromFile`, `setImageFromUrl`, `pasteImageFromClipboard`, `convertImageToEmbedded`,
`convertImageToLinked`, `convertImageToLinkedUrl`, `setImageCaption`,
`setImageWidthPercent`, `setImageAlignment`, plus `refreshImageCell` for runtime previews.

Relevant signals: `dirtyChanged()`, `undoStateChanged()`, `undoRedoPerformed()`,
`pagesChanged()`, `activePageChanged()`, `contentModified()`,
`notificationRequested(const QString &text, int type)`,
`cellRemoved(const QString &cellId)`, and (from the model) `cellsModified()` /
`nonUndoableStateChanged()`.

Every document always has at least one page. Page mutations are undoable; switching pages is
not undoable and never dirties the document. `contentModified()` fires for any page or cell
mutation and is what `NotebookRecovery` listens to (it no longer connects directly to a single
`CellModel`, which would go stale after a page switch).

### 2.10a `SymbolRegistry`

Document-owned registry declared in
[`../../src/app/SymbolRegistry.h`](../../src/app/SymbolRegistry.h). It is not part of
`CellModel` or the `.smax` file; it is rebuilt at runtime by evaluating cells.

| Concept | Meaning |
| --- | --- |
| `SymbolEntry` | `name`, canonical `value`, `origin`, `ownerCellId`, `revision`, `isString`, `isFunction` |
| `SymbolOrigin` | `Maxima` or `Lua`; serialized as `"maxima"` / `"lua"` |
| Staging | `replaceSymbolsForCell(cellId, origin, writes)` replaces that cell's owned writes; omitted names are dropped |
| Last writer wins | Active value per name is the entry with the highest `revision`; removing a cell reveals the next writer |
| Undo | `snapshotForCell()` / `restoreForCell()` preserve revisions for insert/delete/page commands |
| Clearing | `clearOrigin(Maxima)` on Maxima restart keeps Lua symbols; `clear()` on notebook load removes all |
| Placeholders | `substituteMathPlaceholders()` resolves `${name}`, honors `\${`, skips `/* ... */` comments, quotes Lua strings, translates simple published Lua functions in `${f}(args)`/`${f(args)}` calls, and fails fast on unknown names or unsupported functions |

`NotebookDocument` exposes `sharedSymbols`, `symbolsForCell()`, `snapshotSymbolsForCell()`,
`restoreSymbolsForCell()`, and `plotPlaceholderInfoForCell()` to QML and MCP.

### 2.11 `NotebookSerializer`

Stateless static class; it never sees `CellModel` directly and works on
`QVector<NotebookCell>` copies. Header:
[`../../src/app/NotebookSerializer.h`](../../src/app/NotebookSerializer.h).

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

static QByteArray toJson(const QString &title,
                         const QVector<NotebookCell> &cells,
                         const QString &latexPreamble = QString(),
                         const NotebookExportOptions &exportOptions = {});
static bool fromJson(const QByteArray &data, SerializedNotebook *out, QString *errorOut = nullptr);
static bool saveToFile(const QString &filePath,
                       const QString &title,
                       const QVector<NotebookCell> &cells,
                       QString *errorOut = nullptr,
                       const QString &latexPreamble = QString(),
                       const NotebookExportOptions &exportOptions = {});
static bool loadFromFile(const QString &filePath, SerializedNotebook *out, QString *errorOut = nullptr);
```

**File shape.** Root object: `format` (`"dk.insanitysmp.smaxplus.notebook"`), `version`
(`2`), `title`, optional `activePageId`, optional `latexPreamble` (only when non-empty),
optional `exportOptions` (only when different from defaults), and `pages` (always an array;
each page has `cells`, `id`, and `title`). Legacy v1 files with a top-level `cells` array
load as one `"Page 1"`. `saveToFile()` writes through `QSaveFile`, so a failed write never
truncates the existing file.

**Per-cell persistence.** Always written: `id`, `type`, `input`; `title` only when
non-empty; `collapsed` only when `true`. Then by type:

| Type | Additional JSON keys |
| --- | --- |
| `math` | `executionCount`, `outputLatex`, `outputLinear`, `output2D`, `errorMessage`, `outputViewMode`; plus `capturedPlotScript`, `capturedPlotConfig`, optional `plotCollapsed`, optional `plotCustomFields` when a captured plot exists |
| `plot` | `plot` (full `PlotSpec` object), optional `plotCollapsed`; when bound: `boundMathCellId`, `boundAutoUpdate`, optional `boundPlotScript`, optional `plotCustomFields` |
| `image` | `image` object (`embedded`, optional `mimeType`, optional base64 `dataBase64`, optional `filePath`, `caption`, `widthPercent`, non-default `alignment`) |
| `lua` | `executionCount`, `luaOutput`, `luaHasValue`, `errorMessage` |
| `markdown`, `latex` | No extra keys; `editing` is not persisted |

Runtime-only fields (`busy`, `plotBusy`, `latexBusy`, revisions, SVG/path fields, generated
scripts, error strings, image preview/natural size, `editing`) are never written.

**Load behavior.** `fromJson()` requires an object root with a `pages` array (v2) or a legacy
top-level `cells` array (v1, loaded as one `"Page 1"`); otherwise it fails and sets
`*errorOut`. It does **not** validate `format` or `version`. Missing titles
become the localized `Untitled Notebook`; missing cell IDs get fresh UUIDs; missing or
unknown `type` becomes `math`; missing `outputViewMode` becomes `"math2d"`. Plot cells
default to `PlotSpec` field defaults when keys are absent (notably `expressions` becomes
empty, unlike a newly created Plot cell), styles are allow-list validated, and image
`widthPercent`/`alignment` are normalized as described in §2.3. Markdown/LaTeX cells are
loaded with `editing = false`.

### 2.12 `NotebookExporter` Consumption

`NotebookExporter` is also stateless and consumes snapshots
([`../../src/app/NotebookExporter.h`](../../src/app/NotebookExporter.h)). It does not read
`CellModel`; `WorkspaceManager` copies `cellModel()->cells()` into an export snapshot.

```cpp
struct ExportAssetRef {
    QString path;
    qreal logicalWidth = 0.0;
    qreal logicalHeight = 0.0;
};

struct NotebookExportAssets {
    QHash<int, ExportAssetRef> mathGraphics;
    QHash<int, ExportAssetRef> latexGraphics;
    QHash<int, ExportAssetRef> plotGraphics;
    QHash<int, ExportAssetRef> capturedPlotGraphics;
    QHash<int, ExportAssetRef> imageGraphics;
};

static QString toMarkdown(const QString &title, const QVector<NotebookCell> &cells,
                          const NotebookExportOptions &options = {},
                          const NotebookExportAssets &assets = {});
static QString toLatex(const QString &title, const QVector<NotebookCell> &cells,
                       const QString &latexPreamble = QString(),
                       const NotebookExportOptions &options = {},
                       const NotebookExportAssets &assets = {});
static QString toMaximaScript(const QString &title, const QVector<NotebookCell> &cells);
static QString buildPdfHtml(const QString &title, const QVector<NotebookCell> &cells,
                            const NotebookExportOptions &options = {},
                            const NotebookExportAssets &assets = {});
```

The asset maps are keyed by the **row index into the supplied `cells` vector**, so a caller
that mutates the list between asset generation and export would misalign graphics.
`NotebookExporter::isCapturedPlotArtifactOutput()` recognizes the Maxima
`maxima_plot.gp` return artifact so it can be suppressed, and
`countUnevaluatedMathCells()` counts non-empty Math cells that have neither cached output
nor `outputViewMode == "maxima"`.

---

## 3. Key Data Flows & Dependencies

```mermaid
flowchart TD
    QML["QML cell cards\n(NotebookPage + *CellCard)"]
    DOC["NotebookDocument\nadd/remove/move, undo stack"]
    MODEL["CellModel\nQVector<NotebookCell> + ID index"]
    CMD["UndoCommands\nInsert/Remove/Move/Edit/Clear"]
    WS["WorkspaceManager\nsnapshots, save/open, export"]
    SER["NotebookSerializer\n.smax JSON"]
    EXP["NotebookExporter\nPDF/TeX/MD/MAC"]
    ENG["MaximaSession / GnuplotEngine / LatexEngine"]

    QML -- "roles, updateInput,\nupdatePlotField" --> MODEL
    QML -- "add*/removeCell/moveCellTo,\nundo/redo" --> DOC
    DOC -- "setUndoHandlers + commands" --> CMD
    CMD -- "insertCell/removeCell/moveCell,\napplyDirect/restore*" --> MODEL
    DOC -- "cells() copy" --> WS
    WS --> SER
    WS --> EXP
    MODEL -- "async results re-resolved by ID" --> ENG
```

### 3.1 UI → model → undo stack

1. A cell card writes text with `cells.updateInput(row, text)`. `CellModel::setData()`
   invokes the installed `InputEditHandler` instead of writing directly.
2. `NotebookDocument::handleCellInputEdit()` captures the cell ID and pushes an
   `EditCellInputCommand`. Its first `redo()` (performed by `QUndoStack::push`) calls
   `applyInputDirect()`, emitting `InputRole`/`SummaryRole` and `cellsModified`.
3. Plot controls call `cells.updatePlotField(row, field, value)`. Except for `collapsed`,
   this routes to `handlePlotFieldEdit()`, which builds a preview cell with
   `CellModel::applyPlotFieldToCell()` and pushes `EditPlotStateCommand` with
   `mergeKey = "plotField:" + field`. The command's redo calls `restorePlotState()`.
4. `outputViewMode`, `collapsed`, and `plotCollapsed` bypass undo by design and emit
   `nonUndoableStateChanged()`, which still marks the notebook dirty.
5. Cell title edits call `cells.updateTitle(row, title)`, which routes to
   `handleCellTitleEdit()`. It pushes `EditCellTitleCommand` (label `Edit Cell Title`);
   the command's redo calls `applyTitleDirect()`, emitting `TitleRole`/`SummaryRole` and
   `cellsModified`.

### 3.2 Add, remove, and move

- `addMathCell()` / `addPlotCell()` / `addMarkdownCell()` / `addLatexCell()` /
  `addImageCell()` each build a default cell, capture its ID, clamp the insertion row, and
  push an `InsertCellCommand` with a localized label. They return the new ID immediately;
  the insertion happens during the command's first `redo()`.
- `removeCell(row)` pushes `RemoveCellCommand`. Direct model removal
  (`cellModel()->removeCell`) is not undoable and is used by `removeCellDirect()` during
  command redo.
- `moveCellTo(fromRow, toRow)` → `moveCell()` validates both rows and rejects no-ops, then
  pushes `MoveCellCommand`. `CellModel::moveCell()` uses `beginMoveRows` with a destination
  of `toRow + 1` when moving down, and `QVector::move(fromRow, toRow)` for the storage
  change.
- Removing a Math cell auto-detaches Plot cells bound to it: `boundMathCellId` is cleared,
  `boundPlotScript` is copied into `plot.rawScript` when empty, and `mode` becomes `script`
  when expressions are empty. `RemoveCellCommand` reverses this on undo.

### 3.3 Asynchronous engine results

All three engines report back asynchronously, after the user may have inserted or reordered
cells. `NotebookDocument` therefore re-resolves rows by stable ID, never by a cached row:

- Gnuplot requests are named `plot:<cellId>` or `cap:<cellId>`; the completion handler strips
  the prefix and calls `findCellById(cellId)`, which searches every page.
- LaTeX requests may carry a `#token` suffix; the handler extracts the cell ID and looks it
  up.
- Maxima results carry `cellId` (or an `mcp-` request ID for ad-hoc expressions); handlers
  look the row up by ID and write output fields through `mutableCellAt()` +
  `notifyCellChanged()`.

If the cell no longer exists (`indexOfId() == -1`), the result is dropped. `cellRemoved()`
and cancelled engine jobs keep stale results from resurrecting deleted cells.

### 3.4 Dirty state and undo invariants

- `QUndoStack::cleanChanged` drives `NotebookDocument::setDirty(!clean)`.
- `CellModel::cellsModified` also calls `setDirty(true)`, covering edits applied without a
  command.
- `CellModel::nonUndoableStateChanged` calls `m_undoStack.resetClean()` and then
  `setDirty(true)`. Consequence: after a view-mode or collapse change, undoing back to the
  last saved cell content does not restore the clean state.
- Title, LaTeX preamble, and export-option setters also call `resetClean()` and mark dirty.
- `setDirty(false)` first calls `m_undoStack.setClean()`; `clearUndoStack()` clears the stack
  and sets it clean. `WorkspaceManager` calls `clearUndoStack()` + `setDirty(false)` after
  creating or loading a notebook, and `setDirty(false)` after saving.

### 3.5 Save / load

**Save** (`WorkspaceManager::saveNotebook`):

1. Copy `doc->cellModel()->cells()` into a local `QVector<NotebookCell>`.
2. If the path changes, rebase each `ImageSpec::filePath` with
   `NotebookDocument::resolveImagePath()` / `makeStoredImagePath()`.
3. Pass the copy, title, `latexPreamble()`, and `exportOptions()` to
   `NotebookSerializer::saveToFile()`.
4. On success call `setFilePath()` and `setDirty(false)`.

**Open** (`WorkspaceManager::openNotebookFile`):

1. `NotebookSerializer::loadFromFile()` fills a `SerializedNotebook`.
2. Create a `NotebookDocument`, mark it untrusted with `requireLatexTrust()`, set the path,
   title, preamble, export options, and theme.
3. `doc->cellModel()->setCells(std::move(loaded.cells))` performs one model reset and assigns
   IDs to any cells that lacked them.
4. `clearUndoStack()`, `setDirty(false)`, then `refreshAllImageCells()` and
   `renderAllLatexCells()` rebuild runtime-only preview state.

`setCells()` emits `countChanged()` but not `cellsModified()`; this is why the load path must
explicitly reset dirty and undo state.

### 3.6 Export

`WorkspaceManager` snapshots `cellModel()->cells()` and resolves each plot's theme and size
before handing the vector to `NotebookExporter`. Rendered graphics are collected in
`NotebookExportAssets`, keyed by the same row indices. Export never mutates the live model;
the snapshot also keeps temporary preview assets alive if the tab closes mid-export.

### 3.7 Ownership and lifetimes

- `NotebookDocument` owns an ordered `std::vector<NotebookPage>` (`m_pages`), where each
  page owns a `std::unique_ptr<CellModel>`; `cellModel()` returns the active page's model.
  It also owns one `PageModel`, one `OutlineModel`, one `QUndoStack` (`m_undoStack`), one
  `MaximaSession`, one `GnuplotEngine`, one `LatexEngine`, and a shared `QTemporaryDir` for
  previews.
- `CellModel` owns its `QVector<NotebookCell>`, the ID→row hash, the bound-Math→Plot row
  hash, and the two edit handlers (which capture `NotebookDocument *this`).
- `QUndoStack` owns all pushed commands. Commands hold non-owning
  `NotebookDocument *` pointers and stable cell IDs; they must not outlive the document,
  which is guaranteed because the stack is a document member.
- `NotebookSerializer` and `NotebookExporter` own nothing; they take const references and
  copies.

---

## 4. Invariants and Rules

1. **Order is the data.** There is no order field. `rowCount()`, the vector index, the
   `cells` JSON array index, and export asset indices all refer to the same position.
2. **IDs are the stable handle.** QML focus, MCP `cell_id`, undo commands, and async engine
   results use `id`, not a row. IDs are UUIDs without braces. They are generated by
   `createDefaultCell()`, by `insertCell()` when empty, and by `setCells()` when empty.
   Duplicate IDs are not rejected: `rebuildIndices()` uses the last row for a duplicate ID
   in `m_idToRow`, so callers must supply unique IDs.
3. **Pointers into the model are short-lived.** `cells()` returns a reference to the
   internal vector; `cellAt()` / `mutableCellAt()` return pointers into it. Any insert,
   remove, move, `setCells()`, or vector growth invalidates them. Re-resolve with
   `indexOfId()` after structural changes.
4. **Direct mutation must notify.** Writing through `mutableCellAt()` does not emit
   `dataChanged`. Call `notifyCellChanged(row, roles)`, or the relevant
   `restore*`/`apply*Direct` helper, after the write. Structural changes must go through
   `insertCell`/`removeCell`/`moveCell`/`setCells` so `begin*`/`end*` signals stay balanced.
5. **Only one bound Plot cell is discoverable per Math cell.** `rebuildIndices()` records the
   first Plot cell for each `boundMathCellId`; `findBoundPlotRow()` and
   `extractMaximaPlotToCell()` therefore return the first one. Multiple bound Plot cells are
   not rejected, but only the first participates in `linkedPlotCellId`.
6. **Bound-plot invariant.** A Plot cell with a non-empty `boundMathCellId` must reference an
   existing Math cell. Deleting the Math cell clears the binding on its Plot cells, and
   `RemoveCellCommand` restores it on undo.
7. **Type-specific fields are conventional.** The model does not enforce that a Plot cell is
   the only one with a meaningful `plot`, or that a Math cell is the only one with output
   fields. QML and the exporters branch on `CellType`; engine handlers additionally check the
   type before writing runtime state.
8. **Plot normalization is centralized.** Live plot edits clamp samples, angles, and sizes,
   validate style strings, and mark `plotCustomFields`. Direct writes to `PlotSpec` (builder
   code, undo restore, deserialization) must apply equivalent validation themselves.
9. **Runtime fields are disposable.** `busy` flags, revisions, preview/SVG paths, generated
   scripts, and error strings can be cleared or recomputed at any time; they are never
   persisted. Only `NotebookCell` fields marked "Persisted" in §2.5 survive a save/load
   round-trip.
10. **Undo coverage.** Cell insertion, deletion, movement, input text, plot state, image
    state, image metadata, binding changes, output clearing, and page add/rename/move/remove/
    duplicate and cell-to-page moves are undoable. View mode, collapse state, engine output
    arrival, preview refresh, and switching the active page are not; they either emit
    `nonUndoableStateChanged()` or are treated as runtime state.
11. **At least one page always exists.** `removePage()` / `removePageDirect()` refuse to
    remove the last page; `loadPages()` with an empty page list creates `"Page 1"`.
12. **Page IDs are unique.** `loadPages()` generates a fresh UUID for an empty or duplicate
    page ID. `NotebookPage::cells` is a `unique_ptr`, so pages are moved, never copied.
13. **Cross-page plot bindings.** A Plot cell's `boundMathCellId` may reference a Math cell on
    another page. `CellModel::LinkedPlotCellIdRole` is resolved through the document-wide
    `findLinkedPlotCellId()`. Removing the source Math cell or its page detaches the binding
    while preserving the plot script; undo restores it.
14. **Active page index is derived.** Inserting or removing pages adjusts `activePageIndex`
    without changing the active page ID unless the active page itself is removed.

---

## 5. Verified Usage Example

### 5.1 C++ — direct model access

The following snippet is **adapted from the public API**; it is not an existing test. Its
call sequence is modeled on the add/move/remove sequences exercised by
`tests/tst_undo.cpp`, but it is standalone and uses only `CellModel`, so it needs no
`AppSettings`/KConfig setup.

```cpp
#include "app/CellModel.h"

#include <QCoreApplication>
#include <QModelIndex>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    CellModel model;

    // Append a Math cell; addCell() returns the new stable ID.
    const QString mathId = model.addCell(CellType::Math);

    // Insert a Markdown note at row 0. createDefaultCell() seeds editing=true
    // and returns a cell with a fresh UUID.
    NotebookCell note = CellModel::createDefaultCell(CellType::Markdown);
    const QString noteId = model.insertCell(note, 0);

    // Resolve by stable ID instead of holding a row.
    const int mathRow = model.indexOfId(mathId);          // 1
    const QModelIndex mathIndex = model.index(mathRow);

    const QString typeName =
        model.data(mathIndex, CellModel::TypeNameRole).toString();       // "math"
    const QString roleId =
        model.data(mathIndex, CellModel::IdRole).toString();             // == mathId

    // Move the Math cell to the top and remove the note again.
    const bool moved = model.moveCell(mathRow, 0);         // true
    const bool removed = model.removeCell(1);              // true (removes noteId)
    const int noteRow = model.rowOfId(noteId);             // -1

    return (typeName == QLatin1String("math")
            && roleId == mathId
            && moved
            && removed
            && noteRow == -1)
               ? 0
               : 1;
}
```

Notes:

- `model.index(row)` uses the inherited `QAbstractItemModel::index()`; no view is needed.
- The snippet writes no files and starts no engine, so it is safe to run headless.
- When using `AppSettings`/`NotebookDocument` in a test instead, isolate KConfig with
  `QStandardPaths::setTestModeEnabled(true)` as the existing suites do.

### 5.2 QML — reading roles in a delegate

Excerpted in shape from the `ListView` delegate in
[`../../src/qml/NotebookPage.qml`](../../src/qml/NotebookPage.qml) (§ "delegate: Item",
`required property` declarations). The model is the `NotebookDocument::cells` property.

```qml
ListView {
    model: document.cells          // CellModel*, exposed as `cells`

    delegate: Item {
        required property int index
        required property string cellId
        required property int cellType
        required property string cellInput
        required property bool cellCollapsed
        required property string cellSummary
        required property string cellTitle

        // Resolve a row again by stable ID, e.g. after rows were inserted:
        // document.cells.rowOfId(cellId)
    }
}
```

`cellType` is the integer from `CellType` (`0` = Math, `1` = Plot, `2` = Markdown,
`3` = LaTeX, `4` = Image); `NotebookPage.qml` uses those values to choose the card
component. Role names are listed in §2.7; `rowOfId()`, `getCellMap()`, `updateInput()`,
and `updatePlotField()` are the QML-callable model methods.

---

## 6. Source Map

| File | Symbols covered here |
| --- | --- |
| [`../../src/app/CellModel.h`](../../src/app/CellModel.h) | `CellType`, `ImageSpec`, `PlotSpec`, `NotebookExportOptions`, `NotebookCell`, `CellModel` roles and API |
| [`../../src/app/CellModel.cpp`](../../src/app/CellModel.cpp) | Role mapping, summary generation, ID indices, add/insert/remove/move, plot field normalization |
| [`../../src/app/UndoCommands.h`](../../src/app/UndoCommands.h) | Command classes, merge IDs, snapshot structs |
| [`../../src/app/UndoCommands.cpp`](../../src/app/UndoCommands.cpp) | Undo/redo behavior, merge windows, binding restore |
| [`../../src/app/NotebookDocument.h`](../../src/app/NotebookDocument.h) | Model ownership, model-facing API, signals |
| [`../../src/app/NotebookDocument.cpp`](../../src/app/NotebookDocument.cpp) | Undo handoff, add/remove/move commands, dirty tracking, async result lookup by ID |
| [`../../src/app/NotebookSerializer.h`](../../src/app/NotebookSerializer.h) / [`.cpp`](../../src/app/NotebookSerializer.cpp) | `SerializedNotebook`, `.smax` JSON mapping and defaults |
| [`../../src/app/NotebookExporter.h`](../../src/app/NotebookExporter.h) | `ExportAssetRef`, `NotebookExportAssets`, per-cell export entry points |
| [`../../src/app/WorkspaceManager.cpp`](../../src/app/WorkspaceManager.cpp) | Save/load snapshots and `setCells` usage |
| [`../../src/qml/NotebookPage.qml`](../../src/qml/NotebookPage.qml) | Role-name consumption, card selection by `cellType` |
| [`../../src/qml/CellDragHandle.qml`](../../src/qml/CellDragHandle.qml) | Drag reordering that calls `NotebookDocument::moveCellTo()` |
| [`../../tests/tst_undo.cpp`](../../tests/tst_undo.cpp) | Undo/redo, move, binding, and image-state coverage used to validate the above |
