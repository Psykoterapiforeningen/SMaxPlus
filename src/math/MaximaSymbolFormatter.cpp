#include "MaximaSymbolFormatter.h"

#include <QHash>
#include <QStringList>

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
                    if (preserveColumnWidth && rep.size() < token.size()) {
                        const int diff = token.size() - rep.size();
                        const int leftPad = diff / 2;
                        const int rightPad = diff - leftPad;
                        out.append(QString(leftPad, QLatin1Char(' ')));
                        out.append(rep);
                        out.append(QString(rightPad, QLatin1Char(' ')));
                    } else {
                        out.append(rep);
                    }
                    i = end;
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

bool shouldSkipGnuplotDirective(const QString &trimmedLine)
{
    return trimmedLine.startsWith(QStringLiteral("set output"))
           || trimmedLine.startsWith(QStringLiteral("set term "))
           || trimmedLine.startsWith(QStringLiteral("set terminal "))
           || trimmedLine.startsWith(QStringLiteral("set format"))
           || trimmedLine.startsWith(QStringLiteral("set loadpath"))
           || trimmedLine.startsWith(QStringLiteral("set fontpath"))
           || trimmedLine.startsWith(QStringLiteral("load "))
           || trimmedLine.startsWith(QStringLiteral("save "))
           || trimmedLine.startsWith(QStringLiteral("cd "));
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
    const QString trimmed = line.trimmed();
    if (trimmed.isEmpty() || trimmed.startsWith(QLatin1Char('#')) || shouldSkipGnuplotDirective(trimmed)) {
        return line;
    }

    QString out;
    out.reserve(line.size());
    const int n = line.size();
    int i = 0;
    while (i < n) {
        const QChar ch = line.at(i);
        if (ch == QLatin1Char('#')) {
            // Rest of line is a Gnuplot comment
            out.append(line.mid(i));
            break;
        }
        if (ch == QLatin1Char('"') || ch == QLatin1Char('\'')) {
            const QChar quote = ch;
            out.append(quote);
            ++i;
            QString content;
            while (i < n) {
                const QChar c = line.at(i);
                if (quote == QLatin1Char('"') && c == QLatin1Char('\\') && i + 1 < n) {
                    content.append(c);
                    content.append(line.at(i + 1));
                    i += 2;
                    continue;
                }
                if (c == quote) {
                    if (quote == QLatin1Char('\'') && i + 1 < n && line.at(i + 1) == QLatin1Char('\'')) {
                        // Doubled single-quote escape inside single-quoted string
                        content.append(QStringLiteral("''"));
                        i += 2;
                        continue;
                    }
                    ++i;
                    break;
                }
                content.append(c);
                ++i;
            }
            out.append(formatInline(content));
            out.append(quote);
            continue;
        }
        out.append(ch);
        ++i;
    }
    return out;
}

QString MaximaSymbolFormatter::formatGnuplotScriptStrings(const QString &script)
{
    if (script.isEmpty()) {
        return script;
    }
    QStringList lines = script.split(QLatin1Char('\n'));
    for (QString &line : lines) {
        line = formatGnuplotLineStrings(line);
    }
    return lines.join(QLatin1Char('\n'));
}
