#pragma once

#include "app/CellModel.h"

#include <QColor>
#include <QHash>
#include <QObject>
#include <QString>

class QProcess;

struct GnuplotTheme {
    QColor background = QColor(QStringLiteral("#fcfcfc"));
    QColor foreground = QColor(QStringLiteral("#232629"));
    QColor gridColor = QColor(QStringLiteral("#bdc3c7"));
    QColor accentColor = QColor(QStringLiteral("#3daee9"));
    QString fontFamily = QStringLiteral("Noto Sans");
    int fontSize = 10;
};

class GnuplotEngine : public QObject
{
    Q_OBJECT

public:
    explicit GnuplotEngine(QObject *parent = nullptr);
    ~GnuplotEngine() override;

    void setGnuplotExecutable(const QString &path);
    QString gnuplotExecutable() const;

    static QString convertPowersToGnuplot(const QString &expr);
    static QStringList splitTopLevelExpressions(const QString &exprList);
    static QString escapeGnuplotString(const QString &text);

    static QString buildScript(const PlotSpec &spec,
                               const GnuplotTheme &theme,
                               const QString &outputPath,
                               const QString &format = QStringLiteral("svg"),
                               int width = 760,
                               int height = 440);

    static QString restyleMaximaPlotScript(const QString &rawMaximaGp,
                                           const GnuplotTheme &theme,
                                           const QString &outputPath,
                                           const QString &format = QStringLiteral("svg"),
                                           int width = 760,
                                           int height = 440);

    void renderScriptAsync(const QString &requestId,
                           const QString &script,
                           const QString &outputPath);

    bool renderScriptSync(const QString &script,
                          const QString &outputPath,
                          QString *errorOut = nullptr);

Q_SIGNALS:
    void renderFinished(const QString &requestId,
                        const QString &outputPath,
                        const QString &script,
                        const QString &errorMessage);

private:
    static QString buildTerminalHeader(const GnuplotTheme &theme,
                                       const QString &outputPath,
                                       const QString &format,
                                       int width,
                                       int height);

    QString m_executable;
    QHash<QString, QProcess *> m_activeProcesses;
};
