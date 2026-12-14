# Gnuplot Rendering Engine (`GnuplotEngine`)

This document describes the Gnuplot subsystem in `src/engine/`: the `GnuplotEngine` class,
the `GnuplotTheme`/`MaximaPlotMetadata` value types, the `PlotSpec` fields the engine
consumes, style resolution, script generation for all five plot modes, validation of
render input, parsing/restyling of Maxima-generated `.gp` files, and how rendering is
scheduled and reported.

For term definitions — **Plot cell**, **PlotSpec**, **plot mode**, **plot style**, **editor
style**, **export style**, **captured plot**, **bound plot**, **effective style** — see the
[Glossary](../GLOSSARY.md). For the complete `PlotSpec`/`NotebookCell` layout and undo model
see [DATA_MODEL.md](DATA_MODEL.md); this document only lists the `PlotSpec` fields the
Gnuplot engine actually reads. For how Maxima produces the captured `.gp` script see
[MAXIMA_ENGINE.md](MAXIMA_ENGINE.md) ([§3.9](MAXIMA_ENGINE.md#39-inline-plot-capture)); for
report and single-plot export see [EXPORT.md](EXPORT.md); for the subsystem overview see
[ARCHITECTURE.md](ARCHITECTURE.md#45-gnuplot-rendering-engine-gnuplotengine).

Authoritative sources:

- [`src/engine/GnuplotEngine.h`](../../src/engine/GnuplotEngine.h) — `GnuplotTheme`,
  `MaximaPlotMetadata`, the `GnuplotEngine` class.
- [`src/engine/GnuplotEngine.cpp`](../../src/engine/GnuplotEngine.cpp) — theme resolution,
  script builders, parsers, validators, and the `QProcess` runner.
- [`src/app/CellModel.h`](../../src/app/CellModel.h) — `PlotSpec` (engine input) and the
  `NotebookCell` state the engine results are written into.
- [`src/app/NotebookDocument.h`](../../src/app/NotebookDocument.h) /
  [`src/app/NotebookDocument.cpp`](../../src/app/NotebookDocument.cpp) — `PlotExport`, the
  owning engine instance, style/size resolution, temp output paths, and result handling.
- [`src/app/AppSettings.h`](../../src/app/AppSettings.h) /
  [`src/app/AppSettings.cpp`](../../src/app/AppSettings.cpp) — plot defaults, executable
  resolution, symbol-formatting switch.
- [`src/math/MaximaSymbolFormatter.h`](../../src/math/MaximaSymbolFormatter.h) /
  [`src/math/MaximaSymbolFormatter.cpp`](../../src/math/MaximaSymbolFormatter.cpp) — label and
  script string formatting.
- [`tests/tst_gnuplotengine.cpp`](../../tests/tst_gnuplotengine.cpp) — verified behavior for
  every static helper and live rendering.

`GnuplotEngine.cpp` compiles into the `smaxplus_core` static library
([`../../CMakeLists.txt`](../../CMakeLists.txt), `add_library(smaxplus_core ...)`), which is
linked by the `smaxplus` executable and the QtTest targets. The class is **not** registered
with QML and has no command-line options; all configuration goes through its setters or
`AppSettings`.

---

## 1. Purpose & Responsibility

`GnuplotEngine` is the only class in the codebase that builds and runs Gnuplot scripts. It is
a `QObject` because it owns asynchronous `QProcess` jobs, but it owns no notebook data and no
files other than the processes it launches.

Its responsibilities are:

1. **Resolve a plot theme.** Map the four explicit style IDs (`breeze`, `breeze_light`,
   `breeze_dark`, `gnuplot`) plus the `auto` sentinel to a concrete `GnuplotTheme` with
   background, foreground, grid, accent, font, and symbol-formatting settings.
2. **Build complete Gnuplot scripts** from a `PlotSpec` for five modes: `plot2d`, `plot3d`,
   `parametric`, `polar`, and `script`. The generated script always includes the terminal
   type, output path, and encoding preamble; SMaxPlus — not the user script — controls the
   terminal and output path.
3. **Consume Maxima's generated `.gp` files.** Parse the Maxima `plot2d`/`plot3d` call and
   the generated Gnuplot header into `MaximaPlotMetadata`, keep a cleaned raw script
   fallback, and restyle Maxima's output for the resolved theme.
4. **Validate every script before it reaches the interpreter.** Only numeric expressions,
   inline numeric data, and a whitelist of plot/styling commands are accepted. This applies
   to user-authored `script` plots and to scripts captured from Maxima or loaded from a
   notebook.
5. **Render asynchronously (UI preview) or synchronously (export).** Async renders emit
   `renderFinished`; sync renders return a success flag plus an error string.

What it does **not** do:

- It does not own `PlotSpec`, `NotebookCell`, or the UI. `NotebookDocument` supplies the
  spec and theme, chooses output paths, and stores the result in cell roles.
- It does not create or clean temporary directories. `NotebookDocument` owns a shared
  `QTemporaryDir` and names the preview files.
- It does not decide the editor/export style or pixel size; `NotebookDocument` resolves
  `PlotSpec::style`/`exportStyle` and `PlotSpec::width`/`height` before calling it.
- It does not run Maxima, parse Maxima output, or capture `.gp` scripts; that is
  [`MaximaSession`](MAXIMA_ENGINE.md), and `NotebookDocument` hands the captured text here.

---

## 2. Public API

### 2.1 `GnuplotEngine` (class declaration)

Declared in [`src/engine/GnuplotEngine.h`](../../src/engine/GnuplotEngine.h). Exact public
surface:

```cpp
class GnuplotEngine : public QObject
{
    Q_OBJECT

public:
    explicit GnuplotEngine(QObject *parent = nullptr);
    ~GnuplotEngine() override;

    void setGnuplotExecutable(const QString &path);
    QString gnuplotExecutable() const;

    void setRenderTimeoutMs(int timeoutMs);
    int renderTimeoutMs() const;

    static bool resolveUseBreezeStyle(const QString &plotStyle, bool appDefaultBreeze);
    static QString resolvePlotStyle(const QString &plotStyle, const QString &appDefaultStyle);
    static GnuplotTheme breezeLightTheme(const QColor &accentColor = QColor(QStringLiteral("#3daee9")));
    static GnuplotTheme breezeDarkTheme(const QColor &accentColor = QColor(QStringLiteral("#3daee9")));
    static GnuplotTheme resolveThemeForStyle(const QString &effectiveStyle,
                                             const GnuplotTheme &desktopBreezeTheme);
    static QString convertPowersToGnuplot(const QString &expr);
    static QString maximaExprToGnuplot(const QString &maximaExpr);
    static QStringList extractMaximaPlaceholders(const QString &text);
    static QStringList extractPlotSpecPlaceholders(const PlotSpec &spec);
    static bool hasMaximaPlaceholders(const PlotSpec &spec);
    static QString stripPlaceholderDelimiters(const QString &text, bool groupExpressions = false);
    static QString substituteMaximaPlaceholders(const QString &text,
                                                const QHash<QString, QString> &resolvedValues,
                                                bool forExpression);
    static QString validatePlotExpression(const QString &expr);
    static QString validatePlotRangeBound(const QString &expr);
    static QStringList splitTopLevelExpressions(const QString &exprList);
    static QString escapeGnuplotString(const QString &text);
    static MaximaPlotMetadata parseMaximaPlot(const QString &maximaInput, const QString &rawMaximaGp);
    static QString cleanMaximaRawScript(const QString &rawMaximaGp);

    static QString buildScript(const PlotSpec &spec,
                               const GnuplotTheme &theme,
                               const QString &outputPath,
                               const QString &format = QStringLiteral("svg"),
                               int width = 760,
                               int height = 440,
                               const QHash<QString, QString> &resolvedPlaceholders = {},
                               QString *errorOut = nullptr);

    static QString restyleMaximaPlotScript(const QString &rawMaximaGp,
                                           const GnuplotTheme &theme,
                                           const QString &outputPath,
                                           const QString &format = QStringLiteral("svg"),
                                           int width = 760,
                                           int height = 440,
                                           const PlotSpec *overrideSpec = nullptr);

    void cancelRender(const QString &requestId);
    void renderScriptAsync(const QString &requestId,
                           const QString &script,
                           const QString &outputPath,
                           bool captureBounds = false);

    bool renderScriptSync(const QString &script,
                          const QString &outputPath,
                          QString *errorOut = nullptr);

Q_SIGNALS:
    void renderFinished(const QString &requestId,
                        const QString &outputPath,
                        const QString &script,
                        const QString &errorMessage,
                        const QRectF &bounds = {},
                        const PlotTrace &trace = {});

private:
    static QString buildTerminalHeader(const GnuplotTheme &theme,
                                       const QString &outputPath,
                                       const QString &format,
                                       int width,
                                       int height);

    QString m_executable;
    int m_renderTimeoutMs = 15000;
    QHash<QString, QProcess *> m_activeProcesses;
};
```

### 2.2 Method reference

| Member | Kind | Parameters / defaults | Returns | Behavior |
| --- | --- | --- | --- | --- |
| `GnuplotEngine(QObject *parent = nullptr)` | ctor | `parent` | — | Initializes `m_executable` with `QStandardPaths::findExecutable("gnuplot")` (may be empty). `NotebookDocument` later overrides it from `AppSettings`. |
| `~GnuplotEngine()` | dtor | — | — | Reaps every active process (hash first, then any `QProcess` children) with a synchronous kill/wait; no signals are emitted. |
| `setGnuplotExecutable(const QString &path)` | instance | absolute path or executable name | — | Stores the path used by both render methods. No existence check here. |
| `gnuplotExecutable() const` | instance | — | `QString` | Current executable string. |
| `setRenderTimeoutMs(int timeoutMs)` | instance | timeout in ms | — | Stores `qMax(50, timeoutMs)`; no upper clamp. Default `15000`. |
| `renderTimeoutMs() const` | instance | — | `int` | Current timeout. |
| `resolveUseBreezeStyle(plotStyle, appDefaultBreeze)` | static | style ID, fallback flag | `bool` | `true` for the three Breeze IDs; `false` for `gnuplot`; otherwise returns `appDefaultBreeze`. Only the test suite calls this; production code uses `resolvePlotStyle()` + `resolveThemeForStyle()`. |
| `resolvePlotStyle(plotStyle, appDefaultStyle)` | static | plot style, app default | `QString` | Returns an explicit style unchanged; otherwise returns the app default when it is `breeze`/`breeze_light`/`breeze_dark`; otherwise `"gnuplot"`. See §3.2. |
| `breezeLightTheme(accentColor = #3daee9)` | static | accent color | `GnuplotTheme` | Fixed light palette (see §2.3). |
| `breezeDarkTheme(accentColor = #3daee9)` | static | accent color | `GnuplotTheme` | Fixed dark palette (see §2.3). |
| `resolveThemeForStyle(effectiveStyle, desktopBreezeTheme)` | static | resolved style ID, desktop theme | `GnuplotTheme` | Produces the concrete theme used to build a script. See §3.3. |
| `convertPowersToGnuplot(expr)` | static | expression text | `QString` | `^` → `**`, `%pi` → `pi`, `%e` → `exp(1)` outside quotes. See §7.1. |
| `splitTopLevelExpressions(exprList)` | static | comma-separated list | `QStringList` | Splits on commas at bracket/paren depth 0, ignoring quoted commas. See §7.2. |
| `escapeGnuplotString(text)` | static | text | `QString` | Escapes `\` → `\\`, `"` → `\"`, newline → `\n` for embedding in a Gnuplot double-quoted string. |
| `parseMaximaPlot(maximaInput, rawMaximaGp)` | static | Maxima input, generated `.gp` | `MaximaPlotMetadata` | Extracts mode, expressions, labels, ranges, grid/legend, 3D view. See §5.1. |
| `cleanMaximaRawScript(rawMaximaGp)` | static | generated `.gp` | `QString` | Removes Maxima terminal/output/background commands for use as `PlotSpec::rawScript`. See §5.2. |
| `buildScript(spec, theme, outputPath, format = "svg", width = 760, height = 440, resolvedPlaceholders = {}, errorOut = nullptr)` | static | see signature | `QString` | Full script for `plot2d`/`plot3d`/`parametric`/`polar`/`script`; returns an empty string when the structured expressions are invalid. See §4. |
| `restyleMaximaPlotScript(rawMaximaGp, theme, outputPath, format = "svg", width = 760, height = 440, overrideSpec = nullptr)` | static | see signature | `QString` | Rewrites a Maxima `.gp` script with the resolved preamble/theme and optional `PlotSpec` overrides while preserving sampled inline data. See §5.3. |
| `cancelRender(requestId)` | instance | request ID | — | Removes and asynchronously kills the process for that ID. Emits **no** `renderFinished`. |
| `renderScriptAsync(requestId, script, outputPath, captureBounds = false)` | instance | request ID, script, absolute output path | — | Validates, starts `gnuplot`, writes the script to stdin, and emits `renderFinished` exactly once. See §8.1. |
| `renderScriptSync(script, outputPath, errorOut = nullptr)` | instance | script, absolute output path, error sink | `bool` | Blocking render for export. See §8.2. |
| `renderFinished(requestId, outputPath, script, errorMessage, bounds = {}, trace = {})` | signal | — | — | Successful previews return the output path and optional plot geometry. Failures return an empty path and an error message. The signal includes the submitted script. |

Note: `buildTerminalHeader()` is private; it is described in §4.1 because its output is part
of the observable script contract.

### 2.3 `GnuplotTheme`

A plain value struct (no `operator==`) declared in
[`src/engine/GnuplotEngine.h`](../../src/engine/GnuplotEngine.h).

| Field | Type | Default | Meaning |
| --- | --- | --- | --- |
| `background` | `QColor` | `#fcfcfc` | Canvas background for Breeze scripts; also substituted for Maxima's hardcoded `rgb "#ffffff"` when restyling. |
| `foreground` | `QColor` | `#232629` | Borders, tics, key text, and `tc rgb` label color in Breeze scripts. |
| `gridColor` | `QColor` | `#bdc3c7` | Grid/zero-axis style line `101` and legend box border. |
| `accentColor` | `QColor` | `#3daee9` | Replaces series color 1 and Maxima's `rgb "#0000ff"`. |
| `fontFamily` | `QString` | `"Noto Sans"` | Font family used only in the Breeze terminal line; no application code changes it (verified: only `resolveThemeForStyle()` copies it between themes). |
| `fontSize` | `int` | `10` | Font size in the Breeze terminal line. |
| `useBreezeStyle` | `bool` | `true` | `true`: Breeze preamble with theme colors, linetypes, and `tc` suffixes. `false`: Classic Gnuplot styling on a white canvas. |
| `formatSymbols` | `bool` | `true` | When `true`, labels/titles and script strings pass through `MaximaSymbolFormatter`. `NotebookDocument` overwrites this from `AppSettings::formatMaximaSymbols()`. |

`breezeLightTheme()` and `breezeDarkTheme()` build a fresh theme and set only the colors and
`useBreezeStyle = true`; `fontFamily`, `fontSize`, and `formatSymbols` keep the struct
defaults above. If the supplied accent is invalid, both fall back to `#3daee9`.

| Factory | `background` | `foreground` | `gridColor` | `accentColor` |
| --- | --- | --- | --- | --- |
| `GnuplotTheme{}` (default) | `#fcfcfc` | `#232629` | `#bdc3c7` | `#3daee9` |
| `breezeLightTheme(a)` | `#fcfcfc` | `#232629` | `#bdc3c7` | `a` or `#3daee9` |
| `breezeDarkTheme(a)` | `#232629` | `#eff0f1` | `#4d5257` | `a` or `#3daee9` |

### 2.4 `MaximaPlotMetadata`

A plain value struct describing a Maxima-generated plot. It is produced only by
`parseMaximaPlot()` and consumed by `NotebookDocument::applyMaximaMetadataToCell()` and
`extractMaximaPlotToCell()`.

| Field | Type | Default | Meaning |
| --- | --- | --- | --- |
| `mode` | `QString` | `"plot2d"` | Set to `"plot2d"`, `"plot3d"`, or `"parametric"` by the parser. |
| `expressions` | `QString` | empty | Structured comma-separated expressions with domain variables renamed to `x`/`y`/`t`; empty when the plot is not structured (discrete, contour, implicit, 3-argument `plot3d` list). |
| `hasStructuredExpressions` | `bool` | `false` | `true` only when `expressions` can be rebuilt by `buildScript()`. |
| `title` | `QString` | empty | `set title "..."` from the `.gp` preamble. |
| `xLabel` / `yLabel` / `zLabel` | `QString` | empty | `set xlabel`/`ylabel`/`zlabel` from the `.gp` preamble. |
| `xMin` / `xMax` | `double` | `-10.0` / `10.0` | X range; `hasXRange` says whether it was found. |
| `yMin` / `yMax` | `double` | `-2.0` / `2.0` | Y range; `hasYRange` says whether it was found. |
| `tMin` / `tMax` | `double` | `0.0` / `6.28318530718` | Parameter range; `hasTRange` says whether it was found. |
| `hasXRange` / `hasYRange` / `hasTRange` | `bool` | `false` | Range-presence flags. |
| `showGrid` | `bool` | `false` | Last `set grid`/`unset grid` before the plot command. |
| `showLegend` | `bool` | `false` | `true` only when the plot command carries a `title` and no `unset key` was seen. |
| `viewRotX` / `viewRotZ` | `double` | `60.0` / `30.0` | From `set view rotX, rotZ`. |

> **Stale header comment (verified).** The comment on `MaximaPlotMetadata::mode`
> (`// plot2d, plot3d, parametric, script`) does not match the implementation:
> `parseMaximaPlot()` never assigns `"script"` and never assigns `"polar"`; it assigns only
> `plot2d`, `plot3d`, and `parametric`. `polar` and `script` are `PlotSpec` modes handled by
> `buildScript()`, not metadata modes.
> [NEEDS REVIEW: confirm whether captured Maxima polar plots are expected to populate `MaximaPlotMetadata::mode == "polar"`; the parser currently does not detect them.]

### 2.5 `PlotSpec` fields consumed by the engine

`PlotSpec` is declared in [`src/app/CellModel.h`](../../src/app/CellModel.h); the full field
table and serialization live in [DATA_MODEL.md](DATA_MODEL.md#24-plotspec) and
[PERSISTENCE.md](PERSISTENCE.md#37-plotspec-object-all-keys). The Gnuplot engine reads only
the following fields.

| Field | Default | Read by `buildScript()` | Read by `restyleMaximaPlotScript()` | Notes |
| --- | --- | --- | --- | --- |
| `mode` | `"plot2d"` | Yes | No | Selects the script branch. Any value other than `plot3d`, `parametric`, `polar`, or `script` takes the 2D Cartesian branch. |
| `expressions` | `"sin(x), cos(x)"` | Yes | Yes | Structured expressions; split with `splitTopLevelExpressions()`. In `restyle` only used to title a formerly `notitle` curve when enabling the legend. |
| `rawScript` | empty | Yes (`script` mode only) | No | Raw user Gnuplot script. |
| `title` | empty | Yes | Yes (override only) | Omitted when trimmed-empty. |
| `xLabel` / `yLabel` | `"x"` / `"y"` | Yes | Yes (override only) | Omitted when trimmed-empty. |
| `zLabel` | `"z"` | Yes (`plot3d` only) | Yes (`splot` override only) | |
| `xMin` / `xMax` | `-10.0` / `10.0` | Yes | Yes (override only) | `restyle` writes `set xrange` only when `!autoX && xMin < xMax`. |
| `yMin` / `yMax` | `-2.0` / `2.0` | Yes when `!autoY` | Yes (override only) | `restyle` writes `set yrange` only when `!autoY && yMin < yMax`; otherwise emits `set autoscale y` for non-3D plots. |
| `tMin` / `tMax` | `0.0` / `6.28318530718` | Yes (`parametric`/`polar`) | No | |
| `xMinExpr` / `xMaxExpr`, `yMinExpr` / `yMaxExpr`, `tMinExpr` / `tMaxExpr` | empty | Active ranges only | No | Nonempty expressions take precedence over numeric bounds. |
| `autoY` | `true` | Yes | Yes | In `buildScript`, `true` omits `set yrange` (2D) or reuses the x range (3D). |
| `autoX` | `false` | **No** | Yes | Only `restyle` consults it. |
| `showGrid` / `showLegend` | `true` / `true` | Yes | Yes (override only) | |
| `samples` | `1000` | Yes | No | Clamped to `30..20000` by `qBound`. |
| `viewRotX` / `viewRotZ` | `60.0` / `30.0` | Yes (`plot3d`) | Yes (`splot` override only) | |
| `width` / `height` | `0` / `0` | **No** | Only as a filter | `restyle` drops Maxima's `set size ratio` when either is non-zero; the actual size comes from the `width`/`height` arguments supplied by the caller. |
| `style` / `exportStyle` | `"auto"` | **No** | **No** | Resolved by `NotebookDocument` before a theme is passed in. |

`buildScript()` ignores `autoX`, `width`, `height`, `style`, and `exportStyle`; `PlotExport`
and `NotebookDocument` supply the resolved theme and pixel size separately. See §10.

### 2.6 `PlotExport` (export bridge)

Declared in [`src/app/NotebookDocument.h`](../../src/app/NotebookDocument.h):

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
```

`PlotExport::render()` is the only production caller of `renderScriptSync()`:

- `format == "png"` scales `baseSize` by 2; every other format uses 1×.
- An empty `maximaScript` selects `GnuplotEngine::buildScript()`; a non-empty one selects
  `restyleMaximaPlotScript()` with `&spec` as the override.
- It returns the result of `renderScriptSync()`.

`NotebookDocument::plotExport(row)` snapshots `PlotSpec`, the captured/bound Maxima script,
the export theme (`resolvedThemeForPlotExport()`), and the resolved size. The full export
pipeline is documented in [EXPORT.md](EXPORT.md#25-notebookdocument-export-entry-points-and-plotexport).

---

## 3. Styles and Theme Resolution

> There is no `PlotStyle` or `ResolvedPlotStyle` type in the source. A style is a plain
> `QString` ID (`PlotSpec::style`, `PlotSpec::exportStyle`, and the `AppSettings` defaults),
> and its resolved form is a `GnuplotTheme` produced by `resolveThemeForStyle()`.

### 3.1 The four explicit styles plus `auto`

Style IDs are shared by `PlotSpec::style` (editor), `PlotSpec::exportStyle` (export), and
`AppSettings::defaultPlotStyle` / `defaultExportPlotStyle`.

| ID | Inspector label | Effective rendering |
| --- | --- | --- |
| `auto` | **Follow Default (<default>)** | Uses the app-wide editor or export default, then resolves that default. |
| `breeze` | **System Theme** | The desktop Breeze theme passed in by `WorkspaceManager`: `Kirigami.Theme` background, foreground, grid, and accent, with Breeze linetypes and label text colors. |
| `breeze_light` | **Light** | Fixed Breeze light palette (`#fcfcfc` / `#232629` / `#bdc3c7`) with the desktop accent. |
| `breeze_dark` | **Dark** | Fixed Breeze dark palette (`#232629` / `#eff0f1` / `#4d5257`) with the desktop accent. |
| `gnuplot` | **Classic Gnuplot** | Gnuplot's native colors and linetypes on a crisp white (`#ffffff`) canvas. |

The Inspector exposes `["auto", "breeze", "breeze_light", "breeze_dark", "gnuplot"]` for the
editor style and `["auto", "gnuplot", "breeze", "breeze_light", "breeze_dark"]` for the
export style ([`src/qml/InspectorView.qml`](../../src/qml/InspectorView.qml), `styleCombo` and
`exportStyleCombo`). `CellModel` allow-list-validates the same IDs on edit and load
([DATA_MODEL.md](DATA_MODEL.md#24-plotspec)).

App defaults ([`src/app/AppSettings.cpp`](../../src/app/AppSettings.cpp)):

| Setting | Default | Accepted values |
| --- | --- | --- |
| `defaultPlotStyle` | `"breeze"` | `breeze`, `breeze_light`, `breeze_dark`, `gnuplot` |
| `defaultExportPlotStyle` | `"gnuplot"` | `breeze`, `breeze_light`, `breeze_dark`, `gnuplot` |

`auto` is never stored as an app default; an invalid value falls back to `breeze` (editor) or
`gnuplot` (export).

### 3.2 `resolvePlotStyle(plotStyle, appDefaultStyle)`

| `plotStyle` | `appDefaultStyle` | Result |
| --- | --- | --- |
| any of `breeze`, `breeze_light`, `breeze_dark`, `gnuplot` | anything | `plotStyle` (explicit wins) |
| `auto` or any other/unknown value | `breeze`, `breeze_light`, or `breeze_dark` | `appDefaultStyle` |
| `auto` or any other/unknown value | `gnuplot` or any other value | `"gnuplot"` |

This is the **effective style** definition used by the Glossary. Verified cases in
`tests/tst_gnuplotengine.cpp` (`testDefaultGnuplotVsBreezeStyling`).

### 3.3 `resolveThemeForStyle(effectiveStyle, desktopBreezeTheme)`

| `effectiveStyle` | Result |
| --- | --- |
| `breeze_light` | `breezeLightTheme(desktop.accentColor)`, then copies `fontFamily`, `fontSize`, `formatSymbols` from the desktop theme. |
| `breeze_dark` | `breezeDarkTheme(desktop.accentColor)`, then copies the same three fields. |
| `breeze` | A copy of the desktop theme with `useBreezeStyle = true`; its colors are exactly the desktop colors. |
| anything else (`gnuplot`, `auto`, unknown) | A copy of the desktop theme with `useBreezeStyle = false`. Colors are retained in the struct but ignored by the Classic preamble, and no theme colors are substituted during a Classic restyle. |

Callers should pass an already-resolved style. Passing `auto` here does **not** consult
`AppSettings`; it yields Classic styling.

### 3.4 Desktop theme propagation

`WorkspaceManager::updateBreezeTheme(background, foreground, gridColor, accentColor)` assigns
those four fields into its `GnuplotTheme m_currentTheme` (leaving the other fields at their
struct defaults) and calls `NotebookDocument::applyTheme()` for every document
([`src/app/WorkspaceManager.cpp`](../../src/app/WorkspaceManager.cpp)). The defaults for
`fontFamily` (`"Noto Sans"`), `fontSize` (`10`), and `formatSymbols` (`true`) therefore remain
in force in the running application; `NotebookDocument` then overrides `formatSymbols` from
`AppSettings::formatMaximaSymbols()`.

`NotebookDocument::resolvedThemeForPlot(spec)` and
`resolvedThemeForPlotExport(spec)` perform:

```text
effectiveStyle = GnuplotEngine::resolvePlotStyle(spec.style | spec.exportStyle, appDefault)
theme          = GnuplotEngine::resolveThemeForStyle(effectiveStyle, m_theme)
theme.formatSymbols = AppSettings::formatMaximaSymbols()
```

`resolvedSizeForPlot(spec)` returns `spec.width`/`spec.height` when positive, otherwise
`AppSettings::plotWidth()` (default `760`) and `plotHeight()` (default `440`)
([`src/app/NotebookDocument.cpp`](../../src/app/NotebookDocument.cpp)).

---

## 4. Script Generation (`buildScript`)

For standalone structured plots, `extractPlotSpecPlaceholders()` collects each distinct
`${...}` expression once in field order. It skips inactive axes and the hidden 2D Z label.
`NotebookDocument::renderPlotCell()` queues the expressions together in the notebook's
Maxima session. A new request supersedes earlier work on the same plot. Raw scripts
and bound plots bypass this evaluation.

`buildScript()` takes the resolved values as input. Expressions and bounds use Gnuplot
syntax and preserve precedence. Labels use the Maxima text, and curve legends use the
original expression without delimiters. `\${` escapes a literal opening delimiter.
Unresolved values and invalid expressions return an empty script and a diagnostic.
Automatic redraws and image exports use the runtime cache. They never start Maxima.

For expression-based axes, `renderScriptAsync()` appends a fixed request for Gnuplot's
`GPVAL_X_MIN`, `GPVAL_X_MAX`, `GPVAL_Y_MIN` and `GPVAL_Y_MAX` after script validation.
The completion signal carries those coordinates in `bounds` so zoom and pan can start
at the rendered range. This adds no process and leaves the user script allowlist unchanged.

### 4.1 Common preamble (`buildTerminalHeader`)

Every generated script starts with:

```gnuplot
reset
```

Then the terminal/output block. `format == "png"` selects `pngcairo`; every other value
selects `svg` (the public default is `"svg"`).

| Theme | `svg` | `pngcairo` |
| --- | --- | --- |
| Breeze (`useBreezeStyle == true`) | `set terminal svg size W,H dynamic enhanced font "<family>,<size>" background rgb "<background>"` | `set terminal pngcairo size W,H enhanced font "<family>,<size>" background rgb "<background>"` |
| Classic (`useBreezeStyle == false`) | `set terminal svg size W,H dynamic enhanced background rgb "#ffffff"` | `set terminal pngcairo size W,H enhanced background rgb "#ffffff"` |

Both variants then add:

```gnuplot
set output "<escaped outputPath>"
set encoding utf8
```

The Breeze variant additionally emits the following, using the theme colors:

```gnuplot
set border lw 1.2 lc rgb "<foreground>"
set tics textcolor rgb "<foreground>"
set key textcolor rgb "<foreground>"
set style line 101 lc rgb "<gridColor>" lt 0 lw 1
set linetype 1 lc rgb "<accentColor>" lw 2.2
# set linetype 2 through 7 get the remaining Breeze series colors, lw 2.2
```

The Classic variant omits the Breeze `set border`, `set tics`, `set key textcolor`,
`set style line`, and `set linetype` preamble lines, so Gnuplot's native styling applies. The Breeze series palette is
`#3daee9`, `#27ae60`, `#f67400`, `#9b59b6`, `#da4453`, `#1abc9c`, `#fdbc4b` (index 0 replaced
by `accentColor`).

### 4.2 Shared structured preamble

For all modes except `script`, `buildScript()` then emits, in order:

| Condition | Output |
| --- | --- |
| `spec.title` non-empty (trimmed) | `set title "<formatted, escaped>"` (+ ` tc rgb "<foreground>"` for Breeze) |
| `spec.xLabel` non-empty | `set xlabel "..."` (+ `tc`) |
| `spec.yLabel` non-empty | `set ylabel "..."` (+ `tc`) |
| mode `plot3d` and `spec.zLabel` non-empty | `set zlabel "..."` (+ `tc`) |
| `showGrid` | `set grid ls 101` (Breeze) / `set grid` (Classic) |
| not `showGrid` | `unset grid` |
| `showLegend` | `set key top right box lc rgb "<gridColor>"` (Breeze) / `set key top right` (Classic) |
| not `showLegend` | `unset key` |
| always | `set samples <qBound(30, spec.samples, 20000)>` |
| always | `set zeroaxis ls 101` (Breeze) / `set zeroaxis` (Classic) |

Every structured script ends with `unset output`.

### 4.3 Mode branches

`buildScript()` branches on `spec.mode`; `script` is handled before the shared preamble.

| Mode | Additional commands | Curve/data clauses | Notes |
| --- | --- | --- | --- |
| `script` | Preamble, then `# User Gnuplot Script` and `spec.rawScript` (CRLF normalized to LF). | None generated. | Raw script is formatted with `MaximaSymbolFormatter::formatGnuplotScriptStrings()` when `theme.formatSymbols` is true; a trailing newline is ensured; `unset output` is appended. The user script cannot set the terminal or output (see §6). |
| `plot2d` (default branch) | `set xrange [xMin:xMax]`; `set yrange [yMin:yMax]` only when `!autoY`. | For each top-level expression: `<converted expr> with lines [lt N] title "<formatted raw expr>"`. | `lt` cycles 1..7 in Breeze and is omitted in Classic. This branch is also used for unknown mode strings. |
| `plot3d` | `set isosamples 45, 45`; `set hidden3d`; `set pm3d depthorder`; `set palette defined (0 "#1d6fa5", 0.5 "#3daee9", 1 "#27ae60")` (Breeze only); `set view rotX, rotZ`; `set xrange [xMin:xMax]`; `set yrange` from `yMin/yMax` when `!autoY`, otherwise from `xMin/xMax`. | `splot <expr> with pm3d title "<formatted expr>"` per expression. | No `lt` clauses. |
| `parametric` | `set parametric`; `set trange [tMin:tMax]`; `set size ratio -1`; when `!autoY`, also `set xrange` and `set yrange`. | Consecutive pairs: `<x(t)>, <y(t)> with lines [lt N] title "(<fx>, <fy>)"`. | An odd trailing expression is ignored. If no complete pair exists (e.g. a single expression), it emits `cos(t), <expr> with lines title "(cos(t), <expr>)"`. |
| `polar` | `set polar`; `set trange [tMin:tMax]`; `set size ratio -1`; when `showGrid`, `set grid polar ls 101` (Breeze) or `set grid polar` (Classic). | `<r(t)> with lines [lt N] title "<formatted expr>"`. | `set grid` was already emitted in the shared preamble; this is an additional polar-grid command. |

Expressions are converted with `convertPowersToGnuplot()` immediately before being written,
while curve titles use the **original** `PlotSpec` expression text passed through
`MaximaSymbolFormatter::formatInline()`. For example, `sin(%pi*x)` becomes the Gnuplot
expression `sin(pi*x)` with the title `sin(π*x)`.

### 4.4 Invalid structured input

Before any curve clause is generated, `buildScript()` returns an empty `QString` when either:

- `spec.expressions` contains `\n` or `\r`, or
- `validatePlotArguments(convertPowersToGnuplot(spec.expressions), "expression")` fails.

An empty string signals the caller that nothing renderable was produced; the validation in
`renderScriptAsync`/`renderScriptSync` then fails the job with an "unsupported Gnuplot
commands or expressions" error. `tests/tst_gnuplotengine.cpp` (`testRejectsUnsupportedRenderInput`)
verifies `sin(x); cos(x)` and a newline-separated expression both return an empty script.

If the expression string splits into no parts at all (empty or whitespace-only), `buildScript`
emits a single fallback curve:

```gnuplot
plot [<xMin>:<xMax>] sin(x) with lines [lt 1] title "sin(x)"
unset output
```

---

## 5. Maxima `.gp` Parsing, Cleaning, and Restyling

Maxima writes its Gnuplot output to `<temp>/maxima_plot.gp`; `MaximaSession` reads it into
`MaximaEvalResult::capturedPlotScript`
([MAXIMA_ENGINE.md §3.9](MAXIMA_ENGINE.md#39-inline-plot-capture)). `NotebookDocument` then
calls `parseMaximaPlot()`, `cleanMaximaRawScript()`, and `restyleMaximaPlotScript()`.

### 5.1 `parseMaximaPlot(maximaInput, rawMaximaGp)`

Two independent scans:

**Generated-script metadata (scan of `rawMaximaGp`).** Lines are trimmed; blank lines and
`#` comments are skipped; the scan stops at the first `plot ` or `splot ` line.

| Found line | Effect |
| --- | --- |
| `set title`, `set xlabel`, `set ylabel`, `set zlabel` (quoted argument) | Sets the corresponding field, with Gnuplot escapes decoded (`\n`, `\"`, `''`). |
| `unset grid` / `set grid...` | `showGrid = false` / `true` (last one before the plot wins). |
| `unset key` / `set key...` | Records explicit legend suppression/allowance. |
| `set xrange [a:b]`, `set yrange [a:b]` | Sets the range and `hasXRange`/`hasYRange` only when both endpoints parse and `a < b`. |
| `set view a, b` | Sets `viewRotX`/`viewRotZ` when each parses. |
| `splot ...` | Sets `mode = "plot3d"`. |
| `plot ...` or `splot ...` with ` title "` / ` title '` | Sets `hasKeyTitleInPlot`. |

After the scan, `showLegend = !hasExplicitUnsetKey && hasKeyTitleInPlot`.

**Maxima source (scan of `maximaInput`).** `extractLastMaximaPlotCall()` finds the last
`plot2d(`, `plot3d(`, or `contour_plot(` call outside strings and nested `/* ... */`
comments, matches balanced parentheses, and splits its arguments with
`splitTopLevelExpressions()`.

| Maxima input shape | Result |
| --- | --- |
| Single non-list expression | `mode = "plot2d"`, `expressions = <expr>` (domain variable renamed to `x`). |
| List of simple expressions `[e1, e2, ...]` | `mode = "plot2d"`, expressions joined with `", "`. |
| `[parametric, fx, fy]` or `[parametric, fx, fy, [s, lo, hi]]` | `mode = "parametric"`, `expressions = "fx, fy"`, parameter renamed to `t`, `hasTRange` from the 4th element. |
| `[discrete, ...]`, `[contour, ...]`, `[implicit, ...]` | `hasStructuredExpressions = false`; expressions stay empty. |
| `plot3d(expr, [x,...], [y,...])` | `mode = "plot3d"`, expressions renamed to `x`/`y`. |
| `plot3d([fx, fy, fz], ...)` (3-element list) | Treated as a parametric surface: `mode = "plot3d"` but no structured expressions. |
| `contour_plot(...)` | `mode = "plot2d"`, no structured expressions; ranges still parsed. |

Domain ranges come from trailing `[var, min, max]` arguments, excluding known multi-argument
options (`color`, `grid`, `label`, `legend`, `palette`, `style`, `title`, `xlabel`,
`xbounds`, `xtics`, `…`). Endpoints are parsed by `parseSimpleNumber()`, which accepts plain
numbers plus `%pi`, `-%pi`, `%e`, `-%e`, `N*%pi`, and `±%pi/N`. Identifiers are renamed
outside quotes and never when followed by `(` (function-call names are preserved).

**Limitations (verified):** the parser never assigns `"polar"` or `"script"`; a captured polar
plot therefore arrives with `mode == "plot2d"` and its `set polar` line must survive
restyling to stay polar. A list whose elements are themselves bracketed (nested data) is
treated as unstructured.

### 5.2 `cleanMaximaRawScript(rawMaximaGp)`

Produces the script stored in `NotebookCell::plot.rawScript` for a captured/bound plot. It
normalizes CRLF to LF and then drops, **before the first `plot`/`splot` line**:

- Maxima's version-dependent pm3d border lines (the three exact
  `kMaximaBorderCommands`);
- any line starting with `reset`, `set term `, `set terminal `, `set output `,
  `unset output`, `set obj 1 rectangle behind`, or `set obj 1 fc rgb`.

After the plot command it drops only `unset output`. All other lines, including comments and
sampled inline data, are kept; the joined result is trimmed.

### 5.3 `restyleMaximaPlotScript(rawMaximaGp, theme, outputPath, format, width, height, overrideSpec)`

Pipeline:

1. Emit the common terminal/output preamble (§4.1) and a comment
   (`# Restyled Maxima Gnuplot output (Breeze)` or
   `# Maxima Gnuplot output (Classic Gnuplot style)`).
2. Copy the Maxima script line by line, dropping the same preamble commands as
   `cleanMaximaRawScript()`.
3. When `overrideSpec != nullptr`, drop conflicting pre-plot settings before the plot command:
   `set/unset title`, `xlabel`, `ylabel`, `zlabel`, `grid`, `key`, and `set view`; also drop
   `set xrange` when an explicit range is supplied, `set yrange` **always**, and
   `set size ratio` when `width > 0 || height > 0`.
4. On the first `plot`/`splot` line, inject overrides (see table below), optionally strip
   Maxima's inline `[lo:hi]` ranges from the plot command, then copy the line.
5. After the plot command, copy the remaining lines verbatim (except `unset output`).
6. With Breeze styling, replace Maxima's hardcoded `rgb "#0000ff"` with the accent and
   `rgb "#ffffff"` with the theme background on the plot line and pre-plot lines; for pre-plot
   lines, also rewrite `set border`, `set zeroaxis`, and `set palette defined` to Breeze
   equivalents.
7. Append `unset output`, then run `MaximaSymbolFormatter::formatGnuplotScriptStrings()` over
   the whole script when `theme.formatSymbols` is true.

Override injection when `overrideSpec` is supplied:

| `PlotSpec` field | Emitted |
| --- | --- |
| `title` | `set title "..."` or `unset title` when empty |
| `xLabel` / `yLabel` | `set xlabel`/`set ylabel` (or `unset ...`) |
| `zLabel` (only for `splot`) | `set zlabel` (or `unset zlabel`) |
| `viewRotX` / `viewRotZ` (only for `splot`) | `set view rotX, rotZ` |
| `showGrid` | `set grid [ls 101]` or `unset grid` |
| `showLegend` | `set key top right [box lc rgb "<gridColor>"]` or `unset key` |
| `!autoX && xMin < xMax` | `set xrange [xMin:xMax]`, and inline ranges are stripped from the plot line |
| `!autoY && yMin < yMax` | `set yrange [yMin:yMax]`, and inline ranges are stripped from the plot line |
| `!autoY` but no valid range emitted, and not `splot` | `set autoscale y` |
| `showLegend` and `expressions` non-empty | Replaces `'-' notitle` with `'-' title "<expressions>"` so Maxima's sampled curve gets a legend entry |

Maxima's sampled inline data (`'-'` followed by numeric rows and `e`) is preserved; the
restyled script is still renderable by Gnuplot without re-evaluating Maxima.

### 5.4 Metadata-to-cell synchronization

`NotebookDocument::applyMaximaMetadataToCell(cell, maximaInput, rawMaximaGp, preserveCustom)`
calls `parseMaximaPlot()` and `cleanMaximaRawScript()` and writes mode, expressions,
`rawScript`, labels, ranges, grid/legend, and view angles into `cell->plot`. When
`preserveCustom` is true, fields listed in `cell->plotCustomFields` are not overwritten.
The field groupings (`title`, `xRange`, `yRange`, `tRange`, `showGrid`, `showLegend`,
`viewRot`) are defined in [DATA_MODEL.md](DATA_MODEL.md#26-cellmodel).

---

## 6. Validation and the Command Whitelist

`validateGnuplotScript(script, outputLine)` runs inside both render paths after the caller's
script is complete (for user `script` mode this includes SMaxPlus's own preamble). It is a
line-oriented allow-list, not a Gnuplot parser.

### 6.1 Accepted line forms

| Line form | Acceptance |
| --- | --- |
| Empty or whitespace-only | Skipped. |
| Starts with `#` | Skipped (comment). |
| `reset`, `unset output`, `unset multiplot` | Accepted literally. |
| `set encoding utf8`, `set datafile missing "NaN"` | Accepted literally. |
| Numeric inline data | A whole line of numbers (`[-+0-9.eE]+`, `NaN`, `undefined`) separated by spaces/tabs, or exactly `e` or `end`. |
| `set output "<escaped outputPath>"` | Accepted once, only after a valid terminal line. |
| Engine terminal line | Accepted once, before output: exactly `set terminal svg size N,N [dynamic ]enhanced [font "..."] background rgb "#rrggbb"` or `set terminal pngcairo ...` with the same shape. |
| `plot ...` / `splot ...` | Arguments must pass `validatePlotArguments(arguments, "plot")`. |
| `set` / `unset` `<setting> [arguments]` | `<setting>` must be in the whitelist below; arguments must pass `validatePlotArguments(arguments, "setting", setting)`. |

The function returns `outputSet`: a script is valid only if a terminal line was followed by
the exact output line. A script that omits or reorders either is rejected.

### 6.2 `set`/`unset` setting whitelist

Verbatim from [`src/engine/GnuplotEngine.cpp`](../../src/engine/GnuplotEngine.cpp)
(`settings`):

```text
angles autoscale border boxwidth cbrange clip cntrparam colorbox contour
format grid hidden3d isosamples key linetype logscale mapping mxtics mytics
mztics palette parametric pm3d polar samples size style surface tics title trange
urange view vrange x2label x2range x2tics xlabel xrange xtics y2label y2range
xyplane y2tics ylabel yrange ytics zero zeroaxis zlabel zrange ztics
```

Notable exclusions: `output`, `terminal`, `term`, `encoding`, `datafile`, `table`, `load`,
`call`, `print`, `pause`, `shell`, `system`, `do`, `if`, `while`, and every other command not
listed. (`unset multiplot` is accepted literally, but `set multiplot` is not in the list.)

### 6.3 Plot/style keyword whitelist

Inside `plot`/`splot`/`set` arguments, a bare word must be either a numeric plot word or one
of the plot/style keywords below (verbatim `words` list):

```text
with w lines l points p linespoints lp dots impulses steps fsteps histeps boxes
filledcurves vectors errorbars xerrorbars yerrorbars xyerrorbars pm3d image label labels
matrix nonuniform using u every index smooth frequency cumulative unique csplines
acsplines bezier sbezier title t notitle noenhanced enhanced axes x1y1 x1y2 x2y1 x2y2
column valid rgb rgbcolor lc linecolor lt linetype lw linewidth ls linestyle
dt dashtype pt pointtype ps pointsize palette frac cb tc textcolor font
left right top bottom center outside inside box nobox opaque vertical horizontal
front back border default autoscale rotate norotate
offset add mirror nomirror in out scale format log logarithmic degrees radians
depthorder scansautomatic scansforward scansbackward map equal corners2color mean
base surface at b s st bst hidden3d nohidden3d solid empty transparent pattern
noborder defined rgbformulae positive negative gray color model RGB HSV maxcolors
ratio noratio square line fill data function off on screen graph first second
relative absolute two one functions missing utf8 x2 y2 xy xz yz ztics xtics ytics mxtics mytics mztics noxtics noytics
noztics polar nopolar
```

Numeric plot words (`isNumericPlotWord`), the only identifiers accepted in
`expression` position:

```text
x y z u v t pi NaN abs acos acosh airy arg asin asinh atan atan2 atanh besj0 besj1
besy0 besy1 ceil cos cosh erf erfc exp floor gamma ibeta igamma imag int invnorm
lambertw lgamma log log10 norm rand real sgn sin sinh sqrt tan tanh EllipticK EllipticE
EllipticPi fresnelc fresnels
```

### 6.4 Token rules and quoted strings

Arguments are tokenized with `kPlotToken` (numbers, identifiers `[A-Za-z_][A-Za-z_0-9]*`,
quoted strings, whitespace, and the symbol set ``== != <= >= + - * / % ? : , . ( ) [ ] $ < > ! & | ^ ~``).
Strings and symbols are then checked by context:

| Quoted string context | Allowed |
| --- | --- |
| Inline data `'-'` (also `"-"`) in a `plot` line | Yes. |
| After `rgb`, `rgbcolor`, `title`, `font` | Yes. |
| First argument of `set title`, or of a setting ending in `label` (e.g. `set xlabel "x"`, `set label "text"`) | Yes. |
| `set format` value, or after `x`/`y`/`z`/`cb` within `set format` | Yes. |
| Palette color name after `set palette defined` | Yes when preceded by a numeric index. |
| Anything else (notably `plot "file.dat"`, `set table "out"`, `system "..."`) | **No** — validation fails. |

A `.` token is rejected everywhere; `$` is rejected outside `plot`/`splot` lines (column
references such as `$1` are allowed there).

### 6.5 Forbidden forms

| Form | Why it is rejected |
| --- | --- |
| Backticks and control characters (C0 except tab/newline, plus DEL) | `invalidCharacters` regex. |
| Line ending with `\` | Line continuations are not parsed. |
| Semicolon-separated commands on one line | `;` is not tokenizable inside arguments; only one command per line. |
| Unknown `set`/`unset` settings | Not in the whitelist. |
| `set terminal` / `set output` written by a user script | Only the engine-generated shapes are accepted, once and in order. |
| Unknown names in expressions | Must be a numeric plot word (`isNumericPlotWord`); plot/style keywords are accepted only in non-expression arguments. |
| Shell escapes / file access (`!cmd`, `system`, `load`, `print`, quoted filenames) | Not whitelisted; quoted filenames fail the string-context check. |
| Non-absolute output path | Checked before validation in both render paths. |

Consequences: a `script` plot may only contain supported styling and plotting commands, may
not read external data files or run shell commands, and cannot override the SVG/PNG terminal
or output file chosen by SMaxPlus. `tests/tst_gnuplotengine.cpp`
(`testRejectsUnsupportedRenderInput`) verifies that `print 1\nplot sin(x)` is rejected by both
sync and async rendering with the same "unsupported" message.

---

## 7. Expression Helpers

### 7.1 `convertPowersToGnuplot(expr)`

A quote-aware character scan:

| Input | Output | Rule |
| --- | --- | --- |
| `^` | `**` | Outside quoted strings (single-quoted `''` escapes and double-quoted backslash escapes are respected). |
| `%pi` at token start | `pi` | Token start = beginning of string or previous non-space char in `([{,+-*/^<>=!\|?:~%`. |
| `%e` at token start | `exp(1)` | Same boundary rule. |
| Any other `%…` token | unchanged | e.g. `%phi`. |
| `x%e` | unchanged | `e` follows an identifier, not a token-start character. |
| `%` modulo | unchanged | Previous operand is not a token-start character, or the token is just `%`. |

Verified examples (`testPowerAndConstantConversion`, `testExpressionQuotesAndConstantBoundaries`):

```text
x^2 + %pi*sin(x) + %e        ->  x**2 + pi*sin(x) + exp(1)
"x^2" + x^3                  ->  "x^2" + x**3
x%e + x %e + %pi^2 + %e      ->  x%e + x %e + pi**2 + exp(1)
```

### 7.2 `splitTopLevelExpressions(exprList)`

Splits on commas only at bracket/parenthesis depth 0, skipping quoted regions and `${...}` expressions and dropping
empty parts. Verified: `sin(x), atan2(y, x), cos(2*x)` → three parts; quoted commas and
brackets stay inside their part (`testSplitTopLevelExpressions`,
`testExpressionQuotesAndConstantBoundaries`).

### 7.3 `escapeGnuplotString(text)`

Used for every path, title, and label inserted into a double-quoted Gnuplot string: `\` →
`\\`, `"` → `\"`, newline → `\n`.

### 7.4 `MaximaSymbolFormatter` integration

The engine delegates display text to [`MaximaSymbolFormatter`](../../src/math/MaximaSymbolFormatter.h):

| Call site | Formatter method |
| --- | --- |
| `buildScript()` labels/titles | `formatInline()` (skips function calls such as `gamma(x)`; replaces `%pi`, `%e`, `%i`, `%phi`, `%gamma`, `inf`, `minf`, and Greek names). |
| `buildScript()` `script` mode | `formatGnuplotScriptStrings()` over the raw script. |
| `restyleMaximaPlotScript()` override labels | `formatInline()` per label. |
| `restyleMaximaPlotScript()` final output | `formatGnuplotScriptStrings()` over the whole script. |

`formatGnuplotScriptStrings()` only rewrites quoted strings in label positions (`set title`,
`set xlabel`/`ylabel`/`zlabel`/`x2label`/`y2label`/`cblabel`, `set label`, `set key title`,
and `plot`/`splot`/`replot ... title`); it preserves comments, line continuations, escapes,
and directives such as `set format y "%.2e"`. All of this is gated by
`GnuplotTheme::formatSymbols`, which `NotebookDocument` sets from
`AppSettings::formatMaximaSymbols()` (default `true`). Tests verify both the formatted and
the disabled (`formatSymbols = false`) paths (`testMaximaSymbolFormattingInPlots`,
`testRestyleContinuedPlotTitles`).

### 7.5 Shared symbol placeholders and the read-only guarantee

`NotebookDocument::renderPlotInPage()` extracts `${...}` keys with
`GnuplotEngine::extractPlotSpecPlaceholders()` and resolves them in two stages:

1. **Shared registry first.** If `SymbolRegistry` has the key and it is not an active
   Maxima-origin slider variable, the value is formatted with
   `SymbolRegistry::formatForGnuplot()` and inserted immediately. `${f(args)}` calls to
   published Lua functions are evaluated asynchronously in the Lua worker and their scalar
   results are inserted; only the call form is accepted. A plot whose placeholders are all
   registry hits/Lua calls never starts Maxima, so Lua → Plot works without a Maxima install.
2. **Maxima batch for misses.** Remaining keys (Maxima expressions such as `${f(x)}` or
   `${a + 1}`, and active slider variables) are sent in one `MaximaSession` batch request.
   The resolved map is merged with the pre-resolved registry values before
   `startGnuplotPlotRenderInPage()`.

Gnuplot remains strictly read-only: it never calls Maxima or Lua, and neither engine calls
Gnuplot directly. All value sharing flows through the document registry. Plot cards show
origin-badged placeholder chips (`lua` / `maxima`) with the value and writer location; a
chip with a defining cell jumps to that cell across pages. `redrawPlotCell()` and image
exports reuse the last resolved map without re-running Maxima.

---

## 8. Running Gnuplot: Async, Sync, Temp Files, Cancellation

### 8.1 Asynchronous preview (`renderScriptAsync`)

Used for the in-app cell image. Sequence:

1. If `m_executable.trimmed().isEmpty()`, emit
   `renderFinished(requestId, {}, script, "Gnuplot is not installed or not configured. ...")`
   and return.
2. Reject a relative output path.
3. If the output file already exists, remove it (failure emits "Could not remove the previous
   Gnuplot output."). This happens **before** validation, so a rejected script leaves no stale
   image behind.
4. Validate the complete script with the expected `set output "<escaped path>"` line.
5. Create a `QProcess` plus a single-shot `QTimer` with `m_renderTimeoutMs`, register the
   process under `requestId`, and start `m_executable` with the single argument `-d`
   (skips Gnuplot's per-user startup file; see
   [ARCHITECTURE.md §4.5](ARCHITECTURE.md#45-gnuplot-rendering-engine-gnuplotengine)).
6. Write `script.toUtf8()` to stdin. When capturing bounds, append an internal command to report the axis ranges and terminal coordinates from the same render. Close the write channel.
7. On normal exit with code 0 and a non-empty output file, finish any trace analysis and emit
   `renderFinished(requestId, outputPath, script, "", bounds, trace)`. Report failures as described in §9.
8. The timeout kills the process and emits `Gnuplot timed out.`

For Cartesian previews, `PlotTrace` reads Gnuplot's SVG paths on a worker thread while retaining the render slot. It maps the drawn line segments to the reported axes and estimates roots, extrema and intersections. Analysis skips SVGs over 8 MiB and limits markers to 128. Hover events interpolate in memory. Estimates can miss features between samples or be misleading around discontinuities. The overlay appears only in the notebook and Inspector, leaving exported images unchanged.

Each request ID has at most one live process; starting the same ID again supersedes the old
job. `tests/tst_gnuplotengine.cpp` verifies a single emission per request
(`testAsyncFailedToStartSingleEmission`), timeout, supersede, and destructor cleanup
(`testAsyncTimeoutSupersedeAndDestructorCleanup`).

### 8.2 Synchronous export (`renderScriptSync`)

Used by `PlotExport::render()` on export workers, the single-plot exporter, and tests.

1. Empty executable → `false`, `errorOut = "Gnuplot executable is not available."`.
2. Relative/non-absolute output path or invalid script → `false`,
   `errorOut = "This plot uses unsupported Gnuplot commands or expressions."`.
3. Start the same `gnuplot -d` process; `waitForStarted(3000)` failure returns
   `proc.errorString()`.
4. Write the script to stdin, close it, and `waitForFinished(m_renderTimeoutMs)`. Timeout
   kills the process and returns `"Gnuplot timed out."`.
5. Exit code 0 and an existing output file → `true`; otherwise `false` with stderr when
   present, else `"Gnuplot failed."`.

Behavioral asymmetry (verified in the source): the sync path does **not** delete an existing
output file before rendering and checks only for existence, not non-zero size. The async path
does both. A caller that reuses an existing path should therefore prefer a fresh path or the
async path if stale-output masking matters.

### 8.3 Output paths and preview files

The engine itself never creates a directory. Callers pass an absolute path:

- `NotebookDocument` owns `std::shared_ptr<QTemporaryDir> m_plotTempDir` and renders previews
  to `<temp>/plot_<cellId>.svg` (Plot cells) or `<temp>/cap_<cellId>.svg` (captured plots in
  Math cells). The same shared directory also holds LaTeX previews and embedded-image
  previews.
- The directory is exposed as `NotebookDocument::temporaryAssets()` so export snapshots can
  keep preview assets alive after a tab closes ([EXPORT.md](EXPORT.md)).
- Single-plot export goes through `exportPlotImage(row, filePath, format)`; report export
  writes companion plot PNGs (`plot_<n>.png`) through `PlotExport::render()`.

Only `format == "png"` is special-cased (PNG terminal, 2× scale in `PlotExport::render`);
every other string selects the SVG terminal. The engine does not validate `format`.

### 8.4 Cancellation

- `cancelRender(requestId)` removes the process from `m_activeProcesses`, stops its timer,
  disconnects all signals, and kills it. **No `renderFinished` is emitted** for a cancelled
  job.
- `renderScriptAsync()` calls `cancelRender(requestId)` before starting a new job, so a
  re-render for the same cell supersedes the previous one.
- `NotebookDocument::removeCellDirect()` cancels both `plot:<cellId>` and `cap:<cellId>` when
  a cell is deleted, and `~GnuplotEngine()` reaps all remaining processes synchronously.
- Render request IDs used by `NotebookDocument` are exactly `plot:<cellId>` for Plot cells and
  `cap:<cellId>` for captured Maxima plots; `handleGnuplotFinished()` strips the prefix and
  re-resolves the row by stable ID.

---

## 9. Error Reporting

`renderFinished` and `renderScriptSync(errorOut)` report the following conditions (messages
as written in the source):

| Condition | Async `errorMessage` | Sync `errorOut` |
| --- | --- | --- |
| Executable empty | `Gnuplot is not installed or not configured. Install gnuplot or set its path in Settings.` | `Gnuplot executable is not available.` |
| Output path not absolute | `This plot uses unsupported Gnuplot commands or expressions.` | Same message |
| Previous output cannot be removed | `Could not remove the previous Gnuplot output.` | — (no pre-removal) |
| Script failed validation | `This plot uses unsupported Gnuplot commands or expressions.` | Same message |
| Process did not start | `Failed to launch Gnuplot (<path>): <QProcess error>` | `QProcess::errorString()` |
| Timeout | `Gnuplot timed out.` | `Gnuplot timed out.` |
| Non-zero exit | stderr when non-empty, else `Gnuplot exited with code <n>.` | stderr when non-empty, else `Gnuplot failed.` |
| No output produced | stderr when non-empty, else `Gnuplot did not produce an output image.` | stderr when non-empty, else `Gnuplot failed.` |

> [NEEDS REVIEW: the "output path not absolute" case reports the generic unsupported-input message, which does not describe the actual problem.]

`NotebookDocument::handleGnuplotFinished()` writes failures to `NotebookCell::plotError`
(Plot cells) or `NotebookCell::capturedPlotError` (captured Math plots), increments the
matching revision, and emits `plotUpdated(cellId)`. `PlotCellCard.qml` shows
`card.plotError` in a warning `Kirigami.InlineMessage` and hides the empty canvas while an
error is present. Export failures set `NotebookDocument::lastError` (single-plot export) or
surface through the workspace notification/result path ([EXPORT.md §9](EXPORT.md#9-error-reporting)).

---

## 10. Key Data Flows & Dependencies

```mermaid
flowchart TD
    QML["InspectorView / PlotCellCard\nstyle, size, mode, auto-update"]
    DOC["NotebookDocument\nresolvePlotStyle + resolveThemeForStyle\nresolvedSizeForPlot"]
    BUILD["GnuplotEngine::buildScript\nor restyleMaximaPlotScript"]
    ASYNC["renderScriptAsync\nplot:cellId / cap:cellId"]
    SYNC["renderScriptSync\nPlotExport::render"]
    GP["gnuplot -d\n(stdin script, SVG/PNG file)"]
    SIG["renderFinished"]
    ROLES["CellModel plot roles\nplotSvgPath / plotError / revisions"]
    MAX["MaximaSession\nmaxima_plot.gp"]
    PARSE["parseMaximaPlot\ncleanMaximaRawScript"]
    EXP["Workspace export\ncompanion PNG / SVG"]

    QML -- "cells.updatePlotField(...)" --> DOC
    MAX -- "capturedPlotScript" --> DOC
    DOC --> PARSE
    PARSE -- "MaximaPlotMetadata" --> DOC
    DOC --> BUILD
    BUILD --> ASYNC
    BUILD --> SYNC
    ASYNC --> GP
    SYNC --> GP
    GP -- "SVG/PNG" --> SIG
    SIG --> ROLES
    ROLES --> QML
    EXP --> SYNC
```

### 10.1 Ownership and wiring

| Object | Relationship |
| --- | --- |
| `NotebookDocument` | Owns one `GnuplotEngine m_gnuplot` (parented to the document), one shared preview `QTemporaryDir`, and the desktop `GnuplotTheme m_theme`. |
| `WorkspaceManager` | Propagates `Kirigami.Theme` colors through `updateBreezeTheme()`; snapshots `PlotExport` for background exports. |
| `AppSettings` | Supplies `resolvedGnuplotPath`, `defaultPlotStyle`, `defaultExportPlotStyle`, `plotWidth`, `plotHeight`, `plotConfigAutoUpdate`, and `formatMaximaSymbols`. |
| `CellModel` | Stores the `PlotSpec` and all render results; never calls the engine directly. |
| `MaximaSession` | Produces the captured `.gp` text; never renders it. |

Before preview renders and single-plot exports, `NotebookDocument::syncToolPaths()` copies
`AppSettings::resolvedGnuplotPath()` into the engine. Report exports instead carry the
resolved path in the `ExportSnapshot` and start a fresh `GnuplotEngine` on the worker.
`AppSettings::resolveExecutable()` returns a configured path when it is an executable file,
otherwise looks the configured name up in `PATH`, otherwise falls back to
`QStandardPaths::findExecutable("gnuplot")`; when no binary exists, `resolvedGnuplotPath()` is
empty and `gnuplotAvailable` is `false`
([`src/app/AppSettings.cpp`](../../src/app/AppSettings.cpp)). The UI disables plot actions and
shows guidance in that state.

### 10.2 Render triggers

- **Plot cell render** — `NotebookDocument::renderPlotCell(row)` (called by the Inspector's
  **Apply & Plot**/auto-render path, by `evaluateCell()` on a Plot row, and by undoable
  plot-state commands such as zoom/pan/rotate) resolves theme and size,
  chooses `restyleMaximaPlotScript()` for a bound Plot cell with `boundPlotScript` and
  `buildScript()` otherwise, stores `plotGeneratedScript`, sets `plotBusy = true`, and calls
  `renderScriptAsync("plot:<id>", ...)`.
- **Captured Maxima plot** — after a successful evaluation with `capturedPlotScript`
  (`handleMaximaFinished`), `NotebookDocument` restyles to `cap_<id>.svg` and calls
  `renderScriptAsync("cap:<id>", ...)`; if the Math cell has a bound Plot cell with
  `boundAutoUpdate`, it updates that Plot cell instead and renders it.
- **Export** — `PlotExport::render()` calls the appropriate builder and
  `renderScriptSync()` on a worker thread. The export style is resolved independently of the
  editor style, so a Breeze Dark preview can still export Classic Gnuplot (verified by
  `tests/tst_notebookio.cpp`, `testExportPlotUsesExportStyle`).
- **Auto-update** — `InspectorView.qml` commits a field and calls `applyAndRender()` when
  `AppSettings::plotConfigAutoUpdate` is true (or after the 350 ms debounce timer); otherwise
  only **Apply & Plot** commits. Bound plots have their own `boundAutoUpdate` flag, toggled in
  `PlotCellCard.qml`.

### 10.3 Plot defaults (`AppSettings`)

| Property | Default | Constraint / notes |
| --- | --- | --- |
| `plotWidth` | `760` | Setter/load clamp `320..2400`. |
| `plotHeight` | `440` | Setter/load clamp `200..1600`. |
| `defaultPlotStyle` | `"breeze"` | `breeze`, `breeze_light`, `breeze_dark`, `gnuplot`; invalid → `breeze`. |
| `defaultExportPlotStyle` | `"gnuplot"` | Same values; invalid → `gnuplot`. |
| `plotConfigAutoUpdate` | `true` | Inspector auto-render switch. |
| `formatMaximaSymbols` | `true` | Feeds `GnuplotTheme::formatSymbols`. |
| `syncPlotThemeWithBreeze` | `true` | Legacy compatibility: the stored flag mirrors `defaultPlotStyle != "gnuplot"` (set on load and by `setDefaultPlotStyle`); the setter delegates to `defaultPlotStyle` (`true` → `breeze`, `false` → `gnuplot`). |
| `gnuplotPath` / `resolvedGnuplotPath` | empty / resolved | Configured path is stored raw; the resolved path is what the engine receives. |

`PlotSpec::width`/`height` of `0` mean “use these app defaults”; positive values are clamped
by the model to `200..3000` and `160..2400` respectively
([DATA_MODEL.md](DATA_MODEL.md#24-plotspec)).

---

## 11. Verified Usage Example

> **Adapted from the API and the existing test suite, not a verbatim test.** The sequence
> mirrors `testLiveGnuplotRenderStylesAndOverrides()` in
> [`tests/tst_gnuplotengine.cpp`](../../tests/tst_gnuplotengine.cpp). Unlike that test, this
> standalone snippet returns non-zero instead of calling `QSKIP` when `gnuplot` is missing.

```cpp
// Build and synchronously render a Classic Gnuplot 2D script.
// Adapted from tests/tst_gnuplotengine.cpp (testLiveGnuplotRenderStylesAndOverrides).
#include "engine/GnuplotEngine.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTemporaryDir>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    const QString gnuplot = QStandardPaths::findExecutable(QStringLiteral("gnuplot"));
    if (gnuplot.isEmpty()) {
        return 1; // the test suite QSKIPs instead
    }

    GnuplotEngine engine;
    engine.setGnuplotExecutable(gnuplot);

    PlotSpec spec;
    spec.mode = QStringLiteral("plot2d");
    spec.expressions = QStringLiteral("sin(x), cos(x)");
    spec.title = QStringLiteral("Classic Waves");
    spec.xLabel = QStringLiteral("Angle");
    spec.yLabel = QStringLiteral("Value");
    spec.showGrid = true;
    spec.showLegend = true;

    GnuplotTheme classic;              // useBreezeStyle defaults to true, so opt out:
    classic.useBreezeStyle = false;    // white canvas, native Gnuplot colors

    QTemporaryDir dir;
    if (!dir.isValid()) {
        return 1;
    }
    const QString output = dir.filePath(QStringLiteral("classic.svg"));

    const QString script = GnuplotEngine::buildScript(
        spec, classic, output, QStringLiteral("svg"), 840, 420);
    if (script.isEmpty()) { // invalid structured expressions
        return 1;
    }

    QString error;
    if (!engine.renderScriptSync(script, output, &error)) {
        return 1; // error holds the Gnuplot diagnostics
    }

    return QFileInfo(output).size() > 100 ? 0 : 1; // test asserts > 100 bytes
}
```

Expected observable results (matching the test):

- `script` contains `set terminal svg size 840,420 dynamic enhanced background rgb "#ffffff"`,
  no `set linetype ... lc rgb` lines, `set grid`, and no `ls 101` style line.
- `renderScriptSync()` returns `true` and writes a non-empty SVG.

For an asynchronous preview, the same builder result is submitted with a stable request ID
and the completion is observed through the signal (shape taken from the async tests):

```cpp
// Shape of the async check, not a standalone program.
#include <QSignalSpy>

QSignalSpy finished(&engine, &GnuplotEngine::renderFinished);
engine.renderScriptAsync(QStringLiteral("plot:demo"), script, output);
// finished.count() == 1 when the job settles; argument 1 is the output path on
// success (empty on failure) and argument 3 is the error text.
```

`tests/tst_gnuplotengine.cpp` uses exactly this pattern to assert one emission per request
(`testAsyncFailedToStartSingleEmission`).

---

## 12. Source Index

| Area | Files |
| --- | --- |
| Engine API and implementation | [`src/engine/GnuplotEngine.h`](../../src/engine/GnuplotEngine.h), [`src/engine/GnuplotEngine.cpp`](../../src/engine/GnuplotEngine.cpp) |
| Plot data and roles | [`src/app/CellModel.h`](../../src/app/CellModel.h), [`src/app/CellModel.cpp`](../../src/app/CellModel.cpp) |
| Owner, theme/size resolution, temp files, exports | [`src/app/NotebookDocument.h`](../../src/app/NotebookDocument.h), [`src/app/NotebookDocument.cpp`](../../src/app/NotebookDocument.cpp) |
| Theme propagation and background export | [`src/app/WorkspaceManager.h`](../../src/app/WorkspaceManager.h), [`src/app/WorkspaceManager.cpp`](../../src/app/WorkspaceManager.cpp) |
| Plot defaults and executable resolution | [`src/app/AppSettings.h`](../../src/app/AppSettings.h), [`src/app/AppSettings.cpp`](../../src/app/AppSettings.cpp) |
| Symbol/label formatting | [`src/math/MaximaSymbolFormatter.h`](../../src/math/MaximaSymbolFormatter.h), [`src/math/MaximaSymbolFormatter.cpp`](../../src/math/MaximaSymbolFormatter.cpp) |
| UI | [`src/qml/PlotCellCard.qml`](../../src/qml/PlotCellCard.qml), [`src/qml/InspectorView.qml`](../../src/qml/InspectorView.qml), [`src/qml/GuidePage.qml`](../../src/qml/GuidePage.qml) |
| Tests | [`tests/tst_gnuplotengine.cpp`](../../tests/tst_gnuplotengine.cpp), [`tests/tst_notebookio.cpp`](../../tests/tst_notebookio.cpp) |

Related documents:

- [ARCHITECTURE.md](ARCHITECTURE.md#45-gnuplot-rendering-engine-gnuplotengine) — subsystem
  overview and build layout.
- [MAXIMA_ENGINE.md](MAXIMA_ENGINE.md) — how captured `.gp` scripts are produced.
- [DATA_MODEL.md](DATA_MODEL.md) — `PlotSpec`, `NotebookCell`, plot roles, `plotCustomFields`.
- [PERSISTENCE.md](PERSISTENCE.md) — on-disk `PlotSpec` keys and captured-plot state.
- [EXPORT.md](EXPORT.md) — `PlotExport`, single-plot and report export pipelines.
- [BUILDING.md](BUILDING.md) — build and test commands.
- [Glossary](../GLOSSARY.md) — canonical plot vocabulary and exact declarations.
