#include "GnuplotEngine.h"
#include "math/MaximaSymbolFormatter.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>

namespace {

void reapProcessAsync(QProcess *proc)
{
    if (!proc) {
        return;
    }
    proc->disconnect();
    const auto timers = proc->findChildren<QTimer *>();
    for (QTimer *t : timers) {
        t->stop();
        t->disconnect();
    }
    if (proc->state() == QProcess::NotRunning) {
        proc->deleteLater();
        return;
    }
    QObject::connect(proc, &QProcess::finished, proc, &QObject::deleteLater);
    QObject::connect(proc, &QProcess::errorOccurred, proc, [proc](QProcess::ProcessError err) {
        if (err == QProcess::FailedToStart || proc->state() == QProcess::NotRunning) {
            proc->deleteLater();
        }
    });
    proc->kill();
    if (proc->state() == QProcess::NotRunning) {
        proc->deleteLater();
    }
}

void reapProcessSync(QProcess *proc, int timeoutMs = 500)
{
    if (!proc) {
        return;
    }
    proc->disconnect();
    const auto timers = proc->findChildren<QTimer *>();
    for (QTimer *t : timers) {
        t->stop();
        t->disconnect();
    }
    if (proc->state() != QProcess::NotRunning) {
        proc->kill();
        proc->waitForFinished(timeoutMs);
    }
}

const QStringList kBreezeSeriesColors = {
    QStringLiteral("#3daee9"), // Breeze Plasma Blue
    QStringLiteral("#27ae60"), // Breeze Positive Green
    QStringLiteral("#f67400"), // Breeze Neutral Orange
    QStringLiteral("#9b59b6"), // Breeze Purple
    QStringLiteral("#da4453"), // Breeze Negative Red
    QStringLiteral("#1abc9c"), // Breeze Teal
    QStringLiteral("#fdbc4b"), // Breeze Amber
};

QString unescapeGnuplotQuoted(const QString &raw)
{
    QString out;
    out.reserve(raw.size());
    for (int i = 0; i < raw.size(); ++i) {
        const QChar ch = raw.at(i);
        if (ch == QLatin1Char('\\') && i + 1 < raw.size()) {
            const QChar next = raw.at(++i);
            if (next == QLatin1Char('n')) {
                out.append(QLatin1Char('\n'));
            } else {
                out.append(next);
            }
        } else {
            out.append(ch);
        }
    }
    return out;
}

bool extractGnuplotQuotedArg(const QString &trimmedLine, const QString &prefix, QString *out)
{
    if (!trimmedLine.startsWith(prefix)) {
        return false;
    }
    const QString rest = trimmedLine.mid(prefix.size()).trimmed();
    if (rest.isEmpty()) {
        return false;
    }
    const QChar quote = rest.at(0);
    if (quote != QLatin1Char('"') && quote != QLatin1Char('\'')) {
        return false;
    }
    QString content;
    for (int i = 1; i < rest.size(); ++i) {
        const QChar ch = rest.at(i);
        if (ch == QLatin1Char('\\') && quote == QLatin1Char('"') && i + 1 < rest.size()) {
            content.append(ch);
            content.append(rest.at(++i));
        } else if (ch == quote) {
            if (out) {
                *out = (quote == QLatin1Char('"')) ? unescapeGnuplotQuoted(content) : content;
            }
            return true;
        } else {
            content.append(ch);
        }
    }
    return false;
}

bool parseSimpleNumber(const QString &expr, double *out)
{
    QString s = expr.trimmed();
    if (s.isEmpty()) {
        return false;
    }
    bool ok = false;
    double val = s.toDouble(&ok);
    if (ok) {
        if (out) *out = val;
        return true;
    }
    // Handle simple %pi / %e multiples like -%pi, 2*%pi, %pi/2
    s.remove(QLatin1Char(' '));
    constexpr double kPi = 3.14159265358979323846;
    constexpr double kE = 2.71828182845904523536;
    if (s == QStringLiteral("%pi")) { if (out) *out = kPi; return true; }
    if (s == QStringLiteral("-%pi")) { if (out) *out = -kPi; return true; }
    if (s == QStringLiteral("%e")) { if (out) *out = kE; return true; }
    if (s == QStringLiteral("-%e")) { if (out) *out = -kE; return true; }

    static const QRegularExpression mulPiRe(QStringLiteral(R"(^([+-]?\d+(?:\.\d+)?)\*%pi$)"));
    const QRegularExpressionMatch mMul = mulPiRe.match(s);
    if (mMul.hasMatch()) {
        val = mMul.captured(1).toDouble(&ok);
        if (ok) { if (out) *out = val * kPi; return true; }
    }
    static const QRegularExpression divPiRe(QStringLiteral(R"(^([+-]?)%pi/(\d+(?:\.\d+)?)$)"));
    const QRegularExpressionMatch mDiv = divPiRe.match(s);
    if (mDiv.hasMatch()) {
        const double denom = mDiv.captured(2).toDouble(&ok);
        if (ok && denom != 0.0) {
            const double sign = (mDiv.captured(1) == QStringLiteral("-")) ? -1.0 : 1.0;
            if (out) *out = sign * kPi / denom;
            return true;
        }
    }
    return false;
}

bool isIdentChar(QChar ch)
{
    return ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('%');
}

QString renameIdentifierOutsideQuotes(const QString &expr, const QString &fromVar, const QString &toVar)
{
    if (fromVar.isEmpty() || fromVar == toVar) {
        return expr;
    }
    QString out;
    out.reserve(expr.size() + 8);
    bool inSingle = false;
    bool inDouble = false;
    const int n = expr.size();
    const int flen = fromVar.size();
    for (int i = 0; i < n; ) {
        const QChar ch = expr.at(i);
        if (ch == QLatin1Char('\'') && !inDouble) {
            inSingle = !inSingle;
            out.append(ch);
            ++i;
            continue;
        }
        if (ch == QLatin1Char('"') && !inSingle) {
            inDouble = !inDouble;
            out.append(ch);
            ++i;
            continue;
        }
        if (!inSingle && !inDouble && i + flen <= n && expr.mid(i, flen) == fromVar) {
            const bool prevOk = (i == 0) || !isIdentChar(expr.at(i - 1));
            const bool nextOk = (i + flen == n) || !isIdentChar(expr.at(i + flen));
            // Do not rename function call names (followed by '(')
            int peek = i + flen;
            while (peek < n && expr.at(peek).isSpace()) {
                ++peek;
            }
            const bool isFuncCall = (peek < n && expr.at(peek) == QLatin1Char('('));
            if (prevOk && nextOk && !isFuncCall) {
                out.append(toVar);
                i += flen;
                continue;
            }
        }
        out.append(ch);
        ++i;
    }
    return out;
}

bool extractLastMaximaPlotCall(const QString &input, QString *funcNameOut, QString *argsOut)
{
    bool inString = false;
    int commentDepth = 0;
    int lastStart = -1;
    QString lastName;

    const int n = input.size();
    for (int i = 0; i < n; ++i) {
        const QChar ch = input.at(i);
        const QChar next = (i + 1 < n) ? input.at(i + 1) : QChar();
        if (commentDepth > 0) {
            if (ch == QLatin1Char('/') && next == QLatin1Char('*')) {
                ++commentDepth;
                ++i;
            } else if (ch == QLatin1Char('*') && next == QLatin1Char('/')) {
                --commentDepth;
                ++i;
            }
            continue;
        }
        if (inString) {
            if (ch == QLatin1Char('\\') && i + 1 < n) {
                ++i;
            } else if (ch == QLatin1Char('"')) {
                inString = false;
            }
            continue;
        }
        if (ch == QLatin1Char('/') && next == QLatin1Char('*')) {
            commentDepth = 1;
            ++i;
            continue;
        }
        if (ch == QLatin1Char('"')) {
            inString = true;
            continue;
        }

        auto checkCall = [&](const QString &name) {
            if (i + name.size() < n && input.mid(i, name.size()) == name) {
                const bool prevOk = (i == 0) || !isIdentChar(input.at(i - 1));
                int p = i + name.size();
                while (p < n && input.at(p).isSpace()) {
                    ++p;
                }
                if (prevOk && p < n && input.at(p) == QLatin1Char('(')) {
                    lastStart = p;
                    lastName = name;
                }
            }
        };
        checkCall(QStringLiteral("plot2d"));
        checkCall(QStringLiteral("plot3d"));
    }

    if (lastStart < 0) {
        return false;
    }

    // Match balanced parentheses from lastStart
    int depth = 0;
    inString = false;
    commentDepth = 0;
    for (int i = lastStart; i < n; ++i) {
        const QChar ch = input.at(i);
        const QChar next = (i + 1 < n) ? input.at(i + 1) : QChar();
        if (commentDepth > 0) {
            if (ch == QLatin1Char('/') && next == QLatin1Char('*')) {
                ++commentDepth;
                ++i;
            } else if (ch == QLatin1Char('*') && next == QLatin1Char('/')) {
                --commentDepth;
                ++i;
            }
            continue;
        }
        if (inString) {
            if (ch == QLatin1Char('\\') && i + 1 < n) {
                ++i;
            } else if (ch == QLatin1Char('"')) {
                inString = false;
            }
            continue;
        }
        if (ch == QLatin1Char('/') && next == QLatin1Char('*')) {
            commentDepth = 1;
            ++i;
            continue;
        }
        if (ch == QLatin1Char('"')) {
            inString = true;
            continue;
        }
        if (ch == QLatin1Char('(')) {
            ++depth;
        } else if (ch == QLatin1Char(')')) {
            --depth;
            if (depth == 0) {
                if (funcNameOut) *funcNameOut = lastName;
                if (argsOut) *argsOut = input.mid(lastStart + 1, i - lastStart - 1);
                return true;
            }
        }
    }
    return false;
}

bool stripOuterBrackets(const QString &s, QString *innerOut)
{
    const QString t = s.trimmed();
    if (t.size() < 2 || !t.startsWith(QLatin1Char('[')) || !t.endsWith(QLatin1Char(']'))) {
        return false;
    }
    // Verify the opening '[' matches the final ']'
    int depth = 0;
    bool inSingle = false;
    bool inDouble = false;
    for (int i = 0; i < t.size(); ++i) {
        const QChar ch = t.at(i);
        if (ch == QLatin1Char('\'') && !inDouble) inSingle = !inSingle;
        else if (ch == QLatin1Char('"') && !inSingle) inDouble = !inDouble;
        else if (!inSingle && !inDouble) {
            if (ch == QLatin1Char('[')) ++depth;
            else if (ch == QLatin1Char(']')) {
                --depth;
                if (depth == 0 && i < t.size() - 1) {
                    return false;
                }
            }
        }
    }
    if (innerOut) {
        *innerOut = t.mid(1, t.size() - 2).trimmed();
    }
    return true;
}

QString stripInlineRangesFromPlotCmd(const QString &line)
{
    const QString trimmed = line.trimmed();
    QString cmd;
    if (trimmed.startsWith(QStringLiteral("splot "))) {
        cmd = QStringLiteral("splot");
    } else if (trimmed.startsWith(QStringLiteral("plot "))) {
        cmd = QStringLiteral("plot");
    } else {
        return line;
    }

    int pos = line.indexOf(cmd) + cmd.size();
    const int n = line.size();
    while (pos < n) {
        int ws = pos;
        while (ws < n && line.at(ws).isSpace()) {
            ++ws;
        }
        if (ws >= n || line.at(ws) != QLatin1Char('[')) {
            break;
        }
        int close = ws + 1;
        int depth = 1;
        while (close < n && depth > 0) {
            if (line.at(close) == QLatin1Char('[')) ++depth;
            else if (line.at(close) == QLatin1Char(']')) --depth;
            ++close;
        }
        if (depth != 0) {
            break;
        }
        pos = close;
    }
    const QString rest = line.mid(pos).trimmed();
    return cmd + QLatin1Char(' ') + rest;
}

} // namespace

GnuplotEngine::GnuplotEngine(QObject *parent)
    : QObject(parent)
{
    m_executable = QStandardPaths::findExecutable(QStringLiteral("gnuplot"));
}

GnuplotEngine::~GnuplotEngine()
{
    const auto active = std::move(m_activeProcesses);
    m_activeProcesses.clear();
    for (QProcess *proc : active) {
        reapProcessSync(proc);
    }
    const auto children = findChildren<QProcess *>();
    for (QProcess *proc : children) {
        reapProcessSync(proc);
    }
}

void GnuplotEngine::setGnuplotExecutable(const QString &path)
{
    m_executable = path;
}

QString GnuplotEngine::gnuplotExecutable() const
{
    return m_executable;
}

void GnuplotEngine::setRenderTimeoutMs(int timeoutMs)
{
    m_renderTimeoutMs = qMax(50, timeoutMs);
}

int GnuplotEngine::renderTimeoutMs() const
{
    return m_renderTimeoutMs;
}

bool GnuplotEngine::resolveUseBreezeStyle(const QString &plotStyle, bool appDefaultBreeze)
{
    if (plotStyle == QStringLiteral("breeze")
        || plotStyle == QStringLiteral("breeze_light")
        || plotStyle == QStringLiteral("breeze_dark")) {
        return true;
    }
    if (plotStyle == QStringLiteral("gnuplot")) {
        return false;
    }
    return appDefaultBreeze;
}

QString GnuplotEngine::resolvePlotStyle(const QString &plotStyle, const QString &appDefaultStyle)
{
    if (plotStyle == QStringLiteral("gnuplot")
        || plotStyle == QStringLiteral("breeze_light")
        || plotStyle == QStringLiteral("breeze_dark")
        || plotStyle == QStringLiteral("breeze")) {
        return plotStyle;
    }
    if (appDefaultStyle == QStringLiteral("breeze_light")
        || appDefaultStyle == QStringLiteral("breeze_dark")
        || appDefaultStyle == QStringLiteral("breeze")) {
        return appDefaultStyle;
    }
    return QStringLiteral("gnuplot");
}

GnuplotTheme GnuplotEngine::breezeLightTheme(const QColor &accentColor)
{
    GnuplotTheme t;
    t.background = QColor(QStringLiteral("#fcfcfc"));
    t.foreground = QColor(QStringLiteral("#232629"));
    t.gridColor = QColor(QStringLiteral("#bdc3c7"));
    t.accentColor = accentColor.isValid() ? accentColor : QColor(QStringLiteral("#3daee9"));
    t.useBreezeStyle = true;
    return t;
}

GnuplotTheme GnuplotEngine::breezeDarkTheme(const QColor &accentColor)
{
    GnuplotTheme t;
    t.background = QColor(QStringLiteral("#232629"));
    t.foreground = QColor(QStringLiteral("#eff0f1"));
    t.gridColor = QColor(QStringLiteral("#4d5257"));
    t.accentColor = accentColor.isValid() ? accentColor : QColor(QStringLiteral("#3daee9"));
    t.useBreezeStyle = true;
    return t;
}

GnuplotTheme GnuplotEngine::resolveThemeForStyle(const QString &effectiveStyle,
                                                 const GnuplotTheme &desktopBreezeTheme)
{
    if (effectiveStyle == QStringLiteral("breeze_light")) {
        GnuplotTheme t = breezeLightTheme(desktopBreezeTheme.accentColor);
        t.fontFamily = desktopBreezeTheme.fontFamily;
        t.fontSize = desktopBreezeTheme.fontSize;
        t.formatSymbols = desktopBreezeTheme.formatSymbols;
        return t;
    }
    if (effectiveStyle == QStringLiteral("breeze_dark")) {
        GnuplotTheme t = breezeDarkTheme(desktopBreezeTheme.accentColor);
        t.fontFamily = desktopBreezeTheme.fontFamily;
        t.fontSize = desktopBreezeTheme.fontSize;
        t.formatSymbols = desktopBreezeTheme.formatSymbols;
        return t;
    }
    if (effectiveStyle == QStringLiteral("breeze")) {
        GnuplotTheme t = desktopBreezeTheme;
        t.useBreezeStyle = true;
        return t;
    }
    GnuplotTheme t = desktopBreezeTheme;
    t.useBreezeStyle = false;
    return t;
}

MaximaPlotMetadata GnuplotEngine::parseMaximaPlot(const QString &maximaInput, const QString &rawMaximaGp)
{
    MaximaPlotMetadata meta;

    // 1. Parse metadata from the generated Gnuplot script preamble (up to plot/splot)
    static const QRegularExpression rangeRe(
        QStringLiteral(R"(^\s*set\s+(xrange|yrange)\s*\[\s*([^\s:\]]+)\s*:\s*([^\s:\]]+)\s*\])"));
    static const QRegularExpression viewRe(
        QStringLiteral(R"(^\s*set\s+view\s+([^\s,]+)\s*,\s*([^\s,]+))"));

    bool hasExplicitUnsetKey = false;
    bool hasKeyTitleInPlot = false;

    const QStringList gpLines = rawMaximaGp.split(QLatin1Char('\n'));
    for (const QString &rawLine : gpLines) {
        const QString trimmed = rawLine.trimmed();
        if (trimmed.isEmpty() || trimmed.startsWith(QLatin1Char('#'))) {
            continue;
        }

        if (trimmed.startsWith(QStringLiteral("splot ")) || trimmed.startsWith(QStringLiteral("plot "))) {
            if (trimmed.startsWith(QStringLiteral("splot "))) {
                meta.mode = QStringLiteral("plot3d");
            }
            if (trimmed.contains(QStringLiteral(" title \"")) || trimmed.contains(QStringLiteral(" title '"))) {
                hasKeyTitleInPlot = true;
            }
            break;
        }

        QString quoted;
        if (extractGnuplotQuotedArg(trimmed, QStringLiteral("set title "), &quoted)) {
            meta.title = quoted;
            continue;
        }
        if (extractGnuplotQuotedArg(trimmed, QStringLiteral("set xlabel "), &quoted)) {
            meta.xLabel = quoted;
            continue;
        }
        if (extractGnuplotQuotedArg(trimmed, QStringLiteral("set ylabel "), &quoted)) {
            meta.yLabel = quoted;
            continue;
        }
        if (extractGnuplotQuotedArg(trimmed, QStringLiteral("set zlabel "), &quoted)) {
            meta.zLabel = quoted;
            continue;
        }
        if (trimmed == QStringLiteral("unset grid")) {
            meta.showGrid = false;
            continue;
        }
        if (trimmed.startsWith(QStringLiteral("set grid"))) {
            meta.showGrid = true;
            continue;
        }
        if (trimmed == QStringLiteral("unset key")) {
            hasExplicitUnsetKey = true;
            continue;
        }
        if (trimmed.startsWith(QStringLiteral("set key"))) {
            hasExplicitUnsetKey = false;
            continue;
        }

        const QRegularExpressionMatch rm = rangeRe.match(trimmed);
        if (rm.hasMatch()) {
            bool okMin = false;
            bool okMax = false;
            const double lo = rm.captured(2).toDouble(&okMin);
            const double hi = rm.captured(3).toDouble(&okMax);
            if (okMin && okMax && lo < hi) {
                if (rm.captured(1) == QStringLiteral("xrange")) {
                    meta.xMin = lo;
                    meta.xMax = hi;
                    meta.hasXRange = true;
                } else {
                    meta.yMin = lo;
                    meta.yMax = hi;
                    meta.hasYRange = true;
                }
            }
            continue;
        }

        const QRegularExpressionMatch vm = viewRe.match(trimmed);
        if (vm.hasMatch()) {
            bool okX = false;
            bool okZ = false;
            const double rx = vm.captured(1).toDouble(&okX);
            const double rz = vm.captured(2).toDouble(&okZ);
            if (okX) meta.viewRotX = rx;
            if (okZ) meta.viewRotZ = rz;
        }
    }
    meta.showLegend = !hasExplicitUnsetKey && hasKeyTitleInPlot;

    // 2. Parse the Maxima plot2d / plot3d call to populate expressions & mode
    QString funcName;
    QString argsStr;
    if (extractLastMaximaPlotCall(maximaInput, &funcName, &argsStr)) {
        const QStringList args = splitTopLevelExpressions(argsStr);
        if (!args.isEmpty()) {
            const QString exprArg = args.first().trimmed();

            // Extract domain variable names from trailing [var, min, max] args
            QStringList domainVars;
            for (int i = 1; i < args.size(); ++i) {
                QString inner;
                if (stripOuterBrackets(args.at(i), &inner)) {
                    const QStringList parts = splitTopLevelExpressions(inner);
                    if (parts.size() == 3) {
                        const QString varName = parts.at(0).trimmed();
                        double lo = 0.0;
                        double hi = 0.0;
                        if (!varName.isEmpty()
                            && varName != QStringLiteral("x") // still record x
                            && varName != QStringLiteral("y")
                            && varName != QStringLiteral("title")
                            && varName != QStringLiteral("xlabel")
                            && varName != QStringLiteral("ylabel")
                            && varName != QStringLiteral("zlabel")
                            && varName != QStringLiteral("legend")
                            && varName != QStringLiteral("style")
                            && varName != QStringLiteral("color")
                            && varName != QStringLiteral("nticks")
                            && varName != QStringLiteral("grid")) {
                            if (parseSimpleNumber(parts.at(1), &lo) && parseSimpleNumber(parts.at(2), &hi) && lo < hi) {
                                domainVars.append(varName);
                                if (domainVars.size() == 1 && !meta.hasXRange) {
                                    meta.xMin = lo;
                                    meta.xMax = hi;
                                    meta.hasXRange = true;
                                } else if (domainVars.size() == 2 && !meta.hasYRange) {
                                    meta.yMin = lo;
                                    meta.yMax = hi;
                                    meta.hasYRange = true;
                                }
                            }
                        } else if ((varName == QStringLiteral("x") || varName == QStringLiteral("y"))
                                   && parseSimpleNumber(parts.at(1), &lo) && parseSimpleNumber(parts.at(2), &hi) && lo < hi) {
                            domainVars.append(varName);
                            if (varName == QStringLiteral("x") && !meta.hasXRange) {
                                meta.xMin = lo;
                                meta.xMax = hi;
                                meta.hasXRange = true;
                            } else if (varName == QStringLiteral("y") && !meta.hasYRange) {
                                meta.yMin = lo;
                                meta.yMax = hi;
                                meta.hasYRange = true;
                            }
                        }
                    }
                }
            }

            if (funcName == QStringLiteral("plot3d")) {
                meta.mode = QStringLiteral("plot3d");
                QString inner;
                if (stripOuterBrackets(exprArg, &inner)) {
                    const QStringList listItems = splitTopLevelExpressions(inner);
                    // A 3-element list in plot3d is typically a parametric surface [fx, fy, fz]
                    if (listItems.size() != 3) {
                        QStringList normalized;
                        for (QString item : listItems) {
                            if (domainVars.size() >= 1 && domainVars.at(0) != QStringLiteral("x")) {
                                item = renameIdentifierOutsideQuotes(item, domainVars.at(0), QStringLiteral("__smax_x__"));
                            }
                            if (domainVars.size() >= 2 && domainVars.at(1) != QStringLiteral("y")) {
                                item = renameIdentifierOutsideQuotes(item, domainVars.at(1), QStringLiteral("__smax_y__"));
                            }
                            item.replace(QStringLiteral("__smax_x__"), QStringLiteral("x"));
                            item.replace(QStringLiteral("__smax_y__"), QStringLiteral("y"));
                            normalized.append(item.trimmed());
                        }
                        if (!normalized.isEmpty()) {
                            meta.expressions = normalized.join(QStringLiteral(", "));
                            meta.hasStructuredExpressions = true;
                        }
                    }
                } else if (!exprArg.isEmpty()) {
                    QString item = exprArg;
                    if (domainVars.size() >= 1 && domainVars.at(0) != QStringLiteral("x")) {
                        item = renameIdentifierOutsideQuotes(item, domainVars.at(0), QStringLiteral("__smax_x__"));
                    }
                    if (domainVars.size() >= 2 && domainVars.at(1) != QStringLiteral("y")) {
                        item = renameIdentifierOutsideQuotes(item, domainVars.at(1), QStringLiteral("__smax_y__"));
                    }
                    item.replace(QStringLiteral("__smax_x__"), QStringLiteral("x"));
                    item.replace(QStringLiteral("__smax_y__"), QStringLiteral("y"));
                    meta.expressions = item.trimmed();
                    meta.hasStructuredExpressions = true;
                }
            } else {
                // plot2d
                QString inner;
                if (stripOuterBrackets(exprArg, &inner)) {
                    const QStringList listItems = splitTopLevelExpressions(inner);
                    if (!listItems.isEmpty()) {
                        const QString firstTok = listItems.first().trimmed();
                        if (firstTok == QStringLiteral("parametric") && listItems.size() >= 3) {
                            meta.mode = QStringLiteral("parametric");
                            QString fx = listItems.at(1).trimmed();
                            QString fy = listItems.at(2).trimmed();
                            QString paramVar = QStringLiteral("t");
                            if (listItems.size() >= 4) {
                                QString tInner;
                                if (stripOuterBrackets(listItems.at(3), &tInner)) {
                                    const QStringList tParts = splitTopLevelExpressions(tInner);
                                    if (tParts.size() == 3) {
                                        paramVar = tParts.at(0).trimmed();
                                        double tLo = 0.0, tHi = 0.0;
                                        if (parseSimpleNumber(tParts.at(1), &tLo) && parseSimpleNumber(tParts.at(2), &tHi) && tLo < tHi) {
                                            meta.tMin = tLo;
                                            meta.tMax = tHi;
                                            meta.hasTRange = true;
                                        }
                                    }
                                }
                            }
                            if (paramVar != QStringLiteral("t")) {
                                fx = renameIdentifierOutsideQuotes(fx, paramVar, QStringLiteral("t"));
                                fy = renameIdentifierOutsideQuotes(fy, paramVar, QStringLiteral("t"));
                            }
                            meta.expressions = fx + QStringLiteral(", ") + fy;
                            meta.hasStructuredExpressions = true;
                        } else if (firstTok == QStringLiteral("discrete")
                                   || firstTok == QStringLiteral("contour")
                                   || firstTok == QStringLiteral("implicit")) {
                            meta.hasStructuredExpressions = false;
                        } else {
                            // List of curves: [expr1, expr2, ...]
                            QStringList exprs;
                            bool allSimple = true;
                            for (const QString &item : listItems) {
                                QString subInner;
                                if (stripOuterBrackets(item, &subInner)) {
                                    allSimple = false;
                                    break;
                                }
                                QString norm = item.trimmed();
                                if (!domainVars.isEmpty() && domainVars.first() != QStringLiteral("x")) {
                                    norm = renameIdentifierOutsideQuotes(norm, domainVars.first(), QStringLiteral("x"));
                                }
                                if (!norm.isEmpty()) {
                                    exprs.append(norm);
                                }
                            }
                            if (allSimple && !exprs.isEmpty()) {
                                meta.mode = QStringLiteral("plot2d");
                                meta.expressions = exprs.join(QStringLiteral(", "));
                                meta.hasStructuredExpressions = true;
                            }
                        }
                    }
                } else if (!exprArg.isEmpty()) {
                    QString norm = exprArg;
                    if (!domainVars.isEmpty() && domainVars.first() != QStringLiteral("x")) {
                        norm = renameIdentifierOutsideQuotes(norm, domainVars.first(), QStringLiteral("x"));
                    }
                    meta.mode = QStringLiteral("plot2d");
                    meta.expressions = norm;
                    meta.hasStructuredExpressions = true;
                }
            }
        }
    }

    return meta;
}

QString GnuplotEngine::cleanMaximaRawScript(const QString &rawMaximaGp)
{
    QStringList kept;
    bool pastPlotCmd = false;
    const QStringList lines = rawMaximaGp.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        const QString trimmed = line.trimmed();
        if (!pastPlotCmd) {
            if (trimmed.startsWith(QStringLiteral("reset"))
                || trimmed.startsWith(QStringLiteral("set term "))
                || trimmed.startsWith(QStringLiteral("set terminal "))
                || trimmed.startsWith(QStringLiteral("set output "))
                || trimmed.startsWith(QStringLiteral("unset output"))
                || trimmed.startsWith(QStringLiteral("set obj 1 rectangle behind"))
                || trimmed.startsWith(QStringLiteral("set obj 1 fc rgb"))) {
                continue;
            }
            if (trimmed.startsWith(QStringLiteral("plot ")) || trimmed.startsWith(QStringLiteral("splot "))) {
                pastPlotCmd = true;
            }
        } else if (trimmed == QStringLiteral("unset output")) {
            continue;
        }
        kept.append(line);
    }
    return kept.join(QLatin1Char('\n')).trimmed();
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
    QString header;
    header += QStringLiteral("reset\n");

    if (!theme.useBreezeStyle) {
        // Default Gnuplot styling on a crisp white canvas so axes remain readable on dark themes
        if (format == QStringLiteral("png")) {
            header += QStringLiteral("set terminal pngcairo size %1,%2 enhanced background rgb \"#ffffff\"\n")
                          .arg(width)
                          .arg(height);
        } else {
            header += QStringLiteral("set terminal svg size %1,%2 dynamic enhanced background rgb \"#ffffff\"\n")
                          .arg(width)
                          .arg(height);
        }
        header += QStringLiteral("set output \"%1\"\n").arg(escapeGnuplotString(outputPath));
        header += QStringLiteral("set encoding utf8\n");
        return header;
    }

    const QString bg = theme.background.name(QColor::HexRgb);
    const QString fg = theme.foreground.name(QColor::HexRgb);
    const QString grid = theme.gridColor.name(QColor::HexRgb);
    const QString font = QStringLiteral("%1,%2").arg(theme.fontFamily).arg(theme.fontSize);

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
    const bool breeze = theme.useBreezeStyle;
    const QString fg = theme.foreground.name(QColor::HexRgb);
    const QString tcSuffix = breeze ? QStringLiteral(" tc rgb \"%1\"").arg(fg) : QString();
    QString s = buildTerminalHeader(theme, outputPath, format, width, height);

    const bool fmtSyms = theme.formatSymbols;
    auto fmtLabel = [fmtSyms](const QString &s) {
        return fmtSyms ? MaximaSymbolFormatter::formatInline(s) : s;
    };

    if (spec.mode == QStringLiteral("script")) {
        s += QStringLiteral("\n# User Gnuplot Script\n");
        s += fmtSyms ? MaximaSymbolFormatter::formatGnuplotScriptStrings(spec.rawScript) : spec.rawScript;
        if (!s.endsWith(QLatin1Char('\n'))) {
            s += QLatin1Char('\n');
        }
        s += QStringLiteral("unset output\n");
        return s;
    }

    if (!spec.title.trimmed().isEmpty()) {
        s += QStringLiteral("set title \"%1\"%2\n")
                 .arg(escapeGnuplotString(fmtLabel(spec.title.trimmed())), tcSuffix);
    }
    if (!spec.xLabel.trimmed().isEmpty()) {
        s += QStringLiteral("set xlabel \"%1\"%2\n")
                 .arg(escapeGnuplotString(fmtLabel(spec.xLabel.trimmed())), tcSuffix);
    }
    if (!spec.yLabel.trimmed().isEmpty()) {
        s += QStringLiteral("set ylabel \"%1\"%2\n")
                 .arg(escapeGnuplotString(fmtLabel(spec.yLabel.trimmed())), tcSuffix);
    }
    if (spec.mode == QStringLiteral("plot3d") && !spec.zLabel.trimmed().isEmpty()) {
        s += QStringLiteral("set zlabel \"%1\"%2\n")
                 .arg(escapeGnuplotString(fmtLabel(spec.zLabel.trimmed())), tcSuffix);
    }

    if (spec.showGrid) {
        s += breeze ? QStringLiteral("set grid ls 101\n") : QStringLiteral("set grid\n");
    } else {
        s += QStringLiteral("unset grid\n");
    }
    if (spec.showLegend) {
        s += breeze
                 ? QStringLiteral("set key top right box lc rgb \"%1\"\n").arg(theme.gridColor.name(QColor::HexRgb))
                 : QStringLiteral("set key top right\n");
    } else {
        s += QStringLiteral("unset key\n");
    }

    s += QStringLiteral("set samples %1\n").arg(qBound(30, spec.samples, 5000));
    s += breeze ? QStringLiteral("set zeroaxis ls 101\n") : QStringLiteral("set zeroaxis\n");

    const QStringList rawExprs = splitTopLevelExpressions(spec.expressions);
    if (rawExprs.isEmpty()) {
        s += breeze
                 ? QStringLiteral("plot [%1:%2] sin(x) with lines lt 1 title \"sin(x)\"\n").arg(spec.xMin).arg(spec.xMax)
                 : QStringLiteral("plot [%1:%2] sin(x) with lines title \"sin(x)\"\n").arg(spec.xMin).arg(spec.xMax);
        s += QStringLiteral("unset output\n");
        return s;
    }

    if (spec.mode == QStringLiteral("plot3d")) {
        s += QStringLiteral("set isosamples 45, 45\n");
        s += QStringLiteral("set hidden3d\n");
        s += QStringLiteral("set pm3d depthorder\n");
        if (breeze) {
            s += QStringLiteral("set palette defined (0 \"#1d6fa5\", 0.5 \"#3daee9\", 1 \"#27ae60\")\n");
        }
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
                               .arg(gpExpr, escapeGnuplotString(fmtLabel(rawExprs.at(i)))));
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
            const QString ltClause = breeze ? QStringLiteral(" lt %1").arg(lt) : QString();
            clauses.append(QStringLiteral("%1, %2 with lines%3 title \"(%4, %5)\"")
                               .arg(fx, fy, ltClause,
                                    escapeGnuplotString(fmtLabel(rawExprs.at(i))),
                                    escapeGnuplotString(fmtLabel(rawExprs.at(i + 1)))));
        }
        if (clauses.isEmpty()) {
            const QString f = convertPowersToGnuplot(rawExprs.first());
            const QString ltClause = breeze ? QStringLiteral(" lt 1") : QString();
            clauses.append(QStringLiteral("cos(t), %1 with lines%2 title \"(cos(t), %3)\"")
                               .arg(f, ltClause, escapeGnuplotString(fmtLabel(rawExprs.first()))));
        }
        s += QStringLiteral("plot ") + clauses.join(QStringLiteral(", ")) + QLatin1Char('\n');
    } else if (spec.mode == QStringLiteral("polar")) {
        s += QStringLiteral("set polar\n");
        s += QStringLiteral("set trange [%1:%2]\n").arg(spec.tMin).arg(spec.tMax);
        s += QStringLiteral("set size ratio -1\n");
        if (spec.showGrid) {
            s += breeze ? QStringLiteral("set grid polar ls 101\n") : QStringLiteral("set grid polar\n");
        }
        QStringList clauses;
        for (int i = 0; i < rawExprs.size(); ++i) {
            const QString gpExpr = convertPowersToGnuplot(rawExprs.at(i));
            const int lt = (i % kBreezeSeriesColors.size()) + 1;
            const QString ltClause = breeze ? QStringLiteral(" lt %1").arg(lt) : QString();
            clauses.append(QStringLiteral("%1 with lines%2 title \"%3\"")
                               .arg(gpExpr, ltClause, escapeGnuplotString(fmtLabel(rawExprs.at(i)))));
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
            const QString ltClause = breeze ? QStringLiteral(" lt %1").arg(lt) : QString();
            clauses.append(QStringLiteral("%1 with lines%2 title \"%3\"")
                               .arg(gpExpr, ltClause, escapeGnuplotString(fmtLabel(rawExprs.at(i)))));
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
                                               int height,
                                               const PlotSpec *overrideSpec)
{
    const bool breeze = theme.useBreezeStyle;
    const QString fg = theme.foreground.name(QColor::HexRgb);
    const QString bg = theme.background.name(QColor::HexRgb);
    const QString accent = theme.accentColor.isValid()
                               ? theme.accentColor.name(QColor::HexRgb)
                               : QStringLiteral("#3daee9");
    const QString tcSuffix = breeze ? QStringLiteral(" tc rgb \"%1\"").arg(fg) : QString();

    QString out = buildTerminalHeader(theme, outputPath, format, width, height);
    out += breeze
               ? QStringLiteral("\n# Restyled Maxima Gnuplot output (Breeze)\n")
               : QStringLiteral("\n# Maxima Gnuplot output (Classic Gnuplot style)\n");

    bool pastPlotCmd = false;
    const QStringList lines = rawMaximaGp.split(QLatin1Char('\n'));
    for (QString line : lines) {
        if (pastPlotCmd) {
            if (line.trimmed() == QStringLiteral("unset output")) {
                continue;
            }
            out += line + QLatin1Char('\n');
            continue;
        }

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

        const bool isPlotLine = trimmed.startsWith(QStringLiteral("plot "))
                                || trimmed.startsWith(QStringLiteral("splot "));
        const bool is3DLine = trimmed.startsWith(QStringLiteral("splot "));

        if (overrideSpec && !isPlotLine) {
            if (trimmed.startsWith(QStringLiteral("set title"))
                || trimmed == QStringLiteral("unset title")
                || trimmed.startsWith(QStringLiteral("set xlabel"))
                || trimmed == QStringLiteral("unset xlabel")
                || trimmed.startsWith(QStringLiteral("set ylabel"))
                || trimmed == QStringLiteral("unset ylabel")
                || trimmed.startsWith(QStringLiteral("set zlabel"))
                || trimmed == QStringLiteral("unset zlabel")
                || trimmed.startsWith(QStringLiteral("set grid"))
                || trimmed == QStringLiteral("unset grid")
                || trimmed.startsWith(QStringLiteral("set key"))
                || trimmed == QStringLiteral("unset key")
                || trimmed.startsWith(QStringLiteral("set view"))) {
                continue;
            }
            if (!overrideSpec->autoX && overrideSpec->xMin < overrideSpec->xMax
                && trimmed.startsWith(QStringLiteral("set xrange"))) {
                continue;
            }
            if (trimmed.startsWith(QStringLiteral("set yrange"))) {
                // Skip Maxima's fixed yrange so either custom yMin..yMax or autoscale applies cleanly
                continue;
            }
            if ((overrideSpec->width > 0 || overrideSpec->height > 0)
                && trimmed.startsWith(QStringLiteral("set size ratio"))) {
                continue;
            }
        }

        if (isPlotLine) {
            const bool fmtSyms = theme.formatSymbols;
            auto fmtLabel = [fmtSyms](const QString &s) {
                return fmtSyms ? MaximaSymbolFormatter::formatInline(s) : s;
            };
            if (overrideSpec) {
                if (!overrideSpec->title.trimmed().isEmpty()) {
                    out += QStringLiteral("set title \"%1\"%2\n")
                               .arg(escapeGnuplotString(fmtLabel(overrideSpec->title.trimmed())), tcSuffix);
                } else {
                    out += QStringLiteral("unset title\n");
                }
                if (!overrideSpec->xLabel.trimmed().isEmpty()) {
                    out += QStringLiteral("set xlabel \"%1\"%2\n")
                               .arg(escapeGnuplotString(fmtLabel(overrideSpec->xLabel.trimmed())), tcSuffix);
                } else {
                    out += QStringLiteral("unset xlabel\n");
                }
                if (!overrideSpec->yLabel.trimmed().isEmpty()) {
                    out += QStringLiteral("set ylabel \"%1\"%2\n")
                               .arg(escapeGnuplotString(fmtLabel(overrideSpec->yLabel.trimmed())), tcSuffix);
                } else {
                    out += QStringLiteral("unset ylabel\n");
                }
                if (is3DLine) {
                    if (!overrideSpec->zLabel.trimmed().isEmpty()) {
                        out += QStringLiteral("set zlabel \"%1\"%2\n")
                                   .arg(escapeGnuplotString(fmtLabel(overrideSpec->zLabel.trimmed())), tcSuffix);
                    } else {
                        out += QStringLiteral("unset zlabel\n");
                    }
                    out += QStringLiteral("set view %1, %2\n").arg(overrideSpec->viewRotX).arg(overrideSpec->viewRotZ);
                }
                if (overrideSpec->showGrid) {
                    out += breeze ? QStringLiteral("set grid ls 101\n") : QStringLiteral("set grid\n");
                } else {
                    out += QStringLiteral("unset grid\n");
                }
                if (overrideSpec->showLegend) {
                    out += breeze
                               ? QStringLiteral("set key top right box lc rgb \"%1\"\n").arg(theme.gridColor.name(QColor::HexRgb))
                               : QStringLiteral("set key top right\n");
                } else {
                    out += QStringLiteral("unset key\n");
                }
                if (!overrideSpec->autoX && overrideSpec->xMin < overrideSpec->xMax) {
                    out += QStringLiteral("set xrange [%1:%2]\n").arg(overrideSpec->xMin).arg(overrideSpec->xMax);
                    line = stripInlineRangesFromPlotCmd(line);
                }
                if (!overrideSpec->autoY && overrideSpec->yMin < overrideSpec->yMax) {
                    out += QStringLiteral("set yrange [%1:%2]\n").arg(overrideSpec->yMin).arg(overrideSpec->yMax);
                    line = stripInlineRangesFromPlotCmd(line);
                } else if (!is3DLine) {
                    out += QStringLiteral("set autoscale y\n");
                }

                // If user enabled legend on a single-curve Maxima plot emitted with 'notitle', give it a title
                if (overrideSpec->showLegend && !overrideSpec->expressions.trimmed().isEmpty()
                    && line.contains(QStringLiteral("'-' notitle"))) {
                    line.replace(QStringLiteral("'-' notitle"),
                                 QStringLiteral("'-' title \"%1\"").arg(escapeGnuplotString(fmtLabel(overrideSpec->expressions.trimmed()))));
                }
            }

            if (fmtSyms) {
                line = MaximaSymbolFormatter::formatGnuplotLineStrings(line);
            }
            if (breeze) {
                line.replace(QStringLiteral("rgb \"#0000ff\""), QStringLiteral("rgb \"%1\"").arg(accent));
                line.replace(QStringLiteral("rgb \"#ffffff\""), QStringLiteral("rgb \"%1\"").arg(bg));
            }
            out += line + QLatin1Char('\n');
            pastPlotCmd = true;
            continue;
        }

        if (theme.formatSymbols) {
            line = MaximaSymbolFormatter::formatGnuplotLineStrings(line);
        }

        if (breeze) {
            // Adapt Maxima's hardcoded #0000ff curve to Breeze Plasma Blue on dark/light themes
            line.replace(QStringLiteral("rgb \"#0000ff\""), QStringLiteral("rgb \"%1\"").arg(accent));
            line.replace(QStringLiteral("rgb \"#ffffff\""), QStringLiteral("rgb \"%1\"").arg(bg));
            if (trimmed.startsWith(QStringLiteral("set border"))) {
                line = QStringLiteral("set border 4095 lw 1.2 lc rgb \"%1\"").arg(fg);
            } else if (trimmed == QStringLiteral("set zeroaxis")) {
                line = QStringLiteral("set zeroaxis ls 101");
            } else if (trimmed.startsWith(QStringLiteral("set palette defined"))) {
                line = QStringLiteral("set palette defined (0 \"#1d6fa5\", 0.5 \"#3daee9\", 1 \"#27ae60\")");
            }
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

    if (QProcess *prev = m_activeProcesses.take(requestId)) {
        reapProcessAsync(prev);
    }

    auto *proc = new QProcess(this);
    auto *timer = new QTimer(proc);
    timer->setSingleShot(true);
    m_activeProcesses.insert(requestId, proc);

    connect(timer, &QTimer::timeout, this,
            [this, proc, requestId, script]() {
                if (m_activeProcesses.value(requestId) != proc) {
                    return;
                }
                m_activeProcesses.remove(requestId);
                reapProcessAsync(proc);
                Q_EMIT renderFinished(
                    requestId,
                    QString(),
                    script,
                    QStringLiteral("Gnuplot timed out."));
            });

    connect(proc, &QProcess::finished, this,
            [this, proc, timer, requestId, outputPath, script](int exitCode, QProcess::ExitStatus status) {
                timer->stop();
                if (m_activeProcesses.value(requestId) != proc) {
                    proc->deleteLater();
                    return;
                }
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
            [this, proc, timer, requestId, script](QProcess::ProcessError err) {
                if (err != QProcess::FailedToStart) {
                    return;
                }
                timer->stop();
                if (m_activeProcesses.value(requestId) != proc) {
                    proc->deleteLater();
                    return;
                }
                m_activeProcesses.remove(requestId);
                const QString msg = QStringLiteral("Failed to launch Gnuplot (%1): %2")
                                        .arg(m_executable, proc->errorString());
                proc->deleteLater();
                Q_EMIT renderFinished(requestId, QString(), script, msg);
            });

    timer->start(m_renderTimeoutMs);
    proc->start(m_executable, {});
    if (proc->state() != QProcess::NotRunning) {
        proc->write(script.toUtf8());
        proc->closeWriteChannel();
    }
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
    if (!proc.waitForFinished(m_renderTimeoutMs)) {
        proc.kill();
        proc.waitForFinished(1000);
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
