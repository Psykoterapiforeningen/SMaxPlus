---
type: architecture
title: Notebook, Pages, Cells, and Undo Model
description: The document-owned in-memory model for pages, cells, shared symbols, sliders, linked plots, and undo/redo invariants.
tags: [architecture, model, pages, cells, undo, symbols]
verified:
  - by: openwiki/0.9.0
    at: 2026-12-16T10:12:01.383Z
sources:
  - id: openwiki-source-65e5ef343b84132880698fa3
    resource: repo://src/app/CellModel.h
  - id: openwiki-source-421e7c030f5b9b5ab2a8ad30
    resource: repo://src/app/NotebookDocument.cpp
  - id: openwiki-source-301393b2c6e271ff4c5c806e
    resource: repo://src/app/NotebookDocument.h
  - id: openwiki-source-3d5781ec072d8986ca51172e
    resource: repo://src/app/OutlineModel.h
  - id: openwiki-source-907b0f896d6c18c8b42816a0
    resource: repo://src/app/PageModel.h
  - id: openwiki-source-aef58abcf9dbbd2f98d22e96
    resource: repo://src/app/SliderSettings.cpp
  - id: openwiki-source-0b7da98f1fbe8733688a1908
    resource: repo://src/app/SymbolRegistry.cpp
  - id: openwiki-source-97c141aa7dc5a3a14b3467ed
    resource: repo://src/app/SymbolRegistry.h
  - id: openwiki-source-ecea37e85e39d6dada0102fe
    resource: repo://src/app/UndoCommands.h
  - id: openwiki-source-2ca39e67cf82c7d81f2836b7
    resource: repo://tests/tst_cellmodel.cpp
  - id: openwiki-source-78e755df92ff9cc68212387f
    resource: repo://tests/tst_pages.cpp
  - id: openwiki-source-f55c88c58c2de0fcce8b1aa0
    resource: repo://tests/tst_symbolregistry.cpp
  - id: openwiki-source-a98fe6a716a79eca50703fd1
    resource: repo://tests/tst_undo.cpp
generated: { by: "pi", at: "2026-12-16T10:12:01.383Z" }
---

# Notebook, Pages, Cells, and Undo Model

## Ownership and core entities

A `NotebookDocument` is the per-tab coordinator and owner of all notebook state. It holds a vector of `NotebookPage` objects, each with a stable page ID, title, outline-collapse flag, and a `std::unique_ptr<CellModel>`. The document also owns a `PageModel`, an `OutlineModel`, a `SymbolRegistry`, slider settings, an undo stack, and the runtime engine sessions.

`CellModel` is a `QAbstractListModel` over `NotebookCell` values. Each cell has a stable `id`, a `CellType` (`Math`, `Plot`, `Markdown`, `Latex`, `Image`, or `Lua`), common fields such as input, title, execution count, busy/outdated flags, and type-specific state (`PlotSpec`, `ImageSpec`, outputs, diagnostics, runtime paths and revisions). Runtime-only fields such as preview paths, resolved placeholders, rendered bounds, and Lua diagnostics are not part of the persisted schema.

`PageModel` is a lightweight projection of the document's pages for the Pages dock: stable page ID, title, cell count, active state, outline collapse state, and page index. `OutlineModel` is a flattened page/cell list for the Outline dock; page headers are always present and cells appear underneath only while the page is expanded. Both models expose `rowOf...` lookup helpers and are updated by the document as pages and cells mutate.

## Pages and cell identity

Pages are addressed both by index and by stable ID. Lookups such as `findCellById`, `findCellConstById`, `pageIdOfCell`, `cellModelForPageId`, and `findLinkedPlotCellId` resolve across all pages. Cell operations are routed through `CellModel`, while page operations (`addPage`, `renamePageById`, `removePage`, `movePage`, `duplicatePage`, `moveCellToPage`) and their undo commands live in the document layer.

The model enforces a default-page invariant: a notebook always has at least one page, and removing the last page is rejected. Duplicating a page clones cells and remaps cross-page plot bindings to the clones. Deleting a page detaches bound plots that would otherwise reference removed math cells. Switching the active page changes presentation state and does not mark the notebook dirty or push an undo entry.

## Undo, dirty state, and coalescing

`NotebookDocument` owns a `QUndoStack` with an undo limit of 200 commands. Every structural and editable action is expressed as a `QUndoCommand` subclass in `UndoCommands.h`: cell insert/remove/move, input/title edits, plot-state edits, image edits and metadata, page add/remove/rename/move, and cross-page cell movement.

`CellModel` does not push commands itself. The document installs callback handlers via `setUndoHandlers` and a cross-page linked-plot resolver via `setLinkedPlotResolver`. QML calls such as `updateInput`, `updateTitle`, and `updatePlotField` are routed through these handlers into undo commands, while direct methods (`applyInputDirect`, `applyTitleDirect`, `applyPlotFieldDirect`, restore helpers) are used by command redo/undo implementations.

Dirty state tracks the undo stack's clean state: `QUndoStack::cleanChanged` updates `dirty`, and explicit non-undoable metadata edits call `resetClean()` so undoing later cannot falsely make the document clean. Text, title, plot, and image-metadata commands implement `mergeWith` to coalesce consecutive edits; `beginUndoMacro`/`endUndoMacro` group multi-step operations. Undoing an edit on a cell that is not on the active page activates that cell's page first so the result is visible.

## Shared symbols and Lua/Maxima interoperability

`SymbolRegistry` is document-owned and stores symbol writes grouped by owning cell. Each write records its origin (`Maxima` or `Lua`), value, owner cell ID, monotonically increasing revision, and flags for Lua strings and Lua function expressions. The active value for a name is always the write with the highest revision (with a deterministic owner-ID tie-break), so removing or re-evaluating a cell reveals the next-most-recent remaining writer instead of erasing the name.

`replaceSymbolsForCell` stages a cell's complete write set and only allocates new revisions when a value/origin/flag actually changes; unchanged current-owner entries keep their revision. Snapshots and restore operations let undo restore the symbols a deleted Lua cell or page owned. `substituteMathPlaceholders` resolves `${name}` placeholders for Math/Plot inputs, formats entries for Maxima or Gnuplot, parses `${f(args)}` calls that must run in Lua, and returns referenced symbols and pending Lua calls.

## Sliders and dependent recalculation

`SliderSettings` holds `VariableSlider` definitions and an `autoRecalculate` flag. A slider validates its identifier against Maxima keywords, finite/bounded range, positive step not exceeding the range, and playback speed 1–30. Values snap to step multiples with boundary clamping and decimal-noise cleanup; configuration caps the document at 64 sliders.

Binds are injected through a Maxima `block([name:value,...], eval_string(...))` wrapper so the override is dynamically scoped, reaches previously defined functions, and restores prior values when the slider is removed. `dependentCells` conservatively scans Math and Plot cells for statements that depend on changed symbols, respects function parameters as locals, propagates assignments, and includes bound plot cells whose math cell is affected.

## Focused tests

- `tst_cellmodel` covers defaults for all cell types, roles/setData, index integrity across insert/remove/move, plot field validation, summaries, restore helpers, and undo-handler delegation.
- `tst_notebookdocument` covers placeholder substitution, Lua syntax/spacing flows, Lua cell files, shared-symbol publication and reclamation, sequential evaluation, plot placeholders, image helpers, LaTeX operations, and undo-stack helpers.
- `tst_pages` covers the default-page invariant, page model/outline updates, rename validation, duplicate remapping, move/remove undo, cross-page plot detach/resolution, and shared Maxima sessions.
- `tst_undo` verifies symbol restoration on cell/page deletion, structural redo snapshots, coalescing, clean/dirty synchronization, non-undoable metadata staying dirty, and runtime flags reset after undo.
- `tst_symbolregistry` covers identifier validation, fallback behavior across writers, snapshots/restore, deterministic descriptions, function symbols/calls, and placeholder substitution.
