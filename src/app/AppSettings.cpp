#include "AppSettings.h"
#include "ToolPackageInstaller.h"

#include <KConfigGroup>
#include <KSharedConfig>

#include <QApplication>
#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QSaveFile>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QStyleHints>
#include <QUrl>
#include <algorithm>

AppSettings::AppSettings(QObject *parent)
    : QObject(parent)
{
    load();
    refreshToolStatus();
}

QStringList AppSettings::allKnownViews()
{
    return {
        QStringLiteral("palette"),
        QStringLiteral("outline"),
        QStringLiteral("pages"),
        QStringLiteral("inspector"),
        QStringLiteral("symbols"),
        QStringLiteral("reference"),
    };
}

QString AppSettings::managedToolExecutable(const QString &name)
{
    if (name.isEmpty()) {
        return {};
    }
    const QString root = ToolPackageInstaller::managedRoot();
    if (root.isEmpty()) {
        return {};
    }
    QString executableName = name;
#ifdef Q_OS_WIN
    executableName += QStringLiteral(".exe");
#endif
    const QFileInfo info(QDir(ToolPackageInstaller::installDirectory(name, root))
                             .filePath(QStringLiteral("bin/") + executableName));
    return info.isFile() && info.isExecutable() ? info.absoluteFilePath() : QString();
}

QString AppSettings::resolveExecutable(const QString &configuredPath, const QString &defaultName)
{
    const QString trimmed = configuredPath.trimmed();
    if (!trimmed.isEmpty()) {
        const QFileInfo fi(trimmed);
        if (fi.isFile() && fi.isExecutable()) {
            return fi.absoluteFilePath();
        }
        const QString found = QStandardPaths::findExecutable(trimmed);
        if (!found.isEmpty()) {
            return found;
        }
        // A configured path that no longer resolves must not hide a managed
        // download. Do not fall back to PATH here: an explicit typo should stay
        // visible instead of silently running a different copy.
        return managedToolExecutable(defaultName);
    }
    // A tool downloaded into the share directory is an explicit choice, so it is
    // preferred over whatever PATH happens to carry.
    const QString managed = managedToolExecutable(defaultName);
    if (!managed.isEmpty()) {
        return managed;
    }
    const QString path = QStandardPaths::findExecutable(defaultName);
#ifdef Q_OS_WIN
    // Installers cannot update the running application's PATH.
    if (path.isEmpty() && (defaultName == QStringLiteral("maxima") || defaultName == QStringLiteral("gnuplot"))) {
        for (const auto &root : {QStringLiteral("HKEY_CURRENT_USER"), QStringLiteral("HKEY_LOCAL_MACHINE")}) {
            for (const auto format : {QSettings::Registry64Format, QSettings::Registry32Format}) {
                const QSettings registry(root + QStringLiteral("\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall"), format);
                const QString registered = registeredToolPath(registry, defaultName);
                if (!registered.isEmpty()) {
                    return registered;
                }
            }
        }
    }
#endif
    return path;
}

QString AppSettings::registeredToolPath(const QSettings &registry, const QString &name)
{
    const bool gnuplot = name == QStringLiteral("gnuplot");
    if (!gnuplot && name != QStringLiteral("maxima")) {
        return {};
    }
    QString bundled;
    for (const auto &group : registry.childGroups()) {
        const bool maxima = group.startsWith(QStringLiteral("maxima-"), Qt::CaseInsensitive);
        if (!maxima && (!gnuplot || !registry.value(group + QStringLiteral("/DisplayName")).toString()
                                         .startsWith(QStringLiteral("gnuplot"), Qt::CaseInsensitive))) {
            continue;
        }
        QString location = registry.value(group + QStringLiteral("/InstallLocation")).toString();
        if (location.isEmpty() && maxima) {
            // Some NSIS releases only register the path to their uninstaller.
            const QString command = registry.value(group + QStringLiteral("/UninstallString")).toString();
            const QString file = command.startsWith(QLatin1Char('"')) ? command.section(QLatin1Char('"'), 1, 1) : command;
            if (QDir::isAbsolutePath(file)) {
                location = QFileInfo(file).absolutePath();
            }
        }
        if (!QDir::isAbsolutePath(location)) {
            continue;
        }
        QStringList candidates;
        if (!gnuplot) {
            candidates = {QStringLiteral("bin/maxima.bat"), QStringLiteral("bin/maxima.exe")};
        } else if (maxima) {
            candidates = {QStringLiteral("gnuplot/bin/gnuplot.exe"), QStringLiteral("gnuplot/gnuplot.exe")};
        } else {
            candidates = {QStringLiteral("bin/gnuplot.exe")};
        }
        for (const auto &candidate : candidates) {
            const QFileInfo file(QDir(location), candidate);
            if (file.isFile() && file.isExecutable()) {
                if (!gnuplot || !maxima) {
                    return file.absoluteFilePath();
                }
                bundled = file.absoluteFilePath();
                break;
            }
        }
    }
    return bundled;
}

void AppSettings::ensureValidLayout()
{
    const QStringList known = allKnownViews();
    QSet<QString> seen;

    auto sanitize = [&](QStringList &list) {
        QStringList clean;
        for (const QString &v : list) {
            if (known.contains(v) && !seen.contains(v)) {
                seen.insert(v);
                clean.append(v);
            }
        }
        list = std::move(clean);
    };

    sanitize(m_leftPanelViews);
    sanitize(m_rightPanelViews);

    // Ensure every known view belongs to a panel
    for (const QString &v : known) {
        if (!seen.contains(v)) {
            if (v == QStringLiteral("palette") || v == QStringLiteral("outline") || v == QStringLiteral("pages")) {
                m_leftPanelViews.append(v);
            } else {
                m_rightPanelViews.append(v);
                // Keep newly introduced Reference panel hidden by default on config migration
                if (v == QStringLiteral("reference") && !m_hiddenViews.contains(v)) {
                    m_hiddenViews.append(v);
                }
            }
        }
    }

    QStringList cleanHidden;
    for (const QString &v : m_hiddenViews) {
        if (known.contains(v) && !cleanHidden.contains(v)) {
            cleanHidden.append(v);
        }
    }
    m_hiddenViews = std::move(cleanHidden);

    const QStringList visLeft = visibleLeftPanelViews();
    if (!visLeft.contains(m_activeLeftView)) {
        m_activeLeftView = visLeft.isEmpty() ? QString() : visLeft.first();
    }
    const QStringList visRight = visibleRightPanelViews();
    if (!visRight.contains(m_activeRightView)) {
        m_activeRightView = visRight.isEmpty() ? QString() : visRight.first();
    }

    m_leftPanelWidth = std::clamp(m_leftPanelWidth, 180, 720);
    m_rightPanelWidth = std::clamp(m_rightPanelWidth, 200, 800);
}

void AppSettings::load()
{
    const auto cfg = KSharedConfig::openConfig();
    const KConfigGroup recovery = cfg->group(QStringLiteral("Recovery"));
    m_autosaveSeconds = std::clamp(recovery.readEntry(QStringLiteral("AutosaveSeconds"), 30), 0, 3600);
    const KConfigGroup engine = cfg->group(QStringLiteral("Engines"));
    m_maximaPath = engine.readEntry(QStringLiteral("MaximaPath"), QString());
    m_gnuplotPath = engine.readEntry(QStringLiteral("GnuplotPath"), QString());
    m_pdflatexPath = engine.readEntry(QStringLiteral("PdflatexPath"), QString());
    m_dvisvgmPath = engine.readEntry(QStringLiteral("DvisvgmPath"), QString());
    m_usePdflatex = engine.readEntry(QStringLiteral("UsePdflatex"), true);
    m_numericPrecision = std::clamp(engine.readEntry(QStringLiteral("NumericPrecision"), 16), 4, 64);
    m_preferFloatOutput = engine.readEntry(QStringLiteral("PreferFloatOutput"), false);

    const KConfigGroup appearance = cfg->group(QStringLiteral("Appearance"));
    m_editorFontSize = std::clamp(appearance.readEntry(QStringLiteral("EditorFontSize"), 11), 8, 28);
    m_formatMaximaSymbols = appearance.readEntry(QStringLiteral("FormatMaximaSymbols"), true);
    const QString rawOutputView = appearance.readEntry(QStringLiteral("DefaultOutputView"), QStringLiteral("math2d"));
    if (rawOutputView == QStringLiteral("math2d")
        || rawOutputView == QStringLiteral("unicode2d")
        || rawOutputView == QStringLiteral("linear")
        || rawOutputView == QStringLiteral("latex")
        || rawOutputView == QStringLiteral("maxima")) {
        m_defaultOutputView = rawOutputView;
    } else {
        m_defaultOutputView = QStringLiteral("math2d");
    }
    const QString rawUiStyle = appearance.readEntry(QStringLiteral("UiStyle"), QStringLiteral("breeze")).trimmed().toLower();
    m_uiStyle = (rawUiStyle == QStringLiteral("fusion")) ? QStringLiteral("fusion") : QStringLiteral("breeze");
    const QString rawColorScheme = appearance.readEntry(QStringLiteral("ColorScheme"), QStringLiteral("system")).trimmed().toLower();
    if (rawColorScheme == QStringLiteral("light") || rawColorScheme == QStringLiteral("dark")) {
        m_colorScheme = rawColorScheme;
    } else {
        m_colorScheme = QStringLiteral("system");
    }

    const KConfigGroup plotting = cfg->group(QStringLiteral("Plotting"));
    m_plotWidth = std::clamp(plotting.readEntry(QStringLiteral("PlotWidth"), 760), 320, 2400);
    m_plotHeight = std::clamp(plotting.readEntry(QStringLiteral("PlotHeight"), 440), 200, 1600);
    auto sanitizeStyle = [](const QString &s, const QString &fallback) -> QString {
        if (s == QStringLiteral("breeze")
            || s == QStringLiteral("breeze_light")
            || s == QStringLiteral("breeze_dark")
            || s == QStringLiteral("gnuplot")) {
            return s;
        }
        return fallback;
    };
    m_defaultPlotStyle = sanitizeStyle(
        plotting.readEntry(QStringLiteral("DefaultPlotStyle"), QStringLiteral("breeze")),
        QStringLiteral("breeze"));
    // Migrate the legacy boolean toggle to the explicit plot style.
    if (!plotting.hasKey(QStringLiteral("DefaultPlotStyle"))
        && plotting.hasKey(QStringLiteral("SyncPlotThemeWithBreeze"))) {
        m_defaultPlotStyle = plotting.readEntry(QStringLiteral("SyncPlotThemeWithBreeze"), true)
                                 ? QStringLiteral("breeze")
                                 : QStringLiteral("gnuplot");
    }
    m_defaultExportPlotStyle = sanitizeStyle(
        plotting.readEntry(QStringLiteral("DefaultExportPlotStyle"), QStringLiteral("gnuplot")),
        QStringLiteral("gnuplot"));
    m_syncPlotThemeWithBreeze = (m_defaultPlotStyle != QStringLiteral("gnuplot"));
    m_plotConfigAutoUpdate = plotting.readEntry(QStringLiteral("PlotConfigAutoUpdate"), true);

    const KConfigGroup assistance = cfg->group(QStringLiteral("EditorAssistance"));
    m_inlineCompletionEnabled = assistance.readEntry(QStringLiteral("InlineCompletionEnabled"), true);
    m_parameterHintsEnabled = assistance.readEntry(QStringLiteral("ParameterHintsEnabled"), true);
    m_completionMinPrefixLength = std::clamp(assistance.readEntry(QStringLiteral("CompletionMinPrefixLength"), 2), 1, 4);
    const QString rawInsertMode = assistance.readEntry(QStringLiteral("CompletionInsertMode"), QStringLiteral("parens"));
    if (rawInsertMode == QStringLiteral("name") || rawInsertMode == QStringLiteral("parens") || rawInsertMode == QStringLiteral("params")) {
        m_completionInsertMode = rawInsertMode;
    } else {
        m_completionInsertMode = QStringLiteral("parens");
    }

    m_luacheckPath = engine.readEntry(QStringLiteral("LuacheckPath"), QString());
    m_luaLanguageServerPath = engine.readEntry(QStringLiteral("LuaLanguageServerPath"), QString());
    m_luaLintEnabled = engine.readEntry(QStringLiteral("LuaLintEnabled"), true);
    m_luaLanguageServerEnabled = engine.readEntry(QStringLiteral("LuaLanguageServerEnabled"), false);
    m_luaHideFormattingWarnings = engine.readEntry(QStringLiteral("LuaHideFormattingWarnings"), true);

    const KConfigGroup cellFiles = cfg->group(QStringLiteral("CellFiles"));
    m_luaCellFilesDirectory = cellFiles.readEntry(QStringLiteral("LuaCellFilesDirectory"), QString()).trimmed();
    m_luaCellExternalEditorCommand =
        cellFiles.readEntry(QStringLiteral("LuaCellExternalEditorCommand"), QString()).trimmed();

    const KConfigGroup mcp = cfg->group(QStringLiteral("MCP"));
    m_mcpEnabled = mcp.readEntry(QStringLiteral("Enabled"), false);
    m_mcpAllowSettingsChanges = mcp.readEntry(QStringLiteral("AllowSettingsChanges"), false);

    const KConfigGroup layout = cfg->group(QStringLiteral("PanelLayout"));
    auto migrateViewId = [](const QString &id) -> QString {
        return id == QStringLiteral("plot") ? QStringLiteral("inspector") : id;
    };
    auto migrateViewList = [&](QStringList list) -> QStringList {
        for (QString &v : list) {
            v = migrateViewId(v);
        }
        return list;
    };
    m_leftPanelViews = migrateViewList(layout.readEntry(
        QStringLiteral("LeftPanelViews"),
        QStringList{QStringLiteral("palette"), QStringLiteral("outline"), QStringLiteral("pages")}));
    m_rightPanelViews = migrateViewList(layout.readEntry(QStringLiteral("RightPanelViews"),
                                                         QStringList{QStringLiteral("inspector"), QStringLiteral("symbols"), QStringLiteral("reference")}));
    m_hiddenViews = migrateViewList(layout.readEntry(QStringLiteral("HiddenViews"), QStringList{QStringLiteral("reference")}));
    m_leftPanelVisible = layout.readEntry(QStringLiteral("LeftPanelVisible"), true);
    m_rightPanelVisible = layout.readEntry(QStringLiteral("RightPanelVisible"), true);
    m_leftPanelWidth = layout.readEntry(QStringLiteral("LeftPanelWidth"), 270);
    m_rightPanelWidth = layout.readEntry(QStringLiteral("RightPanelWidth"), 360);
    m_activeLeftView = migrateViewId(layout.readEntry(QStringLiteral("ActiveLeftView"), QStringLiteral("palette")));
    m_activeRightView = migrateViewId(layout.readEntry(QStringLiteral("ActiveRightView"), QStringLiteral("inspector")));

    ensureValidLayout();
}

void AppSettings::save()
{
    auto cfg = KSharedConfig::openConfig();
    KConfigGroup recovery = cfg->group(QStringLiteral("Recovery"));
    recovery.writeEntry(QStringLiteral("AutosaveSeconds"), m_autosaveSeconds);
    KConfigGroup engine = cfg->group(QStringLiteral("Engines"));
    engine.writeEntry(QStringLiteral("MaximaPath"), m_maximaPath);
    engine.writeEntry(QStringLiteral("GnuplotPath"), m_gnuplotPath);
    engine.writeEntry(QStringLiteral("PdflatexPath"), m_pdflatexPath);
    engine.writeEntry(QStringLiteral("DvisvgmPath"), m_dvisvgmPath);
    engine.writeEntry(QStringLiteral("UsePdflatex"), m_usePdflatex);
    engine.writeEntry(QStringLiteral("NumericPrecision"), m_numericPrecision);
    engine.writeEntry(QStringLiteral("PreferFloatOutput"), m_preferFloatOutput);

    KConfigGroup appearance = cfg->group(QStringLiteral("Appearance"));
    appearance.writeEntry(QStringLiteral("EditorFontSize"), m_editorFontSize);
    appearance.writeEntry(QStringLiteral("DefaultOutputView"), m_defaultOutputView);
    appearance.writeEntry(QStringLiteral("FormatMaximaSymbols"), m_formatMaximaSymbols);
    appearance.writeEntry(QStringLiteral("UiStyle"), m_uiStyle);
    appearance.writeEntry(QStringLiteral("ColorScheme"), m_colorScheme);

    KConfigGroup plotting = cfg->group(QStringLiteral("Plotting"));
    plotting.writeEntry(QStringLiteral("PlotWidth"), m_plotWidth);
    plotting.writeEntry(QStringLiteral("PlotHeight"), m_plotHeight);
    plotting.writeEntry(QStringLiteral("DefaultPlotStyle"), m_defaultPlotStyle);
    plotting.writeEntry(QStringLiteral("DefaultExportPlotStyle"), m_defaultExportPlotStyle);
    plotting.writeEntry(QStringLiteral("SyncPlotThemeWithBreeze"), m_syncPlotThemeWithBreeze);
    plotting.writeEntry(QStringLiteral("PlotConfigAutoUpdate"), m_plotConfigAutoUpdate);

    KConfigGroup assistance = cfg->group(QStringLiteral("EditorAssistance"));
    assistance.writeEntry(QStringLiteral("InlineCompletionEnabled"), m_inlineCompletionEnabled);
    assistance.writeEntry(QStringLiteral("ParameterHintsEnabled"), m_parameterHintsEnabled);
    assistance.writeEntry(QStringLiteral("CompletionMinPrefixLength"), m_completionMinPrefixLength);
    assistance.writeEntry(QStringLiteral("CompletionInsertMode"), m_completionInsertMode);

    engine.writeEntry(QStringLiteral("LuacheckPath"), m_luacheckPath);
    engine.writeEntry(QStringLiteral("LuaLanguageServerPath"), m_luaLanguageServerPath);
    engine.writeEntry(QStringLiteral("LuaLintEnabled"), m_luaLintEnabled);
    engine.writeEntry(QStringLiteral("LuaLanguageServerEnabled"), m_luaLanguageServerEnabled);
    engine.writeEntry(QStringLiteral("LuaHideFormattingWarnings"), m_luaHideFormattingWarnings);

    KConfigGroup cellFiles = cfg->group(QStringLiteral("CellFiles"));
    cellFiles.writeEntry(QStringLiteral("LuaCellFilesDirectory"), m_luaCellFilesDirectory);
    cellFiles.writeEntry(QStringLiteral("LuaCellExternalEditorCommand"), m_luaCellExternalEditorCommand);

    KConfigGroup mcp = cfg->group(QStringLiteral("MCP"));
    mcp.writeEntry(QStringLiteral("Enabled"), m_mcpEnabled);
    mcp.writeEntry(QStringLiteral("AllowSettingsChanges"), m_mcpAllowSettingsChanges);

    KConfigGroup layout = cfg->group(QStringLiteral("PanelLayout"));
    layout.writeEntry(QStringLiteral("LeftPanelViews"), m_leftPanelViews);
    layout.writeEntry(QStringLiteral("RightPanelViews"), m_rightPanelViews);
    layout.writeEntry(QStringLiteral("HiddenViews"), m_hiddenViews);
    layout.writeEntry(QStringLiteral("LeftPanelVisible"), m_leftPanelVisible);
    layout.writeEntry(QStringLiteral("RightPanelVisible"), m_rightPanelVisible);
    layout.writeEntry(QStringLiteral("LeftPanelWidth"), m_leftPanelWidth);
    layout.writeEntry(QStringLiteral("RightPanelWidth"), m_rightPanelWidth);
    layout.writeEntry(QStringLiteral("ActiveLeftView"), m_activeLeftView);
    layout.writeEntry(QStringLiteral("ActiveRightView"), m_activeRightView);

    cfg->sync();
}

void AppSettings::refreshToolStatus()
{
    const QString newMaxima = resolveExecutable(m_maximaPath, QStringLiteral("maxima"));
    const QString newGnuplot = resolveExecutable(m_gnuplotPath, QStringLiteral("gnuplot"));
    const QString newPdflatex = resolveExecutable(m_pdflatexPath, QStringLiteral("pdflatex"));
    const QString newDvisvgm = resolveExecutable(m_dvisvgmPath, QStringLiteral("dvisvgm"));
    const QString newLuacheck = resolveExecutable(m_luacheckPath, QStringLiteral("luacheck"));
    const QString newLuaLanguageServer =
        resolveExecutable(m_luaLanguageServerPath, QStringLiteral("lua-language-server"));
    const bool latexChanged = (newPdflatex != m_resolvedPdflatexPath || newDvisvgm != m_resolvedDvisvgmPath);
    const bool luaToolsChanged =
        (newLuacheck != m_resolvedLuacheckPath || newLuaLanguageServer != m_resolvedLuaLanguageServerPath);
    if (newMaxima != m_resolvedMaximaPath || newGnuplot != m_resolvedGnuplotPath || latexChanged
        || luaToolsChanged) {
        m_resolvedMaximaPath = newMaxima;
        m_resolvedGnuplotPath = newGnuplot;
        m_resolvedPdflatexPath = newPdflatex;
        m_resolvedDvisvgmPath = newDvisvgm;
        m_resolvedLuacheckPath = newLuacheck;
        m_resolvedLuaLanguageServerPath = newLuaLanguageServer;
        Q_EMIT toolStatusChanged();
        if (latexChanged) {
            Q_EMIT latexRendererChanged();
        }
    }
}

void AppSettings::resetToDefaults()
{
    const bool maximaPathDiff = !m_maximaPath.isEmpty();
    const bool gnuplotPathDiff = !m_gnuplotPath.isEmpty();
    const bool pdflatexPathDiff = !m_pdflatexPath.isEmpty();
    const bool dvisvgmPathDiff = !m_dvisvgmPath.isEmpty();
    const bool usePdflatexDiff = (m_usePdflatex != true);
    const bool autosaveDiff = m_autosaveSeconds != 30;
    const bool precisionDiff = (m_numericPrecision != 16);
    const bool floatDiff = (m_preferFloatOutput != false);
    const bool fontSizeDiff = (m_editorFontSize != 11);
    const bool uiStyleDiff = (m_uiStyle != QStringLiteral("breeze"));
    const bool colorSchemeDiff = (m_colorScheme != QStringLiteral("system"));
    const bool plotWidthDiff = (m_plotWidth != 760);
    const bool plotHeightDiff = (m_plotHeight != 440);
    const bool plotStyleDiff = (m_defaultPlotStyle != QStringLiteral("breeze"));
    const bool syncPlotDiff = (m_syncPlotThemeWithBreeze != true);
    const bool exportStyleDiff = (m_defaultExportPlotStyle != QStringLiteral("gnuplot"));
    const bool autoUpdateDiff = (m_plotConfigAutoUpdate != true);
    const bool outputViewDiff = (m_defaultOutputView != QStringLiteral("math2d"));
    const bool formatSymbolsDiff = (m_formatMaximaSymbols != true);
    const bool assistanceDiff = (!m_inlineCompletionEnabled
                                 || !m_parameterHintsEnabled
                                 || m_completionMinPrefixLength != 2
                                 || m_completionInsertMode != QStringLiteral("parens"));
    const bool luaToolPathsDiff = (!m_luacheckPath.isEmpty() || !m_luaLanguageServerPath.isEmpty());
    const bool luaToolSettingsDiff = (!m_luaLintEnabled || m_luaLanguageServerEnabled
                                      || !m_luaHideFormattingWarnings);
    const bool cellFilesDiff = (!m_luaCellFilesDirectory.isEmpty()
                                || !m_luaCellExternalEditorCommand.isEmpty());
    const bool mcpDiff = (m_mcpEnabled || m_mcpAllowSettingsChanges);

    m_maximaPath.clear();
    m_gnuplotPath.clear();
    m_pdflatexPath.clear();
    m_dvisvgmPath.clear();
    m_usePdflatex = true;
    m_autosaveSeconds = 30;
    m_numericPrecision = 16;
    m_preferFloatOutput = false;
    m_editorFontSize = 11;
    m_uiStyle = QStringLiteral("breeze");
    m_colorScheme = QStringLiteral("system");
    m_plotWidth = 760;
    m_plotHeight = 440;
    m_defaultPlotStyle = QStringLiteral("breeze");
    m_syncPlotThemeWithBreeze = true;
    m_defaultExportPlotStyle = QStringLiteral("gnuplot");
    m_plotConfigAutoUpdate = true;
    m_defaultOutputView = QStringLiteral("math2d");
    m_formatMaximaSymbols = true;
    m_inlineCompletionEnabled = true;
    m_parameterHintsEnabled = true;
    m_completionMinPrefixLength = 2;
    m_completionInsertMode = QStringLiteral("parens");
    m_luaCellFilesDirectory.clear();
    m_luaCellExternalEditorCommand.clear();
    m_luacheckPath.clear();
    m_luaLanguageServerPath.clear();
    m_luaLintEnabled = true;
    m_luaLanguageServerEnabled = false;
    m_luaHideFormattingWarnings = true;
    m_mcpEnabled = false;
    m_mcpAllowSettingsChanges = false;

    m_leftPanelViews = {QStringLiteral("palette"), QStringLiteral("outline"), QStringLiteral("pages")};
    m_rightPanelViews = {QStringLiteral("inspector"), QStringLiteral("symbols"), QStringLiteral("reference")};
    m_hiddenViews = {QStringLiteral("reference")};
    m_leftPanelVisible = true;
    m_rightPanelVisible = true;
    m_leftPanelWidth = 270;
    m_rightPanelWidth = 360;
    m_activeLeftView = QStringLiteral("palette");
    m_activeRightView = QStringLiteral("inspector");
    ensureValidLayout();

    save();

    if (maximaPathDiff) Q_EMIT maximaPathChanged();
    if (gnuplotPathDiff) Q_EMIT gnuplotPathChanged();
    if (pdflatexPathDiff) Q_EMIT pdflatexPathChanged();
    if (dvisvgmPathDiff) Q_EMIT dvisvgmPathChanged();
    if (usePdflatexDiff) {
        Q_EMIT usePdflatexChanged();
        Q_EMIT latexRendererChanged();
    }
    if (autosaveDiff) Q_EMIT autosaveSecondsChanged();
    if (precisionDiff) Q_EMIT numericPrecisionChanged();
    if (floatDiff) Q_EMIT preferFloatOutputChanged();
    if (fontSizeDiff) Q_EMIT editorFontSizeChanged();
    if (uiStyleDiff) Q_EMIT uiStyleChanged();
    if (colorSchemeDiff) Q_EMIT colorSchemeChanged();
    if (plotWidthDiff) Q_EMIT plotWidthChanged();
    if (plotHeightDiff) Q_EMIT plotHeightChanged();
    if (plotStyleDiff) Q_EMIT defaultPlotStyleChanged();
    if (syncPlotDiff) Q_EMIT syncPlotThemeWithBreezeChanged();
    if (exportStyleDiff) Q_EMIT defaultExportPlotStyleChanged();
    if (autoUpdateDiff) Q_EMIT plotConfigAutoUpdateChanged();
    if (outputViewDiff) Q_EMIT defaultOutputViewChanged();
    if (formatSymbolsDiff) Q_EMIT formatMaximaSymbolsChanged();
    if (assistanceDiff) Q_EMIT editorAssistanceChanged();
    if (cellFilesDiff) Q_EMIT cellFilesChanged();
    if (luaToolPathsDiff) Q_EMIT luaToolPathsChanged();
    if (luaToolSettingsDiff) Q_EMIT luaToolSettingsChanged();
    if (mcpDiff) Q_EMIT mcpSettingsChanged();

    Q_EMIT panelViewsChanged();
    Q_EMIT panelVisibilityChanged();
    Q_EMIT panelWidthChanged();
    Q_EMIT activeViewChanged();

    refreshToolStatus();
}

QString AppSettings::maximaPath() const { return m_maximaPath; }
void AppSettings::setMaximaPath(const QString &path)
{
    if (m_maximaPath == path) {
        return;
    }
    m_maximaPath = path;
    save();
    Q_EMIT maximaPathChanged();
    refreshToolStatus();
}

QString AppSettings::gnuplotPath() const { return m_gnuplotPath; }
void AppSettings::setGnuplotPath(const QString &path)
{
    if (m_gnuplotPath == path) {
        return;
    }
    m_gnuplotPath = path;
    save();
    Q_EMIT gnuplotPathChanged();
    refreshToolStatus();
}

QString AppSettings::pdflatexPath() const { return m_pdflatexPath; }
void AppSettings::setPdflatexPath(const QString &path)
{
    if (m_pdflatexPath == path) {
        return;
    }
    m_pdflatexPath = path;
    save();
    Q_EMIT pdflatexPathChanged();
    refreshToolStatus();
}

QString AppSettings::dvisvgmPath() const { return m_dvisvgmPath; }
void AppSettings::setDvisvgmPath(const QString &path)
{
    if (m_dvisvgmPath == path) {
        return;
    }
    m_dvisvgmPath = path;
    save();
    Q_EMIT dvisvgmPathChanged();
    refreshToolStatus();
}

bool AppSettings::usePdflatex() const { return m_usePdflatex; }
void AppSettings::setUsePdflatex(bool enabled)
{
    if (m_usePdflatex == enabled) {
        return;
    }
    m_usePdflatex = enabled;
    save();
    Q_EMIT usePdflatexChanged();
    Q_EMIT latexRendererChanged();
}

void AppSettings::setLuacheckPath(const QString &path)
{
    if (m_luacheckPath == path) {
        return;
    }
    m_luacheckPath = path;
    save();
    Q_EMIT luaToolPathsChanged();
    refreshToolStatus();
}

void AppSettings::setLuaLanguageServerPath(const QString &path)
{
    if (m_luaLanguageServerPath == path) {
        return;
    }
    m_luaLanguageServerPath = path;
    save();
    Q_EMIT luaToolPathsChanged();
    refreshToolStatus();
}

void AppSettings::setLuaLintEnabled(bool enabled)
{
    if (m_luaLintEnabled == enabled) {
        return;
    }
    m_luaLintEnabled = enabled;
    save();
    Q_EMIT luaToolSettingsChanged();
}

void AppSettings::setLuaLanguageServerEnabled(bool enabled)
{
    if (m_luaLanguageServerEnabled == enabled) {
        return;
    }
    m_luaLanguageServerEnabled = enabled;
    save();
    Q_EMIT luaToolSettingsChanged();
}

void AppSettings::setLuaHideFormattingWarnings(bool hidden)
{
    if (m_luaHideFormattingWarnings == hidden) {
        return;
    }
    m_luaHideFormattingWarnings = hidden;
    save();
    Q_EMIT luaToolSettingsChanged();
}

QString AppSettings::resolvedMaximaPath() const { return m_resolvedMaximaPath; }
QString AppSettings::resolvedGnuplotPath() const { return m_resolvedGnuplotPath; }
QString AppSettings::resolvedPdflatexPath() const { return m_resolvedPdflatexPath; }
QString AppSettings::resolvedDvisvgmPath() const { return m_resolvedDvisvgmPath; }
bool AppSettings::maximaAvailable() const { return !m_resolvedMaximaPath.isEmpty(); }
QString AppSettings::luacheckPath() const { return m_luacheckPath; }
QString AppSettings::luaLanguageServerPath() const { return m_luaLanguageServerPath; }
QString AppSettings::resolvedLuacheckPath() const { return m_resolvedLuacheckPath; }
QString AppSettings::resolvedLuaLanguageServerPath() const { return m_resolvedLuaLanguageServerPath; }
bool AppSettings::luacheckAvailable() const { return !m_resolvedLuacheckPath.isEmpty(); }
bool AppSettings::luaLanguageServerAvailable() const { return !m_resolvedLuaLanguageServerPath.isEmpty(); }
bool AppSettings::luaLintEnabled() const { return m_luaLintEnabled; }
bool AppSettings::luaLanguageServerEnabled() const { return m_luaLanguageServerEnabled; }
bool AppSettings::luaHideFormattingWarnings() const { return m_luaHideFormattingWarnings; }
bool AppSettings::gnuplotAvailable() const { return !m_resolvedGnuplotPath.isEmpty(); }
bool AppSettings::pdflatexAvailable() const { return !m_resolvedPdflatexPath.isEmpty(); }
bool AppSettings::dvisvgmAvailable() const { return !m_resolvedDvisvgmPath.isEmpty(); }
bool AppSettings::latexAvailable() const { return pdflatexAvailable() && dvisvgmAvailable(); }
bool AppSettings::latexPdflatexActive() const { return m_usePdflatex && latexAvailable(); }

int AppSettings::autosaveSeconds() const { return m_autosaveSeconds; }
void AppSettings::setAutosaveSeconds(int seconds)
{
    seconds = std::clamp(seconds, 0, 3600);
    if (m_autosaveSeconds == seconds) return;
    m_autosaveSeconds = seconds;
    save();
    Q_EMIT autosaveSecondsChanged();
}

int AppSettings::numericPrecision() const { return m_numericPrecision; }
void AppSettings::setNumericPrecision(int precision)
{
    precision = std::clamp(precision, 4, 64);
    if (m_numericPrecision == precision) {
        return;
    }
    m_numericPrecision = precision;
    save();
    Q_EMIT numericPrecisionChanged();
}

bool AppSettings::preferFloatOutput() const { return m_preferFloatOutput; }
void AppSettings::setPreferFloatOutput(bool prefer)
{
    if (m_preferFloatOutput == prefer) {
        return;
    }
    m_preferFloatOutput = prefer;
    save();
    Q_EMIT preferFloatOutputChanged();
}

int AppSettings::editorFontSize() const { return m_editorFontSize; }
void AppSettings::setEditorFontSize(int size)
{
    size = std::clamp(size, 8, 28);
    if (m_editorFontSize == size) {
        return;
    }
    m_editorFontSize = size;
    save();
    Q_EMIT editorFontSizeChanged();
}

int AppSettings::plotWidth() const { return m_plotWidth; }
void AppSettings::setPlotWidth(int width)
{
    width = std::clamp(width, 320, 2400);
    if (m_plotWidth == width) {
        return;
    }
    m_plotWidth = width;
    save();
    Q_EMIT plotWidthChanged();
}

int AppSettings::plotHeight() const { return m_plotHeight; }
void AppSettings::setPlotHeight(int height)
{
    height = std::clamp(height, 200, 1600);
    if (m_plotHeight == height) {
        return;
    }
    m_plotHeight = height;
    save();
    Q_EMIT plotHeightChanged();
}

bool AppSettings::syncPlotThemeWithBreeze() const { return m_syncPlotThemeWithBreeze; }
void AppSettings::setSyncPlotThemeWithBreeze(bool sync)
{
    setDefaultPlotStyle(sync ? QStringLiteral("breeze") : QStringLiteral("gnuplot"));
}

QString AppSettings::defaultPlotStyle() const { return m_defaultPlotStyle; }
void AppSettings::setDefaultPlotStyle(const QString &style)
{
    const QString normalized = (style == QStringLiteral("breeze")
                                || style == QStringLiteral("breeze_light")
                                || style == QStringLiteral("breeze_dark")
                                || style == QStringLiteral("gnuplot"))
                                   ? style
                                   : QStringLiteral("breeze");
    const bool newSync = (normalized != QStringLiteral("gnuplot"));
    if (m_defaultPlotStyle == normalized && m_syncPlotThemeWithBreeze == newSync) {
        return;
    }
    const bool syncChanged = (m_syncPlotThemeWithBreeze != newSync);
    m_defaultPlotStyle = normalized;
    m_syncPlotThemeWithBreeze = newSync;
    save();
    Q_EMIT defaultPlotStyleChanged();
    if (syncChanged) {
        Q_EMIT syncPlotThemeWithBreezeChanged();
    }
}

QString AppSettings::defaultExportPlotStyle() const { return m_defaultExportPlotStyle; }
void AppSettings::setDefaultExportPlotStyle(const QString &style)
{
    const QString normalized = (style == QStringLiteral("breeze")
                                || style == QStringLiteral("breeze_light")
                                || style == QStringLiteral("breeze_dark")
                                || style == QStringLiteral("gnuplot"))
                                   ? style
                                   : QStringLiteral("gnuplot");
    if (m_defaultExportPlotStyle == normalized) {
        return;
    }
    m_defaultExportPlotStyle = normalized;
    save();
    Q_EMIT defaultExportPlotStyleChanged();
}

bool AppSettings::plotConfigAutoUpdate() const { return m_plotConfigAutoUpdate; }
void AppSettings::setPlotConfigAutoUpdate(bool autoUpdate)
{
    if (m_plotConfigAutoUpdate == autoUpdate) {
        return;
    }
    m_plotConfigAutoUpdate = autoUpdate;
    save();
    Q_EMIT plotConfigAutoUpdateChanged();
}

QString AppSettings::defaultOutputView() const { return m_defaultOutputView; }
void AppSettings::setDefaultOutputView(const QString &view)
{
    const QString normalized = (view == QStringLiteral("math2d")
                                || view == QStringLiteral("unicode2d")
                                || view == QStringLiteral("linear")
                                || view == QStringLiteral("latex")
                                || view == QStringLiteral("maxima"))
                                   ? view
                                   : QStringLiteral("math2d");
    if (m_defaultOutputView == normalized) {
        return;
    }
    m_defaultOutputView = normalized;
    save();
    Q_EMIT defaultOutputViewChanged();
}

bool AppSettings::formatMaximaSymbols() const { return m_formatMaximaSymbols; }
void AppSettings::setFormatMaximaSymbols(bool enabled)
{
    if (m_formatMaximaSymbols == enabled) {
        return;
    }
    m_formatMaximaSymbols = enabled;
    save();
    Q_EMIT formatMaximaSymbolsChanged();
}

bool AppSettings::inlineCompletionEnabled() const { return m_inlineCompletionEnabled; }
void AppSettings::setInlineCompletionEnabled(bool enabled)
{
    if (m_inlineCompletionEnabled == enabled) {
        return;
    }
    m_inlineCompletionEnabled = enabled;
    save();
    Q_EMIT editorAssistanceChanged();
}

bool AppSettings::parameterHintsEnabled() const { return m_parameterHintsEnabled; }
void AppSettings::setParameterHintsEnabled(bool enabled)
{
    if (m_parameterHintsEnabled == enabled) {
        return;
    }
    m_parameterHintsEnabled = enabled;
    save();
    Q_EMIT editorAssistanceChanged();
}

int AppSettings::completionMinPrefixLength() const { return m_completionMinPrefixLength; }
void AppSettings::setCompletionMinPrefixLength(int length)
{
    length = std::clamp(length, 1, 4);
    if (m_completionMinPrefixLength == length) {
        return;
    }
    m_completionMinPrefixLength = length;
    save();
    Q_EMIT editorAssistanceChanged();
}

QString AppSettings::completionInsertMode() const { return m_completionInsertMode; }
void AppSettings::setCompletionInsertMode(const QString &mode)
{
    const QString normalized = (mode == QStringLiteral("name") || mode == QStringLiteral("parens") || mode == QStringLiteral("params"))
                                   ? mode
                                   : QStringLiteral("parens");
    if (m_completionInsertMode == normalized) {
        return;
    }
    m_completionInsertMode = normalized;
    save();
    Q_EMIT editorAssistanceChanged();
}

QString AppSettings::luaCellFilesDirectory() const { return m_luaCellFilesDirectory; }
void AppSettings::setLuaCellFilesDirectory(const QString &path)
{
    QString normalized = path.trimmed();
    if (!normalized.isEmpty()) {
        normalized = QDir::cleanPath(normalized);
    }
    if (m_luaCellFilesDirectory == normalized) {
        return;
    }
    m_luaCellFilesDirectory = normalized;
    save();
    Q_EMIT cellFilesChanged();
}

QString AppSettings::resolvedLuaCellFilesDirectory() const
{
    // Kept in sync with LuaCellFileStore::defaultRootDirectory() so a notebook
    // and the Settings dialog always agree on the location.
    if (!m_luaCellFilesDirectory.isEmpty()) {
        return m_luaCellFilesDirectory;
    }
    const QString data = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (data.isEmpty()) {
        return {};
    }
    return QDir(data).filePath(QStringLiteral("lua-cells"));
}

QString AppSettings::localFileUrl(const QString &path) const
{
    if (path.trimmed().isEmpty()) {
        return {};
    }
    return QUrl::fromLocalFile(QDir::cleanPath(path.trimmed())).toString(QUrl::FullyEncoded);
}

QString AppSettings::localFilePath(const QUrl &url) const
{
    if (!url.isLocalFile()) {
        return {};
    }
    return QDir::cleanPath(url.toLocalFile());
}

QString AppSettings::luaCellExternalEditorCommand() const { return m_luaCellExternalEditorCommand; }
void AppSettings::setLuaCellExternalEditorCommand(const QString &command)
{
    const QString normalized = command.trimmed();
    if (m_luaCellExternalEditorCommand == normalized) {
        return;
    }
    m_luaCellExternalEditorCommand = normalized;
    save();
    Q_EMIT cellFilesChanged();
}

QStringList AppSettings::leftPanelViews() const { return m_leftPanelViews; }
QStringList AppSettings::rightPanelViews() const { return m_rightPanelViews; }
QStringList AppSettings::hiddenViews() const { return m_hiddenViews; }

QStringList AppSettings::visibleLeftPanelViews() const
{
    QStringList out;
    for (const QString &v : m_leftPanelViews) {
        if (!m_hiddenViews.contains(v)) {
            out.append(v);
        }
    }
    return out;
}

QStringList AppSettings::visibleRightPanelViews() const
{
    QStringList out;
    for (const QString &v : m_rightPanelViews) {
        if (!m_hiddenViews.contains(v)) {
            out.append(v);
        }
    }
    return out;
}

bool AppSettings::leftPanelVisible() const { return m_leftPanelVisible; }
void AppSettings::setLeftPanelVisible(bool visible)
{
    bool unhidAny = false;
    if (visible && visibleLeftPanelViews().isEmpty() && !m_leftPanelViews.isEmpty()) {
        // Unhide views docked in left panel when explicitly reopening it
        for (const QString &v : std::as_const(m_leftPanelViews)) {
            unhidAny = m_hiddenViews.removeAll(v) > 0 || unhidAny;
        }
    }
    if (m_leftPanelVisible == visible && !unhidAny) {
        return;
    }
    m_leftPanelVisible = visible;
    ensureValidLayout();
    save();
    Q_EMIT panelViewsChanged();
    Q_EMIT panelVisibilityChanged();
    Q_EMIT activeViewChanged();
}

bool AppSettings::rightPanelVisible() const { return m_rightPanelVisible; }
void AppSettings::setRightPanelVisible(bool visible)
{
    bool unhidAny = false;
    if (visible && visibleRightPanelViews().isEmpty() && !m_rightPanelViews.isEmpty()) {
        for (const QString &v : std::as_const(m_rightPanelViews)) {
            unhidAny = m_hiddenViews.removeAll(v) > 0 || unhidAny;
        }
    }
    if (m_rightPanelVisible == visible && !unhidAny) {
        return;
    }
    m_rightPanelVisible = visible;
    ensureValidLayout();
    save();
    Q_EMIT panelViewsChanged();
    Q_EMIT panelVisibilityChanged();
    Q_EMIT activeViewChanged();
}

int AppSettings::leftPanelWidth() const { return m_leftPanelWidth; }
void AppSettings::setLeftPanelWidth(int width)
{
    width = std::clamp(width, 180, 720);
    if (m_leftPanelWidth == width) {
        return;
    }
    m_leftPanelWidth = width;
    save();
    Q_EMIT panelWidthChanged();
}

int AppSettings::rightPanelWidth() const { return m_rightPanelWidth; }
void AppSettings::setRightPanelWidth(int width)
{
    width = std::clamp(width, 200, 800);
    if (m_rightPanelWidth == width) {
        return;
    }
    m_rightPanelWidth = width;
    save();
    Q_EMIT panelWidthChanged();
}

QString AppSettings::activeLeftView() const { return m_activeLeftView; }
void AppSettings::setActiveLeftView(const QString &viewId)
{
    if (m_activeLeftView == viewId || !visibleLeftPanelViews().contains(viewId)) {
        return;
    }
    m_activeLeftView = viewId;
    save();
    Q_EMIT activeViewChanged();
}

QString AppSettings::activeRightView() const { return m_activeRightView; }
void AppSettings::setActiveRightView(const QString &viewId)
{
    if (m_activeRightView == viewId || !visibleRightPanelViews().contains(viewId)) {
        return;
    }
    m_activeRightView = viewId;
    save();
    Q_EMIT activeViewChanged();
}

QString AppSettings::panelForView(const QString &viewId) const
{
    if (m_leftPanelViews.contains(viewId)) {
        return QStringLiteral("left");
    }
    if (m_rightPanelViews.contains(viewId)) {
        return QStringLiteral("right");
    }
    return QString();
}

bool AppSettings::isViewShown(const QString &viewId) const
{
    if (!allKnownViews().contains(viewId)) {
        return false;
    }
    if (m_hiddenViews.contains(viewId)) {
        return false;
    }
    const QString side = panelForView(viewId);
    return (side == QStringLiteral("left")) ? m_leftPanelVisible : m_rightPanelVisible;
}

void AppSettings::toggleView(const QString &viewId)
{
    if (!allKnownViews().contains(viewId)) {
        return;
    }
    const QString side = panelForView(viewId);
    const bool isLeft = (side == QStringLiteral("left"));

    if (isViewShown(viewId)) {
        // Hide this view; if it was the last visible view in that panel, also collapse the panel
        if (!m_hiddenViews.contains(viewId)) {
            m_hiddenViews.append(viewId);
        }
        if (isLeft && visibleLeftPanelViews().isEmpty()) {
            m_leftPanelVisible = false;
        } else if (!isLeft && visibleRightPanelViews().isEmpty()) {
            m_rightPanelVisible = false;
        }
    } else {
        m_hiddenViews.removeAll(viewId);
        if (isLeft) {
            m_leftPanelVisible = true;
            m_activeLeftView = viewId;
        } else {
            m_rightPanelVisible = true;
            m_activeRightView = viewId;
        }
    }
    ensureValidLayout();
    save();
    Q_EMIT panelViewsChanged();
    Q_EMIT panelVisibilityChanged();
    Q_EMIT activeViewChanged();
}

void AppSettings::showAndFocusView(const QString &viewId)
{
    if (!allKnownViews().contains(viewId)) {
        return;
    }
    m_hiddenViews.removeAll(viewId);
    if (panelForView(viewId) == QStringLiteral("left")) {
        m_leftPanelVisible = true;
        m_activeLeftView = viewId;
    } else {
        m_rightPanelVisible = true;
        m_activeRightView = viewId;
    }
    ensureValidLayout();
    save();
    Q_EMIT panelViewsChanged();
    Q_EMIT panelVisibilityChanged();
    Q_EMIT activeViewChanged();
}

void AppSettings::moveViewToPanel(const QString &viewId, const QString &targetPanel, int targetIndex)
{
    if (!allKnownViews().contains(viewId)) {
        return;
    }
    if (targetPanel != QStringLiteral("left") && targetPanel != QStringLiteral("right")) {
        return;
    }

    const bool samePanel = (panelForView(viewId) == targetPanel);

    m_leftPanelViews.removeAll(viewId);
    m_rightPanelViews.removeAll(viewId);
    m_hiddenViews.removeAll(viewId);

    QStringList &dest = (targetPanel == QStringLiteral("left")) ? m_leftPanelViews : m_rightPanelViews;
    if (targetIndex < 0) {
        dest.append(viewId);
    } else {
        int visibleSeen = 0;
        int insertPos = dest.size();
        for (int i = 0; i < dest.size(); ++i) {
            if (!m_hiddenViews.contains(dest.at(i))) {
                if (visibleSeen == targetIndex) {
                    insertPos = i;
                    break;
                }
                ++visibleSeen;
            }
        }
        dest.insert(insertPos, viewId);
    }

    if (targetPanel == QStringLiteral("left")) {
        m_leftPanelVisible = true;
        m_activeLeftView = viewId;
        if (!samePanel && visibleRightPanelViews().isEmpty()) {
            m_rightPanelVisible = false;
        }
    } else {
        m_rightPanelVisible = true;
        m_activeRightView = viewId;
        if (!samePanel && visibleLeftPanelViews().isEmpty()) {
            m_leftPanelVisible = false;
        }
    }

    ensureValidLayout();
    save();
    Q_EMIT panelViewsChanged();
    Q_EMIT panelVisibilityChanged();
    Q_EMIT activeViewChanged();
}

void AppSettings::resetPanelLayout()
{
    m_leftPanelViews = {QStringLiteral("palette"), QStringLiteral("outline"), QStringLiteral("pages")};
    m_rightPanelViews = {QStringLiteral("inspector"), QStringLiteral("symbols"), QStringLiteral("reference")};
    m_hiddenViews = {QStringLiteral("reference")};
    m_leftPanelVisible = true;
    m_rightPanelVisible = true;
    m_leftPanelWidth = 270;
    m_rightPanelWidth = 360;
    m_activeLeftView = QStringLiteral("palette");
    m_activeRightView = QStringLiteral("inspector");
    ensureValidLayout();
    save();
    Q_EMIT panelViewsChanged();
    Q_EMIT panelVisibilityChanged();
    Q_EMIT panelWidthChanged();
    Q_EMIT activeViewChanged();
}

bool AppSettings::mcpEnabled() const { return m_mcpEnabled; }
void AppSettings::setMcpEnabled(bool enabled)
{
    if (m_mcpEnabled == enabled) {
        return;
    }
    m_mcpEnabled = enabled;
    save();
    Q_EMIT mcpSettingsChanged();
}

bool AppSettings::mcpAllowSettingsChanges() const { return m_mcpAllowSettingsChanges; }
void AppSettings::setMcpAllowSettingsChanges(bool allow)
{
    if (m_mcpAllowSettingsChanges == allow) {
        return;
    }
    m_mcpAllowSettingsChanges = allow;
    save();
    Q_EMIT mcpSettingsChanged();
}

bool AppSettings::hasQmlModule(const QString &moduleUri, const QStringList &importPaths)
{
    const QString trimmedUri = moduleUri.trimmed();
    if (trimmedUri.isEmpty()) {
        return false;
    }

    QString relativePath = trimmedUri;
    relativePath.replace(QLatin1Char('.'), QLatin1Char('/'));
    relativePath.append(QStringLiteral("/qmldir"));

    for (const QString &rawBase : importPaths) {
        QString base = rawBase.trimmed();
        if (base.isEmpty()) {
            continue;
        }
        if (base.startsWith(QStringLiteral("qrc:/"))) {
            base = QStringLiteral(":") + base.mid(4);
        }
        const QFileInfo qmldirInfo(QDir(base).filePath(relativePath));
        if (qmldirInfo.exists() && qmldirInfo.isFile()) {
            return true;
        }
    }
    return false;
}

QString AppSettings::uiStyle() const { return m_uiStyle; }
void AppSettings::setUiStyle(const QString &style)
{
    const QString lower = style.trimmed().toLower();
    const QString normalized = (lower == QStringLiteral("fusion")) ? QStringLiteral("fusion") : QStringLiteral("breeze");
    if (m_uiStyle == normalized) {
        return;
    }
    m_uiStyle = normalized;
    save();
    Q_EMIT uiStyleChanged();
}

QString AppSettings::activeUiStyle() const { return m_activeUiStyle; }
void AppSettings::setActiveUiStyle(const QString &style)
{
    const QString lower = style.trimmed().toLower();
    const QString normalized = (lower == QStringLiteral("fusion")) ? QStringLiteral("fusion") : QStringLiteral("breeze");
    if (m_activeUiStyle == normalized) {
        return;
    }
    m_activeUiStyle = normalized;
    Q_EMIT activeUiStyleChanged();
}

bool AppSettings::breezeStyleAvailable() const { return m_breezeStyleAvailable; }
void AppSettings::setBreezeStyleAvailable(bool available)
{
    if (m_breezeStyleAvailable == available) {
        return;
    }
    m_breezeStyleAvailable = available;
    Q_EMIT breezeStyleAvailableChanged();
}

QString AppSettings::colorScheme() const { return m_colorScheme; }
void AppSettings::setColorScheme(const QString &scheme)
{
    const QString lower = scheme.trimmed().toLower();
    QString normalized = QStringLiteral("system");
    if (lower == QStringLiteral("light") || lower == QStringLiteral("dark")) {
        normalized = lower;
    }
    if (m_colorScheme == normalized) {
        return;
    }
    m_colorScheme = normalized;
    save();
    Q_EMIT colorSchemeChanged();
}

QString AppSettings::resolveQuickControlsStyle(const QStringList &importPaths,
                                               const QString &preferredStyle,
                                               const QString &envStyleOverride)
{
    const QString overrideStyle = envStyleOverride.trimmed();
    if (!overrideStyle.isEmpty()) {
        return overrideStyle;
    }
    if (preferredStyle.trimmed().compare(QStringLiteral("fusion"), Qt::CaseInsensitive) == 0) {
        return QStringLiteral("Fusion");
    }
    if (hasQmlModule(QStringLiteral("org.kde.desktop"), importPaths)) {
        return QStringLiteral("org.kde.desktop");
    }
    return QStringLiteral("Fusion");
}

QPalette AppSettings::buildPaletteForColorScheme(const QString &scheme, const QPalette &systemPalette)
{
    const QString lower = scheme.trimmed().toLower();
    if (lower == QStringLiteral("light")) {
        QPalette pal;
        const QColor window(QStringLiteral("#eff0f1"));
        const QColor windowText(QStringLiteral("#232629"));
        const QColor base(QStringLiteral("#fcfcfc"));
        const QColor altBase(QStringLiteral("#f7f7f7"));
        const QColor button(QStringLiteral("#eff0f1"));
        const QColor highlight(QStringLiteral("#3daee9"));
        const QColor highlightedText(QStringLiteral("#fcfcfc"));
        const QColor disabledText(QStringLiteral("#95a5a6"));
        const QColor link(QStringLiteral("#2980b9"));

        pal.setColor(QPalette::Window, window);
        pal.setColor(QPalette::WindowText, windowText);
        pal.setColor(QPalette::Base, base);
        pal.setColor(QPalette::AlternateBase, altBase);
        pal.setColor(QPalette::ToolTipBase, base);
        pal.setColor(QPalette::ToolTipText, windowText);
        pal.setColor(QPalette::PlaceholderText, QColor(QStringLiteral("#7f8c8d")));
        pal.setColor(QPalette::Text, windowText);
        pal.setColor(QPalette::Button, button);
        pal.setColor(QPalette::ButtonText, windowText);
        pal.setColor(QPalette::BrightText, QColor(QStringLiteral("#ffffff")));
        pal.setColor(QPalette::Link, link);
        pal.setColor(QPalette::LinkVisited, QColor(QStringLiteral("#7f8c8d")));
        pal.setColor(QPalette::Highlight, highlight);
        pal.setColor(QPalette::HighlightedText, highlightedText);
        pal.setColor(QPalette::Light, QColor(QStringLiteral("#ffffff")));
        pal.setColor(QPalette::Midlight, QColor(QStringLiteral("#f6f7f7")));
        pal.setColor(QPalette::Mid, QColor(QStringLiteral("#bdc3c7")));
        pal.setColor(QPalette::Dark, QColor(QStringLiteral("#888e93")));
        pal.setColor(QPalette::Shadow, QColor(QStringLiteral("#474a4c")));

        pal.setColor(QPalette::Disabled, QPalette::WindowText, disabledText);
        pal.setColor(QPalette::Disabled, QPalette::Text, disabledText);
        pal.setColor(QPalette::Disabled, QPalette::ButtonText, disabledText);
        pal.setColor(QPalette::Disabled, QPalette::Highlight, QColor(QStringLiteral("#bdc3c7")));
        pal.setColor(QPalette::Disabled, QPalette::HighlightedText, QColor(QStringLiteral("#7f8c8d")));
        return pal;
    }

    if (lower == QStringLiteral("dark")) {
        QPalette pal;
        const QColor window(QStringLiteral("#2a2e32"));
        const QColor windowText(QStringLiteral("#fcfcfc"));
        const QColor base(QStringLiteral("#1b1e20"));
        const QColor altBase(QStringLiteral("#232629"));
        const QColor button(QStringLiteral("#31363b"));
        const QColor highlight(QStringLiteral("#3daee9"));
        const QColor highlightedText(QStringLiteral("#fcfcfc"));
        const QColor disabledText(QStringLiteral("#7f8c8d"));
        const QColor link(QStringLiteral("#1d99f3"));

        pal.setColor(QPalette::Window, window);
        pal.setColor(QPalette::WindowText, windowText);
        pal.setColor(QPalette::Base, base);
        pal.setColor(QPalette::AlternateBase, altBase);
        pal.setColor(QPalette::ToolTipBase, button);
        pal.setColor(QPalette::ToolTipText, windowText);
        pal.setColor(QPalette::PlaceholderText, disabledText);
        pal.setColor(QPalette::Text, windowText);
        pal.setColor(QPalette::Button, button);
        pal.setColor(QPalette::ButtonText, windowText);
        pal.setColor(QPalette::BrightText, QColor(QStringLiteral("#ffffff")));
        pal.setColor(QPalette::Link, link);
        pal.setColor(QPalette::LinkVisited, QColor(QStringLiteral("#9b59b6")));
        pal.setColor(QPalette::Highlight, highlight);
        pal.setColor(QPalette::HighlightedText, highlightedText);
        pal.setColor(QPalette::Light, QColor(QStringLiteral("#4d5257")));
        pal.setColor(QPalette::Midlight, QColor(QStringLiteral("#3b4045")));
        pal.setColor(QPalette::Mid, QColor(QStringLiteral("#232629")));
        pal.setColor(QPalette::Dark, QColor(QStringLiteral("#1b1e20")));
        pal.setColor(QPalette::Shadow, QColor(QStringLiteral("#121416")));

        pal.setColor(QPalette::Disabled, QPalette::WindowText, disabledText);
        pal.setColor(QPalette::Disabled, QPalette::Text, disabledText);
        pal.setColor(QPalette::Disabled, QPalette::ButtonText, disabledText);
        pal.setColor(QPalette::Disabled, QPalette::Highlight, QColor(QStringLiteral("#4d5257")));
        pal.setColor(QPalette::Disabled, QPalette::HighlightedText, disabledText);
        return pal;
    }

    return systemPalette;
}

QString AppSettings::ensureColorSchemeFile(const QString &scheme)
{
    const QString lower = scheme.trimmed().toLower();
    if (lower != QStringLiteral("light") && lower != QStringLiteral("dark")) {
        return QString();
    }

    const QString systemFile = QStandardPaths::locate(
        QStandardPaths::GenericDataLocation,
        lower == QStringLiteral("light")
            ? QStringLiteral("color-schemes/BreezeLight.colors")
            : QStringLiteral("color-schemes/BreezeDark.colors"));
    if (!systemFile.isEmpty()) {
        return systemFile;
    }

    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (dataDir.isEmpty()) {
        return QString();
    }

    const QString schemesDir = QDir(dataDir).filePath(QStringLiteral("color-schemes"));
    if (!QDir().mkpath(schemesDir)) {
        return QString();
    }

    const QString targetPath = QDir(schemesDir).filePath(
        lower == QStringLiteral("light")
            ? QStringLiteral("SMaxPlusBreezeLight.colors")
            : QStringLiteral("SMaxPlusBreezeDark.colors"));

    static const char kBreezeLightColors[] = R"([General]
ColorScheme=BreezeLight
Name=Breeze Light

[KDE]
contrast=4

[ColorEffects:Disabled]
Color=56,56,56
ColorAmount=0
ColorEffect=0
ContrastAmount=0.65
ContrastEffect=1
IntensityAmount=0.1
IntensityEffect=2

[ColorEffects:Inactive]
ChangeSelectionColor=true
Color=112,111,110
ColorAmount=0.025
ColorEffect=2
ContrastAmount=0.1
ContrastEffect=2
Enable=false
IntensityAmount=0
IntensityEffect=0

[Colors:Button]
BackgroundAlternate=189,195,199
BackgroundNormal=252,252,252
DecorationFocus=61,174,233
DecorationHover=147,206,233
ForegroundActive=61,174,233
ForegroundInactive=112,125,138
ForegroundLink=41,128,185
ForegroundNegative=218,68,83
ForegroundNeutral=246,116,0
ForegroundNormal=35,38,41
ForegroundPositive=39,174,96
ForegroundVisited=155,89,182

[Colors:Complementary]
BackgroundAlternate=30,87,116
BackgroundNormal=42,46,50
DecorationFocus=61,174,233
DecorationHover=61,174,233
ForegroundActive=61,174,233
ForegroundInactive=161,169,177
ForegroundLink=29,153,243
ForegroundNegative=218,68,83
ForegroundNeutral=246,116,0
ForegroundNormal=252,252,252
ForegroundPositive=39,174,96
ForegroundVisited=155,89,182

[Colors:Header]
BackgroundAlternate=239,240,241
BackgroundNormal=222,224,226
DecorationFocus=61,174,233
DecorationHover=147,206,233
ForegroundActive=61,174,233
ForegroundInactive=112,125,138
ForegroundLink=41,128,185
ForegroundNegative=218,68,83
ForegroundNeutral=246,116,0
ForegroundNormal=35,38,41
ForegroundPositive=39,174,96
ForegroundVisited=155,89,182

[Colors:Header][Inactive]
BackgroundAlternate=227,229,231
BackgroundNormal=239,240,241
DecorationFocus=61,174,233
DecorationHover=147,206,233
ForegroundActive=61,174,233
ForegroundInactive=112,125,138
ForegroundLink=41,128,185
ForegroundNegative=218,68,83
ForegroundNeutral=246,116,0
ForegroundNormal=35,38,41
ForegroundPositive=39,174,96
ForegroundVisited=155,89,182

[Colors:Selection]
BackgroundAlternate=163,212,250
BackgroundNormal=61,174,233
DecorationFocus=61,174,233
DecorationHover=147,206,233
ForegroundActive=252,252,252
ForegroundInactive=112,125,138
ForegroundLink=253,188,75
ForegroundNegative=176,55,69
ForegroundNeutral=198,92,0
ForegroundNormal=255,255,255
ForegroundPositive=23,104,57
ForegroundVisited=155,89,182

[Colors:Tooltip]
BackgroundAlternate=239,240,241
BackgroundNormal=247,247,247
DecorationFocus=61,174,233
DecorationHover=147,206,233
ForegroundActive=61,174,233
ForegroundInactive=112,125,138
ForegroundLink=41,128,185
ForegroundNegative=218,68,83
ForegroundNeutral=246,116,0
ForegroundNormal=35,38,41
ForegroundPositive=39,174,96
ForegroundVisited=155,89,182

[Colors:View]
BackgroundAlternate=247,247,247
BackgroundNormal=255,255,255
DecorationFocus=61,174,233
DecorationHover=147,206,233
ForegroundActive=61,174,233
ForegroundInactive=112,125,138
ForegroundLink=41,128,185
ForegroundNegative=218,68,83
ForegroundNeutral=246,116,0
ForegroundNormal=35,38,41
ForegroundPositive=39,174,96
ForegroundVisited=155,89,182

[Colors:Window]
BackgroundAlternate=227,229,231
BackgroundNormal=239,240,241
DecorationFocus=61,174,233
DecorationHover=147,206,233
ForegroundActive=61,174,233
ForegroundInactive=112,125,138
ForegroundLink=41,128,185
ForegroundNegative=218,68,83
ForegroundNeutral=246,116,0
ForegroundNormal=35,38,41
ForegroundPositive=39,174,96
ForegroundVisited=155,89,182
)";

    static const char kBreezeDarkColors[] = R"([General]
ColorScheme=BreezeDark
Name=Breeze Dark

[KDE]
contrast=4

[ColorEffects:Disabled]
Color=56,56,56
ColorAmount=0
ColorEffect=0
ContrastAmount=0.65
ContrastEffect=1
IntensityAmount=0.1
IntensityEffect=2

[ColorEffects:Inactive]
ChangeSelectionColor=true
Color=112,111,110
ColorAmount=0.025
ColorEffect=2
ContrastAmount=0.1
ContrastEffect=2
Enable=false
IntensityAmount=0
IntensityEffect=0

[Colors:Button]
BackgroundAlternate=30,87,116
BackgroundNormal=49,54,59
DecorationFocus=61,174,233
DecorationHover=61,174,233
ForegroundActive=61,174,233
ForegroundInactive=161,169,177
ForegroundLink=29,153,243
ForegroundNegative=218,68,83
ForegroundNeutral=246,116,0
ForegroundNormal=252,252,252
ForegroundPositive=39,174,96
ForegroundVisited=155,89,182

[Colors:Complementary]
BackgroundAlternate=30,87,116
BackgroundNormal=42,46,50
DecorationFocus=61,174,233
DecorationHover=61,174,233
ForegroundActive=61,174,233
ForegroundInactive=161,169,177
ForegroundLink=29,153,243
ForegroundNegative=218,68,83
ForegroundNeutral=246,116,0
ForegroundNormal=252,252,252
ForegroundPositive=39,174,96
ForegroundVisited=155,89,182

[Colors:Header]
BackgroundAlternate=35,38,41
BackgroundNormal=49,54,59
DecorationFocus=61,174,233
DecorationHover=61,174,233
ForegroundActive=61,174,233
ForegroundInactive=161,169,177
ForegroundLink=29,153,243
ForegroundNegative=218,68,83
ForegroundNeutral=246,116,0
ForegroundNormal=252,252,252
ForegroundPositive=39,174,96
ForegroundVisited=155,89,182

[Colors:Header][Inactive]
BackgroundAlternate=49,54,59
BackgroundNormal=42,46,50
DecorationFocus=61,174,233
DecorationHover=61,174,233
ForegroundActive=61,174,233
ForegroundInactive=161,169,177
ForegroundLink=29,153,243
ForegroundNegative=218,68,83
ForegroundNeutral=246,116,0
ForegroundNormal=252,252,252
ForegroundPositive=39,174,96
ForegroundVisited=155,89,182

[Colors:Selection]
BackgroundAlternate=29,153,243
BackgroundNormal=61,174,233
DecorationFocus=61,174,233
DecorationHover=61,174,233
ForegroundActive=252,252,252
ForegroundInactive=161,169,177
ForegroundLink=253,188,75
ForegroundNegative=176,55,69
ForegroundNeutral=198,92,0
ForegroundNormal=252,252,252
ForegroundPositive=23,104,57
ForegroundVisited=155,89,182

[Colors:Tooltip]
BackgroundAlternate=49,54,59
BackgroundNormal=49,54,59
DecorationFocus=61,174,233
DecorationHover=61,174,233
ForegroundActive=61,174,233
ForegroundInactive=161,169,177
ForegroundLink=29,153,243
ForegroundNegative=218,68,83
ForegroundNeutral=246,116,0
ForegroundNormal=252,252,252
ForegroundPositive=39,174,96
ForegroundVisited=155,89,182

[Colors:View]
BackgroundAlternate=35,38,41
BackgroundNormal=27,30,32
DecorationFocus=61,174,233
DecorationHover=61,174,233
ForegroundActive=61,174,233
ForegroundInactive=161,169,177
ForegroundLink=29,153,243
ForegroundNegative=218,68,83
ForegroundNeutral=246,116,0
ForegroundNormal=252,252,252
ForegroundPositive=39,174,96
ForegroundVisited=155,89,182

[Colors:Window]
BackgroundAlternate=49,54,59
BackgroundNormal=42,46,50
DecorationFocus=61,174,233
DecorationHover=61,174,233
ForegroundActive=61,174,233
ForegroundInactive=161,169,177
ForegroundLink=29,153,243
ForegroundNegative=218,68,83
ForegroundNeutral=246,116,0
ForegroundNormal=252,252,252
ForegroundPositive=39,174,96
ForegroundVisited=155,89,182
)";

    const QByteArray desired = (lower == QStringLiteral("light"))
        ? QByteArray(kBreezeLightColors)
        : QByteArray(kBreezeDarkColors);

    QFile existing(targetPath);
    if (!existing.exists() || existing.size() != desired.size()) {
        QSaveFile f(targetPath);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            return QString();
        }
        if (f.write(desired) != desired.size() || !f.flush() || !f.commit()) {
            f.cancelWriting();
            return QString();
        }
    }
    return targetPath;
}

void AppSettings::applyColorScheme(const QString &scheme, const QPalette &systemPalette)
{
    if (!qApp) {
        return;
    }

    const QString lower = scheme.trimmed().toLower();
    const QString kdeScheme = ensureColorSchemeFile(lower);
    qApp->setProperty("KDE_COLOR_SCHEME_PATH", kdeScheme.isEmpty() ? QVariant() : QVariant(kdeScheme));

#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    if (auto *hints = QGuiApplication::styleHints()) {
        if (lower == QStringLiteral("light")) {
            hints->setColorScheme(Qt::ColorScheme::Light);
        } else if (lower == QStringLiteral("dark")) {
            hints->setColorScheme(Qt::ColorScheme::Dark);
        } else {
            hints->unsetColorScheme();
        }
    }
#endif

    QApplication::setPalette(buildPaletteForColorScheme(lower, systemPalette));

    // Explicitly notify Kirigami/qqc2-desktop-style and Breeze to reload KDE_COLOR_SCHEME_PATH
    // even if QStyleHints::setColorScheme() already mutated the palette.
    QEvent paletteEvent(QEvent::ApplicationPaletteChange);
    QCoreApplication::sendEvent(qApp, &paletteEvent);
}
