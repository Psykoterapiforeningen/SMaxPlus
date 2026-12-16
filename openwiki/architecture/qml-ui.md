---
type: architecture
title: QML and Kirigami UI Layer
description: How SMaxPlus composes its Kirigami/QML interface, cell cards, dockable tool views, dialogs, guides, and QML tests over the C++ context objects.
tags: [architecture, qml, kirigami, ui]
verified:
  - by: openwiki/0.9.0
    at: 2026-12-16T10:12:01.383Z
sources:
  - id: openwiki-source-2e3cce1059d3d2606e2c535c
    resource: repo://src/app/AppSettings.cpp
  - id: openwiki-source-937e405ed9a616412fc10eb4
    resource: repo://src/qml/DockPanel.qml
  - id: openwiki-source-bd7f1c1f91fcd2abcd02b0fd
    resource: repo://src/qml/GuidePage.qml
  - id: openwiki-source-38af25effa1cea8600ff0f9a
    resource: repo://src/qml/Main.qml
  - id: openwiki-source-7c4bf204c26277221e847c44
    resource: repo://src/qml/MathCellCard.qml
  - id: openwiki-source-0aa96b7a250cc64f0b15b86f
    resource: repo://src/qml/NotebookPage.qml
  - id: openwiki-source-23f4faeb55be0bc48509a619
    resource: repo://src/qml/SettingsDialog.qml
  - id: openwiki-source-8de3b1579cde160a3f47ab93
    resource: repo://tests/QmlTestHelper.h
  - id: openwiki-source-b035233058b5595807f45f22
    resource: repo://tests/tst_qml_cells.cpp
  - id: openwiki-source-96af11dfd7acdc61452200f0
    resource: repo://tests/tst_qml_dockviews.cpp
generated: { by: "pi", at: "2026-12-16T10:12:01.383Z" }
---

# QML and Kirigami UI Layer

## Application shell

`src/qml/Main.qml` is the root `Kirigami.ApplicationWindow`. It binds the window title to `Workspace.currentDocument`, prefixing a bullet when the document is dirty, synchronizes Kirigami theme colors to the C++ backend (`Workspace.updateBreezeTheme`), opens recovery prompts at startup when `Workspace.recoveryEntries` is non-empty, and exposes helper functions for guide examples, scrolling, snippet insertion, saving, exporting, and unsaved-change prompts.

The header is deliberately implemented as an `ApplicationWindow.header` with two rows rather than a native `menuBar`: a slim `Controls.MenuBar` for File/Edit/Notebook/etc. actions and a `Controls.TabBar` for open notebooks (titles include the dirty bullet and close buttons). Window shortcuts are enabled only when no layer/dialog is open and a document exists, preventing conflicts with modal text entry.

Closing the window intercepts dirty documents: `onClosing` blocks the close and walks `Workspace.dirtyDocuments()` through save/discard/cancel prompts. Closing a single tab follows the same prompt queue. Clean shutdowns call `Workspace.finishRecovery()`.

The central workspace is a `Controls.SplitView` with a resizable/hideable left `DockPanel`, the center `NotebookPage`, and a right `DockPanel`. Split handle widths are persisted back to `AppSettings.leftPanelWidth`/`rightPanelWidth`; a floating drag layer and edge `DropArea`s support dragging dock tabs between panels.

## Dockable tool views

`DockPanel.qml` receives `panelSide`, ordered `viewIds`, `activeViewId`, the current document, inspector cell ID, and drag layer. It renders a tab strip from `AppSettings.visibleLeftPanelViews`/`visibleRightPanelViews`, tab hide buttons, and a `Loader` that maps `activeViewId` to one of six view components: `palette`, `outline`, `pages`, `inspector`, `symbols`, or `reference`.

Tabs use drag keys `smax-dock-tab`. Same-panel drops calculate a reorder insertion index; cross-panel drops move the view into the other panel; dropping onto a panel or its tab strip calls `AppSettings.moveViewToPanel(viewId, side, index)`. Since view membership/order/visibility live in `AppSettings`, the layout survives restarts and remains synchronized with menu actions that show/focus views. All known view IDs must remain consistent with `AppSettings::allKnownViews()`.

The docked views themselves are ordinary QML files:

- `PaletteView.qml` provides insertable atoms/macros/templates that call back into the notebook page.
- `OutlineView.qml` renders the flattened page/cell `OutlineModel`, supports collapsing pages, selecting cells, and moving cells to pages.
- `PagesView.qml` renders the `PageModel` with add/rename/duplicate/delete/move/select operations.
- `InspectorView.qml` edits the selected cell's plot/image properties and exposes plot navigation/rotation controls.
- `SymbolsView.qml` shows shared Maxima/Lua symbols, their origins, owners, and values, including live state.
- `ReferenceView.qml` searches Maxima documentation through `MaximaRef`.

## Notebook page and cell cards

`NotebookPage.qml` is a `Kirigami.ScrollablePage` whose `ListView` is bound to `document.cells`. Each delegate receives all exposed `CellModel` role values as required QML properties (input, outputs, plot state, image/latex/lua state, busy/outdated/collapsed state, title, summary, diagnostics) and a `Loader` chooses the card component by `cellType`:

- Math → `MathCellCard.qml`
- Plot → `PlotCellCard.qml`
- LaTeX → `LatexCellCard.qml`
- Image → `ImageCellCard.qml`
- Lua → `LuaCellCard.qml`
- Markdown → `MarkdownCellCard.qml`

Cards are thin views over `NotebookDocument`: actions call document methods such as `evaluateCell(row)`, `removeCell(row)`, `cells.updateInput(row, text)`, `cells.updatePlotField(row, "collapsed", ...)`, and `cells.setCollapsed(...)`. Because those methods route through the document's undo handlers, UI edits participate in undo/redo and dirty tracking. Cards also host shared subcomponents: `CellTitleEditor`, `CellDragHandle`, `CellPageMoveButton`, `PlotToolbar`, `PlotTraceOverlay`, and `SliderPanel` (shown above the cells when sliders are configured).

`insertCellOfType` maps toolbar/menu requests (`math`, `plot`, `markdown`, `latex`, `lua`, `image`) to document add methods, optionally appends, positions the list at the new row, and focuses its primary editor. `insertIntoActiveCell` handles template/example snippets from guides or the help viewer.

## Dialogs, guides, and settings

`SettingsDialog.qml` is a `Kirigami.Dialog` using `Kirigami.FormLayout` sections for application preferences: Maxima/Gnuplot/Lua tool paths, output defaults, appearance, editor/autocomplete options, formatting, Lua cell-file settings, and MCP server settings. It also hosts tool installation status/progress controls (`ToolInstaller`) and a directory chooser for Lua cell files. `NotebookConfigDialog.qml` holds per-notebook options (e.g. LaTeX trust and output defaults). `RecoveryDialog.qml` lists recoverable sessions and offers restore/discard actions.

`GuidePage.qml` is an in-app documentation/example browser with three tabs: the SMaxPlus guide (workflow, shortcuts, sliders), the Maxima guide (symbolic and numerical recipes), and the Gnuplot guide (2D/3D/parametric/polar examples). Example buttons call `Main.qml` helpers (`runExampleInNotebook`, `runPlotExampleInNotebook`) to insert cells into the active notebook and execute or render them. All user-facing strings use `i18n`/`i18nc` per project conventions.

## QML/C++ boundary and testing

Production QML imports `dk.insanitysmp.smaxplus 1.0` and receives C++ context objects (`AppSettings`, `Workspace`, `ToolInstaller`, `MaximaRef`, `McpServer`, `AboutData`) in `src/main.cpp`. QML talks to models through roles, invokable document/cell methods, signals, and properties rather than reaching into C++ storage.

`tests/QmlTestHelper.h` registers the same QML types (`MathFormulaItem`, `CellModel`, `PageModel`, `OutlineModel`, `NotebookDocument`), installs the localization domain and context properties, and loads either inline QML (`createFromQml`) or production resources (`createFromFile` against `SMAXPLUS_QML_URL`). It provides `hostInWindow`, recursive item lookup by text/accessible name/objectName, and key-event helpers. `tst_qml_cells` exercises individual production cards/subcomponents (math, plot including placeholder chips, markdown, latex, image, Lua, title editor, drag handle), while `tst_qml_dockviews` exercises `DockPanel` and all docked views, and `tst_plottoolbar` covers plot toolbar controls.
