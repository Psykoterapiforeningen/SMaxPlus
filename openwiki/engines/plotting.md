---
type: architecture
title: Gnuplot Plotting and Plot Interaction
description: Gnuplot script construction/restyling, Maxima plot capture and binding, async SVG and sync PNG/SVG export rendering, bounds and trace analysis, and interactive zoom/pan/rotate controls.
tags: [engine, gnuplot, plotting, svg, interaction]
verified:
  - by: openwiki/0.9.0
    at: 2026-12-16T10:12:01.383Z
sources:
  - id: openwiki-source-65e5ef343b84132880698fa3
    resource: repo://src/app/CellModel.h
  - id: openwiki-source-421e7c030f5b9b5ab2a8ad30
    resource: repo://src/app/NotebookDocument.cpp
  - id: openwiki-source-bd025641b2de0e205b3cf2d8
    resource: repo://src/engine/GnuplotEngine.cpp
  - id: openwiki-source-8180ca79a7f5acf71ef7242c
    resource: repo://src/engine/PlotTrace.cpp
  - id: openwiki-source-2d7f7b962f045f75b971d6ec
    resource: repo://src/engine/PlotTrace.h
  - id: openwiki-source-a3fa0bfd432ac39a934904da
    resource: repo://src/qml/PlotCellCard.qml
  - id: openwiki-source-5d17ee74e0b24fe4f4450fcb
    resource: repo://src/qml/PlotToolbar.qml
  - id: openwiki-source-44789cdad1c2a632688fd788
    resource: repo://src/qml/PlotTraceOverlay.qml
  - id: openwiki-source-1bbb00519d1db1a1d505608c
    resource: repo://tests/tst_gnuplotengine.cpp
  - id: openwiki-source-3e53d4b4f17b66777478d75b
    resource: repo://tests/tst_plottoolbar.cpp
generated: { by: "pi", at: "2026-12-16T10:12:01.383Z" }
---

# Gnuplot Plotting and Plot Interaction

## Plot data model

A plot is represented by `PlotSpec` in `src/app/CellModel.h`: mode (`plot2d`, `plot3d`, `parametric`, `polar`, `script`), expressions, optional title/x/y/z labels, numeric and expression range bounds (`xMin/xMax`, `yMin/yMax`, `tMin/tMax`, autoX/autoY), grid/legend/sample controls, 3D view angles, width/height, style and exportStyle (`auto`, `breeze`, `breeze_light`, `breeze_dark`, `gnuplot`), and raw Gnuplot script. Plot cells also store `plotSvgPath`, generated script, error/busy state, revision, collapsed state, resolved placeholder values, runtime `plotRenderedBounds`, and Maxima binding state (`boundMathCellId`, `boundAutoUpdate`, `boundPlotScript`, `plotCustomFields`). Math cells carry captured Maxima plot fields (`capturedPlotScript`, generated script, SVG path, error, revision) plus their override `PlotSpec`.

Maxima input is processed by `GnuplotEngine::parseMaximaPlot(maximaInput, rawMaximaGp)`. It parses the generated Maxima Gnuplot preamble/script for mode, title/labels, ranges, grid/legend, and 3D view, then parses the Maxima `plot2d`/`plot3d`/`contour_plot` call for expressions and domain options; `applyMaximaMetadataToCell` merges that metadata into a cell while preserving fields listed in `plotCustomFields` (e.g. user-edited title/labels, `xRange`/`yRange`, `viewRot`). `cleanMaximaRawScript` strips Maxima's header to a raw usable Gnuplot script.

## Script construction and restyling

`GnuplotEngine::buildScript(spec, theme, outputPath, format, width, height, resolvedPlaceholders, errorOut)` checks that all `${...}` placeholders have values (otherwise reports `Click Plot to evaluate ...`), emits a `reset` + terminal/output header, then mode-specific commands:

- `plot2d`: Cartesian `set xrange`, optional fixed `yrange`/autoscale, samples, grid/legend, `plot` clauses with curve titles.
- `plot3d`: `set isosamples 45, 45`, hidden3d/pm3d depth ordering, palette/view/xrange/yrange, `splot ... with pm3d`.
- `parametric`: `set parametric`, `trange`, paired x/y expressions.
- `polar`: `set polar`, `trange`, polar grid optional.
- `script`: inserts `spec.rawScript` verbatim after the terminal header and appends `unset output`.

Expressions are split at top level (`splitTopLevelExpressions`), validated (`validatePlotExpression` and `validatePlotRangeBound`), converted from Maxima syntax/powers to Gnuplot (`maximaExprToGnuplot`, `convertPowersToGnuplot`), and legend labels may be formatted via `MaximaSymbolFormatter`. Labels/elements are escaped with `escapeGnuplotString`. Breeze themes add a palette of seven line types, typography, border/tics colors and grid/zeroaxis styles; classic Gnuplot style keeps a readable white background. `resolveUseBreezeStyle`/`resolvePlotStyle`/`resolveThemeForStyle` implement `auto`, `breeze`, `breeze_light`, `breeze_dark`, and `gnuplot` resolution.

`restyleMaximaPlotScript(rawMaximaGp, theme, outputPath, format, width, height, overrideSpec)` reuses Maxima's captured Gnuplot script but replaces the terminal header and removes Maxima's version-specific border/terminal/output commands, maps the hardcoded blue/white colors to the theme accent/background, and optionally rewrites title/labels/grid/legend/x-y ranges/view from `overrideSpec` (stripping inline ranges from the plot command and using `set autoscale y` when appropriate). This lets user overrides and theme changes restyle a captured plot without re-running Maxima.

Placeholder handling is shared by structured and script plots: `extractPlotSpecPlaceholders` discovers `${...}` keys across expressions/ranges/labels/raw script; `hasMaximaPlaceholders`; `stripPlaceholderDelimiters`; and `substituteMaximaPlaceholders(text, resolvedValues, forExpression)` insert resolved values (expression vs text mode). Unresolved placeholders block rendering with an actionable error. Validation rejects dangerous/unsupported Gnuplot commands: `validatePlotExpression` allows only numeric expressions/plot keywords, while `validateGnuplotScript` whitelists terminal headers, settings, plot commands, inline data and bounded chars before execution.

## Maxima capture and binding workflow

`MaximaSession` captures the temporary Gnuplot script emitted by Maxima into `MaximaEvalResult::capturedPlotScript`, and `NotebookDocument` copies it onto the Math cell. If the Math cell has no linked Plot cell, the captured plot is restyled and rendered inline in the Math cell. If a bound Plot cell exists and `boundAutoUpdate` is on, the new script is copied to `boundPlotScript`, metadata is merged (preserving custom fields), and the plot is re-rendered.

`extractMaximaPlotToCell(mathRow)` creates a dedicated Plot cell linked to the Math cell (or syncs an existing one), with `boundAutoUpdate = true`, copied `PlotSpec`, custom fields, and metadata applied. The linked Plot cell retains undo/redo commands for edit/unbind (`unbindPlotCell` makes it independent), and can be re-synced on manual Plot/render (pulling the latest captured script if changed). If the linked Math cell has not produced a script, rendering reports "Run the linked Math cell before plotting."

Standalone Plot cells resolve `${...}` placeholders before rendering: values from the shared `SymbolRegistry` (Lua/Maxima symbols) are pre-resolved, Lua function calls are evaluated asynchronously, and remaining placeholders are evaluated in one batched Maxima call (`MaximaSession::buildBatchEvalExpression`) using unique separators. Pending placeholder groups are cancelled/superseded on new renders, and unresolved/failed placeholders surface in `plotError`. During batch resolution the cell is marked busy and `plotResolvedPlaceholders` caches successful values.

## Rendering, bounds, and trace analysis

`GnuplotEngine` renders scripts by spawning `gnuplot -d` and feeding the script on stdin. For async rendering (`renderScriptAsync`):

- Missing executable, non-absolute output path, inability to remove old output, or script validation failure emits `renderFinished` immediately with an error.
- A request ID is queued in `m_renderQueue`; at most two renders run concurrently, and each has a timeout (default 15 s, minimum 50 ms). `cancelRender` removes queued work or kills/retires active processes; processes are reaped asynchronously.
- Output paths are absolute and alternate between two files per cell (based on revision parity) so QML can keep showing the previous SVG while Gnuplot writes the new frame, including during continuous slider playback.
- Success requires normal exit and a nonempty output file. If `captureBounds` is requested, the engine appends a `print sprintf("SMAX_BOUNDS ...", GPVAL_X_MIN, GPVAL_X_MAX, GPVAL_Y_MIN, GPVAL_Y_MAX, GPVAL_TERM_*)` line to the same Gnuplot process; stderr is parsed by `parseRenderedBounds` into data bounds and terminal rectangle.
- For SVG output with valid terminal bounds, the file is read on a worker thread (max 8 MiB) and parsed into `PlotTrace`; the render slot remains occupied until analysis finishes so stale traces cannot replace newer plots. `renderFinished` carries path, script, error, bounds and trace.

`renderScriptSync(script, outputPath, errorOut)` is used by export: it validates the script, runs Gnuplot, waits for start/completion with the render timeout, kills on timeout, checks exit code and output existence. Export builds the script with width/height scaled ×2 for PNG and ×1 for SVG (`PlotExport::render`), either from `PlotSpec` or by restyling a captured Maxima/bound script. Preview output lives in a shared `QTemporaryDir`; export writes directly to the caller-chosen path.

`PlotTrace::fromSvg(svg, bounds, terminal)` parses Gnuplot's SVG `gnuplot_plot_*` path groups into piecewise-linear curves in normalized SVG coordinates, maps them to data coordinates using the actual axis terminal rectangle, and detects up to 128 markers: roots (zero crossings/tangent roots on the zero line), local maxima/minima, and curve intersections (bounded merge budget). `at(u, v)` returns the interpolated curve point nearest the cursor within the axis area. `NotebookDocument` stores traces only for successful `plot2d` renders and exposes `plotMarkers(cellId)` / `tracePlot(cellId, u, v)` to QML.

## Interactive controls and invariants

`PlotCellCard` embeds `PlotToolbar` above the rendered SVG. `PlotToolbar` is a responsive two-group toolbar: `leadingContent` and `trailingContent` components stay on one row when they fit, otherwise the trailing group wraps below and the implicit height grows. The plot card exposes Plot, Script preview toggle, SVG/PNG export, and a collapsible rendered area; the SVG image is loaded asynchronously with a debounced `sourceSize` and a cache-busting `plotRevision`, and `PlotTraceOverlay` renders hover markers and a cursor readout in the painted image rectangle (excluding letterboxing).

`PlotTraceOverlay` uses `HoverHandler`, highlights the closest marker within 10 px or falls back to `document.tracePlot` interpolation, labels roots/intersections/maxima/minima, and shows `x ≈ ... y ≈ ...` with five significant digits.

Navigation actions call `NotebookDocument`:

- `zoomPlotCell(row, factor)` requires valid `plotRenderedBounds`/range metadata (otherwise asks the user to evaluate the range first), scales x range around center, sets `autoX=false` and records custom `xRange`; scales fixed y range similarly if `!autoY`.
- `panPlotCell(row, dxFraction, dyFraction)` shifts ranges by fractions of current spans and marks them custom; same rendered-bounds precondition.
- `rotatePlot3D(row, dRotX, dRotZ)` adjusts view angles, clamps rotX to [5, 175], wraps rotZ into [0, 360), and marks `viewRot` custom.
- `resetPlotView(row)` resets standalone ranges to defaults; for captured/bound Maxima plots it removes custom `xRange`, `yRange`, `viewRot` and re-applies metadata from the source script.
- All navigation changes go through undoable `EditPlotStateCommand`s and trigger re-render; script-mode plots disable zoom/pan/reset buttons in QML.

## Tests

`tst_gnuplotengine` covers power/constant conversion, top-level expression splitting, 2D/3D themed scripts, Maxima script restyling and overrides, parse metadata/ranges/symbols, rejecting unsupported render input, not reusing stale output, live Gnuplot rendering (skipped when gnuplot is missing), async start-failure single emission, bounded preview queue, timeout/supersede/destructor cleanup, inline data/high resolution, placeholder helpers, parametric/polar/script modes, and escape/clean/cancel helpers. `tst_plottoolbar` is a QML test of responsive toolbar layout, height/width/spacing and wrapping behavior.
