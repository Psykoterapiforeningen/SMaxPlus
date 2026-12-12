#include "MaximaSymbolFormatter.h"

#include <QHash>
#include <QStringList>
#include <algorithm>

namespace {

bool isIdentChar(QChar ch)
{
    return ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('%');
}

const QHash<QString, QString> &maximaSymbolMap()
{
    static const QHash<QString, QString> map = {
        // Maxima built-in symbolic constants
        {QStringLiteral("%pi"), QStringLiteral("π")},
        {QStringLiteral("%e"), QStringLiteral("e")},
        {QStringLiteral("%i"), QStringLiteral("i")},
        {QStringLiteral("%phi"), QStringLiteral("φ")},
        {QStringLiteral("%gamma"), QStringLiteral("γ")},
        {QStringLiteral("inf"), QStringLiteral("∞")},
        {QStringLiteral("minf"), QStringLiteral("-∞")},
        // Lowercase Greek
        {QStringLiteral("alpha"), QStringLiteral("α")},
        {QStringLiteral("beta"), QStringLiteral("β")},
        {QStringLiteral("gamma"), QStringLiteral("γ")},
        {QStringLiteral("delta"), QStringLiteral("δ")},
        {QStringLiteral("epsilon"), QStringLiteral("ε")},
        {QStringLiteral("zeta"), QStringLiteral("ζ")},
        {QStringLiteral("eta"), QStringLiteral("η")},
        {QStringLiteral("theta"), QStringLiteral("θ")},
        {QStringLiteral("iota"), QStringLiteral("ι")},
        {QStringLiteral("kappa"), QStringLiteral("κ")},
        {QStringLiteral("lambda"), QStringLiteral("λ")},
        {QStringLiteral("mu"), QStringLiteral("μ")},
        {QStringLiteral("nu"), QStringLiteral("ν")},
        {QStringLiteral("xi"), QStringLiteral("ξ")},
        {QStringLiteral("omicron"), QStringLiteral("ο")},
        {QStringLiteral("pi"), QStringLiteral("π")},
        {QStringLiteral("rho"), QStringLiteral("ρ")},
        {QStringLiteral("sigma"), QStringLiteral("σ")},
        {QStringLiteral("tau"), QStringLiteral("τ")},
        {QStringLiteral("upsilon"), QStringLiteral("υ")},
        {QStringLiteral("phi"), QStringLiteral("φ")},
        {QStringLiteral("chi"), QStringLiteral("χ")},
        {QStringLiteral("psi"), QStringLiteral("ψ")},
        {QStringLiteral("omega"), QStringLiteral("ω")},
        // Uppercase Greek (distinct from Latin capitals, matching LatexParser)
        {QStringLiteral("Gamma"), QStringLiteral("Γ")},
        {QStringLiteral("Delta"), QStringLiteral("Δ")},
        {QStringLiteral("Theta"), QStringLiteral("Θ")},
        {QStringLiteral("Lambda"), QStringLiteral("Λ")},
        {QStringLiteral("Xi"), QStringLiteral("Ξ")},
        {QStringLiteral("Pi"), QStringLiteral("Π")},
        {QStringLiteral("Sigma"), QStringLiteral("Σ")},
        {QStringLiteral("Upsilon"), QStringLiteral("Υ")},
        {QStringLiteral("Phi"), QStringLiteral("Φ")},
        {QStringLiteral("Psi"), QStringLiteral("Ψ")},
        {QStringLiteral("Omega"), QStringLiteral("Ω")},
    };
    return map;
}

QString formatTextImpl(const QString &text, bool preserveColumnWidth)
{
    if (text.isEmpty()) {
        return text;
    }

    const auto &symMap = maximaSymbolMap();
    const int n = text.size();
    QString out;
    out.reserve(n);

    int i = 0;
    while (i < n) {
        const QChar ch = text.at(i);
        const bool canStart = (ch == QLatin1Char('%') && i + 1 < n && text.at(i + 1).isLetter())
                              || ch.isLetter();
        if (canStart && (i == 0 || !isIdentChar(text.at(i - 1)))) {
            int end = i + 1;
            while (end < n && isIdentChar(text.at(end))) {
                ++end;
            }
            const QString token = text.mid(i, end - i);
            auto it = symMap.constFind(token);
            if (it != symMap.constEnd()) {
                // Avoid replacing function calls like gamma(x) or beta(a, b),
                // while still allowing parenthetical labels like "theta (%pi)".
                const bool isFuncCall = !token.startsWith(QLatin1Char('%'))
                                        && end < n && text.at(end) == QLatin1Char('(');
                if (!isFuncCall) {
                    const QString &rep = it.value();
                    int marksEnd = end;
                    while (marksEnd < n && text.at(marksEnd).isMark()) {
                        ++marksEnd;
                    }
                    if (preserveColumnWidth && rep.size() < token.size()) {
                        const int diff = token.size() - rep.size();
                        const int leftPad = diff / 2;
                        const int rightPad = diff - leftPad;
                        out.append(QString(leftPad, QLatin1Char(' ')));
                        out.append(rep);
                        out.append(QStringView(text).mid(end, marksEnd - end));
                        out.append(QString(rightPad, QLatin1Char(' ')));
                    } else {
                        out.append(rep);
                        out.append(QStringView(text).mid(end, marksEnd - end));
                    }
                    i = marksEnd;
                    continue;
                }
            }
            out.append(token);
            i = end;
            continue;
        }
        out.append(ch);
        ++i;
    }

    return out;
}

bool isGnuplotLabelDirective(QStringView word)
{
    return word == u"title" || word == u"xlabel" || word == u"ylabel" || word == u"zlabel"
           || word == u"x2label" || word == u"y2label" || word == u"cblabel";
}

qsizetype continuationLength(QStringView script, qsizetype i)
{
    if (script.mid(i, 2) == u"\\\n") {
        return 2;
    }
    return script.mid(i, 3) == u"\\\r\n" ? 3 : 0;
}

qsizetype quotedEscapeLength(QStringView script, qsizetype i, QChar quote)
{
    if (const qsizetype continuation = continuationLength(script, i)) {
        return continuation;
    }
    if (quote == u'\'' && script.mid(i, 2) == u"''") {
        return 2;
    }
    if (quote == u'"' && script.at(i) == u'\\' && i + 1 < script.size()) {
        // Gnuplot also accepts up to three octal digits after a backslash.
        qsizetype end = i + 1;
        while (end < script.size() && end <= i + 3 && script.at(end) >= u'0' && script.at(end) <= u'7') {
            ++end;
        }
        return qMax(qsizetype(2), end - i);
    }
    return 0;
}

qsizetype appendGnuplotString(QString &out, QStringView script, qsizetype start, bool format)
{
    const QChar quote = script.at(start);
    QString formatted;
    qsizetype textStart = start + 1;
    qsizetype i = textStart;
    while (i < script.size()) {
        const qsizetype escape = quotedEscapeLength(script, i, quote);
        if (escape) {
            if (format) {
                formatted += formatTextImpl(script.mid(textStart, i - textStart).toString(), false);
                formatted += script.mid(i, escape);
            }
            i += escape;
            textStart = i;
        } else if (script.at(i) == quote) {
            if (format) {
                out += quote;
                out += formatted;
                out += formatTextImpl(script.mid(textStart, i - textStart).toString(), false);
                out += quote;
            } else {
                out += script.mid(start, i - start + 1);
            }
            return i + 1;
        } else if (script.at(i) == u'\n') {
            break;
        } else {
            ++i;
        }
    }
    out += script.mid(start, i - start);
    return i;
}

} // namespace

QString MaximaSymbolFormatter::formatInline(const QString &text)
{
    return formatTextImpl(text, false);
}

QString MaximaSymbolFormatter::format2DText(const QString &text)
{
    if (text.isEmpty()) {
        return text;
    }
    if (!text.contains(QLatin1Char('\n'))) {
        return formatTextImpl(text, false);
    }

    QStringList lines = text.split(QLatin1Char('\n'));
    for (QString &line : lines) {
        line = formatTextImpl(line, true);
        while (line.endsWith(QLatin1Char(' '))) {
            line.chop(1);
        }
    }
    return lines.join(QLatin1Char('\n'));
}

QString MaximaSymbolFormatter::formatGnuplotLineStrings(const QString &line)
{
    return formatGnuplotScriptStrings(line);
}

QString MaximaSymbolFormatter::formatGnuplotScriptStrings(const QString &script)
{
    // Inline plot data can dwarf the commands. Only quoted strings need formatting.
    const qsizetype lastQuote = std::max(script.lastIndexOf(u'"'), script.lastIndexOf(u'\''));
    if (lastQuote < 0) {
        return script;
    }
    QString out;
    out.reserve(script.size());
    QStringView firstWord;
    QStringView secondWord;
    QStringView lastWord;
    bool expectCommand = true;
    bool expectSetDirective = false;
    bool expectLabel = false;
    bool allowLabelTag = false;
    int depth = 0;
    qsizetype i = 0;
    while (i <= lastQuote) {
        const QChar ch = script.at(i);
        if (const qsizetype continuation = continuationLength(script, i)) {
            out += QStringView(script).mid(i, continuation);
            i += continuation;
            continue;
        }
        if (ch == u'#') {
            const qsizetype end = script.indexOf(u'\n', i);
            out += QStringView(script).mid(i, end < 0 ? -1 : end - i);
            i = end < 0 ? script.size() : end;
            continue;
        }
        if (ch == u'\n' || (ch == u';' && depth == 0)) {
            expectCommand = true;
            expectSetDirective = false;
            expectLabel = false;
            allowLabelTag = false;
            depth = 0;
            firstWord = secondWord = lastWord = {};
        } else if (ch == u'"' || ch == u'\'') {
            i = appendGnuplotString(out, script, i, depth == 0 && expectLabel);
            expectCommand = expectSetDirective = expectLabel = allowLabelTag = false;
            lastWord = {};
            continue;
        } else if (ch.isLetterOrNumber() || ch == u'_') {
            const qsizetype start = i++;
            while (i < script.size() && (script.at(i).isLetterOrNumber() || script.at(i) == u'_')) {
                ++i;
            }
            const auto word = QStringView(script).mid(start, i - start);
            if (expectCommand) {
                firstWord = word;
                expectSetDirective = word == u"set";
            } else if (expectSetDirective) {
                secondWord = word;
                expectSetDirective = false;
                allowLabelTag = word == u"label";
                expectLabel = allowLabelTag || isGnuplotLabelDirective(word);
            } else if (allowLabelTag && ch.isDigit()) {
                allowLabelTag = false;
            } else {
                allowLabelTag = false;
                expectLabel = depth == 0 && word == u"title"
                              && ((firstWord == u"set" && secondWord == u"key")
                                  || ((firstWord == u"plot" || firstWord == u"splot" || firstWord == u"replot")
                                      && lastWord != firstWord && lastWord != u"with"));
            }
            expectCommand = false;
            lastWord = word;
            out += word;
            continue;
        } else if (!ch.isSpace()) {
            expectCommand = expectSetDirective = expectLabel = allowLabelTag = false;
            lastWord = {};
            if (ch == u'(' || ch == u'[' || ch == u'{') {
                ++depth;
            } else if ((ch == u')' || ch == u']' || ch == u'}') && depth > 0) {
                --depth;
            }
        }
        out += ch;
        ++i;
    }
    out += QStringView(script).sliced(i);
    return out;
}
