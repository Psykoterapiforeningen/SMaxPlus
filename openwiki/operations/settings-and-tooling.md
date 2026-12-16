---
title: Settings, Tool Detection, and Installation
type: "Reference"
openwiki_generated: true
verified:
  - by: openwiki/0.9.0
    at: 2026-12-16T10:12:01.383Z
sources:
  - id: openwiki-source-8037e2358a2c4f9b2c722a11
    resource: repo://AGENTS.md
  - id: openwiki-source-2e3cce1059d3d2606e2c535c
    resource: repo://src/app/AppSettings.cpp
  - id: openwiki-source-478cabdcee93ad207f47355a
    resource: repo://src/app/AppSettings.h
  - id: openwiki-source-585dde2db015735f55422bdd
    resource: repo://src/app/ToolInstaller.cpp
  - id: openwiki-source-faeec8b9a6e87871bbd998f5
    resource: repo://src/app/ToolInstaller.h
  - id: openwiki-source-025afc994c0a07604aa2ec1b
    resource: repo://src/app/ToolPackageInstaller.cpp
  - id: openwiki-source-1556a7b8205a8a55c574b164
    resource: repo://src/app/ToolPackageInstaller.h
  - id: openwiki-source-6951d86ad045f4d63f31cd46
    resource: repo://tests/tst_appsettings.cpp
  - id: openwiki-source-a19d39d1bdf6227f20198f32
    resource: repo://tests/tst_toolinstaller.cpp
  - id: openwiki-source-7d4084252cd2840f19f9a784
    resource: repo://tests/tst_toolpackageinstaller.cpp
generated: { by: "pi", at: "2026-12-16T10:12:01.383Z" }
---

`AppSettings` is the QML-exposed settings object backed by KConfig (`KSharedConfig::openConfig()`). It loads values in its constructor, resolves tool executables, saves on each setter, and emits targeted change notifications. KConfig groups keep recovery, engine paths, appearance, plotting, editor assistance, Lua cell files, MCP, and dock layout settings separate.

## Configuration Keys and Defaults

- **Recovery**: `AutosaveSeconds` defaults to 30 and is clamped to 0–3600.
- **Engines**: `MaximaPath`, `GnuplotPath`, `PdflatexPath`, `DvisvgmPath`, `LuacheckPath`, and `LuaLanguageServerPath` default to empty (meaning auto-detection). `UsePdflatex` defaults to true, `NumericPrecision` to 16 (clamped 4–64), `PreferFloatOutput` to false, `LuaLintEnabled` to true, `LuaLanguageServerEnabled` to false, and `LuaHideFormattingWarnings` to true.
- **Appearance**: `EditorFontSize` defaults to 11 (clamped 8–28), `FormatMaximaSymbols` to true, `DefaultOutputView` to `math2d` (allowed: `math2d`, `unicode2d`, `linear`, `latex`, `maxima`), `UiStyle` to `breeze` (or `fusion`), and `ColorScheme` to `system` (or `light`/`dark`).
- **Plotting**: `PlotWidth` defaults to 760 (clamped 320–2400), `PlotHeight` to 440 (clamped 200–1600), `DefaultPlotStyle` and `DefaultExportPlotStyle` to `breeze`/`gnuplot`, `SyncPlotThemeWithBreeze` and `PlotConfigAutoUpdate` to true.
- **Editor assistance**: `InlineCompletionEnabled` and `ParameterHintsEnabled` default to true, `CompletionMinPrefixLength` to 2 (clamped 1–4), and `CompletionInsertMode` to `parens`.
- **Lua cell files**: `LuaCellFilesDirectory` defaults to the platform default when unset; `LuaCellExternalEditorCommand` is empty by default.
- **MCP**: `Enabled` and `AllowSettingsChanges` both default to false.
- **Layout**: `LeftPanelViews` defaults to `palette, outline, pages`; `RightPanelViews` to `inspector, symbols, reference`; `HiddenViews` to `reference`; both panels are visible; `LeftPanelWidth` defaults to 270 (clamped 180–720), `RightPanelWidth` to 360 (clamped 200–800), and active views to `palette`/`inspector`.

Invalid or out-of-range values are normalized on load and on setters. `resetToDefaults()` restores these defaults, saves, and emits change signals only for values that changed.

## Dock Views and Layout Invariants

`AppSettings::allKnownViews()` is the authoritative six-view list: `palette`, `outline`, `pages`, `inspector`, `symbols`, and `reference`. `ensureValidLayout()` removes duplicate/unknown entries, moves hidden views out of visible ordering, guarantees every known view has a panel, keeps hidden state consistent, and repairs active-view and width values. `isViewShown()` requires a known view that is not hidden and whose panel is visible.

`toggleView()` hides a view and collapses its panel when it was the last visible view, or unhides/activates it. `showAndFocusView()` makes a view visible and active. `moveViewToPanel()` removes the view from both panels and hidden lists, inserts it into the target panel (optionally before a visible index), activates it, and collapses an emptied opposite panel. `resetPanelLayout()` restores the default ordering, visibility, widths, and active views.

When adding or renaming a dock view, update `AppSettings::allKnownViews()`, `DockPanel.qml`, `Main.qml`, and `tests/tst_notebookio.cpp`. QML helpers that check view visibility must read reactive `AppSettings` properties explicitly so bindings re-evaluate when `panelLayoutChanged` fires.

## Executable Resolution and Tool Status

`resolveExecutable(configuredPath, defaultName)` trims the configured path and accepts it when it names an executable file; otherwise it tries `QStandardPaths::findExecutable(trimmed)`. A configured path that no longer resolves falls back only to a managed downloaded copy, not PATH, so a typo remains visible rather than silently running another installation. With no configured path, the managed tool in `<AppLocalDataLocation>/tools/<key>/...` is preferred over PATH. If PATH fails for `maxima` or `gnuplot` on Windows, the resolver consults Uninstall registry entries under HKCU/HKLM for 64-bit and 32-bit registry views, including Maxima installs that bundle Gnuplot.

`refreshToolStatus()` resolves Maxima, Gnuplot, `pdflatex`, `dvisvgm`, `luacheck`, and `lua-language-server`, stores the resolved paths, and emits `toolStatusChanged` when any change. LaTeX changes also emit `latexRendererChanged`. Availability helpers check non-empty resolved paths; `latexAvailable()` requires both `pdflatex` and `dvisvgm`, and `latexPdflatexActive()` additionally requires `UsePdflatex`.

## Tool Installation Flows

`ToolInstaller` identifies missing tools from `AppSettings` status. Maxima and Gnuplot are checked unconditionally; `luacheck` is considered only when `LuaLintEnabled` is on, and `lua-language-server` only when `LuaLanguageServerEnabled` is on. It exposes per-tool progress rows (`name`, `state`, `detail`, `percent`, `version`), a one-line activity message, errors, and an `awaitingConfirmation` flag.

The package-manager backend is selected by platform:

- **Linux**: `linuxBackend("/usr/bin")` requires `/usr/bin/pkexec` and uses absolute paths under `/usr/bin` for `apt-get`, `dnf`, `pacman`, or `zypper` (never PATH, notebook data, or user-supplied paths). apt-get installs `maxima`, `gnuplot`, and `lua-check` (no lua-language-server); pacman installs `maxima`, `gnuplot`, `luacheck`, and `lua-language-server`; dnf/zypper and unrecognized managers install only Maxima and Gnuplot. Commands are elevated through `pkexec --disable-internal-agent`.
- **Windows**: `winget` is located under `%LOCALAPPDATA%/Microsoft/WindowsApps/winget.exe` and invoked with `--source winget --exact --no-upgrade --disable-interactivity --id`; Maxima is `MaximaTeam.Maxima`, Gnuplot `gnuplot.gnuplot`, and Lua language server `LuaLS.lua-language-server`. Luacheck has no verified winget identifier, so it is offered as a download where available. Winget installs one package per invocation; other package managers batch installable packages in one command.
- **Other platforms**: no system backend is returned, leaving manual guidance or supported downloads.

`installMissing()` builds the rows, runs the package manager through a detached `QProcess` with stdin closed and merged output, and records tools that became available even if the command later fails. Package-manager failure still offers downloads for tools the manager does not carry. Tools with a pinned download require user consent: they enter an approval state, `activity()` shows what is ready, and nothing is fetched until `confirmDownloads()`. `cancel()` stops pending or running work.

`ToolPackageInstaller` only downloads two tools: single-executable `luacheck` and the `lua-language-server` archive. Each asset is pinned by version, URL, byte count, and SHA-256; an empty or mismatched digest fails closed and writes/executes nothing. Downloads are limited to 64 MiB; unpacked archives are bounded to 256 MiB and 10,000 entries. Archives are staged in a sibling directory, validated through verbose tar listings to reject links, special files, absolute/traversing names, Windows trailing-dot/space aliases and alternate streams, and only replace an existing install after verification and extraction succeed. `managedRoot()` is `<AppLocalDataLocation>/tools`; each tool installs into `<root>/<key>`.

## Tests and Isolation

Settings, installer, and package-installer suites call `QStandardPaths::setTestModeEnabled(true)` in `initTestCase()`, keeping KConfig and managed downloads out of the real user profile. `tst_appsettings` covers defaults/reset, Lua paths and toggles, managed-tool resolution precedence, legacy page-view migration, clamping/validation, KConfig round trips, tool resolution/LaTeX flags, legacy sync-plot-theme migration, color schemes, and panel layout edge cases.

`tst_toolinstaller` uses a stand-in backend process and temporary files (no package manager, network, or admin access), covering Linux and Windows command construction, Windows bundled Gnuplot/install locations, install-once/refresh behavior, re-checks and overrides, partial failure/retry, feature-gated Lua tools, apt/pacman package names, uninstallable-tool reporting, progress rows, download consent/checksum rejection, cancellation leaving no install, failure still offering downloads, no-op when tools exist, and unavailable/canceled starts. `tst_toolpackageinstaller` injects a local fetcher and covers digest handling, pinned platforms/assets, managed root placement, single-file installs, checksum mismatch/disk preservation, empty/oversized downloads, progress, archive extraction and escape/symlink rejection, verbose listing restrictions, reinstall replacement, and an opt-in live download gated by `SMAX_LIVE_DOWNLOAD=1`; archive tests skip when no tar program is available, and symlink fixtures skip on Windows.
