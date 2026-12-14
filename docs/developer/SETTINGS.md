# Application Settings & Tool Resolution

This document describes `AppSettings` ([`../../src/app/AppSettings.h`](../../src/app/AppSettings.h),
[`../../src/app/AppSettings.cpp`](../../src/app/AppSettings.cpp)): the process-wide preference
store backed by KConfig, the external-tool resolver that decides whether Maxima, Gnuplot,
LaTeX, luacheck, and lua-language-server are usable, the Lua cell-file workspace settings, the
Quick Controls / color-scheme resolver used at startup, and the dock panel layout state machine.

For term definitions (**dock panel**, **tool view**, **active view**, **hidden view**,
**pdflatex active**, **plot style**, **editor/export style**) see the
[Glossary](../GLOSSARY.md). For what consumes the settings see
[WORKSPACE.md](WORKSPACE.md), [GNUPLOT_ENGINE.md](GNUPLOT_ENGINE.md),
[LATEX_ENGINE.md](LATEX_ENGINE.md), [LUA_EDITOR_ASSISTANCE.md](LUA_EDITOR_ASSISTANCE.md),
and [DATA_MODEL.md](DATA_MODEL.md); the MCP-facing settings tools are described in
[MCP.md](MCP.md). Build and test commands live in
[BUILDING.md](BUILDING.md); the subsystem overview is in [ARCHITECTURE.md](ARCHITECTURE.md)
§4.2.

Authoritative sources:

- [`../../src/app/AppSettings.h`](../../src/app/AppSettings.h) — properties, signal
  declarations, static helpers, private member defaults.
- [`../../src/app/AppSettings.cpp`](../../src/app/AppSettings.cpp) — `load()`, `save()`,
  `ensureValidLayout()`, `refreshToolStatus()`, `resetToDefaults()`, style/color resolution.
- [`../../src/main.cpp`](../../src/main.cpp) — construction order, style/color bootstrapping,
  QML context property.
- [`../../src/qml/SettingsDialog.qml`](../../src/qml/SettingsDialog.qml) — every control's
  binding.
- [`../../src/qml/Main.qml`](../../src/qml/Main.qml) — dock panel bindings and **View** menu.
- [`../../tests/tst_notebookio.cpp`](../../tests/tst_notebookio.cpp) — verified layout,
  tool-resolution, style, and palette behavior.

`AppSettings.cpp` compiles into the `smaxplus_core` static library, so the test targets link
it as well as the `smaxplus` executable ([`../../CMakeLists.txt`](../../CMakeLists.txt),
[BUILDING.md](BUILDING.md)).

---

## 1. Purpose & Responsibility

`AppSettings` is a single `QObject` subclass that:

1. **Owns every user preference** except per-notebook data. Notebook title, LaTeX preamble,
   export options, cell content, plot specs, and trust state live in `NotebookDocument` /
   `.smax` ([DATA_MODEL.md](DATA_MODEL.md)); nothing here is serialized into a notebook.
2. **Persists those preferences** in eight KConfig groups through
   `KSharedConfig::openConfig()` (§3).
3. **Resolves external tools** (`maxima`, `gnuplot`, `pdflatex`, `dvisvgm`, `luacheck`,
   `lua-language-server`) from an optional user-supplied path, the managed download folder, or
   `PATH`, caching the result and exposing `*Available` booleans for non-blocking UI guidance (§5).
4. **Resolves the UI toolkit style and color scheme** at startup and exposes the *resolved*
   values separately from the *requested* ones (§6).
5. **Owns the dock panel layout** — which tool view lives in which panel, tab order, which
   views are hidden, panel visibility, widths, and the active tab per panel — and enforces the
   layout invariants on every mutation (§7).

It does **not** create engines, read notebooks, or render anything. It stores a value; the
consumers listed in §8 read it.

All getters are cheap cached reads; every *persisted* setter writes through to KConfig
immediately. There is no explicit `commit()` beyond the internal `save()` call those setters
make (the two runtime-only style setters are the exception; see §3.2).

---

## 2. Construction & Lifetime

```cpp
explicit AppSettings(QObject *parent = nullptr);   // AppSettings.h
```

The constructor runs `load()` and then `refreshToolStatus()`:

```cpp
AppSettings::AppSettings(QObject *parent) : QObject(parent)
{
    load();
    refreshToolStatus();
}
```

Consequences:

- Constructing the object is enough to obtain valid `resolved*Path` / `*Available` values;
  no signal has to fire first.
- `main.cpp` creates exactly one instance and exposes it as the QML root context property
  `AppSettings` ([`../../src/main.cpp`](../../src/main.cpp), `engine.rootContext()->setContextProperty(...)`).
  Tests construct their own instances (see §10.1) — there is no singleton accessor.
- `AppSettings` must be constructed **after** `KAboutData::setApplicationData()` when the
  KConfig file name should follow the application name (§3). `main.cpp` does this: `KAboutData`
  is set up at line 71, `AppSettings settings;` is constructed at line 86.

---

## 3. Configuration Storage (KConfig)

### 3.1 File and groups

`load()` and `save()` both call `KSharedConfig::openConfig()` **with no file-name argument**.
KConfig therefore uses the application name plus `rc`: with `applicationName` set to
`smaxplus` by `KAboutData::setApplicationData()`, the file is `smaxplusrc` in the user's
configuration directory (`$XDG_CONFIG_HOME`, normally `~/.config`).

> **Caution:** this file is only named `smaxplusrc` because of *when* `AppSettings` is
> constructed in `main.cpp`. A tool or fork that constructs `AppSettings` before setting the
> application name would read and write a differently named file.

Test suites isolate this file with `QStandardPaths::setTestModeEnabled(true)`
([`../../tests/tst_notebookio.cpp`](../../tests/tst_notebookio.cpp),
[`../../tests/tst_undo.cpp`](../../tests/tst_undo.cpp)), as required by
[`../../AGENTS.md`](../../AGENTS.md).

The configuration uses eight groups.

| Group | Read in `load()` | Written in `save()` |
| --- | --- | --- |
| `Recovery` | yes | yes |
| `Engines` | yes | yes |
| `Appearance` | yes | yes |
| `Plotting` | yes | yes |
| `EditorAssistance` | yes | yes |
| `CellFiles` | yes | yes |
| `MCP` | yes | yes |
| `PanelLayout` | yes (with `plot`→`inspector` migration) | yes |

### 3.2 Load / save / reset timing

| Operation | When it runs | Persists? | Emits? |
| --- | --- | --- | --- |
| `load()` (private) | Constructor only | No — it only reads. Normalized/clamped values are **not** written back until a later `save()`. | No |
| `save()` (private) | End of every setter, plus `resetToDefaults()`, `resetPanelLayout()`, `toggleView()`, `showAndFocusView()`, `moveViewToPanel()`, `setLeftPanelVisible()`, `setRightPanelVisible()` | Yes — writes all eight groups and calls `cfg->sync()` | No |
| `resetToDefaults()` (`Q_INVOKABLE`) | **Reset Defaults** in `SettingsDialog.qml` | Yes (calls `ensureValidLayout()` → `save()` → conditional signals → `refreshToolStatus()`) | Conditionally, per changed value; panel signals always |
| `refreshToolStatus()` (`Q_INVOKABLE`) | Constructor, every path setter, `resetToDefaults()`, **Re-check Tools** button | No | `toolStatusChanged` (and `latexRendererChanged`) only when a resolved path changed |

`setActiveUiStyle()` and `setBreezeStyleAvailable()` are the two setters that do **not** call
`save()`: they hold the *runtime-resolved* values (§6) and are never persisted.

`sync()` is called once at the end of `save()`, so a setter returns only after the value has
been flushed to disk. There is no debouncing on the settings side; the debounced write for
panel widths happens in QML, not here (§9.2).

---

## 4. Public API: Properties, Getters, Setters, Signals

### 4.1 Property / NOTIFY map

Every `Q_PROPERTY` is declared in
[`../../src/app/AppSettings.h`](../../src/app/AppSettings.h). "C++ setter" is the method
invoked by QML `WRITE`; a setter that sees an unchanged value returns without emitting.

| Property | Type | Access | NOTIFY signal | C++ setter |
| --- | --- | --- | --- | --- |
| `maximaPath` | `QString` | RW | `maximaPathChanged` | `setMaximaPath(const QString &)` |
| `gnuplotPath` | `QString` | RW | `gnuplotPathChanged` | `setGnuplotPath(const QString &)` |
| `pdflatexPath` | `QString` | RW | `pdflatexPathChanged` | `setPdflatexPath(const QString &)` |
| `dvisvgmPath` | `QString` | RW | `dvisvgmPathChanged` | `setDvisvgmPath(const QString &)` |
| `usePdflatex` | `bool` | RW | `usePdflatexChanged` | `setUsePdflatex(bool)` |
| `resolvedMaximaPath` | `QString` | R | `toolStatusChanged` | — |
| `resolvedGnuplotPath` | `QString` | R | `toolStatusChanged` | — |
| `resolvedPdflatexPath` | `QString` | R | `toolStatusChanged` | — |
| `resolvedDvisvgmPath` | `QString` | R | `toolStatusChanged` | — |
| `maximaAvailable` | `bool` | R | `toolStatusChanged` | — |
| `gnuplotAvailable` | `bool` | R | `toolStatusChanged` | — |
| `pdflatexAvailable` | `bool` | R | `toolStatusChanged` | — |
| `dvisvgmAvailable` | `bool` | R | `toolStatusChanged` | — |
| `latexAvailable` | `bool` | R | `toolStatusChanged` | — |
| `latexPdflatexActive` | `bool` | R | `latexRendererChanged` | — |
| `luacheckPath` | `QString` | RW | `luaToolPathsChanged` | `setLuacheckPath(const QString &)` |
| `resolvedLuacheckPath` | `QString` | R | `toolStatusChanged` | — |
| `luacheckAvailable` | `bool` | R | `toolStatusChanged` | — |
| `luaLanguageServerPath` | `QString` | RW | `luaToolPathsChanged` | `setLuaLanguageServerPath(const QString &)` |
| `resolvedLuaLanguageServerPath` | `QString` | R | `toolStatusChanged` | — |
| `luaLanguageServerAvailable` | `bool` | R | `toolStatusChanged` | — |
| `luaLintEnabled` | `bool` | RW | `luaToolSettingsChanged` | `setLuaLintEnabled(bool)` |
| `luaLanguageServerEnabled` | `bool` | RW | `luaToolSettingsChanged` | `setLuaLanguageServerEnabled(bool)` |
| `luaHideFormattingWarnings` | `bool` | RW | `luaToolSettingsChanged` | `setLuaHideFormattingWarnings(bool)` |
| `luaCellFilesDirectory` | `QString` | RW | `cellFilesChanged` | `setLuaCellFilesDirectory(const QString &)` |
| `resolvedLuaCellFilesDirectory` | `QString` | R | `cellFilesChanged` | — |
| `luaCellExternalEditorCommand` | `QString` | RW | `cellFilesChanged` | `setLuaCellExternalEditorCommand(const QString &)` |
| `autosaveSeconds` | `int` | RW | `autosaveSecondsChanged` | `setAutosaveSeconds(int)` |
| `numericPrecision` | `int` | RW | `numericPrecisionChanged` | `setNumericPrecision(int)` |
| `preferFloatOutput` | `bool` | RW | `preferFloatOutputChanged` | `setPreferFloatOutput(bool)` |
| `editorFontSize` | `int` | RW | `editorFontSizeChanged` | `setEditorFontSize(int)` |
| `uiStyle` | `QString` | RW | `uiStyleChanged` | `setUiStyle(const QString &)` |
| `activeUiStyle` | `QString` | R | `activeUiStyleChanged` | `setActiveUiStyle(const QString &)` *(C++ only)* |
| `breezeStyleAvailable` | `bool` | R | `breezeStyleAvailableChanged` | `setBreezeStyleAvailable(bool)` *(C++ only)* |
| `colorScheme` | `QString` | RW | `colorSchemeChanged` | `setColorScheme(const QString &)` |
| `plotWidth` | `int` | RW | `plotWidthChanged` | `setPlotWidth(int)` |
| `plotHeight` | `int` | RW | `plotHeightChanged` | `setPlotHeight(int)` |
| `syncPlotThemeWithBreeze` | `bool` | RW | `syncPlotThemeWithBreezeChanged` | `setSyncPlotThemeWithBreeze(bool)` *(delegates, §4.3)* |
| `defaultPlotStyle` | `QString` | RW | `defaultPlotStyleChanged` | `setDefaultPlotStyle(const QString &)` |
| `defaultExportPlotStyle` | `QString` | RW | `defaultExportPlotStyleChanged` | `setDefaultExportPlotStyle(const QString &)` |
| `plotConfigAutoUpdate` | `bool` | RW | `plotConfigAutoUpdateChanged` | `setPlotConfigAutoUpdate(bool)` |
| `defaultOutputView` | `QString` | RW | `defaultOutputViewChanged` | `setDefaultOutputView(const QString &)` |
| `formatMaximaSymbols` | `bool` | RW | `formatMaximaSymbolsChanged` | `setFormatMaximaSymbols(bool)` |
| `inlineCompletionEnabled` | `bool` | RW | `editorAssistanceChanged` | `setInlineCompletionEnabled(bool)` |
| `parameterHintsEnabled` | `bool` | RW | `editorAssistanceChanged` | `setParameterHintsEnabled(bool)` |
| `completionMinPrefixLength` | `int` | RW | `editorAssistanceChanged` | `setCompletionMinPrefixLength(int)` |
| `completionInsertMode` | `QString` | RW | `editorAssistanceChanged` | `setCompletionInsertMode(const QString &)` |
| `mcpEnabled` | `bool` | RW | `mcpSettingsChanged` | `setMcpEnabled(bool)` |
| `mcpAllowSettingsChanges` | `bool` | RW | `mcpSettingsChanged` | `setMcpAllowSettingsChanges(bool)` |
| `leftPanelViews` | `QStringList` | R | `panelViewsChanged` | — (use `moveViewToPanel`) |
| `rightPanelViews` | `QStringList` | R | `panelViewsChanged` | — |
| `visibleLeftPanelViews` | `QStringList` | R | `panelViewsChanged` | — |
| `visibleRightPanelViews` | `QStringList` | R | `panelViewsChanged` | — |
| `hiddenViews` | `QStringList` | R | `panelViewsChanged` | — |
| `leftPanelVisible` | `bool` | RW | `panelVisibilityChanged` | `setLeftPanelVisible(bool)` |
| `rightPanelVisible` | `bool` | RW | `panelVisibilityChanged` | `setRightPanelVisible(bool)` |
| `leftPanelWidth` | `int` | RW | `panelWidthChanged` | `setLeftPanelWidth(int)` |
| `rightPanelWidth` | `int` | RW | `panelWidthChanged` | `setRightPanelWidth(int)` |
| `activeLeftView` | `QString` | RW | `activeViewChanged` | `setActiveLeftView(const QString &)` |
| `activeRightView` | `QString` | RW | `activeViewChanged` | `setActiveRightView(const QString &)` |

The four `EditorAssistance` properties share one NOTIFY signal, as do the three Lua tooling
toggles (`luaToolSettingsChanged`), the two `MCP` properties, and the five panel-list
properties — coarse-grained by design, because QML only needs to re-read the group. Both Lua
tool paths share `luaToolPathsChanged`, and the two Lua cell-file properties share
`cellFilesChanged`.

### 4.2 Signal emission rules

| Signal | Emitted by / when |
| --- | --- |
| `maximaPathChanged`, `gnuplotPathChanged`, `pdflatexPathChanged`, `dvisvgmPathChanged` | The corresponding setter, after `save()`, before `refreshToolStatus()`. |
| `luaToolPathsChanged` | `setLuacheckPath()` / `setLuaLanguageServerPath()`, after `save()`, before `refreshToolStatus()`. |
| `luaToolSettingsChanged` | Any of the three Lua toggles (`luaLintEnabled`, `luaLanguageServerEnabled`, `luaHideFormattingWarnings`), after `save()`. |
| `cellFilesChanged` | `setLuaCellFilesDirectory()` (normalised with `QDir::cleanPath`) or `setLuaCellExternalEditorCommand()`, after `save()`, and when `resetToDefaults()` clears either. |
| `toolStatusChanged` | `refreshToolStatus()` when the newly resolved `maxima`, `gnuplot`, `pdflatex`, `dvisvgm`, `luacheck`, or `lua-language-server` path differs from the cached one. |
| `latexRendererChanged` | `refreshToolStatus()` when the resolved `pdflatex` **or** `dvisvgm` path changed; `setUsePdflatex()` always; `resetToDefaults()` when `usePdflatex` changed. |
| `usePdflatexChanged` | `setUsePdflatex()` (followed immediately by `latexRendererChanged`). |
| `numericPrecisionChanged`, `preferFloatOutputChanged`, `editorFontSizeChanged` | Their setters, after clamping and `save()`. |
| `uiStyleChanged` | `setUiStyle()` when the normalized value changes. |
| `activeUiStyleChanged`, `breezeStyleAvailableChanged` | Their runtime-only setters. |
| `colorSchemeChanged` | `setColorScheme()` when the normalized value changes. |
| `plotWidthChanged`, `plotHeightChanged` | Their setters, after clamping. |
| `defaultPlotStyleChanged` | `setDefaultPlotStyle()`; any `breeze*`/`gnuplot` change, including via `setSyncPlotThemeWithBreeze()`. |
| `syncPlotThemeWithBreezeChanged` | `setDefaultPlotStyle()` **only if** the derived sync flag flipped. |
| `defaultExportPlotStyleChanged` | `setDefaultExportPlotStyle()`. |
| `plotConfigAutoUpdateChanged` | `setPlotConfigAutoUpdate()`. |
| `defaultOutputViewChanged`, `formatMaximaSymbolsChanged` | Their setters. |
| `editorAssistanceChanged` | Any of the four `EditorAssistance` setters. |
| `mcpSettingsChanged` | `setMcpEnabled()` / `setMcpAllowSettingsChanges()`. |
| `panelViewsChanged` | `toggleView()`, `showAndFocusView()`, `moveViewToPanel()`, `resetPanelLayout()`, `setLeftPanelVisible()`, `setRightPanelVisible()`, and `resetToDefaults()`. |
| `panelVisibilityChanged` | `toggleView()`, `showAndFocusView()`, `moveViewToPanel()`, `resetPanelLayout()`, `setLeftPanelVisible()`, `setRightPanelVisible()`, and `resetToDefaults()`. |
| `panelWidthChanged` | `setLeftPanelWidth()`, `setRightPanelWidth()`, `resetPanelLayout()`, `resetToDefaults()`. |
| `activeViewChanged` | `setActiveLeftView()`, `setActiveRightView()`, and all layout mutators. |

Notably, `defaultPlotStyleChanged` is **not** emitted by `setSyncPlotThemeWithBreeze()` unless
the effective style actually changed, and `syncPlotThemeWithBreezeChanged` is not emitted when
only a Breeze *variant* changes (`breeze` → `breeze_dark` keeps sync `true`).

### 4.3 `SyncPlotThemeWithBreeze` compatibility behavior

`SyncPlotThemeWithBreeze` is a legacy key kept for configuration compatibility. Its runtime
value is **derived**, not authoritative:

- `load()` sets `m_syncPlotThemeWithBreeze = (m_defaultPlotStyle != "gnuplot")`. The stored
  `SyncPlotThemeWithBreeze` key is **ignored** on read.
- `save()` still writes the derived value, so older builds and external readers see a
  consistent flag.
- `setSyncPlotThemeWithBreeze(true)` calls `setDefaultPlotStyle("breeze")`;
  `setSyncPlotThemeWithBreeze(false)` calls `setDefaultPlotStyle("gnuplot")`.
- `resetToDefaults()` sets both `defaultPlotStyle = "breeze"` and
  `syncPlotThemeWithBreeze = true`.

Consequence: any Breeze variant (`breeze`, `breeze_light`, `breeze_dark`) counts as “sync
enabled”; only `gnuplot` reports `false`. Editing the stored key by hand has no effect until
`DefaultPlotStyle` changes.

### 4.4 Static helpers and `Q_INVOKABLE` API

```cpp
// Declared in AppSettings.h; all static except the Q_INVOKABLE methods.
static bool hasQmlModule(const QString &moduleUri, const QStringList &importPaths);
static QString resolveQuickControlsStyle(const QStringList &importPaths,
                                         const QString &preferredStyle = QStringLiteral("breeze"),
                                         const QString &envStyleOverride = QString());
static QPalette buildPaletteForColorScheme(const QString &scheme, const QPalette &systemPalette);
static QString ensureColorSchemeFile(const QString &scheme);
static void applyColorScheme(const QString &scheme, const QPalette &systemPalette);

Q_INVOKABLE bool isViewShown(const QString &viewId) const;
Q_INVOKABLE QString panelForView(const QString &viewId) const;
Q_INVOKABLE void toggleView(const QString &viewId);
Q_INVOKABLE void showAndFocusView(const QString &viewId);
Q_INVOKABLE void moveViewToPanel(const QString &viewId, const QString &targetPanel,
                                 int targetIndex = -1);
Q_INVOKABLE void resetPanelLayout();
Q_INVOKABLE void refreshToolStatus();
Q_INVOKABLE void resetToDefaults();
Q_INVOKABLE QString localFileUrl(const QString &path) const;
Q_INVOKABLE QString localFilePath(const QUrl &url) const;
```

`localFileUrl()` / `localFilePath()` round-trip local paths through `QUrl` for the folder
dialog, preserving spaces, percent signs, and Windows drive paths.

Private helpers (not callable from QML): `load()`, `save()`, `ensureValidLayout()`,
`static QStringList allKnownViews()`,
`static QString resolveExecutable(const QString &configuredPath, const QString &defaultName)`.

---

## 5. Configuration Groups: Keys, Types, Defaults, Ranges

Defaults below are the values in `load()` (used when the key is absent) and in
`resetToDefaults()`. Where they differ, both are listed. Types are the KConfig storage type
(`QString`, `bool`, `int`, `QStringList`).

The `Recovery` group stores `AutosaveSeconds` as an integer from 0 to 3600. The default is 30. A change restarts the timer immediately. Zero stops scheduled writes and leaves existing copies available for recovery.

### 5.1 `Engines`

| Key | Type | Default | Clamp / validation | Notes |
| --- | --- | --- | --- | --- |
| `MaximaPath` | `QString` | `""` | See `resolveExecutable()` (§5.7) | Empty = auto-detect `maxima` |
| `GnuplotPath` | `QString` | `""` | same | Empty = auto-detect `gnuplot` |
| `PdflatexPath` | `QString` | `""` | same | Empty = auto-detect `pdflatex` |
| `DvisvgmPath` | `QString` | `""` | same | Empty = auto-detect `dvisvgm` |
| `UsePdflatex` | `bool` | `true` | — | Gates `latexPdflatexActive()`; does not affect `latexAvailable()` |
| `NumericPrecision` | `int` | `16` | **4–64** (clamped on load *and* in the setter) | Maxima `fpprec`; passed per evaluation, where `MaximaSession` clamps it again with `qBound(4, precision, 64)` |
| `PreferFloatOutput` | `bool` | `false` | — | Maxima `numer: true` |
| `LuacheckPath` | `QString` | `""` | See `resolveExecutable()` (§5.7) | Empty = auto-detect `luacheck` |
| `LuaLanguageServerPath` | `QString` | `""` | same | Empty = auto-detect `lua-language-server` |
| `LuaLintEnabled` | `bool` | `true` | — | Gates luacheck in the Lua check round; an unresolved binary also disables it |
| `LuaLanguageServerEnabled` | `bool` | `false` | — | Opt-in: starts `lua-language-server` for Lua cells |
| `LuaHideFormattingWarnings` | `bool` | `true` | — | Hides luacheck's 6xx formatting family and lua-language-server's style/formatting diagnostics; semantic findings stay on |

The Lua tool keys are the only ones filtered by feature toggles: the Lua
check round snapshots them on the GUI thread through
`NotebookDocument::luaToolSettings()` before an off-thread pass, so the pool thread
never reads `AppSettings`. `luaToolPathsChanged()` reports edited paths,
`luaToolSettingsChanged()` the toggles, and `toolStatusChanged()` fires when a
resolved binary actually changed ([LUA_EDITOR_ASSISTANCE.md](LUA_EDITOR_ASSISTANCE.md) §6.3).

### 5.2 `Appearance`

| Key | Type | Default | Clamp / validation | Notes |
| --- | --- | --- | --- | --- |
| `EditorFontSize` | `int` | `11` | **8–28** (clamped on load *and* in the setter) | Points; used by every editor/preview |
| `DefaultOutputView` | `QString` | `"math2d"` | Allow-list: `math2d`, `unicode2d`, `linear`, `latex`, `maxima`; anything else → `math2d` | Seed for new Math cells |
| `FormatMaximaSymbols` | `bool` | `true` | — | `%pi` → `π` in 2D text and plot labels |
| `UiStyle` | `QString` | `"breeze"` | `fusion` or `breeze` only; trimmed and lower-cased; anything else → `breeze` | *Requested* style; applied on restart (§6) |
| `ColorScheme` | `QString` | `"system"` | `light`, `dark`, or `system`; trimmed/lower-cased; anything else → `system` | Applied live (§6) |

### 5.3 `Plotting`

| Key | Type | Default | Clamp / validation | Notes |
| --- | --- | --- | --- | --- |
| `PlotWidth` | `int` | `760` | **320–2400** (load and setter) | Default width for plots with `PlotSpec::width == 0` |
| `PlotHeight` | `int` | `440` | **200–1600** (load and setter) | Default height |
| `DefaultPlotStyle` | `QString` | `"breeze"` | Allow-list: `breeze`, `breeze_light`, `breeze_dark`, `gnuplot`; anything else → `breeze` | Editor/preview default for `PlotSpec::style == "auto"` |
| `DefaultExportPlotStyle` | `QString` | `"gnuplot"` | Same allow-list; anything else → `gnuplot` | Export default for `PlotSpec::exportStyle == "auto"` |
| `PlotConfigAutoUpdate` | `bool` | `true` | — | Inspector re-renders on change vs. **Apply & Plot** |
| `SyncPlotThemeWithBreeze` | `bool` | derived (`true` when `DefaultPlotStyle != "gnuplot"`) | Read value ignored; written on save | Legacy; see §4.3 |

The allow-list is the same in `load()`, in the setters, and in
`CellModel`/`NotebookSerializer` plot-style validation ([DATA_MODEL.md](DATA_MODEL.md) §2.4);
`auto` is valid only per-plot, never as an app default.

### 5.4 `EditorAssistance`

| Key | Type | Default | Clamp / validation | Notes |
| --- | --- | --- | --- | --- |
| `InlineCompletionEnabled` | `bool` | `true` | — | Ghost-text completions in Math editors |
| `ParameterHintsEnabled` | `bool` | `true` | — | Calltips inside parentheses |
| `CompletionMinPrefixLength` | `int` | `2` | **1–4** (load and setter) | Minimum typed prefix before suggesting |
| `CompletionInsertMode` | `QString` | `"parens"` | Allow-list: `name`, `parens`, `params`; anything else → `parens` | How a function completion is inserted |

### 5.4a `CellFiles`

The Lua cell file workspace described in [LUA_EDITOR_ASSISTANCE.md](LUA_EDITOR_ASSISTANCE.md) §6.2.

| Key | Type | Default | Notes |
| --- | --- | --- | --- |
| `LuaCellFilesDirectory` | `QString` | empty | Override trimmed and normalised with `QDir::cleanPath`. Empty means "use the platform default", which is `QStandardPaths::AppLocalDataLocation + "/lua-cells"` (or empty when no app data location exists) and is what `resolvedLuaCellFilesDirectory()` returns. `LuaCellFileStore` writes there; the directory is kept, its per-notebook subdirectories are removed or swept by marker+lock. |
| `LuaCellExternalEditorCommand` | `QString` | empty | Trimmed command template. The template is split with `QProcess::splitCommand` first; then `%f` in each argument becomes the file path, or the path is appended as one argument when no placeholder is present. Started with `QProcess::startDetached`, so no shell is involved and spaces stay intact. Empty means "use the system handler" (`QDesktopServices::openUrl`). |

Both properties share `cellFilesChanged()`, and `resetToDefaults()` clears both.

### 5.5 `MCP`

| Key | Type | Default | Notes |
| --- | --- | --- | --- |
| `Enabled` | `bool` | `false` | Start the local `QLocalServer`; `McpServer` connects to `mcpSettingsChanged` |
| `AllowSettingsChanges` | `bool` | `false` | Permits MCP `update_settings`; executable paths and these two toggles stay read-only to MCP |

Both are disabled by default. `McpServer::syncWithSettings()` starts or stops the server on
every `mcpSettingsChanged`, and `McpTools` re-emits `notifications/tools/list_changed` from the
same signal.

### 5.6 `PanelLayout`

| Key | Type | Default | Clamp / validation |
| --- | --- | --- | --- |
| `LeftPanelViews` | `QStringList` | `{palette, outline, pages}` | Sanitized by `ensureValidLayout()` (§7.2) |
| `RightPanelViews` | `QStringList` | `{inspector, symbols, reference}` | same |
| `HiddenViews` | `QStringList` | `{reference}` | Known views only, de-duplicated |
| `LeftPanelVisible` | `bool` | `true` | — |
| `RightPanelVisible` | `bool` | `true` | — |
| `LeftPanelWidth` | `int` | `270` | **180–720** (setter and `ensureValidLayout()`) |
| `RightPanelWidth` | `int` | `360` | **200–800** (setter and `ensureValidLayout()`) |
| `ActiveLeftView` | `QString` | `"palette"` | Must be a *visible* left view after load |
| `ActiveRightView` | `QString` | `"inspector"` | Must be a *visible* right view after load |

All five list/active keys pass through the legacy-ID migration described in §7.1 before
`ensureValidLayout()` runs.

### 5.7 Tool resolution: `resolveExecutable`, `resolved*`, `*Available`

```cpp
static QString AppSettings::resolveExecutable(const QString &configuredPath,
                                              const QString &defaultName);
```

Algorithm ([`../../src/app/AppSettings.cpp`](../../src/app/AppSettings.cpp)):

1. `configuredPath` is trimmed.
2. If non-empty and names an existing **file** that is executable, its `absoluteFilePath()` is
   returned (the user's path is used verbatim, symlink-resolved).
3. If non-empty but not such a file, `QStandardPaths::findExecutable(trimmed)` is returned —
   so a bare command name in the setting still works, and a directory yields an empty string.
   If that also fails, the managed folder is checked as a last resort for that configured path,
   so a stale custom path cannot hide a freshly downloaded tool; a broken path does not fall
   through to `PATH`.
4. If empty, try the managed folder: `managedToolExecutable(defaultName)` looks for
   `<AppLocalDataLocation>/tools/<name>/bin/<name>[.exe]`, which is where
   [`ToolPackageInstaller`](../../src/app/ToolPackageInstaller.cpp) places a downloaded tool. An
   explicit install beats a possibly stale `PATH` entry.
5. If empty, try `QStandardPaths::findExecutable(defaultName)` (the default names are
   `maxima`, `gnuplot`, `pdflatex`, `dvisvgm`, `luacheck`, `lua-language-server`).
6. On Windows, if Maxima or Gnuplot is still missing, `registeredToolPath()` checks installed
   programs in the user and machine registry views. It verifies executable files in known
   subdirectories, including Maxima's bundled Gnuplot, without changing the saved path.

[`ToolInstaller`](../../src/app/ToolInstaller.cpp) calls `refreshToolStatus()` before installation
and after each package manager exit. A single shared instance prevents overlapping requests.
WinGet installs Maxima first when both tools are missing and skips a separate Gnuplot install
if the first package supplies it. The Linux backend passes only fixed package names and
absolute system program paths to `pkexec`. No settings or notebook text become arguments.

`refreshToolStatus()` runs this for every resolved tool, compares the results with the cached
`m_resolved*Path` members, and only then assigns and emits. Derived accessors:

| Accessor | Definition |
| --- | --- |
| `resolvedMaximaPath()` etc. | Cached absolute path, or empty when unresolved |
| `maximaAvailable()` | `!m_resolvedMaximaPath.isEmpty()` |
| `gnuplotAvailable()` | `!m_resolvedGnuplotPath.isEmpty()` |
| `pdflatexAvailable()` / `dvisvgmAvailable()` | Non-empty cached path |
| `luacheckAvailable()` / `luaLanguageServerAvailable()` | Non-empty cached `resolvedLuacheckPath()` / `resolvedLuaLanguageServerPath()` |
| `latexAvailable()` | `pdflatexAvailable() && dvisvgmAvailable()` — **both** tools are required |
| `latexPdflatexActive()` | `m_usePdflatex && latexAvailable()` — the effective gate for external LaTeX |

Because `latexAvailable()` is a conjunction, a machine with `pdflatex` but no `dvisvgm`
reports `pdflatexAvailable() == true` and `latexAvailable() == false`. This is the state the
LaTeX editor surfaces as “fallback to the built-in renderer”
([LATEX_ENGINE.md](LATEX_ENGINE.md)).

Tests: `tests/tst_notebookio.cpp` `testDirectoryIsNotAnExecutable` proves a directory path
resolves to an empty string (and therefore to `maximaAvailable() == false`).

---

## 6. UI Style & Color-Scheme Resolution

### 6.1 `hasQmlModule`

```cpp
static bool AppSettings::hasQmlModule(const QString &moduleUri, const QStringList &importPaths);
```

Converts dots to slashes (`org.kde.desktop` → `org/kde/desktop`), appends `/qmldir`, and
returns `true` when that file exists under any import path. A `qrc:/`-prefixed import path is
rewritten to the `:/` resource form first. An empty/whitespace `moduleUri` returns `false`.

### 6.2 `resolveQuickControlsStyle`

```cpp
static QString AppSettings::resolveQuickControlsStyle(const QStringList &importPaths,
                                                      const QString &preferredStyle = QStringLiteral("breeze"),
                                                      const QString &envStyleOverride = QString());
```

Resolution order:

1. Non-empty `envStyleOverride` → returned trimmed and unchanged (so `QT_QUICK_CONTROLS_STYLE`
   always wins and is never second-guessed).
2. `preferredStyle == "fusion"` (trimmed, case-insensitive) → `"Fusion"`.
3. `hasQmlModule("org.kde.desktop", importPaths)` → `"org.kde.desktop"` (the Breeze desktop
   controls style).
4. Otherwise → `"Fusion"` (built-in Qt fallback).

`preferredStyle` defaults to `"breeze"`, but any non-`fusion` value still goes through the
module check — it is a two-way switch, not an arbitrary style name.

`main.cpp` only calls it when `QT_QUICK_CONTROLS_STYLE` is empty; otherwise it derives
`activeUiStyle` from the environment value directly.

### 6.3 `buildPaletteForColorScheme`

```cpp
static QPalette AppSettings::buildPaletteForColorScheme(const QString &scheme,
                                                        const QPalette &systemPalette);
```

- `"light"` → a hard-coded KDE Breeze Light palette (`#eff0f1` window, `#232629` text,
  `#3daee9` highlight, `#fcfcfc` base, plus disabled roles).
- `"dark"` → a hard-coded Breeze Dark palette (`#2a2e32` window, `#fcfcfc` text, `#1b1e20`
  base, `#31363b` button, `#3daee9` highlight).
- Anything else (including `"system"`) → `systemPalette` unchanged.

`tests/tst_notebookio.cpp` `testQuickControlsStyleFallback` asserts that `system` returns the
input `Window` color, `light` has a lighter `Window` than `WindowText`, and `dark` the reverse.

### 6.4 `ensureColorSchemeFile`

```cpp
static QString AppSettings::ensureColorSchemeFile(const QString &scheme);
```

Returns an empty string for `system`. For `light`/`dark` it first looks for
`color-schemes/BreezeLight.colors` / `BreezeDark.colors` under
`QStandardPaths::GenericDataLocation`. If absent, it materializes
`SMaxPlusBreezeLight.colors` / `SMaxPlusBreezeDark.colors` under
`AppLocalDataLocation/color-schemes/` from an embedded `.colors` payload and returns that
path. This exists so KColorScheme / Breeze consumers (dialogs, `qqc2-desktop-style`) can be
pointed at a scheme file even on systems without KDE's color-scheme package.

### 6.5 `applyColorScheme`

```cpp
static void AppSettings::applyColorScheme(const QString &scheme, const QPalette &systemPalette);
```

No-op when `qApp` is null (so it is safe in non-GUI code paths). Otherwise it:

1. Resolves `ensureColorSchemeFile(scheme)` and sets the application property
   `KDE_COLOR_SCHEME_PATH` (or clears it for `system`).
2. On Qt ≥ 6.8, sets `QGuiApplication::styleHints()->setColorScheme(Light|Dark)`, or
   `unsetColorScheme()` for `system`.
3. Calls `QApplication::setPalette(buildPaletteForColorScheme(...))`.
4. Sends an `ApplicationPaletteChange` event so Kirigami, `qqc2-desktop-style`, and Breeze
   re-read the scheme path even when step 2 already changed the palette.

`main.cpp` applies it once with `settings.colorScheme()` and re-applies it from the
`colorSchemeChanged` signal, so the **Color scheme** combo box takes effect without a restart.

### 6.6 `uiStyle`, `activeUiStyle`, `breezeStyleAvailable`

| Property | Meaning | Persisted | Set by |
| --- | --- | --- | --- |
| `uiStyle` | What the user asked for: `breeze` or `fusion` | Yes (`Appearance/UiStyle`) | **Settings → Interface style**, `setUiStyle()` |
| `activeUiStyle` | What is actually loaded: `breeze` or `fusion` | **No** | `main.cpp` after `QQuickStyle::setStyle()` / env inspection |
| `breezeStyleAvailable` | Whether `org.kde.desktop` was found in the import paths | **No** | `main.cpp` via `hasQmlModule()` |

`activeUiStyle` is normalized with the same `fusion`-else-`breeze` rule as `uiStyle`. QML
compares the two: `SettingsDialog.qml` shows “Restart SMaxPlus to apply the new interface
style.” when they differ, and “Breeze style is not installed on this system; using Fusion
instead.” when `uiStyle == "breeze"` but `breezeStyleAvailable` is false.

Qt **Widgets** dialogs are matched separately: `main.cpp` calls
`QApplication::setStyle("Fusion")` when `activeUiStyle() == "fusion"`, otherwise
`QApplication::setStyle("Breeze")` when Breeze is in `QStyleFactory::keys()`.

---

## 7. Dock Layout API & Invariants

### 7.1 View IDs and the legacy `plot` → `inspector` migration

```cpp
static QStringList AppSettings::allKnownViews();   // palette, outline, pages, inspector, symbols, reference
```

`pages` is docked in the left panel and visible by default. Existing configurations that lack
it gain it as a visible left-panel tab during `ensureValidLayout()`.

Panel IDs passed to `moveViewToPanel()` are exactly `"left"` and `"right"`.

`load()` migrates the legacy dock view ID `plot` to `inspector` before validation, in
`LeftPanelViews`, `RightPanelViews`, `HiddenViews`, `ActiveLeftView`, and `ActiveRightView`.
The migration is **read-only normalization**: the rewritten values reach disk on the next
`save()` (any layout mutator). No migration version key is stored.

Verified by `tests/tst_notebookio.cpp` `testDockPanelLayoutOperations`, which writes a
`PanelLayout` group containing `plot` and then asserts that a freshly constructed
`AppSettings` reports `panelForView("inspector") == "left"`, a visible left list of
`{palette, inspector, outline, pages}`, and `activeLeftView() == "inspector"`.

### 7.2 `ensureValidLayout` invariants

`ensureValidLayout()` runs at the end of `load()`, after `toggleView()`,
`showAndFocusView()`, `moveViewToPanel()`, `resetPanelLayout()`, `setLeftPanelVisible()`,
`setRightPanelVisible()`, and `resetToDefaults()`. It enforces:

1. **No unknown IDs, no duplicates.** `LeftPanelViews` and `RightPanelViews` are filtered
   against `allKnownViews()`, keeping the first occurrence in list order.
2. **Every known view is docked exactly once.** Any known view not present in either panel is
   appended: `palette`/`outline`/`pages` → left, everything else → right. A newly introduced
   `reference` view is additionally appended to `HiddenViews`, which is why Reference is
   docked on the right but hidden on a migrated/default layout. `pages` stays visible on
   migration, so existing configurations gain the Pages tab.
3. **`HiddenViews` is a subset of the known views**, de-duplicated, order preserved.
4. **Active views are visible views.** If `ActiveLeftView` is not in
   `visibleLeftPanelViews()`, it becomes the first visible left view, or an empty string when
   the panel has none; the same for the right panel.
5. **Widths are clamped** to `180..720` (left) and `200..800` (right).

“Hidden” is orthogonal to “docked”: a hidden view keeps its panel and its position in that
panel's list and simply does not appear in `visible*PanelViews()`.

### 7.3 Layout API behavior

| Method | Behavior |
| --- | --- |
| `visibleLeftPanelViews()` / `visibleRightPanelViews()` | The panel's list minus `HiddenViews`, order preserved |
| `panelForView(viewId)` | `"left"` if in the left list, `"right"` if in the right list, **`"left"` for an unknown ID** (see note). Hidden-but-docked views still report their panel |
| `isViewShown(viewId)` | `false` if hidden; otherwise the owning panel's `*PanelVisible` flag |
| `toggleView(viewId)` | Ignores unknown IDs. If shown: hide it, and if that empties the panel's visible list, also set the panel invisible. If not shown: unhide it, make its panel visible, and make it the panel's active view |
| `showAndFocusView(viewId)` | Ignores unknown IDs. Always unhides, makes the panel visible, and activates the view |
| `moveViewToPanel(viewId, targetPanel, targetIndex = -1)` | Ignores unknown IDs and target panels other than `left`/`right`. Removes the view from both panels and from `HiddenViews`, appends when `targetIndex < 0`, otherwise inserts at the given **visible** index (hidden entries are skipped while counting). Makes the target panel visible and the view active; if the move crossed panels and the source panel has no visible views left, the source panel is hidden |
| `resetPanelLayout()` | Restores the defaults from §5.6, then `ensureValidLayout()`, `save()`, and all four panel signals |
| `setLeftPanelVisible(true)` / `setRightPanelVisible(true)` | If the panel has docked views but none visible, unhides **all** of that panel's views first, then makes the panel visible (documented by `testReopenPanelWithOnlyHiddenViews`) |
| `setActiveLeftView(id)` / `setActiveRightView(id)` | Ignored unless `id` is already in that panel's visible list |
| `setLeftPanelWidth(int)` / `setRightPanelWidth(int)` | Clamps, saves, emits `panelWidthChanged` |

Note on `panelForView`: because the function falls through to `"left"` for IDs in neither
list, an unknown ID is reported as belonging to the left panel. The public mutators validate
their input first (layout mutators against `allKnownViews()`, the active-view setters against
the panel's visible list), so this only matters for defensive callers.

Panel widths are persisted from QML only when the user releases a split handle and the panel
is at least its minimum width (`Main.qml`, `onHandlePressedChanged`), which keeps transient
zero-width layouts during hiding out of the config file.

---

## 8. Key Data Flows & Dependencies

```mermaid
flowchart LR
    subgraph cfg["KConfig (~/.config/smaxplusrc)"]
        E["Engines"]
        A["Appearance"]
        P["Plotting"]
        EA["EditorAssistance"]
        M["MCP"]
        L["PanelLayout"]
    end
    S["AppSettings"]
    MAIN["main.cpp"]
    DOC["NotebookDocument"]
    WS["WorkspaceManager"]
    MS["McpServer / McpTools"]
    QML["QML: SettingsDialog, Main, cells, Inspector"]

    cfg -- "load() on construction" --> S
    S -- "save() in persisted setters" --> cfg
    MAIN -- "hasQmlModule / resolveQuickControlsStyle / applyColorScheme" --> S
    MAIN -- "context property AppSettings" --> QML
    QML -- "property assignment" --> S
    S -- "toolStatusChanged" --> WS
    S -- "latexRendererChanged" --> DOC
    S -- "mcpSettingsChanged" --> MS
    DOC -- "read at evaluation/render time" --> S
```

### 8.1 Dependency direction

`AppSettings` depends only on Qt (`QObject`, `QPalette`, `QStandardPaths`, `QApplication`,
`QStyleHints`) and KConfig (`KConfigGroup`, `KSharedConfig`). It includes nothing from
`src/app`, `src/engine`, `src/math`, or `src/mcp`, so every other layer may depend on it.
`src/main.cpp` wires it into the QML context and into `WorkspaceManager`, `McpServer`, and
`MaximaReference`.

### 8.2 Who reads what, and when

| Consumer | Values read | Timing |
| --- | --- | --- |
| `main.cpp` | `resolvedMaximaPath`, `hasQmlModule`, `uiStyle`, `colorScheme`, `activeUiStyle`, `breezeStyleAvailable` | Once at startup (plus `toolStatusChanged` → `MaximaReference::setMaximaExecutable`) |
| `WorkspaceManager` | `resolvedGnuplotPath`, `resolvedPdflatexPath`, `resolvedDvisvgmPath`, `latexPdflatexActive` | Per export/render; also reacts to `toolStatusChanged` by calling `syncToolPaths()` on every document |
| `NotebookDocument` | `resolved*Path` (including Lua tools), `luaLintEnabled`, `luaLanguageServerEnabled`, `luaHideFormattingWarnings`, `luaCellFilesDirectory`, `luaCellExternalEditorCommand`, `defaultOutputView`, `preferFloatOutput`, `numericPrecision`, `formatMaximaSymbols`, `defaultPlotStyle`, `defaultExportPlotStyle`, `latexPdflatexActive` | On construction, before each evaluation/render/export/check round, on `latexRendererChanged` (re-sync paths + re-render LaTeX cells), on `luaToolSettingsChanged` / Lua path changes (refresh Lua checks), and on `cellFilesChanged` (compare normalised root, keep files when only the command changes) |
| `McpServer` | `mcpEnabled` | On construction and every `mcpSettingsChanged` |
| `McpTools` | All non-path preferences | On `get_settings` / `update_settings`; emits `tools/list_changed` on `mcpSettingsChanged` |
| QML | Everything except the runtime-only `active*` internals | Via property bindings; setters are invoked on control activation |

Two important consequences:

- **Preference changes are pulled, not pushed.** There is no `numericPrecisionChanged`
  connection in `NotebookDocument`; a new precision applies to the *next* evaluation because
  the value is read inside `evaluateCellForRequest()`.
- **`defaultOutputView` is a seed, not a live mode.** It is read in `addMathCell()` when a
  Math cell is created; existing cells keep their own `outputViewMode`
  ([DATA_MODEL.md](DATA_MODEL.md) §2.5).

### 8.3 Settings applied at startup (`main.cpp` sequence)

1. `KIconTheme::initTheme()`, `QApplication`, `KLocalizedString::setApplicationDomain`.
2. `KAboutData` + `KAboutData::setApplicationData()` — fixes the application name (and thus the
   KConfig file name).
3. `AppSettings settings;` — loads the config and resolves tools.
4. `MaximaReference maximaRef; maximaRef.setMaximaExecutable(settings.resolvedMaximaPath());`
   plus a `toolStatusChanged` connection that re-applies the path.
5. `WorkspaceManager workspace(&settings);` and `McpServer mcpServer(&workspace, &settings, &maximaRef);`.
6. QML type registration, then `QQmlApplicationEngine` and `engine.addImportPath(<appDir>/qml)`
   when bundled.
7. `hasQmlModule("org.kde.desktop", importPaths)` → `settings.setBreezeStyleAvailable(...)`.
8. If `QT_QUICK_CONTROLS_STYLE` is empty: `resolveQuickControlsStyle(importPaths, settings.uiStyle())`
   → `QQuickStyle::setStyle()`, add a `Fusion` fallback style for non-Fusion choices, and set
   `activeUiStyle("breeze")` for `org.kde.desktop` or `"fusion"` otherwise. If the environment
   variable is set, `activeUiStyle` is derived from it instead.
9. Match Qt Widgets: `QApplication::setStyle("Fusion")` or `"Breeze"`.
10. `AppSettings::applyColorScheme(settings.colorScheme(), initialSystemPalette);` and a
    `colorSchemeChanged` connection re-applying it.
11. Expose `AppSettings`, `ToolInstaller`, `Workspace`, `MaximaRef`, `McpServer`, and `AboutData` as context
    properties and load the `Main` QML module.

---

## 9. UI Integration

### 9.1 `SettingsDialog.qml`

`SettingsDialog.qml` is a `Kirigami.Dialog` with `standardButtons: Kirigami.Dialog.Close` and
two custom footer actions: **Reset Defaults** → `AppSettings.resetToDefaults()` and
**Re-check Tools** → `AppSettings.refreshToolStatus()`. There is **no** OK/Cancel pair: every
control writes its property on commit, so changes apply and persist immediately.

Control-to-property mapping (each control reads its property through a binding and writes it
back from a change handler):

| Dialog control | Property | Extra behavior |
| --- | --- | --- |
| Maxima executable field | `maximaPath` (`onEditingFinished`) | Placeholder shows `resolvedMaximaPath` or “Auto-detect (maxima)”; status icon is `data-success`/`data-error` from `maximaAvailable` |
| Gnuplot executable field | `gnuplotPath` | Placeholder `resolvedGnuplotPath`; icon `data-success`/`data-warning` |
| “Use pdflatex when installed” | `usePdflatex` | Disables both LaTeX path fields |
| pdflatex / dvisvgm fields | `pdflatexPath`, `dvisvgmPath` | Placeholders from `resolved*Path`; icons from `*Available` |
| Lua cell files directory | *(read-only label)*, **Change…**, **Clear now** | Shows `resolvedLuaCellFilesDirectory`; the `FolderDialog` converts through `localFileUrl()` / `localFilePath()` and lives outside `FormLayout`; **Clear now** calls `Workspace.clearLuaCellFiles()` and shows the removed count |
| Open Lua files with | `luaCellExternalEditorCommand` | Placeholder `System default, e.g. code %f` |
| Lua linting / Language server / Formatting warnings | `luaLintEnabled`, `luaLanguageServerEnabled`, `luaHideFormattingWarnings` | Checkboxes; path fields disable while a feature is off or installation is busy |
| luacheck / lua-language-server fields | `luacheckPath`, `luaLanguageServerPath` | Placeholders from `resolved*Path`; status icons from `*Available` |
| Lua tools actions | `ToolInstaller.installMissing()`, `confirmDownloads()`, `cancel()` | **Install Missing Tools** disabled while busy or awaiting confirmation; **Download and Install** / **Not Now** shown while confirming; **Cancel** shown while busy |
| Lua progress / activity / error / Download folder | *(read-only)* | Binds `ToolInstaller.progress` rows (`name`, `state`, `detail`, `percent`), `activity`, `error`, and `managedDirectory`; text labels use `Text.PlainText` |
| Floating-point precision | `numericPrecision` | SpinBox `4..64` — the same range as the clamp |
| Prefer floating-point approximations | `preferFloatOutput` | — |
| Interface style | `uiStyle` | Shows the restart/fallback note from §6.6 |
| Color scheme | `colorScheme` | Applies live |
| Editor font size | `editorFontSize` | SpinBox `8..28` |
| Default math output | `defaultOutputView` | Combo over the five view IDs |
| Symbol formatting | `formatMaximaSymbols` | — |
| Editor plot styling | `defaultPlotStyle` | Combo order `breeze`, `breeze_light`, `breeze_dark`, `gnuplot` |
| Export plot styling | `defaultExportPlotStyle` | Combo order `gnuplot`, `breeze`, `breeze_light`, `breeze_dark` |
| Automatically re-render plots | `plotConfigAutoUpdate` | — |
| Default plot size | `plotWidth` (`320..2400`), `plotHeight` (`200..1600`) | Two SpinBoxes, `stepSize: 40` |
| Autocompletion | `inlineCompletionEnabled` | — |
| Parameter hints | `parameterHintsEnabled` | — |
| Function completion inserts | `completionInsertMode` | Combo: “Name only”, “Name with parentheses”, “Name with parameter names” |
| Minimum prefix length | `completionMinPrefixLength` | SpinBox `1..4` |
| Enable local MCP server | `mcpEnabled` | — |
| Allow MCP clients to change preferences | `mcpAllowSettingsChanges` | Enabled only while `mcpEnabled` |
| Status / Client configuration | *(read-only)* | Binds `McpServer.clientConnected`, `McpServer.listening`, `McpServer.statusText`, `McpServer.clientConfigSnippet`; the snippet’s monospace size is `Math.max(8, editorFontSize - 2)` |

Every SpinBox range mirrors the corresponding C++ clamp, so the dialog cannot submit an
out-of-range value; the clamps still matter for hand-edited config files and MCP calls.

### 9.2 `Main.qml`

- **View menu**: `toggleView("palette"|"outline"|"inspector"|"symbols"|"reference")`,
  **Move View to Panel** entries calling `moveViewToPanel(id, "left"|"right")`, and
  **Reset Panel Layout** → `resetPanelLayout()`. Menu check state uses
  `isViewCurrentlyShown()`, which deliberately reads `visibleLeftPanelViews`,
  `visibleRightPanelViews`, `leftPanelVisible`, and `rightPanelVisible` so the binding
  re-evaluates whenever any of those properties changes (`panelViewsChanged` /
  `panelVisibilityChanged`).
- **Panel visibility**: `leftPanelShown` / `rightPanelShown` combine
  `*PanelVisible && visible*PanelViews.length > 0`; the split handles write
  `leftPanelWidth` / `rightPanelWidth` only when released and at least `180` / `200` px wide.
- **Dock panels**: `DockPanel` receives `viewIds: AppSettings.visibleLeftPanelViews` /
  `visibleRightPanelViews`, `activeViewId: AppSettings.activeLeftView` /
  `activeRightView`, and forwards `viewActivated`, `moveViewRequested` (→
  `moveViewToPanel`), `hideViewRequested` (→ `toggleView`), and `hidePanelRequested` back to
  `AppSettings`. `DockPanel.qml` reads no `AppSettings` properties itself
  ([`../../src/qml/DockPanel.qml`](../../src/qml/DockPanel.qml)).
- **MCP indicator**: the tab-strip button is `visible: AppSettings.mcpEnabled` and opens
  `SettingsDialog`.
- **Settings entry points**: **Help → Configure SMaxPlus…** (`Ctrl+,`) and the header
  `configure` button both call `settingsDialog.open()`; `Workspace::inspectorRequested` /
  `referenceRequested` call `showAndFocusView("inspector"|"reference")`.
- **Theme re-push**: a `Connections` block on `AppSettings::colorSchemeChanged` schedules
  `syncThemeToBackend()`, which pushes `Kirigami.Theme` colors into the workspace so Breeze
  Gnuplot styling matches a newly selected palette.

---

## 10. Verified Usage Example

### 10.1 C++ — layout, clamping, and defaults

> **Adapted, not an existing test.** This standalone program exercises the same call sequence
> as `TestNotebookIO::testDockPanelLayoutOperations` in
> [`../../tests/tst_notebookio.cpp`](../../tests/tst_notebookio.cpp) (layout order, panel
> auto-hide, `showAndFocusView`, `resetPanelLayout`). It is not part of `tests/CMakeLists.txt`
> and is not run by `ctest`; the test suite uses `QVERIFY`/`QCOMPARE` instead of the plain
> boolean checks below.

```cpp
// Adapted from tests/tst_notebookio.cpp (testDockPanelLayoutOperations).
#include "app/AppSettings.h"

#include <QCoreApplication>
#include <QStandardPaths>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    // Same isolation the test suites use: redirect KConfig out of the real ~/.config.
    QStandardPaths::setTestModeEnabled(true);

    AppSettings settings;
    settings.resetPanelLayout();

    // Defaults from §5.6: Reference is docked on the right but hidden.
    const bool leftIsDefault = settings.visibleLeftPanelViews()
        == QStringList{QStringLiteral("palette"), QStringLiteral("outline")};
    const bool rightIsDefault = settings.visibleRightPanelViews()
        == QStringList{QStringLiteral("inspector"), QStringLiteral("symbols")};
    const bool referenceHidden = !settings.isViewShown(QStringLiteral("reference"));

    // Move Inspector from the right panel to visible index 1 of the left panel.
    settings.moveViewToPanel(QStringLiteral("inspector"), QStringLiteral("left"), 1);
    const bool inspectorMoved = settings.panelForView(QStringLiteral("inspector"))
            == QStringLiteral("left")
        && settings.visibleLeftPanelViews()
            == QStringList{QStringLiteral("palette"), QStringLiteral("inspector"),
                           QStringLiteral("outline")}
        && settings.activeLeftView() == QStringLiteral("inspector");

    // Symbols is now the only visible right view; hiding it collapses the panel.
    settings.toggleView(QStringLiteral("symbols"));
    const bool panelCollapsed = !settings.isViewShown(QStringLiteral("symbols"))
        && !settings.rightPanelVisible();

    // showAndFocusView() re-opens the panel and activates the view.
    settings.showAndFocusView(QStringLiteral("symbols"));
    const bool symbolsFocused = settings.isViewShown(QStringLiteral("symbols"))
        && settings.rightPanelVisible()
        && settings.activeRightView() == QStringLiteral("symbols");

    // Width setters clamp to the documented ranges (180..720 / 200..800).
    settings.setLeftPanelWidth(10);
    settings.setRightPanelWidth(5000);
    const bool widthsClamped = settings.leftPanelWidth() == 180
        && settings.rightPanelWidth() == 800;

    return (leftIsDefault && rightIsDefault && referenceHidden && inspectorMoved
            && panelCollapsed && symbolsFocused && widthsClamped)
               ? 0
               : 1;
}
```

Notes:

- `AppSettings` construction performs the KConfig load and tool resolution; no additional
  initialization call is required.
- The example never calls `applyColorScheme()`, so it needs no `QApplication`/`QGuiApplication`;
  the class still links Qt Gui because `AppSettings.h` includes `QPalette`. In the real app
  `applyColorScheme()` is called from `main.cpp` after `QApplication` exists (it returns early
  when `qApp` is null).
- `QStandardPaths::setTestModeEnabled(true)` must be called before the first `AppSettings`
  instance, exactly as `tests/tst_undo.cpp` does in `initTestCase()`.

### 10.2 QML — binding a control to a property

> Excerpted in shape from [`../../src/qml/SettingsDialog.qml`](../../src/qml/SettingsDialog.qml)
> (the **Editor plot styling** combo box). `AppSettings` is the root context property set in
> `main.cpp`.

```qml
Controls.ComboBox {
    Kirigami.FormData.label: i18n("Editor plot styling:")
    readonly property var styleIds: ["breeze", "breeze_light", "breeze_dark", "gnuplot"]
    model: [i18n("System Theme"), i18n("Light"), i18n("Dark"), i18n("Classic Gnuplot")]
    currentIndex: Math.max(0, styleIds.indexOf(AppSettings.defaultPlotStyle))
    onActivated: (idx) => AppSettings.defaultPlotStyle = styleIds[idx]
}
```

Reading `AppSettings.defaultPlotStyle` creates the binding; assigning through
`onActivated` calls `setDefaultPlotStyle()`, which normalizes the value, writes and syncs
KConfig, and emits `defaultPlotStyleChanged` (plus `syncPlotThemeWithBreezeChanged` when the
derived sync flag flips).

---

## 11. Tests Referencing Settings

| Test | File | What it verifies |
| --- | --- | --- |
| `testDockPanelLayoutOperations` | [`../../tests/tst_notebookio.cpp`](../../tests/tst_notebookio.cpp) | Visible lists, within-panel reorder, cross-panel move via visible index, `toggleView` auto-hiding an emptied panel, `showAndFocusView`, `resetPanelLayout`, the legacy `plot`→`inspector` migration, hidden-by-default Reference, plot/export style allow-lists, `plotConfigAutoUpdate`, completion defaults and validation, `defaultOutputView` validation, `uiStyle`/`colorScheme` validation and reset |
| `testReopenPanelWithOnlyHiddenViews` | same | `setLeftPanelVisible(true)` / `setRightPanelVisible(true)` unhide all panel views when every view is hidden; exactly one `panelViewsChanged` per call; values survive a fresh `AppSettings` |
| `testDirectoryIsNotAnExecutable` | same | A directory in `MaximaPath` resolves to an empty `resolvedMaximaPath` |
| `testQuickControlsStyleFallback` | same | `hasQmlModule`, `resolveQuickControlsStyle` (fallback, env override, mock `qmldir`), `buildPaletteForColorScheme`, `ensureColorSchemeFile` |
| `TestUndo::initTestCase` + all slots | [`../../tests/tst_undo.cpp`](../../tests/tst_undo.cpp) | `AppSettings` construction under `QStandardPaths::setTestModeEnabled(true)` as a dependency of `NotebookDocument` |

---

## 12. Related Documents

- [ARCHITECTURE.md](ARCHITECTURE.md) §4.1–4.2 — startup sequence and the settings subsystem
  summary.
- [BUILDING.md](BUILDING.md) — dependencies (KConfig, Breeze), build targets, headless tests.
- [DATA_MODEL.md](DATA_MODEL.md) — `PlotSpec` style defaults and `outputViewMode`, which the
  settings here seed.
- [WORKSPACE.md](WORKSPACE.md) — how `WorkspaceManager` and `NotebookDocument` consume tool
  paths and theme values.
- [GNUPLOT_ENGINE.md](GNUPLOT_ENGINE.md) — how `defaultPlotStyle` / `defaultExportPlotStyle`
  become a `GnuplotTheme`.
- [LATEX_ENGINE.md](LATEX_ENGINE.md) — how `usePdflatex`, `latexAvailable()`, and
  `latexPdflatexActive()` gate external LaTeX.
- [MCP.md](MCP.md) — `get_settings` / `update_settings`, the read-only path keys,
  and the `mcpSettingsChanged` → `tools/list_changed` bridge.
- [Glossary](../GLOSSARY.md) — **dock panel**, **tool view**, **active view**, **hidden view**,
  **pdflatex active**.
