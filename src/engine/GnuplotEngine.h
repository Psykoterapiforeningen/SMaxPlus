#pragma once

#include "app/CellModel.h"
#include "PlotTrace.h"

#include <QColor>
#include <QHash>
#include <QObject>
#include <QQueue>
#include <QString>

class QProcess;

struct GnuplotTheme {
    QColor background = QColor(QStringLiteral("#fcfcfc"));
    QColor foreground = QColor(QStringLiteral("#232629"));
    QColor gridColor = QColor(QStringLiteral("#bdc3c7"));
    QColor accentColor = QColor(QStringLiteral("#3daee9"));
    QString fontFamily = QStringLiteral("Noto Sans");
    int fontSize = 10;
    bool useBreezeStyle = true;
    bool formatSymbols = true;
};

struct MaximaPlotMetadata {
    QString mode = QStringLiteral("plot2d"); // plot2d, plot3d, parametric, script
    QString expressions;
    bool hasStructuredExpressions = false;
    QString title;
    QString xLabel;
    QString yLabel;
    QString zLabel;
    double xMin = -10.0;
    double xMax = 10.0;
    double yMin = -2.0;
    double yMax = 2.0;
    double tMin = 0.0;
    double tMax = 6.28318530718;
    bool hasXRange = false;
    bool hasYRange = false;
    bool hasTRange = false;
    bool showGrid = false;
    bool showLegend = false;
    double viewRotX = 60.0;
    double viewRotZ = 30.0;
};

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
    static GnuplotTheme resolveThemeForStyle(const QString &effectiveStyle, const GnuplotTheme &desktopBreezeTheme);
    static QString convertPowersToGnuplot(const QString &expr);
    static QString maximaExprToGnuplot(const QString &maximaExpr);
    static QStringList extractMaximaPlaceholders(const QString &text);
    static QStringList extractPlotSpecPlaceholders(const PlotSpec &spec);
    static bool hasMaximaPlaceholders(const PlotSpec &spec);
    static QString stripPlaceholderDelimiters(const QString &text, bool groupExpressions = false);
    static QString substituteMaximaPlaceholders(const QString &text,
                                                const QHash<QString, QString> &resolvedValues,
                                                bool forExpression,
                                                QString *errorOut = nullptr);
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

    bool isRendering() const { return !m_activeProcesses.isEmpty() || !m_renderQueue.isEmpty(); }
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

    struct PendingRender {
        QString script;
        QString outputPath;
        QString executable;
        int timeoutMs;
        bool captureBounds = false;
    };
    void startNextRender();
    void releaseRender(const QString &requestId);

    QString m_executable;
    int m_renderTimeoutMs = 15000;
    QHash<QString, QProcess *> m_activeProcesses;
    QQueue<QString> m_renderQueue;
    QHash<QString, PendingRender> m_pendingRenders;
};
