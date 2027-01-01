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
#include <utility>

namespace {

QString normalizeOutputView(const QString &view)
{
    if (view == QStringLiteral("math2d") || view == QStringLiteral("unicode2d")
        || view == QStringLiteral("linear") || view == QStringLiteral("latex")
        || view == QStringLiteral("maxima")) {
        return view;
    }
    return QStringLiteral("math2d");
}

QString normalizePlotStyle(const QString &style, const QString &fallback)
{
    if (style == QStringLiteral("breeze") || style == QStringLiteral("breeze_light")
        || style == QStringLiteral("breeze_dark") || style == QStringLiteral("gnuplot")) {
        return style;
    }
    return fallback;
}

QString normalizeUiStyle(const QString &style)
{
    return style.trimmed().toLower() == QStringLiteral("fusion")
               ? QStringLiteral("fusion")
               : QStringLiteral("breeze");
}

QString normalizeColorScheme(const QString &scheme)
{
    const QString lower = scheme.trimmed().toLower();
    return (lower == QStringLiteral("light") || lower == QStringLiteral("dark"))
               ? lower
               : QStringLiteral("system");
}

QString normalizeInsertMode(const QString &mode)
{
    return (mode == QStringLiteral("name") || mode == QStringLiteral("parens") || mode == QStringLiteral("params"))
               ? mode
               : QStringLiteral("parens");
}

QByteArray buildBreezeColorScheme(bool dark)
{
    struct ColorRoles {
        const char *decFocus, *decHover, *fgActive, *fgInactive, *fgLink, *fgNeg, *fgNeu, *fgNorm, *fgPos, *fgVis;
    };
    struct SectionBg { const char *name, *alt, *norm; const ColorRoles *roles; };

    static constexpr ColorRoles kLightBase{"61,174,233", "147,206,233", "61,174,233", "112,125,138", "41,128,185",
                                           "218,68,83", "246,116,0", "35,38,41", "39,174,96", "155,89,182"};
    static constexpr ColorRoles kLightSel{"61,174,233", "147,206,233", "252,252,252", "112,125,138", "253,188,75",
                                          "176,55,69", "198,92,0", "255,255,255", "23,104,57", "155,89,182"};
    static constexpr ColorRoles kDarkBase{"61,174,233", "61,174,233", "61,174,233", "161,169,177", "29,153,243",
                                          "218,68,83", "246,116,0", "252,252,252", "39,174,96", "155,89,182"};
    static constexpr ColorRoles kDarkSel{"61,174,233", "61,174,233", "252,252,252", "161,169,177", "253,188,75",
                                         "176,55,69", "198,92,0", "252,252,252", "23,104,57", "155,89,182"};
    static constexpr SectionBg kLightSections[] = {
        {"Colors:Button", "189,195,199", "252,252,252", &kLightBase},
        {"Colors:Complementary", "30,87,116", "42,46,50", &kDarkBase},
        {"Colors:Header", "239,240,241", "222,224,226", &kLightBase},
        {"Colors:Header][Inactive", "227,229,231", "239,240,241", &kLightBase},
        {"Colors:Selection", "163,212,250", "61,174,233", &kLightSel},
        {"Colors:Tooltip", "239,240,241", "247,247,247", &kLightBase},
        {"Colors:View", "247,247,247", "255,255,255", &kLightBase},
        {"Colors:Window", "227,229,231", "239,240,241", &kLightBase},
    };
    static constexpr SectionBg kDarkSections[] = {
        {"Colors:Button", "30,87,116", "49,54,59", &kDarkBase},
        {"Colors:Complementary", "30,87,116", "42,46,50", &kDarkBase},
        {"Colors:Header", "35,38,41", "49,54,59", &kDarkBase},
        {"Colors:Header][Inactive", "49,54,59", "42,46,50", &kDarkBase},
        {"Colors:Selection", "29,153,243", "61,174,233", &kDarkSel},
        {"Colors:Tooltip", "49,54,59", "49,54,59", &kDarkBase},
        {"Colors:View", "35,38,41", "27,30,32", &kDarkBase},
        {"Colors:Window", "49,54,59", "42,46,50", &kDarkBase},
    };

    QByteArray out = dark
                         ? QByteArray("[General]\nColorScheme=BreezeDark\nName=Breeze Dark\n\n")
                         : QByteArray("[General]\nColorScheme=BreezeLight\nName=Breeze Light\n\n");
    out += "[KDE]\ncontrast=4\n\n"
           "[ColorEffects:Disabled]\nColor=56,56,56\nColorAmount=0\nColorEffect=0\n"
           "ContrastAmount=0.65\nContrastEffect=1\nIntensityAmount=0.1\nIntensityEffect=2\n\n"
           "[ColorEffects:Inactive]\nChangeSelectionColor=true\nColor=112,111,110\n"
           "ColorAmount=0.025\nColorEffect=2\nContrastAmount=0.1\nContrastEffect=2\n"
           "Enable=false\nIntensityAmount=0\nIntensityEffect=0\n";

    const SectionBg *sections = dark ? kDarkSections : kLightSections;
    for (int i = 0; i < 8; ++i) {
        const auto &s = sections[i];
        const auto &r = *s.roles;
        out += "\n[";
        out += s.name;
        out += "]\nBackgroundAlternate="; out += s.alt;
        out += "\nBackgroundNormal="; out += s.norm;
        out += "\nDecorationFocus="; out += r.decFocus;
        out += "\nDecorationHover="; out += r.decHover;
        out += "\nForegroundActive="; out += r.fgActive;
        out += "\nForegroundInactive="; out += r.fgInactive;
        out += "\nForegroundLink="; out += r.fgLink;
        out += "\nForegroundNegative="; out += r.fgNeg;
        out += "\nForegroundNeutral="; out += r.fgNeu;
        out += "\nForegroundNormal="; out += r.fgNorm;
        out += "\nForegroundPositive="; out += r.fgPos;
        out += "\nForegroundVisited="; out += r.fgVis;
        out += "\n";
    }
    return out;
}

} // namespace

template <typename T, typename Signal>
bool AppSettings::setSetting(T &member, T value, Signal signal, bool persist)
{
    if (member == value) return false;
    member = std::move(value);
    if (persist) save();
    Q_EMIT (this->*signal)();
    return true;
}

template <typename Signal>
void AppSettings::setToolPath(QString &member, const QString &path, Signal signal)
{
    if (setSetting(member, path, signal)) refreshToolStatus();
}

template <typename Signal>
void AppSettings::setClamped(int &member, int value, int lo, int hi, Signal signal)
{
    setSetting(member, std::clamp(value, lo, hi), signal);
}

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
    m_defaultOutputView = normalizeOutputView(appearance.readEntry(QStringLiteral("DefaultOutputView"), QStringLiteral("math2d")));
    m_uiStyle = normalizeUiStyle(appearance.readEntry(QStringLiteral("UiStyle"), QStringLiteral("breeze")));
    m_colorScheme = normalizeColorScheme(appearance.readEntry(QStringLiteral("ColorScheme"), QStringLiteral("system")));

    const KConfigGroup plotting = cfg->group(QStringLiteral("Plotting"));
    m_plotWidth = std::clamp(plotting.readEntry(QStringLiteral("PlotWidth"), 760), 320, 2400);
    m_plotHeight = std::clamp(plotting.readEntry(QStringLiteral("PlotHeight"), 440), 200, 1600);
    m_defaultPlotStyle = normalizePlotStyle(
        plotting.readEntry(QStringLiteral("DefaultPlotStyle"), QStringLiteral("breeze")),
        QStringLiteral("breeze"));
    // Migrate the legacy boolean toggle to the explicit plot style.
    if (!plotting.hasKey(QStringLiteral("DefaultPlotStyle"))
        && plotting.hasKey(QStringLiteral("SyncPlotThemeWithBreeze"))) {
        m_defaultPlotStyle = plotting.readEntry(QStringLiteral("SyncPlotThemeWithBreeze"), true)
                                 ? QStringLiteral("breeze")
                                 : QStringLiteral("gnuplot");
    }
    m_defaultExportPlotStyle = normalizePlotStyle(
        plotting.readEntry(QStringLiteral("DefaultExportPlotStyle"), QStringLiteral("gnuplot")),
        QStringLiteral("gnuplot"));
    m_syncPlotThemeWithBreeze = (m_defaultPlotStyle != QStringLiteral("gnuplot"));
    m_plotConfigAutoUpdate = plotting.readEntry(QStringLiteral("PlotConfigAutoUpdate"), true);

    const KConfigGroup assistance = cfg->group(QStringLiteral("EditorAssistance"));
    m_inlineCompletionEnabled = assistance.readEntry(QStringLiteral("InlineCompletionEnabled"), true);
    m_parameterHintsEnabled = assistance.readEntry(QStringLiteral("ParameterHintsEnabled"), true);
    m_completionMinPrefixLength = std::clamp(assistance.readEntry(QStringLiteral("CompletionMinPrefixLength"), 2), 1, 4);
    m_completionInsertMode = normalizeInsertMode(assistance.readEntry(QStringLiteral("CompletionInsertMode"), QStringLiteral("parens")));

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

void AppSettings::applyDefaultPanelLayout()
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
}

void AppSettings::resetToDefaults()
{
    auto reset = [](auto &member, auto value) {
        if (member == value) return false;
        member = std::move(value);
        return true;
    };

    const bool maximaPathDiff = reset(m_maximaPath, QString());
    const bool gnuplotPathDiff = reset(m_gnuplotPath, QString());
    const bool pdflatexPathDiff = reset(m_pdflatexPath, QString());
    const bool dvisvgmPathDiff = reset(m_dvisvgmPath, QString());
    const bool usePdflatexDiff = reset(m_usePdflatex, true);
    const bool autosaveDiff = reset(m_autosaveSeconds, 30);
    const bool precisionDiff = reset(m_numericPrecision, 16);
    const bool floatDiff = reset(m_preferFloatOutput, false);
    const bool fontSizeDiff = reset(m_editorFontSize, 11);
    const bool uiStyleDiff = reset(m_uiStyle, QStringLiteral("breeze"));
    const bool colorSchemeDiff = reset(m_colorScheme, QStringLiteral("system"));
    const bool plotWidthDiff = reset(m_plotWidth, 760);
    const bool plotHeightDiff = reset(m_plotHeight, 440);
    const bool plotStyleDiff = reset(m_defaultPlotStyle, QStringLiteral("breeze"));
    const bool syncPlotDiff = reset(m_syncPlotThemeWithBreeze, true);
    const bool exportStyleDiff = reset(m_defaultExportPlotStyle, QStringLiteral("gnuplot"));
    const bool autoUpdateDiff = reset(m_plotConfigAutoUpdate, true);
    const bool outputViewDiff = reset(m_defaultOutputView, QStringLiteral("math2d"));
    const bool formatSymbolsDiff = reset(m_formatMaximaSymbols, true);
    // Bitwise | so every grouped field is reset (no short-circuiting).
    const bool assistanceDiff = reset(m_inlineCompletionEnabled, true)
                                | reset(m_parameterHintsEnabled, true)
                                | reset(m_completionMinPrefixLength, 2)
                                | reset(m_completionInsertMode, QStringLiteral("parens"));
    const bool luaToolPathsDiff = reset(m_luacheckPath, QString())
                                  | reset(m_luaLanguageServerPath, QString());
    const bool luaToolSettingsDiff = reset(m_luaLintEnabled, true)
                                     | reset(m_luaLanguageServerEnabled, false)
                                     | reset(m_luaHideFormattingWarnings, true);
    const bool cellFilesDiff = reset(m_luaCellFilesDirectory, QString())
                               | reset(m_luaCellExternalEditorCommand, QString());
    const bool mcpDiff = reset(m_mcpEnabled, false)
                         | reset(m_mcpAllowSettingsChanges, false);

    applyDefaultPanelLayout();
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

void AppSettings::setMaximaPath(const QString &path) { setToolPath(m_maximaPath, path, &AppSettings::maximaPathChanged); }
void AppSettings::setGnuplotPath(const QString &path) { setToolPath(m_gnuplotPath, path, &AppSettings::gnuplotPathChanged); }
void AppSettings::setPdflatexPath(const QString &path) { setToolPath(m_pdflatexPath, path, &AppSettings::pdflatexPathChanged); }
void AppSettings::setDvisvgmPath(const QString &path) { setToolPath(m_dvisvgmPath, path, &AppSettings::dvisvgmPathChanged); }
void AppSettings::setLuacheckPath(const QString &path) { setToolPath(m_luacheckPath, path, &AppSettings::luaToolPathsChanged); }
void AppSettings::setLuaLanguageServerPath(const QString &path) { setToolPath(m_luaLanguageServerPath, path, &AppSettings::luaToolPathsChanged); }

void AppSettings::setUsePdflatex(bool enabled)
{
    if (setSetting(m_usePdflatex, enabled, &AppSettings::usePdflatexChanged)) Q_EMIT latexRendererChanged();
}
void AppSettings::setLuaLintEnabled(bool enabled) { setSetting(m_luaLintEnabled, enabled, &AppSettings::luaToolSettingsChanged); }
void AppSettings::setLuaLanguageServerEnabled(bool enabled) { setSetting(m_luaLanguageServerEnabled, enabled, &AppSettings::luaToolSettingsChanged); }
void AppSettings::setLuaHideFormattingWarnings(bool hidden) { setSetting(m_luaHideFormattingWarnings, hidden, &AppSettings::luaToolSettingsChanged); }
void AppSettings::setAutosaveSeconds(int seconds) { setClamped(m_autosaveSeconds, seconds, 0, 3600, &AppSettings::autosaveSecondsChanged); }
void AppSettings::setNumericPrecision(int precision) { setClamped(m_numericPrecision, precision, 4, 64, &AppSettings::numericPrecisionChanged); }
void AppSettings::setPreferFloatOutput(bool prefer) { setSetting(m_preferFloatOutput, prefer, &AppSettings::preferFloatOutputChanged); }
void AppSettings::setEditorFontSize(int size) { setClamped(m_editorFontSize, size, 8, 28, &AppSettings::editorFontSizeChanged); }
void AppSettings::setPlotWidth(int width) { setClamped(m_plotWidth, width, 320, 2400, &AppSettings::plotWidthChanged); }
void AppSettings::setPlotHeight(int height) { setClamped(m_plotHeight, height, 200, 1600, &AppSettings::plotHeightChanged); }
void AppSettings::setSyncPlotThemeWithBreeze(bool sync) { setDefaultPlotStyle(sync ? QStringLiteral("breeze") : QStringLiteral("gnuplot")); }

void AppSettings::setDefaultPlotStyle(const QString &style)
{
    const QString normalized = normalizePlotStyle(style, QStringLiteral("breeze"));
    const bool newSync = (normalized != QStringLiteral("gnuplot"));
    if (m_defaultPlotStyle == normalized && m_syncPlotThemeWithBreeze == newSync) return;
    const bool syncChanged = (m_syncPlotThemeWithBreeze != newSync);
    m_defaultPlotStyle = normalized;
    m_syncPlotThemeWithBreeze = newSync;
    save();
    Q_EMIT defaultPlotStyleChanged();
    if (syncChanged) Q_EMIT syncPlotThemeWithBreezeChanged();
}

void AppSettings::setDefaultExportPlotStyle(const QString &style) { setSetting(m_defaultExportPlotStyle, normalizePlotStyle(style, QStringLiteral("gnuplot")), &AppSettings::defaultExportPlotStyleChanged); }
void AppSettings::setPlotConfigAutoUpdate(bool autoUpdate) { setSetting(m_plotConfigAutoUpdate, autoUpdate, &AppSettings::plotConfigAutoUpdateChanged); }
void AppSettings::setDefaultOutputView(const QString &view) { setSetting(m_defaultOutputView, normalizeOutputView(view), &AppSettings::defaultOutputViewChanged); }
void AppSettings::setFormatMaximaSymbols(bool enabled) { setSetting(m_formatMaximaSymbols, enabled, &AppSettings::formatMaximaSymbolsChanged); }
void AppSettings::setInlineCompletionEnabled(bool enabled) { setSetting(m_inlineCompletionEnabled, enabled, &AppSettings::editorAssistanceChanged); }
void AppSettings::setParameterHintsEnabled(bool enabled) { setSetting(m_parameterHintsEnabled, enabled, &AppSettings::editorAssistanceChanged); }
void AppSettings::setCompletionMinPrefixLength(int length) { setClamped(m_completionMinPrefixLength, length, 1, 4, &AppSettings::editorAssistanceChanged); }
void AppSettings::setCompletionInsertMode(const QString &mode) { setSetting(m_completionInsertMode, normalizeInsertMode(mode), &AppSettings::editorAssistanceChanged); }

void AppSettings::setLuaCellFilesDirectory(const QString &path)
{
    QString normalized = path.trimmed();
    if (!normalized.isEmpty()) normalized = QDir::cleanPath(normalized);
    setSetting(m_luaCellFilesDirectory, normalized, &AppSettings::cellFilesChanged);
}

QString AppSettings::resolvedLuaCellFilesDirectory() const
{
    // Kept in sync with LuaCellFileStore::defaultRootDirectory().
    if (!m_luaCellFilesDirectory.isEmpty()) return m_luaCellFilesDirectory;
    const QString data = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    return data.isEmpty() ? QString() : QDir(data).filePath(QStringLiteral("lua-cells"));
}

QString AppSettings::localFileUrl(const QString &path) const
{
    return path.trimmed().isEmpty() ? QString() : QUrl::fromLocalFile(QDir::cleanPath(path.trimmed())).toString(QUrl::FullyEncoded);
}

QString AppSettings::localFilePath(const QUrl &url) const
{
    return url.isLocalFile() ? QDir::cleanPath(url.toLocalFile()) : QString();
}

void AppSettings::setLuaCellExternalEditorCommand(const QString &command)
{
    setSetting(m_luaCellExternalEditorCommand, command.trimmed(), &AppSettings::cellFilesChanged);
}

QStringList AppSettings::visibleViewsFor(const QStringList &views) const
{
    QStringList out;
    for (const QString &v : views) {
        if (!m_hiddenViews.contains(v)) out.append(v);
    }
    return out;
}

QStringList AppSettings::visibleLeftPanelViews() const { return visibleViewsFor(m_leftPanelViews); }
QStringList AppSettings::visibleRightPanelViews() const { return visibleViewsFor(m_rightPanelViews); }

void AppSettings::commitPanelLayoutChange(bool widthChanged)
{
    ensureValidLayout();
    save();
    Q_EMIT panelViewsChanged();
    Q_EMIT panelVisibilityChanged();
    if (widthChanged) Q_EMIT panelWidthChanged();
    Q_EMIT activeViewChanged();
}

void AppSettings::setPanelVisible(bool &member, const QStringList &views, bool visible)
{
    bool unhidAny = false;
    if (visible && visibleViewsFor(views).isEmpty() && !views.isEmpty()) {
        for (const QString &v : views) {
            unhidAny = (m_hiddenViews.removeAll(v) > 0) || unhidAny;
        }
    }
    if (member == visible && !unhidAny) return;
    member = visible;
    commitPanelLayoutChange();
}

void AppSettings::setLeftPanelVisible(bool visible) { setPanelVisible(m_leftPanelVisible, m_leftPanelViews, visible); }
void AppSettings::setRightPanelVisible(bool visible) { setPanelVisible(m_rightPanelVisible, m_rightPanelViews, visible); }
void AppSettings::setLeftPanelWidth(int width) { setClamped(m_leftPanelWidth, width, 180, 720, &AppSettings::panelWidthChanged); }
void AppSettings::setRightPanelWidth(int width) { setClamped(m_rightPanelWidth, width, 200, 800, &AppSettings::panelWidthChanged); }

void AppSettings::setActiveView(QString &member, const QStringList &views, const QString &viewId)
{
    if (member == viewId || !visibleViewsFor(views).contains(viewId)) return;
    member = viewId;
    save();
    Q_EMIT activeViewChanged();
}

void AppSettings::setActiveLeftView(const QString &viewId) { setActiveView(m_activeLeftView, m_leftPanelViews, viewId); }
void AppSettings::setActiveRightView(const QString &viewId) { setActiveView(m_activeRightView, m_rightPanelViews, viewId); }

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
    commitPanelLayoutChange();
}

void AppSettings::showAndFocusView(const QString &viewId)
{
    if (!allKnownViews().contains(viewId)) return;
    m_hiddenViews.removeAll(viewId);
    if (panelForView(viewId) == QStringLiteral("left")) {
        m_leftPanelVisible = true;
        m_activeLeftView = viewId;
    } else {
        m_rightPanelVisible = true;
        m_activeRightView = viewId;
    }
    commitPanelLayoutChange();
}

void AppSettings::moveViewToPanel(const QString &viewId, const QString &targetPanel, int targetIndex)
{
    if (!allKnownViews().contains(viewId)) return;
    if (targetPanel != QStringLiteral("left") && targetPanel != QStringLiteral("right")) return;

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
        if (!samePanel && visibleRightPanelViews().isEmpty()) m_rightPanelVisible = false;
    } else {
        m_rightPanelVisible = true;
        m_activeRightView = viewId;
        if (!samePanel && visibleLeftPanelViews().isEmpty()) m_leftPanelVisible = false;
    }
    commitPanelLayoutChange();
}

void AppSettings::resetPanelLayout()
{
    applyDefaultPanelLayout();
    commitPanelLayoutChange(true);
}

void AppSettings::setMcpEnabled(bool enabled) { setSetting(m_mcpEnabled, enabled, &AppSettings::mcpSettingsChanged); }
void AppSettings::setMcpAllowSettingsChanges(bool allow) { setSetting(m_mcpAllowSettingsChanges, allow, &AppSettings::mcpSettingsChanged); }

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

void AppSettings::setUiStyle(const QString &style) { setSetting(m_uiStyle, normalizeUiStyle(style), &AppSettings::uiStyleChanged); }
void AppSettings::setActiveUiStyle(const QString &style) { setSetting(m_activeUiStyle, normalizeUiStyle(style), &AppSettings::activeUiStyleChanged, false); }
void AppSettings::setBreezeStyleAvailable(bool available) { setSetting(m_breezeStyleAvailable, available, &AppSettings::breezeStyleAvailableChanged, false); }
void AppSettings::setColorScheme(const QString &scheme) { setSetting(m_colorScheme, normalizeColorScheme(scheme), &AppSettings::colorSchemeChanged); }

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
    struct PaletteSpec {
        const char *window, *windowText, *base, *altBase, *toolTipBase, *placeholder, *button;
        const char *link, *linkVisited, *highlight, *highlightedText;
        const char *light, *midlight, *mid, *dark, *shadow;
        const char *disabledText, *disabledHighlight, *disabledHighlightedText;
    };
    static constexpr PaletteSpec kLight{
        "#eff0f1", "#232629", "#fcfcfc", "#f7f7f7", "#fcfcfc", "#7f8c8d", "#eff0f1",
        "#2980b9", "#7f8c8d", "#3daee9", "#fcfcfc",
        "#ffffff", "#f6f7f7", "#bdc3c7", "#888e93", "#474a4c",
        "#95a5a6", "#bdc3c7", "#7f8c8d",
    };
    static constexpr PaletteSpec kDark{
        "#2a2e32", "#fcfcfc", "#1b1e20", "#232629", "#31363b", "#7f8c8d", "#31363b",
        "#1d99f3", "#9b59b6", "#3daee9", "#fcfcfc",
        "#4d5257", "#3b4045", "#232629", "#1b1e20", "#121416",
        "#7f8c8d", "#4d5257", "#7f8c8d",
    };

    const QString lower = scheme.trimmed().toLower();
    if (lower != QStringLiteral("light") && lower != QStringLiteral("dark")) {
        return systemPalette;
    }
    const PaletteSpec &s = (lower == QStringLiteral("light")) ? kLight : kDark;
    const QColor windowText(QString::fromLatin1(s.windowText));
    const QColor disabledText(QString::fromLatin1(s.disabledText));

    QPalette pal;
    pal.setColor(QPalette::Window, QColor(QString::fromLatin1(s.window)));
    pal.setColor(QPalette::WindowText, windowText);
    pal.setColor(QPalette::Base, QColor(QString::fromLatin1(s.base)));
    pal.setColor(QPalette::AlternateBase, QColor(QString::fromLatin1(s.altBase)));
    pal.setColor(QPalette::ToolTipBase, QColor(QString::fromLatin1(s.toolTipBase)));
    pal.setColor(QPalette::ToolTipText, windowText);
    pal.setColor(QPalette::PlaceholderText, QColor(QString::fromLatin1(s.placeholder)));
    pal.setColor(QPalette::Text, windowText);
    pal.setColor(QPalette::Button, QColor(QString::fromLatin1(s.button)));
    pal.setColor(QPalette::ButtonText, windowText);
    pal.setColor(QPalette::BrightText, QColor(QStringLiteral("#ffffff")));
    pal.setColor(QPalette::Link, QColor(QString::fromLatin1(s.link)));
    pal.setColor(QPalette::LinkVisited, QColor(QString::fromLatin1(s.linkVisited)));
    pal.setColor(QPalette::Highlight, QColor(QString::fromLatin1(s.highlight)));
    pal.setColor(QPalette::HighlightedText, QColor(QString::fromLatin1(s.highlightedText)));
    pal.setColor(QPalette::Light, QColor(QString::fromLatin1(s.light)));
    pal.setColor(QPalette::Midlight, QColor(QString::fromLatin1(s.midlight)));
    pal.setColor(QPalette::Mid, QColor(QString::fromLatin1(s.mid)));
    pal.setColor(QPalette::Dark, QColor(QString::fromLatin1(s.dark)));
    pal.setColor(QPalette::Shadow, QColor(QString::fromLatin1(s.shadow)));
    pal.setColor(QPalette::Disabled, QPalette::WindowText, disabledText);
    pal.setColor(QPalette::Disabled, QPalette::Text, disabledText);
    pal.setColor(QPalette::Disabled, QPalette::ButtonText, disabledText);
    pal.setColor(QPalette::Disabled, QPalette::Highlight, QColor(QString::fromLatin1(s.disabledHighlight)));
    pal.setColor(QPalette::Disabled, QPalette::HighlightedText, QColor(QString::fromLatin1(s.disabledHighlightedText)));
    return pal;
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

    const QByteArray desired = buildBreezeColorScheme(lower == QStringLiteral("dark"));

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
