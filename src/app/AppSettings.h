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

    QString maximaPath() const { return m_maximaPath; }
    void setMaximaPath(const QString &path);

    QString gnuplotPath() const { return m_gnuplotPath; }
    void setGnuplotPath(const QString &path);

    QString luacheckPath() const { return m_luacheckPath; }
    void setLuacheckPath(const QString &path);
    QString luaLanguageServerPath() const { return m_luaLanguageServerPath; }
    void setLuaLanguageServerPath(const QString &path);
    QString resolvedLuacheckPath() const { return m_resolvedLuacheckPath; }
    QString resolvedLuaLanguageServerPath() const { return m_resolvedLuaLanguageServerPath; }
    bool luacheckAvailable() const { return !m_resolvedLuacheckPath.isEmpty(); }
    bool luaLanguageServerAvailable() const { return !m_resolvedLuaLanguageServerPath.isEmpty(); }
    bool luaLintEnabled() const { return m_luaLintEnabled; }
    void setLuaLintEnabled(bool enabled);
    bool luaLanguageServerEnabled() const { return m_luaLanguageServerEnabled; }
    void setLuaLanguageServerEnabled(bool enabled);
    bool luaHideFormattingWarnings() const { return m_luaHideFormattingWarnings; }
    void setLuaHideFormattingWarnings(bool hidden);

    QString pdflatexPath() const { return m_pdflatexPath; }
    void setPdflatexPath(const QString &path);

    QString dvisvgmPath() const { return m_dvisvgmPath; }
    void setDvisvgmPath(const QString &path);

    bool usePdflatex() const { return m_usePdflatex; }
    void setUsePdflatex(bool enabled);

    QString resolvedMaximaPath() const { return m_resolvedMaximaPath; }
    QString resolvedGnuplotPath() const { return m_resolvedGnuplotPath; }
    QString resolvedPdflatexPath() const { return m_resolvedPdflatexPath; }
    QString resolvedDvisvgmPath() const { return m_resolvedDvisvgmPath; }
    bool maximaAvailable() const { return !m_resolvedMaximaPath.isEmpty(); }
    bool gnuplotAvailable() const { return !m_resolvedGnuplotPath.isEmpty(); }
    bool pdflatexAvailable() const { return !m_resolvedPdflatexPath.isEmpty(); }
    bool dvisvgmAvailable() const { return !m_resolvedDvisvgmPath.isEmpty(); }
    bool latexAvailable() const { return pdflatexAvailable() && dvisvgmAvailable(); }
    bool latexPdflatexActive() const { return m_usePdflatex && latexAvailable(); }

    int autosaveSeconds() const { return m_autosaveSeconds; }
    void setAutosaveSeconds(int seconds);
    int numericPrecision() const { return m_numericPrecision; }
    void setNumericPrecision(int precision);

    bool preferFloatOutput() const { return m_preferFloatOutput; }
    void setPreferFloatOutput(bool prefer);

    int editorFontSize() const { return m_editorFontSize; }
    void setEditorFontSize(int size);

    QString uiStyle() const { return m_uiStyle; }
    void setUiStyle(const QString &style);

    QString activeUiStyle() const { return m_activeUiStyle; }
    void setActiveUiStyle(const QString &style);

    bool breezeStyleAvailable() const { return m_breezeStyleAvailable; }
    void setBreezeStyleAvailable(bool available);

    QString colorScheme() const { return m_colorScheme; }
    void setColorScheme(const QString &scheme);

    int plotWidth() const { return m_plotWidth; }
    void setPlotWidth(int width);

    int plotHeight() const { return m_plotHeight; }
    void setPlotHeight(int height);

    bool syncPlotThemeWithBreeze() const { return m_syncPlotThemeWithBreeze; }
    void setSyncPlotThemeWithBreeze(bool sync);

    QString defaultPlotStyle() const { return m_defaultPlotStyle; }
    void setDefaultPlotStyle(const QString &style);

    QString defaultExportPlotStyle() const { return m_defaultExportPlotStyle; }
    void setDefaultExportPlotStyle(const QString &style);

    bool plotConfigAutoUpdate() const { return m_plotConfigAutoUpdate; }
    void setPlotConfigAutoUpdate(bool autoUpdate);

    QString defaultOutputView() const { return m_defaultOutputView; }
    void setDefaultOutputView(const QString &view);

    bool formatMaximaSymbols() const { return m_formatMaximaSymbols; }
    void setFormatMaximaSymbols(bool enabled);

    bool inlineCompletionEnabled() const { return m_inlineCompletionEnabled; }
    void setInlineCompletionEnabled(bool enabled);

    bool parameterHintsEnabled() const { return m_parameterHintsEnabled; }
    void setParameterHintsEnabled(bool enabled);

    int completionMinPrefixLength() const { return m_completionMinPrefixLength; }
    void setCompletionMinPrefixLength(int length);

    QString completionInsertMode() const { return m_completionInsertMode; }
    void setCompletionInsertMode(const QString &mode);

    QString luaCellFilesDirectory() const { return m_luaCellFilesDirectory; }
    void setLuaCellFilesDirectory(const QString &path);
    QString resolvedLuaCellFilesDirectory() const;
    QString luaCellExternalEditorCommand() const { return m_luaCellExternalEditorCommand; }
    void setLuaCellExternalEditorCommand(const QString &command);
    Q_INVOKABLE QString localFileUrl(const QString &path) const;
    Q_INVOKABLE QString localFilePath(const QUrl &url) const;

    bool mcpEnabled() const { return m_mcpEnabled; }
    void setMcpEnabled(bool enabled);

    bool mcpAllowSettingsChanges() const { return m_mcpAllowSettingsChanges; }
    void setMcpAllowSettingsChanges(bool allow);

    QStringList leftPanelViews() const { return m_leftPanelViews; }
    QStringList rightPanelViews() const { return m_rightPanelViews; }
    QStringList visibleLeftPanelViews() const;
    QStringList visibleRightPanelViews() const;
    QStringList hiddenViews() const { return m_hiddenViews; }

    bool leftPanelVisible() const { return m_leftPanelVisible; }
    void setLeftPanelVisible(bool visible);

    bool rightPanelVisible() const { return m_rightPanelVisible; }
    void setRightPanelVisible(bool visible);

    int leftPanelWidth() const { return m_leftPanelWidth; }
    void setLeftPanelWidth(int width);

    int rightPanelWidth() const { return m_rightPanelWidth; }
    void setRightPanelWidth(int width);

    QString activeLeftView() const { return m_activeLeftView; }
    void setActiveLeftView(const QString &viewId);

    QString activeRightView() const { return m_activeRightView; }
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
    void applyDefaultPanelLayout();
    void commitPanelLayoutChange(bool widthChanged = false);
    QStringList visibleViewsFor(const QStringList &views) const;
    void setPanelVisible(bool &member, const QStringList &views, bool visible);
    void setActiveView(QString &member, const QStringList &views, const QString &viewId);
    template <typename T, typename Signal>
    bool setSetting(T &member, T value, Signal signal, bool persist = true);
    template <typename Signal>
    void setToolPath(QString &member, const QString &path, Signal signal);
    template <typename Signal>
    void setClamped(int &member, int value, int lo, int hi, Signal signal);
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
