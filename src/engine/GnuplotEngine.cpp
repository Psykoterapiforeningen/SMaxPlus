#include "GnuplotEngine.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>

namespace {

const QStringList kBreezeSeriesColors = {
    QStringLiteral("#3daee9"), // Breeze Plasma Blue
    QStringLiteral("#27ae60"), // Breeze Positive Green
    QStringLiteral("#f67400"), // Breeze Neutral Orange
    QStringLiteral("#9b59b6"), // Breeze Purple
    QStringLiteral("#da4453"), // Breeze Negative Red
    QStringLiteral("#1abc9c"), // Breeze Teal
    QStringLiteral("#fdbc4b"), // Breeze Amber
};

} // namespace

GnuplotEngine::GnuplotEngine(QObject *parent)
    : QObject(parent)
{
    m_executable = QStandardPaths::findExecutable(QStringLiteral("gnuplot"));
}

GnuplotEngine::~GnuplotEngine()
{
    for (QProcess *proc : std::as_const(m_activeProcesses)) {
        if (proc) {
            proc->kill();
            proc->waitForFinished(500);
            proc->deleteLater();
        }
    }
    m_activeProcesses.clear();
}

void GnuplotEngine::setGnuplotExecutable(const QString &path)
{
    m_executable = path;
}

QString GnuplotEngine::gnuplotExecutable() const
{
    return m_executable;
}

QString GnuplotEngine::escapeGnuplotString(const QString &text)
{
    QString out = text;
    out.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    out.replace(QLatin1Char('"'), QStringLiteral("\\\""));
    out.replace(QLatin1Char('\n'), QStringLiteral("\\n"));
    return out;
}

QString GnuplotEngine::convertPowersToGnuplot(const QString &expr)
{
    QString out;
    out.reserve(expr.size() + 8);
    bool inSingle = false;
    bool inDouble = false;
    for (int i = 0; i < expr.size(); ++i) {
        const QChar ch = expr.at(i);
        if (ch == QLatin1Char('\'') && !inDouble) {
            inSingle = !inSingle;
            out.append(ch);
        } else if (ch == QLatin1Char('"') && !inSingle) {
            inDouble = !inDouble;
            out.append(ch);
        } else if (!inSingle && !inDouble && ch == QLatin1Char('^')) {
            out.append(QStringLiteral("**"));
        } else {
            out.append(ch);
        }
    }
    // Common Maxima constant shorthands -> Gnuplot equivalents
    static const QRegularExpression rePi(QStringLiteral(R"(%pi\b)"));
    static const QRegularExpression reE(QStringLiteral(R"(%e\b)"));
    out.replace(rePi, QStringLiteral("pi"));
    out.replace(reE, QStringLiteral("exp(1)"));
    return out;
}

QStringList GnuplotEngine::splitTopLevelExpressions(const QString &exprList)
{
    QStringList parts;
    QString current;
    int depth = 0;
    bool inSingle = false;
    bool inDouble = false;

    for (int i = 0; i < exprList.size(); ++i) {
        const QChar ch = exprList.at(i);
        if (ch == QLatin1Char('\'') && !inDouble) {
            inSingle = !inSingle;
            current.append(ch);
        } else if (ch == QLatin1Char('"') && !inSingle) {
            inDouble = !inDouble;
            current.append(ch);
        } else if (!inSingle && !inDouble) {
            if (ch == QLatin1Char('(') || ch == QLatin1Char('[')) {
                ++depth;
                current.append(ch);
            } else if (ch == QLatin1Char(')') || ch == QLatin1Char(']')) {
                depth = qMax(0, depth - 1);
                current.append(ch);
            } else if (depth == 0 && ch == QLatin1Char(',')) {
                const QString trimmed = current.trimmed();
                if (!trimmed.isEmpty()) {
                    parts.append(trimmed);
                }
                current.clear();
            } else {
                current.append(ch);
            }
        } else {
            current.append(ch);
        }
    }
    const QString last = current.trimmed();
    if (!last.isEmpty()) {
        parts.append(last);
    }
    return parts;
}

QString GnuplotEngine::buildTerminalHeader(const GnuplotTheme &theme,
                                           const QString &outputPath,
                                           const QString &format,
                                           int width,
                                           int height)
{
    const QString bg = theme.background.name(QColor::HexRgb);
    const QString fg = theme.foreground.name(QColor::HexRgb);
    const QString grid = theme.gridColor.name(QColor::HexRgb);
    const QString font = QStringLiteral("%1,%2").arg(theme.fontFamily).arg(theme.fontSize);

    QString header;
    header += QStringLiteral("reset\n");
    if (format == QStringLiteral("png")) {
        header += QStringLiteral("set terminal pngcairo size %1,%2 enhanced font \"%3\" background rgb \"%4\"\n")
                      .arg(width)
                      .arg(height)
                      .arg(escapeGnuplotString(font), bg);
    } else {
        header += QStringLiteral("set terminal svg size %1,%2 dynamic enhanced font \"%3\" background rgb \"%4\"\n")
                      .arg(width)
                      .arg(height)
                      .arg(escapeGnuplotString(font), bg);
    }
    header += QStringLiteral("set output \"%1\"\n").arg(escapeGnuplotString(outputPath));
    header += QStringLiteral("set encoding utf8\n");
    header += QStringLiteral("set border lw 1.2 lc rgb \"%1\"\n").arg(fg);
    header += QStringLiteral("set tics textcolor rgb \"%1\"\n").arg(fg);
    header += QStringLiteral("set key textcolor rgb \"%1\"\n").arg(fg);
    header += QStringLiteral("set style line 101 lc rgb \"%1\" lt 0 lw 1\n").arg(grid);

    // Register Breeze palette line types
    for (int i = 0; i < kBreezeSeriesColors.size(); ++i) {
        const QString color = (i == 0 && theme.accentColor.isValid())
                                  ? theme.accentColor.name(QColor::HexRgb)
                                  : kBreezeSeriesColors.at(i);
        header += QStringLiteral("set linetype %1 lc rgb \"%2\" lw 2.2\n").arg(i + 1).arg(color);
    }
    return header;
}

QString GnuplotEngine::buildScript(const PlotSpec &spec,
                                   const GnuplotTheme &theme,
                                   const QString &outputPath,
                                   const QString &format,
                                   int width,
                                   int height)
{
    const QString fg = theme.foreground.name(QColor::HexRgb);
    QString s = buildTerminalHeader(theme, outputPath, format, width, height);

    if (spec.mode == QStringLiteral("script")) {
        s += QStringLiteral("\n# User Gnuplot Script\n");
        s += spec.rawScript;
        if (!s.endsWith(QLatin1Char('\n'))) {
            s += QLatin1Char('\n');
        }
        s += QStringLiteral("unset output\n");
        return s;
    }

    if (!spec.title.trimmed().isEmpty()) {
        s += QStringLiteral("set title \"%1\" tc rgb \"%2\"\n")
                 .arg(escapeGnuplotString(spec.title.trimmed()), fg);
    }
    if (!spec.xLabel.trimmed().isEmpty()) {
        s += QStringLiteral("set xlabel \"%1\" tc rgb \"%2\"\n")
                 .arg(escapeGnuplotString(spec.xLabel.trimmed()), fg);
    }
    if (!spec.yLabel.trimmed().isEmpty()) {
        s += QStringLiteral("set ylabel \"%1\" tc rgb \"%2\"\n")
                 .arg(escapeGnuplotString(spec.yLabel.trimmed()), fg);
    }
    if (spec.mode == QStringLiteral("plot3d") && !spec.zLabel.trimmed().isEmpty()) {
        s += QStringLiteral("set zlabel \"%1\" tc rgb \"%2\"\n")
                 .arg(escapeGnuplotString(spec.zLabel.trimmed()), fg);
    }

    if (spec.showGrid) {
        s += QStringLiteral("set grid ls 101\n");
    } else {
        s += QStringLiteral("unset grid\n");
    }
    if (spec.showLegend) {
        s += QStringLiteral("set key top right box lc rgb \"%1\"\n").arg(theme.gridColor.name(QColor::HexRgb));
    } else {
        s += QStringLiteral("unset key\n");
    }

    s += QStringLiteral("set samples %1\n").arg(qBound(30, spec.samples, 5000));
    s += QStringLiteral("set zeroaxis ls 101\n");

    const QStringList rawExprs = splitTopLevelExpressions(spec.expressions);
    if (rawExprs.isEmpty()) {
        s += QStringLiteral("plot [%1:%2] sin(x) with lines lt 1 title \"sin(x)\"\n")
                 .arg(spec.xMin)
                 .arg(spec.xMax);
        s += QStringLiteral("unset output\n");
        return s;
    }

    if (spec.mode == QStringLiteral("plot3d")) {
        s += QStringLiteral("set isosamples 45, 45\n");
        s += QStringLiteral("set hidden3d\n");
        s += QStringLiteral("set pm3d depthorder\n");
        s += QStringLiteral("set palette defined (0 \"#1d6fa5\", 0.5 \"#3daee9\", 1 \"#27ae60\")\n");
        s += QStringLiteral("set view %1, %2\n").arg(spec.viewRotX).arg(spec.viewRotZ);
        s += QStringLiteral("set xrange [%1:%2]\n").arg(spec.xMin).arg(spec.xMax);
        if (!spec.autoY) {
            s += QStringLiteral("set yrange [%1:%2]\n").arg(spec.yMin).arg(spec.yMax);
        } else {
            s += QStringLiteral("set yrange [%1:%2]\n").arg(spec.xMin).arg(spec.xMax);
        }
        QStringList clauses;
        for (int i = 0; i < rawExprs.size(); ++i) {
            const QString gpExpr = convertPowersToGnuplot(rawExprs.at(i));
            clauses.append(QStringLiteral("%1 with pm3d title \"%2\"")
                               .arg(gpExpr, escapeGnuplotString(rawExprs.at(i))));
        }
        s += QStringLiteral("splot ") + clauses.join(QStringLiteral(", ")) + QLatin1Char('\n');
    } else if (spec.mode == QStringLiteral("parametric")) {
        s += QStringLiteral("set parametric\n");
        s += QStringLiteral("set trange [%1:%2]\n").arg(spec.tMin).arg(spec.tMax);
        s += QStringLiteral("set size ratio -1\n");
        if (!spec.autoY) {
            s += QStringLiteral("set xrange [%1:%2]\n").arg(spec.xMin).arg(spec.xMax);
            s += QStringLiteral("set yrange [%1:%2]\n").arg(spec.yMin).arg(spec.yMax);
        }
        QStringList clauses;
        for (int i = 0; i + 1 < rawExprs.size(); i += 2) {
            const QString fx = convertPowersToGnuplot(rawExprs.at(i));
            const QString fy = convertPowersToGnuplot(rawExprs.at(i + 1));
            const int lt = ((i / 2) % kBreezeSeriesColors.size()) + 1;
            clauses.append(QStringLiteral("%1, %2 with lines lt %3 title \"(%4, %5)\"")
                               .arg(fx, fy)
                               .arg(lt)
                               .arg(escapeGnuplotString(rawExprs.at(i)),
                                    escapeGnuplotString(rawExprs.at(i + 1))));
        }
        if (clauses.isEmpty()) {
            const QString f = convertPowersToGnuplot(rawExprs.first());
            clauses.append(QStringLiteral("cos(t), %1 with lines lt 1 title \"(cos(t), %2)\"")
                               .arg(f, escapeGnuplotString(rawExprs.first())));
        }
        s += QStringLiteral("plot ") + clauses.join(QStringLiteral(", ")) + QLatin1Char('\n');
    } else if (spec.mode == QStringLiteral("polar")) {
        s += QStringLiteral("set polar\n");
        s += QStringLiteral("set trange [%1:%2]\n").arg(spec.tMin).arg(spec.tMax);
        s += QStringLiteral("set size ratio -1\n");
        s += QStringLiteral("set grid polar ls 101\n");
        QStringList clauses;
        for (int i = 0; i < rawExprs.size(); ++i) {
            const QString gpExpr = convertPowersToGnuplot(rawExprs.at(i));
            const int lt = (i % kBreezeSeriesColors.size()) + 1;
            clauses.append(QStringLiteral("%1 with lines lt %2 title \"%3\"")
                               .arg(gpExpr)
                               .arg(lt)
                               .arg(escapeGnuplotString(rawExprs.at(i))));
        }
        s += QStringLiteral("plot ") + clauses.join(QStringLiteral(", ")) + QLatin1Char('\n');
    } else {
        // Default 2D Cartesian plot
        s += QStringLiteral("set xrange [%1:%2]\n").arg(spec.xMin).arg(spec.xMax);
        if (!spec.autoY) {
            s += QStringLiteral("set yrange [%1:%2]\n").arg(spec.yMin).arg(spec.yMax);
        }
        QStringList clauses;
        for (int i = 0; i < rawExprs.size(); ++i) {
            const QString gpExpr = convertPowersToGnuplot(rawExprs.at(i));
            const int lt = (i % kBreezeSeriesColors.size()) + 1;
            clauses.append(QStringLiteral("%1 with lines lt %2 title \"%3\"")
                               .arg(gpExpr)
                               .arg(lt)
                               .arg(escapeGnuplotString(rawExprs.at(i))));
        }
        s += QStringLiteral("plot ") + clauses.join(QStringLiteral(", ")) + QLatin1Char('\n');
    }

    s += QStringLiteral("unset output\n");
    return s;
}

QString GnuplotEngine::restyleMaximaPlotScript(const QString &rawMaximaGp,
                                               const GnuplotTheme &theme,
                                               const QString &outputPath,
                                               const QString &format,
                                               int width,
                                               int height)
{
    const QString fg = theme.foreground.name(QColor::HexRgb);
    const QString bg = theme.background.name(QColor::HexRgb);
    const QString accent = theme.accentColor.isValid()
                               ? theme.accentColor.name(QColor::HexRgb)
                               : QStringLiteral("#3daee9");

    QString out = buildTerminalHeader(theme, outputPath, format, width, height);
    out += QStringLiteral("\n# Restyled Maxima Gnuplot output\n");

    const QStringList lines = rawMaximaGp.split(QLatin1Char('\n'));
    for (QString line : lines) {
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith(QStringLiteral("reset"))
            || trimmed.startsWith(QStringLiteral("set term "))
            || trimmed.startsWith(QStringLiteral("set terminal "))
            || trimmed.startsWith(QStringLiteral("set output "))
            || trimmed.startsWith(QStringLiteral("unset output"))
            || trimmed.startsWith(QStringLiteral("set obj 1 rectangle behind"))
            || trimmed.startsWith(QStringLiteral("set obj 1 fc rgb"))) {
            continue;
        }
        // Adapt Maxima's hardcoded #0000ff curve to Breeze Plasma Blue on dark/light themes
        line.replace(QStringLiteral("rgb \"#0000ff\""), QStringLiteral("rgb \"%1\"").arg(accent));
        line.replace(QStringLiteral("rgb \"#ffffff\""), QStringLiteral("rgb \"%1\"").arg(bg));
        if (trimmed.startsWith(QStringLiteral("set border"))) {
            line = QStringLiteral("set border 4095 lw 1.2 lc rgb \"%1\"").arg(fg);
        }
        out += line + QLatin1Char('\n');
    }
    out += QStringLiteral("unset output\n");
    return out;
}

void GnuplotEngine::renderScriptAsync(const QString &requestId,
                                      const QString &script,
                                      const QString &outputPath)
{
    if (m_executable.trimmed().isEmpty()) {
        Q_EMIT renderFinished(
            requestId,
            QString(),
            script,
            QStringLiteral("Gnuplot is not installed or not configured. Install gnuplot or set its path in Settings."));
        return;
    }

    if (m_activeProcesses.contains(requestId)) {
        if (QProcess *prev = m_activeProcesses.take(requestId)) {
            disconnect(prev, nullptr, this, nullptr);
            prev->kill();
            prev->deleteLater();
        }
    }

    auto *proc = new QProcess(this);
    m_activeProcesses.insert(requestId, proc);

    connect(proc, &QProcess::finished, this,
            [this, proc, requestId, outputPath, script](int exitCode, QProcess::ExitStatus status) {
                m_activeProcesses.remove(requestId);
                const QString errOut = QString::fromUtf8(proc->readAllStandardError()).trimmed();
                proc->deleteLater();

                if (status != QProcess::NormalExit || exitCode != 0) {
                    Q_EMIT renderFinished(
                        requestId,
                        QString(),
                        script,
                        errOut.isEmpty()
                            ? QStringLiteral("Gnuplot exited with code %1.").arg(exitCode)
                            : errOut);
                    return;
                }
                if (!QFileInfo::exists(outputPath) || QFileInfo(outputPath).size() == 0) {
                    Q_EMIT renderFinished(
                        requestId,
                        QString(),
                        script,
                        errOut.isEmpty()
                            ? QStringLiteral("Gnuplot did not produce an output image.")
                            : errOut);
                    return;
                }
                Q_EMIT renderFinished(requestId, outputPath, script, QString());
            });

    connect(proc, &QProcess::errorOccurred, this,
            [this, proc, requestId, script](QProcess::ProcessError) {
                if (!m_activeProcesses.contains(requestId)) {
                    return;
                }
                m_activeProcesses.remove(requestId);
                const QString msg = QStringLiteral("Failed to launch Gnuplot (%1): %2")
                                        .arg(m_executable, proc->errorString());
                proc->deleteLater();
                Q_EMIT renderFinished(requestId, QString(), script, msg);
            });

    proc->start(m_executable, {});
    proc->write(script.toUtf8());
    proc->closeWriteChannel();
}

bool GnuplotEngine::renderScriptSync(const QString &script,
                                     const QString &outputPath,
                                     QString *errorOut)
{
    if (m_executable.trimmed().isEmpty()) {
        if (errorOut) {
            *errorOut = QStringLiteral("Gnuplot executable is not available.");
        }
        return false;
    }
    QProcess proc;
    proc.start(m_executable, {});
    if (!proc.waitForStarted(3000)) {
        if (errorOut) {
            *errorOut = proc.errorString();
        }
        return false;
    }
    proc.write(script.toUtf8());
    proc.closeWriteChannel();
    if (!proc.waitForFinished(10000)) {
        proc.kill();
        if (errorOut) {
            *errorOut = QStringLiteral("Gnuplot timed out.");
        }
        return false;
    }
    const QString err = QString::fromUtf8(proc.readAllStandardError()).trimmed();
    if (proc.exitCode() != 0 || !QFileInfo::exists(outputPath)) {
        if (errorOut) {
            *errorOut = err.isEmpty() ? QStringLiteral("Gnuplot failed.") : err;
        }
        return false;
    }
    return true;
}
