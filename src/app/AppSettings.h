#pragma once

#include <QObject>
#include <QPalette>
#include <QString>
#include <QStringList>
#include <QUrl>

class QSettings;

class AppSettings : public QObject
{
    Q_OBJECT

    Q_PROPERTY(QString maximaPath READ maximaPath WRITE setMaximaPath NOTIFY maximaPathChanged)
    Q_PROPERTY(QString gnuplotPath READ gnuplotPath WRITE setGnuplotPath NOTIFY gnuplotPathChanged)
    Q_PROPERTY(QString pdflatexPath READ pdflatexPath WRITE setPdflatexPath NOTIFY pdflatexPathChanged)
    Q_PROPERTY(QString dvisvgmPath READ dvisvgmPath WRITE setDvisvgmPath NOTIFY dvisvgmPathChanged)
    Q_PROPERTY(bool usePdflatex READ usePdflatex WRITE setUsePdflatex NOTIFY usePdflatexChanged)
    Q_PROPERTY(QString resolvedMaximaPath READ resolvedMaximaPath NOTIFY toolStatusChanged)
    Q_PROPERTY(QString resolvedGnuplotPath READ resolvedGnuplotPath NOTIFY toolStatusChanged)
    Q_PROPERTY(QString resolvedPdflatexPath READ resolvedPdflatexPath NOTIFY toolStatusChanged)
    Q_PROPERTY(QString resolvedDvisvgmPath READ resolvedDvisvgmPath NOTIFY toolStatusChanged)
    Q_PROPERTY(bool maximaAvailable READ maximaAvailable NOTIFY toolStatusChanged)
    Q_PROPERTY(bool gnuplotAvailable READ gnuplotAvailable NOTIFY toolStatusChanged)
    Q_PROPERTY(bool pdflatexAvailable READ pdflatexAvailable NOTIFY toolStatusChanged)
    Q_PROPERTY(bool dvisvgmAvailable READ dvisvgmAvailable NOTIFY toolStatusChanged)
    Q_PROPERTY(bool latexAvailable READ latexAvailable NOTIFY toolStatusChanged)
    Q_PROPERTY(QString luacheckPath READ luacheckPath WRITE setLuacheckPath NOTIFY luaToolPathsChanged)
    Q_PROPERTY(QString resolvedLuacheckPath READ resolvedLuacheckPath NOTIFY toolStatusChanged)
    Q_PROPERTY(bool luacheckAvailable READ luacheckAvailable NOTIFY toolStatusChanged)
    Q_PROPERTY(QString luaLanguageServerPath READ luaLanguageServerPath WRITE setLuaLanguageServerPath NOTIFY luaToolPathsChanged)
    Q_PROPERTY(QString resolvedLuaLanguageServerPath READ resolvedLuaLanguageServerPath NOTIFY toolStatusChanged)
    Q_PROPERTY(bool luaLanguageServerAvailable READ luaLanguageServerAvailable NOTIFY toolStatusChanged)
    Q_PROPERTY(bool luaLintEnabled READ luaLintEnabled WRITE setLuaLintEnabled NOTIFY luaToolSettingsChanged)
    Q_PROPERTY(bool luaLanguageServerEnabled READ luaLanguageServerEnabled WRITE setLuaLanguageServerEnabled NOTIFY luaToolSettingsChanged)
    Q_PROPERTY(bool luaHideFormattingWarnings READ luaHideFormattingWarnings WRITE setLuaHideFormattingWarnings NOTIFY luaToolSettingsChanged)
    Q_PROPERTY(bool latexPdflatexActive READ latexPdflatexActive NOTIFY latexRendererChanged)

    Q_PROPERTY(int autosaveSeconds READ autosaveSeconds WRITE setAutosaveSeconds NOTIFY autosaveSecondsChanged)
    Q_PROPERTY(int numericPrecision READ numericPrecision WRITE setNumericPrecision NOTIFY numericPrecisionChanged)
    Q_PROPERTY(bool preferFloatOutput READ preferFloatOutput WRITE setPreferFloatOutput NOTIFY preferFloatOutputChanged)
    Q_PROPERTY(int editorFontSize READ editorFontSize WRITE setEditorFontSize NOTIFY editorFontSizeChanged)
    Q_PROPERTY(QString uiStyle READ uiStyle WRITE setUiStyle NOTIFY uiStyleChanged)
    Q_PROPERTY(QString activeUiStyle READ activeUiStyle NOTIFY activeUiStyleChanged)
    Q_PROPERTY(bool breezeStyleAvailable READ breezeStyleAvailable NOTIFY breezeStyleAvailableChanged)
    Q_PROPERTY(QString colorScheme READ colorScheme WRITE setColorScheme NOTIFY colorSchemeChanged)
    Q_PROPERTY(int plotWidth READ plotWidth WRITE setPlotWidth NOTIFY plotWidthChanged)
    Q_PROPERTY(int plotHeight READ plotHeight WRITE setPlotHeight NOTIFY plotHeightChanged)
    Q_PROPERTY(bool syncPlotThemeWithBreeze READ syncPlotThemeWithBreeze WRITE setSyncPlotThemeWithBreeze NOTIFY syncPlotThemeWithBreezeChanged)
    Q_PROPERTY(QString defaultPlotStyle READ defaultPlotStyle WRITE setDefaultPlotStyle NOTIFY defaultPlotStyleChanged)
    Q_PROPERTY(QString defaultExportPlotStyle READ defaultExportPlotStyle WRITE setDefaultExportPlotStyle NOTIFY defaultExportPlotStyleChanged)
    Q_PROPERTY(bool plotConfigAutoUpdate READ plotConfigAutoUpdate WRITE setPlotConfigAutoUpdate NOTIFY plotConfigAutoUpdateChanged)
    Q_PROPERTY(QString defaultOutputView READ defaultOutputView WRITE setDefaultOutputView NOTIFY defaultOutputViewChanged)
    Q_PROPERTY(bool formatMaximaSymbols READ formatMaximaSymbols WRITE setFormatMaximaSymbols NOTIFY formatMaximaSymbolsChanged)

    // Editor Assistance (inline autocompletion & parameter hints)
    Q_PROPERTY(bool inlineCompletionEnabled READ inlineCompletionEnabled WRITE setInlineCompletionEnabled NOTIFY editorAssistanceChanged)
    Q_PROPERTY(bool parameterHintsEnabled READ parameterHintsEnabled WRITE setParameterHintsEnabled NOTIFY editorAssistanceChanged)
    Q_PROPERTY(int completionMinPrefixLength READ completionMinPrefixLength WRITE setCompletionMinPrefixLength NOTIFY editorAssistanceChanged)
    Q_PROPERTY(QString completionInsertMode READ completionInsertMode WRITE setCompletionInsertMode NOTIFY editorAssistanceChanged)
    Q_PROPERTY(QString luaCellFilesDirectory READ luaCellFilesDirectory WRITE setLuaCellFilesDirectory NOTIFY cellFilesChanged)
    Q_PROPERTY(QString resolvedLuaCellFilesDirectory READ resolvedLuaCellFilesDirectory NOTIFY cellFilesChanged)
    Q_PROPERTY(QString luaCellExternalEditorCommand READ luaCellExternalEditorCommand WRITE setLuaCellExternalEditorCommand NOTIFY cellFilesChanged)

    // MCP (Model Context Protocol) server for AI agents
    Q_PROPERTY(bool mcpEnabled READ mcpEnabled WRITE setMcpEnabled NOTIFY mcpSettingsChanged)
    Q_PROPERTY(bool mcpAllowSettingsChanges READ mcpAllowSettingsChanges WRITE setMcpAllowSettingsChanges NOTIFY mcpSettingsChanged)

    // Dockable side panel layout properties
    Q_PROPERTY(QStringList leftPanelViews READ leftPanelViews NOTIFY panelViewsChanged)
    Q_PROPERTY(QStringList rightPanelViews READ rightPanelViews NOTIFY panelViewsChanged)
    Q_PROPERTY(QStringList visibleLeftPanelViews READ visibleLeftPanelViews NOTIFY panelViewsChanged)
    Q_PROPERTY(QStringList visibleRightPanelViews READ visibleRightPanelViews NOTIFY panelViewsChanged)
    Q_PROPERTY(QStringList hiddenViews READ hiddenViews NOTIFY panelViewsChanged)
    Q_PROPERTY(bool leftPanelVisible READ leftPanelVisible WRITE setLeftPanelVisible NOTIFY panelVisibilityChanged)
    Q_PROPERTY(bool rightPanelVisible READ rightPanelVisible WRITE setRightPanelVisible NOTIFY panelVisibilityChanged)
    Q_PROPERTY(int leftPanelWidth READ leftPanelWidth WRITE setLeftPanelWidth NOTIFY panelWidthChanged)
    Q_PROPERTY(int rightPanelWidth READ rightPanelWidth WRITE setRightPanelWidth NOTIFY panelWidthChanged)
    Q_PROPERTY(QString activeLeftView READ activeLeftView WRITE setActiveLeftView NOTIFY activeViewChanged)
    Q_PROPERTY(QString activeRightView READ activeRightView WRITE setActiveRightView NOTIFY activeViewChanged)

public:
    explicit AppSettings(QObject *parent = nullptr);

    QString maximaPath() const;
    void setMaximaPath(const QString &path);

    QString gnuplotPath() const;
    void setGnuplotPath(const QString &path);

    // Lua tooling (docs/developer/LUA_EDITOR_ASSISTANCE.md): configured paths,
    // the resolved executables, and the two feature toggles.
    QString luacheckPath() const;
    void setLuacheckPath(const QString &path);
    QString luaLanguageServerPath() const;
    void setLuaLanguageServerPath(const QString &path);
    QString resolvedLuacheckPath() const;
    QString resolvedLuaLanguageServerPath() const;
    bool luacheckAvailable() const;
    bool luaLanguageServerAvailable() const;
    bool luaLintEnabled() const;
    void setLuaLintEnabled(bool enabled);
    bool luaLanguageServerEnabled() const;
    void setLuaLanguageServerEnabled(bool enabled);
    bool luaHideFormattingWarnings() const;
    void setLuaHideFormattingWarnings(bool hidden);

    QString pdflatexPath() const;
    void setPdflatexPath(const QString &path);

    QString dvisvgmPath() const;
    void setDvisvgmPath(const QString &path);

    bool usePdflatex() const;
    void setUsePdflatex(bool enabled);

    QString resolvedMaximaPath() const;
    QString resolvedGnuplotPath() const;
    QString resolvedPdflatexPath() const;
    QString resolvedDvisvgmPath() const;
    bool maximaAvailable() const;
    bool gnuplotAvailable() const;
    bool pdflatexAvailable() const;
    bool dvisvgmAvailable() const;
    bool latexAvailable() const;
    bool latexPdflatexActive() const;

    int autosaveSeconds() const;
    void setAutosaveSeconds(int seconds);
    int numericPrecision() const;
    void setNumericPrecision(int precision);

    bool preferFloatOutput() const;
    void setPreferFloatOutput(bool prefer);

    int editorFontSize() const;
    void setEditorFontSize(int size);

    QString uiStyle() const;
    void setUiStyle(const QString &style);

    QString activeUiStyle() const;
    void setActiveUiStyle(const QString &style);

    bool breezeStyleAvailable() const;
    void setBreezeStyleAvailable(bool available);

    QString colorScheme() const;
    void setColorScheme(const QString &scheme);

    int plotWidth() const;
    void setPlotWidth(int width);

    int plotHeight() const;
    void setPlotHeight(int height);

    bool syncPlotThemeWithBreeze() const;
    void setSyncPlotThemeWithBreeze(bool sync);

    QString defaultPlotStyle() const;
    void setDefaultPlotStyle(const QString &style);

    QString defaultExportPlotStyle() const;
    void setDefaultExportPlotStyle(const QString &style);

    bool plotConfigAutoUpdate() const;
    void setPlotConfigAutoUpdate(bool autoUpdate);

    QString defaultOutputView() const;
    void setDefaultOutputView(const QString &view);

    bool formatMaximaSymbols() const;
    void setFormatMaximaSymbols(bool enabled);

    bool inlineCompletionEnabled() const;
    void setInlineCompletionEnabled(bool enabled);

    bool parameterHintsEnabled() const;
    void setParameterHintsEnabled(bool enabled);

    int completionMinPrefixLength() const;
    void setCompletionMinPrefixLength(int length);

    QString completionInsertMode() const;
    void setCompletionInsertMode(const QString &mode);

    // Lua cell file workspace (see docs/developer/LUA_EDITOR_ASSISTANCE.md).
    QString luaCellFilesDirectory() const;
    void setLuaCellFilesDirectory(const QString &path);
    // The configured directory, or the platform default when it is unset.
    QString resolvedLuaCellFilesDirectory() const;
    QString luaCellExternalEditorCommand() const;
    void setLuaCellExternalEditorCommand(const QString &command);
    // QUrl round-trips for the folder dialog, so Windows drive paths and
    // percent-encoded characters survive intact.
    Q_INVOKABLE QString localFileUrl(const QString &path) const;
    Q_INVOKABLE QString localFilePath(const QUrl &url) const;

    bool mcpEnabled() const;
    void setMcpEnabled(bool enabled);

    bool mcpAllowSettingsChanges() const;
    void setMcpAllowSettingsChanges(bool allow);

    // Dockable side panel getters/setters & actions
    QStringList leftPanelViews() const;
    QStringList rightPanelViews() const;
    QStringList visibleLeftPanelViews() const;
    QStringList visibleRightPanelViews() const;
    QStringList hiddenViews() const;

    bool leftPanelVisible() const;
    void setLeftPanelVisible(bool visible);

    bool rightPanelVisible() const;
    void setRightPanelVisible(bool visible);

    int leftPanelWidth() const;
    void setLeftPanelWidth(int width);

    int rightPanelWidth() const;
    void setRightPanelWidth(int width);

    QString activeLeftView() const;
    void setActiveLeftView(const QString &viewId);

    QString activeRightView() const;
    void setActiveRightView(const QString &viewId);

    Q_INVOKABLE bool isViewShown(const QString &viewId) const;
    Q_INVOKABLE QString panelForView(const QString &viewId) const;
    Q_INVOKABLE void toggleView(const QString &viewId);
    Q_INVOKABLE void showAndFocusView(const QString &viewId);
    Q_INVOKABLE void moveViewToPanel(const QString &viewId, const QString &targetPanel, int targetIndex = -1);
    Q_INVOKABLE void resetPanelLayout();

    Q_INVOKABLE void refreshToolStatus();
    Q_INVOKABLE void resetToDefaults();

    static QString registeredToolPath(const QSettings &registry, const QString &name);
    static bool hasQmlModule(const QString &moduleUri, const QStringList &importPaths);
    static QString resolveQuickControlsStyle(const QStringList &importPaths,
                                             const QString &preferredStyle = QStringLiteral("breeze"),
                                             const QString &envStyleOverride = QString());
    static QPalette buildPaletteForColorScheme(const QString &scheme, const QPalette &systemPalette);
    static QString ensureColorSchemeFile(const QString &scheme);
    static void applyColorScheme(const QString &scheme, const QPalette &systemPalette);

Q_SIGNALS:
    void maximaPathChanged();
    void gnuplotPathChanged();
    void pdflatexPathChanged();
    void dvisvgmPathChanged();
    void usePdflatexChanged();
    void latexRendererChanged();
    void toolStatusChanged();
    void luaToolPathsChanged();
    void luaToolSettingsChanged();
    void autosaveSecondsChanged();
    void numericPrecisionChanged();
    void preferFloatOutputChanged();
    void editorFontSizeChanged();
    void uiStyleChanged();
    void activeUiStyleChanged();
    void breezeStyleAvailableChanged();
    void colorSchemeChanged();
    void plotWidthChanged();
    void plotHeightChanged();
    void syncPlotThemeWithBreezeChanged();
    void defaultPlotStyleChanged();
    void defaultExportPlotStyleChanged();
    void plotConfigAutoUpdateChanged();
    void defaultOutputViewChanged();
    void formatMaximaSymbolsChanged();
    void editorAssistanceChanged();
    void cellFilesChanged();
    void mcpSettingsChanged();
    void panelViewsChanged();
    void panelVisibilityChanged();
    void panelWidthChanged();
    void activeViewChanged();

private:
    void load();
    void save();
    void ensureValidLayout();
    static QStringList allKnownViews();
    // Tools that were downloaded into the SMaxPlus data directory. An explicit
    // install beats whatever a stale PATH finds, and loses to a path the user
    // typed into Settings.
    static QString managedToolExecutable(const QString &name);
    static QString resolveExecutable(const QString &configuredPath, const QString &defaultName);

    QString m_maximaPath;
    QString m_gnuplotPath;
    QString m_luacheckPath;
    QString m_luaLanguageServerPath;
    QString m_resolvedLuacheckPath;
    QString m_resolvedLuaLanguageServerPath;
    bool m_luaLintEnabled = true;
    bool m_luaLanguageServerEnabled = false;
    bool m_luaHideFormattingWarnings = true;
    QString m_pdflatexPath;
    QString m_dvisvgmPath;
    bool m_usePdflatex = true;
    QString m_resolvedMaximaPath;
    QString m_resolvedGnuplotPath;
    QString m_resolvedPdflatexPath;
    QString m_resolvedDvisvgmPath;
    int m_autosaveSeconds = 30;
    int m_numericPrecision = 16;
    bool m_preferFloatOutput = false;
    int m_editorFontSize = 11;
    QString m_uiStyle = QStringLiteral("breeze"); // "breeze", "fusion"
    QString m_activeUiStyle = QStringLiteral("breeze");
    bool m_breezeStyleAvailable = true;
    QString m_colorScheme = QStringLiteral("system"); // "system", "light", "dark"
    int m_plotWidth = 760;
    int m_plotHeight = 440;
    bool m_syncPlotThemeWithBreeze = true;
    QString m_defaultPlotStyle = QStringLiteral("breeze"); // "breeze", "breeze_light", "breeze_dark", "gnuplot"
    QString m_defaultExportPlotStyle = QStringLiteral("gnuplot"); // "gnuplot", "breeze", "breeze_light", "breeze_dark"
    bool m_plotConfigAutoUpdate = true;
    QString m_defaultOutputView = QStringLiteral("math2d");
    bool m_formatMaximaSymbols = true;

    bool m_inlineCompletionEnabled = true;
    bool m_parameterHintsEnabled = true;
    int m_completionMinPrefixLength = 2;
    QString m_completionInsertMode = QStringLiteral("parens"); // "name", "parens", "params"
    QString m_luaCellFilesDirectory;                       // empty = platform default
    QString m_luaCellExternalEditorCommand;

    bool m_mcpEnabled = false;
    bool m_mcpAllowSettingsChanges = false;

    QStringList m_leftPanelViews = {QStringLiteral("palette"), QStringLiteral("outline"), QStringLiteral("pages")};
    QStringList m_rightPanelViews = {QStringLiteral("inspector"), QStringLiteral("symbols"), QStringLiteral("reference")};
    QStringList m_hiddenViews = {QStringLiteral("reference")};
    bool m_leftPanelVisible = true;
    bool m_rightPanelVisible = true;
    int m_leftPanelWidth = 270;
    int m_rightPanelWidth = 360;
    QString m_activeLeftView = QStringLiteral("palette");
    QString m_activeRightView = QStringLiteral("inspector");
};
