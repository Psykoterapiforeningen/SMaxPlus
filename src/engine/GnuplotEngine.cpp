#include "GnuplotEngine.h"
#include "LuaFunctionTranslator.h"
#include "math/MaximaSymbolFormatter.h"

#include <KLocalizedString>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QtConcurrentRun>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QStringTokenizer>
#include <QTimer>
#include <cmath>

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

// Gnuplot versions differ in how they style pm3d borders. Skip only the exact
// conditionals emitted by Maxima and retain its portable pm3d settings.
const QStringList kMaximaBorderCommands = {
    QStringLiteral("if (GPVAL_VERSION < 5.0) set style line 100 lt rgb \"#000000\" lw 1; set pm3d hidden3d 100"),
    QStringLiteral("if ((GPVAL_VERSION >= 5.0) && (GPVAL_VERSION < 6.0)) set pm3d hidden3d 100 border lw 0.5 lt rgb \"#000000\""),
    QStringLiteral("if (GPVAL_VERSION >= 6.0) set pm3d hidden3d border lw 0.5 lt rgb \"#000000\""),
};

const QRegularExpression kPlotToken(QStringLiteral(
    R"token((?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][+-]?[0-9]+)?|[A-Za-z_][A-Za-z_0-9]*|"(?:[^"\\]|\\[^\r\n])*"|'[^'\\]*'|[ \t]+|(?:==|!=|<=|>=|[-+*/%?:,.()\[\]$<>!&|^~]))token"));

bool isNumericPlotWord(const QString &word)
{
    static const QStringList words = QStringLiteral(
        "x y z u v t pi NaN abs acos acosh airy arg asin asinh atan atan2 atanh besj0 besj1 "
        "besy0 besy1 ceil cos cosh erf erfc exp floor gamma ibeta igamma imag int invnorm "
        "lambertw lgamma log log10 norm rand real sgn sin sinh sqrt tan tanh EllipticK EllipticE "
        "EllipticPi fresnelc fresnels").split(QLatin1Char(' '));
    return words.contains(word);
}

// Only numeric expressions and plotting/style keywords are accepted. In particular,
// unknown names, command separators, macros, and string-valued expressions never
// reach the interpreter.
bool validatePlotArguments(const QString &arguments, const QString &command,
                           const QString &setting = {})
{
    static const QStringList words = QStringLiteral(
        "with w lines l points p linespoints lp dots impulses steps fsteps histeps boxes "
        "filledcurves vectors errorbars xerrorbars yerrorbars xyerrorbars pm3d image label labels "
        "matrix nonuniform using u every index smooth frequency cumulative unique csplines "
        "acsplines bezier sbezier title t notitle noenhanced enhanced axes x1y1 x1y2 x2y1 x2y2 "
        "column valid rgb rgbcolor lc linecolor lt linetype lw linewidth ls linestyle "
        "dt dashtype pt pointtype ps pointsize palette frac cb tc textcolor font "
        "left right top bottom center outside inside box nobox opaque vertical horizontal "
        "front back border default autoscale rotate norotate "
        "offset add mirror nomirror in out scale format log logarithmic degrees radians "
        "depthorder scansautomatic scansforward scansbackward map equal corners2color mean "
        "base surface at b s st bst hidden3d nohidden3d solid empty transparent pattern "
        "noborder defined rgbformulae positive negative gray color model RGB HSV maxcolors "
        "ratio noratio square line fill data function off on screen graph first second "
        "relative absolute two one functions missing utf8 x2 y2 xy xz yz ztics xtics ytics mxtics mytics mztics noxtics noytics "
        "noztics polar nopolar"
    ).split(QLatin1Char(' '), Qt::SkipEmptyParts);

    const bool plotting = command == QStringLiteral("plot");
    const bool expression = command == QStringLiteral("expression");
    QString previous;
    qsizetype offset = 0;
    while (offset < arguments.size()) {
        if (!expression && arguments.at(offset) == QLatin1Char('#')) {
            break;
        }
        const auto match = kPlotToken.match(arguments, offset, QRegularExpression::NormalMatch,
                                           QRegularExpression::AnchorAtOffsetMatchOption);
        if (!match.hasMatch()) {
            return false;
        }
        const QString token = match.captured();
        offset = match.capturedEnd();
        const QChar first = token.front();
        if (first.isSpace()) {
            continue;
        }
        if (first == QLatin1Char('"') || first == QLatin1Char('\'')) {
            const bool inlineData = plotting && token.mid(1, token.size() - 2) == QStringLiteral("-");
            const bool text = previous == QStringLiteral("rgb") || previous == QStringLiteral("rgbcolor")
                || previous == QStringLiteral("title") || previous == QStringLiteral("font")
                || (previous.isEmpty() && (setting == QStringLiteral("title") || setting.endsWith(QStringLiteral("label"))))
                || (setting == QStringLiteral("format") &&
                    (previous.isEmpty() || previous == QStringLiteral("x") || previous == QStringLiteral("y")
                     || previous == QStringLiteral("z") || previous == QStringLiteral("cb")));
            const bool paletteColor = setting == QStringLiteral("palette")
                && arguments.startsWith(QStringLiteral("defined ")) && !previous.isEmpty() && previous.front().isDigit();
            if (!inlineData && !text && !paletteColor) {
                return false;
            }
        } else if (first.isLetter() || first == QLatin1Char('_')) {
            if (!isNumericPlotWord(token) && (expression || !words.contains(token))) {
                return false;
            }
        } else if (token == QStringLiteral(".") || (token == QStringLiteral("$") && !plotting)) {
            return false;
        }
        previous = token;
    }
    return true;
}

bool validateGnuplotScript(const QString &script, const QString &outputLine)
{
    static const QRegularExpression invalidCharacters(QStringLiteral("[`\\x00-\\x08\\x0b-\\x1f\\x7f]"));
    static const QRegularExpression settingPattern(QStringLiteral(R"(^(set|unset)[ \t]+([a-z0-9]+)(?:[ \t]+(.*))?$)"));
    static const QRegularExpression plotPattern(QStringLiteral(R"(^s?plot[ \t]+(.+)$)"));
    static const QRegularExpression dataPattern(QStringLiteral(R"(^(?:(?:[-+0-9.eE]+|NaN|undefined)(?:[ \t]+(?:[-+0-9.eE]+|NaN|undefined))*|e|end)$)"));
    static const QRegularExpression terminalPattern(QStringLiteral(
        R"(^(?:svg|pngcairo) size [0-9]+,[0-9]+ (?:dynamic )?enhanced (?:font "(?:[^"\\]|\\.)*" )?background rgb "#[0-9a-f]{6}"$)"));
    static const QStringList settings = QStringLiteral(
        "angles autoscale border boxwidth cbrange clip cntrparam colorbox contour "
        "format grid hidden3d isosamples key linetype logscale mapping mxtics mytics "
        "mztics palette parametric pm3d polar samples size style surface tics title trange "
        "urange view vrange x2label x2range x2tics xlabel xrange xtics y2label y2range "
        "xyplane y2tics ylabel yrange ytics zero zeroaxis zlabel zrange ztics").split(QLatin1Char(' '));
    if (script.contains(invalidCharacters)) {
        return false;
    }

    bool terminalSet = false;
    bool outputSet = false;
    for (const QStringView rawLine : QStringView(script).tokenize(u'\n')) {
        const QStringView line = rawLine.trimmed();
        if (line.endsWith(QLatin1Char('\\'))) {
            return false;
        }
        if (line.isEmpty() || line.startsWith(QLatin1Char('#')) || line == QStringLiteral("reset")
            || line == QStringLiteral("unset output") || line == QStringLiteral("unset multiplot")
            || line == QStringLiteral("set encoding utf8") || line == QStringLiteral("set datafile missing \"NaN\"")
            || dataPattern.matchView(line).hasMatch()) {
            continue;
        }
        if (!outputSet && terminalSet && line == outputLine) {
            outputSet = true;
            continue;
        }
        const auto plot = plotPattern.matchView(line);
        if (plot.hasMatch() && validatePlotArguments(plot.captured(1), QStringLiteral("plot"))) {
            continue;
        }
        const auto settingMatch = settingPattern.matchView(line);
        const QString setting = settingMatch.captured(2);
        const QString arguments = settingMatch.captured(3);
        if (!terminalSet && setting == QStringLiteral("terminal") && settingMatch.captured(1) == QStringLiteral("set")
            && terminalPattern.match(arguments).hasMatch()) {
            terminalSet = true;
            continue;
        }
        if (!settings.contains(setting) || !validatePlotArguments(arguments, QStringLiteral("setting"), setting)) {
            return false;
        }
    }
    return outputSet;
}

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

bool isQuote(QChar ch)
{
    return ch == u'"' || ch == u'\'';
}

// Return the position of the closing quote, or the end of the string.
qsizetype quotedEnd(QStringView text, qsizetype start)
{
    const QChar quote = text.at(start);
    for (qsizetype i = start + 1; i < text.size(); ++i) {
        const QChar ch = text.at(i);
        if (i + 1 < text.size() && ((quote == u'"' && ch == u'\\')
                                    || (quote == u'\'' && ch == quote && text.at(i + 1) == quote))) {
            ++i;
        } else if (ch == quote) {
            return i;
        }
    }
    return text.size();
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
    if (!isQuote(quote)) {
        return false;
    }
    const qsizetype end = quotedEnd(rest, 0);
    if (end == rest.size()) {
        return false;
    }
    if (out) {
        const QString content = rest.mid(1, end - 1);
        *out = quote == u'"' ? unescapeGnuplotQuoted(content)
                           : QString(content).replace(QStringLiteral("''"), QStringLiteral("'"));
    }
    return true;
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

QString renameIdentifiersOutsideQuotes(QStringView expr, QStringView xVar, QStringView yVar = {},
                                       QChar firstTarget = u'x')
{
    QString out;
    out.reserve(expr.size());
    for (qsizetype i = 0; i < expr.size();) {
        const QChar ch = expr.at(i);
        if (isQuote(ch)) {
            const qsizetype end = qMin(quotedEnd(expr, i) + 1, expr.size());
            out += expr.mid(i, end - i);
            i = end;
        } else if (isIdentChar(ch)) {
            const qsizetype start = i++;
            while (i < expr.size() && isIdentChar(expr.at(i))) {
                ++i;
            }
            const auto token = expr.mid(start, i - start);
            qsizetype peek = i;
            while (peek < expr.size() && expr.at(peek).isSpace()) {
                ++peek;
            }
            const bool isFunction = peek < expr.size() && expr.at(peek) == u'(';
            if (!isFunction && token == xVar) {
                out += firstTarget;
            } else if (!isFunction && token == yVar) {
                out += u'y';
            } else {
                out += token;
            }
        } else {
            out += ch;
            ++i;
        }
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
        checkCall(QStringLiteral("contour_plot"));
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
    for (qsizetype i = 0; i < t.size(); ++i) {
        const QChar ch = t.at(i);
        if (isQuote(ch)) {
            i = quotedEnd(t, i);
            if (i == t.size()) {
                return false;
            }
        } else if (ch == u'[') {
            ++depth;
        } else if (ch == u']' && --depth == 0 && i < t.size() - 1) {
            return false;
        }
    }
    if (depth != 0) {
        return false;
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

    for (const QStringView rawLine : QStringView(rawMaximaGp).tokenize(u'\n')) {
        const QString trimmed = rawLine.trimmed().toString();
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

            const bool is3D = funcName == QStringLiteral("plot3d");
            const bool isContour = funcName == QStringLiteral("contour_plot");
            static const QRegularExpression identifierRe(QStringLiteral(R"(^[\p{L}_%][\p{L}\p{N}_%]*$)"));
            // These options take multiple arguments and can look like [variable, min, max].
            static const QStringList nonDomainOptions = {
                QStringLiteral("color"), QStringLiteral("color_bar_tics"), QStringLiteral("grid"),
                QStringLiteral("label"), QStringLiteral("legend"), QStringLiteral("levels"),
                QStringLiteral("palette"), QStringLiteral("point_type"), QStringLiteral("sample"),
                QStringLiteral("style"), QStringLiteral("title"), QStringLiteral("xlabel"),
                QStringLiteral("xbounds"), QStringLiteral("xtics"), QStringLiteral("ybounds"),
                QStringLiteral("ylabel"), QStringLiteral("ytics"), QStringLiteral("xy_scale"),
                QStringLiteral("z"), QStringLiteral("zlabel"), QStringLiteral("ztics"),
                QStringLiteral("gnuplot_curve_titles"), QStringLiteral("gnuplot_curve_styles"),
            };
            struct Domain {
                QString name;
                double min = 0;
                double max = 0;
                bool hasRange = false;
            };
            Domain xDomain;
            Domain yDomain;
            QList<Domain> otherDomains;
            for (qsizetype i = 1; i < args.size(); ++i) {
                QString inner;
                if (!stripOuterBrackets(args.at(i), &inner)) {
                    continue;
                }
                const QStringList parts = splitTopLevelExpressions(inner);
                if (parts.size() != 3 || !identifierRe.match(parts.first()).hasMatch()
                    || nonDomainOptions.contains(parts.first())) {
                    continue;
                }
                Domain domain{parts.first()};
                domain.hasRange = parseSimpleNumber(parts.at(1), &domain.min)
                                  && parseSimpleNumber(parts.at(2), &domain.max)
                                  && domain.min < domain.max;
                if (domain.name == u"x") {
                    xDomain = domain;
                } else if (domain.name == u"y") {
                    yDomain = domain;
                } else if (domain.hasRange) {
                    otherDomains.append(domain);
                }
            }
            if (xDomain.name.isEmpty() && !otherDomains.isEmpty()) {
                xDomain = otherDomains.takeFirst();
            }
            if ((is3D || isContour) && yDomain.name.isEmpty() && !otherDomains.isEmpty()) {
                yDomain = otherDomains.takeFirst();
            }
            if (!meta.hasXRange && xDomain.hasRange) {
                meta.xMin = xDomain.min;
                meta.xMax = xDomain.max;
                meta.hasXRange = true;
            }
            if (!meta.hasYRange && yDomain.hasRange) {
                meta.yMin = yDomain.min;
                meta.yMax = yDomain.max;
                meta.hasYRange = true;
            }

            const QString &plot2dVar = xDomain.name.isEmpty() ? yDomain.name : xDomain.name;
            if (isContour) {
                // A contour needs Maxima's sampled output even when its expression is simple.
                meta.mode = QStringLiteral("plot2d");
            } else if (is3D) {
                meta.mode = QStringLiteral("plot3d");
                QString inner;
                const bool isList = stripOuterBrackets(exprArg, &inner);
                const QStringList items = isList ? splitTopLevelExpressions(inner) : QStringList{exprArg};
                // A 3-element list in plot3d is typically a parametric surface [fx, fy, fz].
                if (!exprArg.isEmpty() && (!isList || items.size() != 3)) {
                    QStringList normalized;
                    for (const QString &item : items) {
                        normalized.append(renameIdentifiersOutsideQuotes(item, xDomain.name, yDomain.name));
                    }
                    meta.expressions = normalized.join(QStringLiteral(", "));
                    meta.hasStructuredExpressions = !normalized.isEmpty();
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
                                fx = renameIdentifiersOutsideQuotes(fx, paramVar, {}, u't');
                                fy = renameIdentifiersOutsideQuotes(fy, paramVar, {}, u't');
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
                                if (!plot2dVar.isEmpty()) {
                                    norm = renameIdentifiersOutsideQuotes(norm, plot2dVar);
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
                    if (!plot2dVar.isEmpty()) {
                        norm = renameIdentifiersOutsideQuotes(norm, plot2dVar);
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
    QString kept;
    kept.reserve(rawMaximaGp.size());
    QString source = rawMaximaGp;
    source.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    bool pastPlotCmd = false;
    for (const QStringView line : QStringView(source).tokenize(u'\n')) {
        const QStringView trimmed = line.trimmed();
        if (!pastPlotCmd) {
            if (kMaximaBorderCommands.contains(trimmed)
                || trimmed.startsWith(QStringLiteral("reset"))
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
        kept += line;
        kept += u'\n';
    }
    return std::move(kept).trimmed();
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
    QChar previous;
    for (qsizetype i = 0; i < expr.size();) {
        const QChar ch = expr.at(i);
        if (isQuote(ch)) {
            const qsizetype end = qMin(quotedEnd(expr, i) + 1, expr.size());
            out += QStringView(expr).mid(i, end - i);
            i = end;
        } else if (ch == u'^') {
            out += QStringLiteral("**");
            ++i;
        } else if (ch == u'%' && (previous.isNull() || QStringView(u"([{,+-*/^<>=!&|?:~%").contains(previous))) {
            qsizetype end = i + 1;
            while (end < expr.size() && isIdentChar(expr.at(end)) && expr.at(end) != u'%') {
                ++end;
            }
            const auto token = QStringView(expr).mid(i, end - i);
            if (token == u"%pi") {
                out += QStringLiteral("pi");
            } else if (token == u"%e") {
                out += QStringLiteral("exp(1)");
            } else {
                out += token;
            }
            previous = expr.at(end - 1);
            i = end;
            continue;
        } else {
            out += ch;
            ++i;
        }
        if (!ch.isSpace()) {
            previous = ch;
        }
    }
    return out;
}

namespace {

qsizetype findPlaceholderEnd(const QString &text, qsizetype openBraceIndex)
{
    int depth = 1;
    for (qsizetype i = openBraceIndex + 1; i < text.size(); ++i) {
        const QChar ch = text.at(i);
        if (ch == u'"') {
            i = quotedEnd(text, i);
        } else if (ch == u'{') {
            ++depth;
        } else if (ch == u'}') {
            --depth;
            if (depth == 0) {
                return i;
            }
        }
    }
    return -1;
}

// Extraction, legend text, Maxima export and Gnuplot substitution must agree on
// nesting, quoting and escapes. A null output lets extraction skip copying text.
template<typename Visitor>
void visitPlaceholders(const QString &text, QString *output, Visitor visit)
{
    qsizetype start = 0;
    while (true) {
        const qsizetype pos = text.indexOf(QStringLiteral("${"), start);
        if (pos < 0) break;
        const bool escaped = pos > start && text.at(pos - 1) == u'\\';
        if (escaped) {
            if (output) {
                *output += QStringView(text).mid(start, pos - start - 1);
                *output += QStringLiteral("${");
            }
            start = pos + 2;
            continue;
        }
        const qsizetype end = findPlaceholderEnd(text, pos + 1);
        if (end < 0) break;
        if (output) *output += QStringView(text).mid(start, pos - start);
        visit(text.mid(pos + 2, end - pos - 2).trimmed());
        start = end + 1;
    }
    if (output) *output += QStringView(text).mid(start);
}

bool isAtomicGnuplotExpr(const QString &expr)
{
    const QString t = expr.trimmed();
    if (t.isEmpty()) {
        return true;
    }
    static const QRegularExpression simpleNumRe(QStringLiteral(R"(^(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][+-]?[0-9]+)?$)"));
    if (simpleNumRe.match(t).hasMatch()) {
        return true;
    }
    static const QRegularExpression simpleIdentRe(QStringLiteral(R"(^[A-Za-z_][A-Za-z_0-9]*$)"));
    if (simpleIdentRe.match(t).hasMatch()) {
        return true;
    }
    if (t.front() == u'(' && t.back() == u')') {
        int depth = 0;
        for (qsizetype i = 0; i < t.size(); ++i) {
            const QChar ch = t.at(i);
            if (ch == u'(') {
                ++depth;
            } else if (ch == u')') {
                --depth;
                if (depth == 0 && i < t.size() - 1) {
                    return false;
                }
            }
        }
        return depth == 0;
    }
    return false;
}

} // namespace

QString GnuplotEngine::maximaExprToGnuplot(const QString &maximaExpr)
{
    QString s = maximaExpr.trimmed();
    if (s.isEmpty()) {
        return s;
    }

    // Normalize Maxima bigfloat exponent notation (e.g. 1.5b-3 -> 1.5e-3)
    static const QRegularExpression bigfloatRe(QStringLiteral(R"((?<![A-Za-z_0-9])([0-9]+(?:\.[0-9]*)?|\.[0-9]+)[bB]([+-]?[0-9]+))"));
    s.replace(bigfloatRe, QStringLiteral(R"(\1e\2)"));

    // Map Maxima math function names whose Gnuplot names differ
    static const QRegularExpression ceilingRe(QStringLiteral(R"(\bceiling(?=\s*\())"));
    s.replace(ceilingRe, QStringLiteral("ceil"));
    static const QRegularExpression signumRe(QStringLiteral(R"(\bsignum(?=\s*\())"));
    s.replace(signumRe, QStringLiteral("sgn"));

    // Avoid Gnuplot truncating integer division (e.g. 1/2 -> 0) by promoting integer numerators before '/'
    static const QRegularExpression intDivRe(QStringLiteral(R"((?<![A-Za-z_0-9.])(?<![eE][+-])([0-9]+)(?=\s*/))"));
    s.replace(intDivRe, QStringLiteral(R"(\1.0)"));

    return convertPowersToGnuplot(s);
}

static void collectPlaceholderKeys(const QString &text, QSet<QString> &seen, QStringList &keys)
{
    visitPlaceholders(text, nullptr, [&](const QString &key) {
        if (!key.isEmpty() && !seen.contains(key)) {
            seen.insert(key);
            keys.append(key);
        }
    });
}

QStringList GnuplotEngine::extractMaximaPlaceholders(const QString &text)
{
    QStringList result;
    QSet<QString> seen;
    collectPlaceholderKeys(text, seen, result);
    return result;
}

QStringList GnuplotEngine::extractPlotSpecPlaceholders(const PlotSpec &spec)
{
    if (spec.mode == QStringLiteral("script")) {
        return {};
    }
    QStringList result;
    QSet<QString> seen;
    auto collect = [&](const QString &field) {
        collectPlaceholderKeys(field, seen, result);
    };
    collect(spec.expressions);
    collect(spec.title);
    collect(spec.xLabel);
    collect(spec.yLabel);
    if (spec.mode == QStringLiteral("plot3d")) collect(spec.zLabel);

    const bool isParamOrPolar = (spec.mode == QStringLiteral("parametric")
                                 || spec.mode == QStringLiteral("polar"));
    if (isParamOrPolar) {
        collect(spec.tMinExpr);
        collect(spec.tMaxExpr);
    }
    if (spec.mode != QStringLiteral("polar") && (!isParamOrPolar || !spec.autoY)) {
        collect(spec.xMinExpr);
        collect(spec.xMaxExpr);
    }
    if (spec.mode != QStringLiteral("polar") && !spec.autoY) {
        collect(spec.yMinExpr);
        collect(spec.yMaxExpr);
    }
    return result;
}

bool GnuplotEngine::hasMaximaPlaceholders(const PlotSpec &spec)
{
    return !extractPlotSpecPlaceholders(spec).isEmpty();
}

QString GnuplotEngine::stripPlaceholderDelimiters(const QString &text, bool groupExpressions)
{
    QString out;
    out.reserve(text.size());
    visitPlaceholders(text, &out, [&](const QString &key) {
        out += groupExpressions && !isAtomicGnuplotExpr(key) ? u'(' + key + u')' : key;
    });
    return out;
}

QString GnuplotEngine::substituteMaximaPlaceholders(const QString &text,
                                                    const QHash<QString, QString> &resolvedValues,
                                                    bool forExpression,
                                                    QString *errorOut)
{
    if (errorOut) {
        errorOut->clear();
    }
    if (!text.contains(QStringLiteral("${"))) return text;

    QString out;
    out.reserve(text.size());
    qsizetype start = 0;
    while (true) {
        const qsizetype pos = text.indexOf(QStringLiteral("${"), start);
        if (pos < 0) {
            break;
        }
        const bool escaped = pos > start && text.at(pos - 1) == QLatin1Char('\\');
        if (escaped) {
            out += QStringView(text).mid(start, pos - start - 1);
            out += QStringLiteral("${");
            start = pos + 2;
            continue;
        }
        const qsizetype end = findPlaceholderEnd(text, pos + 1);
        if (end < 0) {
            break;
        }
        out += QStringView(text).mid(start, pos - start);
        const QString key = text.mid(pos + 2, end - pos - 2).trimmed();
        const auto it = resolvedValues.constFind(key);
        if (it == resolvedValues.constEnd()) {
            out += QStringLiteral("${") + key + QLatin1Char('}');
            start = end + 1;
            continue;
        }
        const QString value = it.value();
        if (!forExpression) {
            out += value;
            start = end + 1;
            continue;
        }
        if (LuaFunctionTranslator::isFunctionSource(value)) {
            qsizetype callStart = end + 1;
            while (callStart < text.size() && text.at(callStart).isSpace()) {
                ++callStart;
            }
            if (callStart >= text.size() || text.at(callStart) != QLatin1Char('(')) {
                if (errorOut) {
                    *errorOut = i18n(
                        "Lua function '%1' must be called with arguments in a plot expression.", key);
                }
                return {};
            }
            int depth = 0;
            qsizetype callEnd = -1;
            for (qsizetype p = callStart; p < text.size(); ++p) {
                const QChar ch = text.at(p);
                if (ch == QLatin1Char('"') || ch == QLatin1Char('\'')) {
                    p = quotedEnd(text, p);
                    continue;
                }
                if (ch == QLatin1Char('(')) {
                    ++depth;
                } else if (ch == QLatin1Char(')')) {
                    --depth;
                    if (depth == 0) {
                        callEnd = p;
                        break;
                    }
                }
            }
            if (callEnd < 0) {
                if (errorOut) {
                    *errorOut = i18n("Unclosed argument list for Lua function '%1'.", key);
                }
                return {};
            }
            const QString inner = text.mid(callStart + 1, callEnd - callStart - 1).trimmed();
            QStringList arguments;
            if (!inner.isEmpty()) {
                int argDepth = 0;
                qsizetype argStart = 0;
                bool parseError = false;
                for (qsizetype j = 0; j <= inner.size(); ++j) {
                    const bool atEnd = j == inner.size();
                    const QChar ch = atEnd ? QChar() : inner.at(j);
                    if (!atEnd && (ch == QLatin1Char('"') || ch == QLatin1Char('\''))) {
                        j = quotedEnd(inner, j);
                        continue;
                    }
                    if (!atEnd && (ch == QLatin1Char('(') || ch == QLatin1Char('[')
                                   || ch == QLatin1Char('{'))) {
                        ++argDepth;
                        continue;
                    }
                    if (!atEnd && (ch == QLatin1Char(')') || ch == QLatin1Char(']')
                                   || ch == QLatin1Char('}'))) {
                        --argDepth;
                        if (argDepth < 0) {
                            parseError = true;
                            break;
                        }
                        continue;
                    }
                    if (atEnd || (ch == QLatin1Char(',') && argDepth == 0)) {
                        const QString argument = inner.mid(argStart, j - argStart).trimmed();
                        if (argument.isEmpty()) {
                            parseError = true;
                            break;
                        }
                        arguments.append(argument);
                        argStart = j + 1;
                    }
                }
                if (parseError || argDepth != 0) {
                    if (errorOut) {
                        *errorOut = i18n("Invalid argument list for Lua function '%1'.", key);
                    }
                    return {};
                }
            }
            QString translated;
            QString translationError;
            if (!LuaFunctionTranslator::toMaximaCall(value, arguments, &translated,
                                                     &translationError)) {
                if (errorOut) {
                    *errorOut = i18n("Lua function '%1' cannot be used in a plot: %2",
                                     key, translationError);
                }
                return {};
            }
            const QString converted = maximaExprToGnuplot(translated);
            out += isAtomicGnuplotExpr(converted) ? converted : u'(' + converted + u')';
            start = callEnd + 1;
            continue;
        }
        const QString converted = maximaExprToGnuplot(value);
        out += isAtomicGnuplotExpr(converted) ? converted : u'(' + converted + u')';
        start = end + 1;
    }
    out += QStringView(text).mid(start);
    return out;
}

QString GnuplotEngine::validatePlotRangeBound(const QString &expr)
{
    const QString trimmed = expr.trimmed();
    if (trimmed.isEmpty()) {
        return {};
    }
    if (trimmed.contains(QLatin1Char('\n')) || trimmed.contains(QLatin1Char('\r'))) {
        return i18n("Plot range bounds must be on a single line.");
    }
    if (trimmed.contains(QLatin1Char(':')) || trimmed.contains(QLatin1Char('['))
        || trimmed.contains(QLatin1Char(']')) || trimmed.contains(QLatin1Char(','))) {
        return i18n("Plot range bounds cannot contain ':', '[', ']', or ','.");
    }
    return validatePlotExpression(trimmed);
}

QString GnuplotEngine::validatePlotExpression(const QString &expr)
{
    if (expr.contains(QLatin1Char('\n')) || expr.contains(QLatin1Char('\r'))) {
        return i18n("Plot expressions must be on a single line.");
    }
    const QString gpExpr = convertPowersToGnuplot(expr);
    if (validatePlotArguments(gpExpr, QStringLiteral("expression"))) {
        return {};
    }

    qsizetype offset = 0;
    while (offset < gpExpr.size()) {
        const auto match = kPlotToken.match(gpExpr, offset, QRegularExpression::NormalMatch,
                                           QRegularExpression::AnchorAtOffsetMatchOption);
        if (!match.hasMatch()) {
            return i18n("This plot uses unsupported Gnuplot commands or expressions.");
        }
        const QString token = match.captured();
        offset = match.capturedEnd();
        const QChar first = token.front();
        if (first.isSpace()) {
            continue;
        }
        if ((first.isLetter() || first == QLatin1Char('_')) && !isNumericPlotWord(token)) {
            return i18n("Undefined Maxima variable or unsupported symbol in plot expression: %1", token);
        }
    }
    return i18n("This plot uses unsupported Gnuplot commands or expressions.");
}

QStringList GnuplotEngine::splitTopLevelExpressions(const QString &exprList)
{
    QStringList parts;
    int depth = 0;
    qsizetype start = 0;
    for (qsizetype i = 0; i < exprList.size(); ++i) {
        const QChar ch = exprList.at(i);
        if (ch == u'$' && i + 1 < exprList.size() && exprList.at(i + 1) == u'{') {
            // Maxima uses an apostrophe to suppress evaluation, not as a string delimiter.
            const qsizetype end = findPlaceholderEnd(exprList, i + 1);
            if (end < 0) break;
            i = end;
        } else if (isQuote(ch)) {
            i = quotedEnd(exprList, i);
        } else if (ch == u'(' || ch == u'[' || ch == u'{') {
            ++depth;
        } else if (ch == u')' || ch == u']' || ch == u'}') {
            depth = qMax(0, depth - 1);
        } else if (depth == 0 && ch == u',') {
            const QString part = exprList.mid(start, i - start).trimmed();
            if (!part.isEmpty()) {
                parts.append(part);
            }
            start = i + 1;
        }
    }
    const QString last = exprList.mid(start).trimmed();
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
                                   int height,
                                   const QHash<QString, QString> &resolvedPlaceholders,
                                   QString *errorOut)
{
    if (errorOut) errorOut->clear();
    const auto fail = [errorOut](const QString &message) {
        if (errorOut) *errorOut = message;
        return QString();
    };
    for (const QString &key : extractPlotSpecPlaceholders(spec)) {
        if (!resolvedPlaceholders.contains(key)) {
            return fail(i18n("Click Plot to evaluate the Maxima expression '%1'.", key));
        }
    }

    const bool breeze = theme.useBreezeStyle;
    const QString fg = theme.foreground.name(QColor::HexRgb);
    const QString tcSuffix = breeze ? QStringLiteral(" tc rgb \"%1\"").arg(fg) : QString();
    QString s = buildTerminalHeader(theme, outputPath, format, width, height);

    const bool fmtSyms = theme.formatSymbols;
    auto fmtLabel = [fmtSyms](const QString &s) {
        return fmtSyms ? MaximaSymbolFormatter::formatInline(s) : s;
    };
    auto resolveLabel = [&resolvedPlaceholders](const QString &text) {
        return substituteMaximaPlaceholders(text, resolvedPlaceholders, false);
    };

    if (spec.mode == QStringLiteral("script")) {
        s += QStringLiteral("\n# User Gnuplot Script\n");
        QString source = spec.rawScript;
        source.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        s += fmtSyms ? MaximaSymbolFormatter::formatGnuplotScriptStrings(source) : source;
        if (!s.endsWith(QLatin1Char('\n'))) {
            s += QLatin1Char('\n');
        }
        s += QStringLiteral("unset output\n");
        return s;
    }

    const QString titleText = resolveLabel(spec.title).trimmed();
    const QString xLabelText = resolveLabel(spec.xLabel).trimmed();
    const QString yLabelText = resolveLabel(spec.yLabel).trimmed();
    const QString zLabelText = resolveLabel(spec.zLabel).trimmed();

    if (!titleText.isEmpty()) {
        s += QStringLiteral("set title \"%1\"%2\n")
                 .arg(escapeGnuplotString(fmtLabel(titleText)), tcSuffix);
    }
    if (!xLabelText.isEmpty()) {
        s += QStringLiteral("set xlabel \"%1\"%2\n")
                 .arg(escapeGnuplotString(fmtLabel(xLabelText)), tcSuffix);
    }
    if (!yLabelText.isEmpty()) {
        s += QStringLiteral("set ylabel \"%1\"%2\n")
                 .arg(escapeGnuplotString(fmtLabel(yLabelText)), tcSuffix);
    }
    if (spec.mode == QStringLiteral("plot3d") && !zLabelText.isEmpty()) {
        s += QStringLiteral("set zlabel \"%1\"%2\n")
                 .arg(escapeGnuplotString(fmtLabel(zLabelText)), tcSuffix);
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

    s += QStringLiteral("set samples %1\n").arg(qBound(30, spec.samples, 20000));
    s += breeze ? QStringLiteral("set zeroaxis ls 101\n") : QStringLiteral("set zeroaxis\n");

    auto resolveRangeBound = [&](const QString &expr, double fallback, QString *out) -> bool {
        if (expr.trimmed().isEmpty()) {
            *out = QString::number(fallback, 'g', 15);
            return true;
        }
        QString substitutionError;
        const QString substituted = substituteMaximaPlaceholders(
            expr, resolvedPlaceholders, true, &substitutionError);
        if (!substitutionError.isEmpty()) {
            if (errorOut) *errorOut = substitutionError;
            return false;
        }
        const QString error = validatePlotRangeBound(substituted);
        if (!error.isEmpty()) {
            if (errorOut) *errorOut = error;
            return false;
        }
        *out = convertPowersToGnuplot(substituted).trimmed();
        return true;
    };

    const bool isParamOrPolar = (spec.mode == QStringLiteral("parametric")
                                 || spec.mode == QStringLiteral("polar"));
    QString xMinStr;
    QString xMaxStr;
    QString yMinStr;
    QString yMaxStr;
    QString tMinStr;
    QString tMaxStr;

    if (isParamOrPolar) {
        if (!resolveRangeBound(spec.tMinExpr, spec.tMin, &tMinStr)
            || !resolveRangeBound(spec.tMaxExpr, spec.tMax, &tMaxStr)) {
            return {};
        }
    }
    if (spec.mode != QStringLiteral("polar") && (!isParamOrPolar || !spec.autoY)) {
        if (!resolveRangeBound(spec.xMinExpr, spec.xMin, &xMinStr)
            || !resolveRangeBound(spec.xMaxExpr, spec.xMax, &xMaxStr)) {
            return {};
        }
    }
    if (spec.mode != QStringLiteral("polar") && !spec.autoY) {
        if (!resolveRangeBound(spec.yMinExpr, spec.yMin, &yMinStr)
            || !resolveRangeBound(spec.yMaxExpr, spec.yMax, &yMaxStr)) {
            return {};
        }
    }

    if (spec.expressions.contains(QLatin1Char('\n')) || spec.expressions.contains(QLatin1Char('\r'))) {
        return fail(i18n("Plot expressions must be on a single line."));
    }
    const QStringList rawExprs = splitTopLevelExpressions(spec.expressions);
    if (rawExprs.isEmpty()) {
        if (xMinStr.isEmpty() || xMaxStr.isEmpty()) {
            if (!resolveRangeBound(spec.xMinExpr, spec.xMin, &xMinStr)
                || !resolveRangeBound(spec.xMaxExpr, spec.xMax, &xMaxStr)) {
                return {};
            }
        }
        s += breeze
                 ? QStringLiteral("plot [%1:%2] sin(x) with lines lt 1 title \"sin(x)\"\n").arg(xMinStr, xMaxStr)
                 : QStringLiteral("plot [%1:%2] sin(x) with lines title \"sin(x)\"\n").arg(xMinStr, xMaxStr);
        s += QStringLiteral("unset output\n");
        return s;
    }

    QStringList gpExprs;
    QStringList legendExprs;
    gpExprs.reserve(rawExprs.size());
    legendExprs.reserve(rawExprs.size());
    for (const QString &rawExpr : rawExprs) {
        QString substitutionError;
        const QString substituted = substituteMaximaPlaceholders(
            rawExpr, resolvedPlaceholders, true, &substitutionError);
        if (!substitutionError.isEmpty()) return fail(substitutionError);
        const QString error = validatePlotExpression(substituted);
        if (!error.isEmpty()) return fail(error);
        gpExprs.append(convertPowersToGnuplot(substituted));
        legendExprs.append(stripPlaceholderDelimiters(rawExpr));
    }

    if (spec.mode == QStringLiteral("plot3d")) {
        s += QStringLiteral("set isosamples 45, 45\n");
        s += QStringLiteral("set hidden3d\n");
        s += QStringLiteral("set pm3d depthorder\n");
        if (breeze) {
            s += QStringLiteral("set palette defined (0 \"#1d6fa5\", 0.5 \"#3daee9\", 1 \"#27ae60\")\n");
        }
        s += QStringLiteral("set view %1, %2\n").arg(spec.viewRotX).arg(spec.viewRotZ);
        s += QStringLiteral("set xrange [%1:%2]\n").arg(xMinStr, xMaxStr);
        if (!spec.autoY) {
            s += QStringLiteral("set yrange [%1:%2]\n").arg(yMinStr, yMaxStr);
        } else {
            s += QStringLiteral("set yrange [%1:%2]\n").arg(xMinStr, xMaxStr);
        }
        QStringList clauses;
        for (int i = 0; i < gpExprs.size(); ++i) {
            clauses.append(QStringLiteral("%1 with pm3d title \"%2\"")
                               .arg(gpExprs.at(i), escapeGnuplotString(fmtLabel(legendExprs.at(i)))));
        }
        s += QStringLiteral("splot ") + clauses.join(QStringLiteral(", ")) + QLatin1Char('\n');
    } else if (spec.mode == QStringLiteral("parametric")) {
        s += QStringLiteral("set parametric\n");
        s += QStringLiteral("set trange [%1:%2]\n").arg(tMinStr, tMaxStr);
        s += QStringLiteral("set size ratio -1\n");
        if (!spec.autoY) {
            s += QStringLiteral("set xrange [%1:%2]\n").arg(xMinStr, xMaxStr);
            s += QStringLiteral("set yrange [%1:%2]\n").arg(yMinStr, yMaxStr);
        }
        QStringList clauses;
        for (int i = 0; i + 1 < gpExprs.size(); i += 2) {
            const int lt = ((i / 2) % kBreezeSeriesColors.size()) + 1;
            const QString ltClause = breeze ? QStringLiteral(" lt %1").arg(lt) : QString();
            clauses.append(QStringLiteral("%1, %2 with lines%3 title \"(%4, %5)\"")
                               .arg(gpExprs.at(i), gpExprs.at(i + 1), ltClause,
                                    escapeGnuplotString(fmtLabel(legendExprs.at(i))),
                                    escapeGnuplotString(fmtLabel(legendExprs.at(i + 1)))));
        }
        if (clauses.isEmpty()) {
            const QString ltClause = breeze ? QStringLiteral(" lt 1") : QString();
            clauses.append(QStringLiteral("cos(t), %1 with lines%2 title \"(cos(t), %3)\"")
                               .arg(gpExprs.first(), ltClause, escapeGnuplotString(fmtLabel(legendExprs.first()))));
        }
        s += QStringLiteral("plot ") + clauses.join(QStringLiteral(", ")) + QLatin1Char('\n');
    } else if (spec.mode == QStringLiteral("polar")) {
        s += QStringLiteral("set polar\n");
        s += QStringLiteral("set trange [%1:%2]\n").arg(tMinStr, tMaxStr);
        s += QStringLiteral("set size ratio -1\n");
        if (spec.showGrid) {
            s += breeze ? QStringLiteral("set grid polar ls 101\n") : QStringLiteral("set grid polar\n");
        }
        QStringList clauses;
        for (int i = 0; i < gpExprs.size(); ++i) {
            const int lt = (i % kBreezeSeriesColors.size()) + 1;
            const QString ltClause = breeze ? QStringLiteral(" lt %1").arg(lt) : QString();
            clauses.append(QStringLiteral("%1 with lines%2 title \"%3\"")
                               .arg(gpExprs.at(i), ltClause, escapeGnuplotString(fmtLabel(legendExprs.at(i)))));
        }
        s += QStringLiteral("plot ") + clauses.join(QStringLiteral(", ")) + QLatin1Char('\n');
    } else {
        // Default 2D Cartesian plot
        s += QStringLiteral("set xrange [%1:%2]\n").arg(xMinStr, xMaxStr);
        if (!spec.autoY) {
            s += QStringLiteral("set yrange [%1:%2]\n").arg(yMinStr, yMaxStr);
        }
        QStringList clauses;
        for (int i = 0; i < gpExprs.size(); ++i) {
            const int lt = (i % kBreezeSeriesColors.size()) + 1;
            const QString ltClause = breeze ? QStringLiteral(" lt %1").arg(lt) : QString();
            clauses.append(QStringLiteral("%1 with lines%2 title \"%3\"")
                               .arg(gpExprs.at(i), ltClause, escapeGnuplotString(fmtLabel(legendExprs.at(i)))));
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

    QString source = rawMaximaGp;
    source.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    bool pastPlotCmd = false;
    out.reserve(out.size() + source.size());
    for (const QStringView rawLine : QStringView(source).tokenize(u'\n')) {
        if (pastPlotCmd) {
            if (rawLine.trimmed() != u"unset output") {
                out += rawLine;
                out += u'\n';
            }
            continue;
        }

        QString line = rawLine.toString();
        const QString trimmed = line.trimmed();
        if (kMaximaBorderCommands.contains(trimmed)
            || trimmed.startsWith(QStringLiteral("reset"))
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

            if (breeze) {
                line.replace(QStringLiteral("rgb \"#0000ff\""), QStringLiteral("rgb \"%1\"").arg(accent));
                line.replace(QStringLiteral("rgb \"#ffffff\""), QStringLiteral("rgb \"%1\"").arg(bg));
            }
            out += line + QLatin1Char('\n');
            pastPlotCmd = true;
            continue;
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
    return theme.formatSymbols ? MaximaSymbolFormatter::formatGnuplotScriptStrings(out) : out;
}

void GnuplotEngine::cancelRender(const QString &requestId)
{
    if (m_pendingRenders.remove(requestId)) {
        m_renderQueue.removeAll(requestId);
    }
    if (QProcess *process = m_activeProcesses.value(requestId)) {
        releaseRender(requestId);
        reapProcessAsync(process);
    }
}

static QRectF parseRenderedBounds(const QString &stderrText, QRectF *terminal)
{
    const QStringList fields = stderrText.section(QLatin1Char('\n'), -1).split(QLatin1Char(' '));
    if (fields.size() != 9 || fields.first() != QStringLiteral("SMAX_BOUNDS")) return {};
    double values[8];
    for (int i = 0; i < 8; ++i) {
        bool ok = false;
        values[i] = fields.at(i + 1).toDouble(&ok);
        if (!ok || !std::isfinite(values[i])) return {};
    }
    *terminal = QRectF(QPointF(values[4], values[6]), QPointF(values[5], values[7]));
    return QRectF(QPointF(values[0], values[2]), QPointF(values[1], values[3]));
}

void GnuplotEngine::renderScriptAsync(const QString &requestId,
                                      const QString &script,
                                      const QString &outputPath,
                                      bool captureBounds)
{
    cancelRender(requestId);
    if (m_executable.trimmed().isEmpty()) {
        Q_EMIT renderFinished(
            requestId,
            QString(),
            script,
            QStringLiteral("Gnuplot is not installed or not configured. Install gnuplot or set its path in Settings."));
        return;
    }

    if (!QDir::isAbsolutePath(outputPath)) {
        Q_EMIT renderFinished(requestId, {}, script, i18n("This plot uses unsupported Gnuplot commands or expressions."));
        return;
    }

    if (QFileInfo::exists(outputPath) && !QFile::remove(outputPath)) {
        Q_EMIT renderFinished(requestId, {}, script, i18n("Could not remove the previous Gnuplot output."));
        return;
    }

    if (!validateGnuplotScript(
            script, QStringLiteral("set output \"%1\"").arg(escapeGnuplotString(outputPath)))) {
        Q_EMIT renderFinished(requestId, {}, script, i18n("This plot uses unsupported Gnuplot commands or expressions."));
        return;
    }

    m_pendingRenders.insert(requestId, {script, outputPath, m_executable, m_renderTimeoutMs, captureBounds});
    m_renderQueue.enqueue(requestId);
    startNextRender();
}

void GnuplotEngine::releaseRender(const QString &requestId)
{
    m_activeProcesses.remove(requestId);
    if (!m_renderQueue.isEmpty()) {
        // A launch failure may be synchronous. Continue on the next event loop turn.
        QMetaObject::invokeMethod(this, &GnuplotEngine::startNextRender, Qt::QueuedConnection);
    }
}

void GnuplotEngine::startNextRender()
{
    constexpr int maxActiveRenders = 2;
    if (m_activeProcesses.size() >= maxActiveRenders || m_renderQueue.isEmpty()) {
        return;
    }
    const QString requestId = m_renderQueue.dequeue();
    const auto pending = m_pendingRenders.take(requestId);
    const auto &script = pending.script;
    const auto &outputPath = pending.outputPath;
    const bool captureBounds = pending.captureBounds;
    auto *proc = new QProcess(this);
    auto *timer = new QTimer(proc);
    timer->setSingleShot(true);
    m_activeProcesses.insert(requestId, proc);

    connect(timer, &QTimer::timeout, this,
            [this, proc, requestId, script]() {
                if (m_activeProcesses.value(requestId) != proc) {
                    return;
                }
                releaseRender(requestId);
                reapProcessAsync(proc);
                Q_EMIT renderFinished(
                    requestId,
                    QString(),
                    script,
                    QStringLiteral("Gnuplot timed out."));
            });

    connect(proc, &QProcess::finished, this,
            [this, proc, timer, requestId, outputPath, script, captureBounds](int exitCode, QProcess::ExitStatus status) {
                timer->stop();
                if (m_activeProcesses.value(requestId) != proc) {
                    proc->deleteLater();
                    return;
                }
                const QString errOut = QString::fromUtf8(proc->readAllStandardError()).trimmed();
                if (status != QProcess::NormalExit || exitCode != 0) {
                    releaseRender(requestId);
                    proc->deleteLater();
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
                    releaseRender(requestId);
                    proc->deleteLater();
                    Q_EMIT renderFinished(
                        requestId,
                        QString(),
                        script,
                        errOut.isEmpty()
                            ? QStringLiteral("Gnuplot did not produce an output image.")
                            : errOut);
                    return;
                }
                QRectF terminal;
                const QRectF bounds = captureBounds ? parseRenderedBounds(errOut, &terminal) : QRectF{};
                if (!terminal.isValid() || !outputPath.endsWith(QStringLiteral(".svg"))) {
                    releaseRender(requestId);
                    proc->deleteLater();
                    Q_EMIT renderFinished(requestId, outputPath, script, QString(), bounds);
                    return;
                }
                // Keep the render slot until analysis completes. Cancellation retires
                // the process and its watcher, so old traces cannot replace a new plot.
                auto *watcher = new QFutureWatcher<PlotTrace>(proc);
                connect(watcher, &QFutureWatcher<PlotTrace>::finished, this,
                        [this, watcher, proc, requestId, outputPath, script, bounds]() {
                    if (m_activeProcesses.value(requestId) != proc) return;
                    releaseRender(requestId);
                    proc->deleteLater();
                    Q_EMIT renderFinished(requestId, outputPath, script, QString(), bounds, watcher->result());
                });
                watcher->setFuture(QtConcurrent::run([outputPath, bounds, terminal]() {
                    QFile svg(outputPath);
                    if (!svg.open(QIODevice::ReadOnly) || svg.size() > 8 * 1024 * 1024) return PlotTrace{};
                    return PlotTrace::fromSvg(svg.readAll(), bounds, terminal);
                }));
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
                releaseRender(requestId);
                const QString msg = QStringLiteral("Failed to launch Gnuplot (%1): %2")
                                        .arg(proc->program(), proc->errorString());
                proc->deleteLater();
                Q_EMIT renderFinished(requestId, QString(), script, msg);
            });

    timer->start(pending.timeoutMs);
    proc->start(pending.executable, {QStringLiteral("-d")});
    if (proc->state() != QProcess::NotRunning) {
        proc->write(script.toUtf8());
        if (captureBounds) {
            // Read the actual range in the same process, without evaluating user
            // expressions twice or allowing print in user-supplied scripts.
            proc->write("\nprint sprintf(\"SMAX_BOUNDS %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g\", "
                        "GPVAL_X_MIN, GPVAL_X_MAX, GPVAL_Y_MIN, GPVAL_Y_MAX, "
                        "GPVAL_TERM_XMIN, GPVAL_TERM_XMAX, GPVAL_TERM_YMIN, GPVAL_TERM_YMAX)\n");
        }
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
    if (!QDir::isAbsolutePath(outputPath) || !validateGnuplotScript(
            script, QStringLiteral("set output \"%1\"").arg(escapeGnuplotString(outputPath)))) {
        if (errorOut) {
            *errorOut = i18n("This plot uses unsupported Gnuplot commands or expressions.");
        }
        return false;
    }
    QProcess proc;
    proc.start(m_executable, {QStringLiteral("-d")});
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
