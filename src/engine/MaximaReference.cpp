#include "MaximaReference.h"
#include "MaximaSession.h"
#include "ProcessReaper.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTimer>
#include <algorithm>
#include <utility>

namespace {

constexpr auto reapProcessAsync = ProcessReaper::reapAsync;
inline void reapProcessSync(QProcess *proc, int timeoutMs = 500) { ProcessReaper::reapSync(proc, timeoutMs); }

inline bool isAllAscii(QStringView s) noexcept
{
    for (const QChar ch : s) {
        if (ch.unicode() >= 128) {
            return false;
        }
    }
    return true;
}

inline char16_t asciiLower(char16_t c) noexcept
{
    return (c >= u'A' && c <= u'Z') ? static_cast<char16_t>(c + (u'a' - u'A')) : c;
}

inline int compareCaseInsensitiveFast(QStringView a, QStringView b)
{
    const qsizetype minLen = std::min(a.size(), b.size());
    for (qsizetype i = 0; i < minLen; ++i) {
        const char16_t ca = a.at(i).unicode();
        const char16_t cb = b.at(i).unicode();
        if (ca >= 128 || cb >= 128) {
            return a.compare(b, Qt::CaseInsensitive);
        }
        const char16_t la = asciiLower(ca);
        const char16_t lb = asciiLower(cb);
        if (la != lb) {
            return la < lb ? -1 : 1;
        }
    }
    if (a.size() == b.size()) {
        return 0;
    }
    return a.size() < b.size() ? -1 : 1;
}

inline bool startsWithCaseInsensitiveFast(QStringView s, QStringView lowerPrefix, bool prefixIsAscii)
{
    const qsizetype pLen = lowerPrefix.size();
    if (s.size() < pLen) {
        return false;
    }
    if (!prefixIsAscii) {
        return s.startsWith(lowerPrefix, Qt::CaseInsensitive);
    }
    for (qsizetype i = 0; i < pLen; ++i) {
        const char16_t c = s.at(i).unicode();
        if (c >= 128) {
            return s.startsWith(lowerPrefix, Qt::CaseInsensitive);
        }
        if (asciiLower(c) != lowerPrefix.at(i).unicode()) {
            return false;
        }
    }
    return true;
}

inline bool containsCaseInsensitiveFast(QStringView s, QStringView lowerNeedle, bool needleIsAscii)
{
    const qsizetype nLen = lowerNeedle.size();
    if (nLen == 0) {
        return true;
    }
    if (s.size() < nLen) {
        return false;
    }
    if (!needleIsAscii) {
        return s.contains(lowerNeedle, Qt::CaseInsensitive);
    }
    const char16_t first = lowerNeedle.at(0).unicode();
    const qsizetype lastStart = s.size() - nLen;
    for (qsizetype i = 0; i <= lastStart; ++i) {
        const char16_t c0 = s.at(i).unicode();
        if (c0 >= 128) {
            return s.contains(lowerNeedle, Qt::CaseInsensitive);
        }
        if (asciiLower(c0) != first) {
            continue;
        }
        bool match = true;
        for (qsizetype j = 1; j < nLen; ++j) {
            const char16_t cj = s.at(i + j).unicode();
            if (cj >= 128) {
                return s.contains(lowerNeedle, Qt::CaseInsensitive);
            }
            if (asciiLower(cj) != lowerNeedle.at(j).unicode()) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

bool readSymbolCache(const QString &cachePath, const QString &expectedHeader, QStringList *outSymbols)
{
    if (expectedHeader.isEmpty() || !outSymbols) {
        return false;
    }
    QFile file(cachePath);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QByteArray headerLine = file.readLine(4096).trimmed();
    if (QString::fromUtf8(headerLine) != expectedHeader) {
        return false;
    }
    QStringList symbols;
    while (!file.atEnd()) {
        const QByteArray line = file.readLine(1024).trimmed();
        if (!line.isEmpty()) {
            symbols.append(QString::fromUtf8(line));
        }
    }
    if (symbols.isEmpty()) {
        return false;
    }
    *outSymbols = std::move(symbols);
    return true;
}

void writeSymbolCache(const QString &cachePath, const QString &header, const QStringList &symbols)
{
    if (cachePath.isEmpty() || header.isEmpty() || symbols.isEmpty()) {
        return;
    }
    const QFileInfo fi(cachePath);
    QDir().mkpath(fi.path());
    QSaveFile file(cachePath);
    if (!file.open(QIODevice::WriteOnly)) {
        return;
    }
    file.write(header.toUtf8());
    file.write("\n", 1);
    for (const QString &sym : symbols) {
        file.write(sym.toUtf8());
        file.write("\n", 1);
    }
    file.commit();
}

// Keep the weakest retained match at the front once the caller's limit is
// reached. A common prefix can match thousands of symbols on every keystroke.
template<typename T, typename Less>
void appendRanked(QVector<T> &entries, T entry, int limit, Less better)
{
    if (limit <= 0 || entries.size() < limit) {
        entries.append(std::move(entry));
        if (entries.size() == limit) {
            std::make_heap(entries.begin(), entries.end(), better);
        }
    } else if (better(entry, entries.constFirst())) {
        std::pop_heap(entries.begin(), entries.end(), better);
        entries.last() = std::move(entry);
        std::push_heap(entries.begin(), entries.end(), better);
    }
}

inline bool stepStringOrComment(const QString &text, int pos, int &i, bool &inString, int &commentDepth)
{
    const QChar ch = text.at(i);
    const QChar next = (i + 1 < pos) ? text.at(i + 1) : QChar();
    if (commentDepth > 0) {
        if (ch == QLatin1Char('/') && next == QLatin1Char('*')) { ++commentDepth; ++i; }
        else if (ch == QLatin1Char('*') && next == QLatin1Char('/')) { --commentDepth; ++i; }
        return true;
    }
    if (inString) {
        if (ch == QLatin1Char('\\') && i + 1 < pos) ++i;
        else if (ch == QLatin1Char('"')) inString = false;
        return true;
    }
    if (ch == QLatin1Char('/') && next == QLatin1Char('*')) { commentDepth = 1; ++i; return true; }
    if (ch == QLatin1Char('"')) { inString = true; return true; }
    return false;
}

QVariantMap makeSearchItem(const QString &name, const QString &kind, const QString &category,
                           const QString &signature, const QString &summary, const QString &source)
{
    return {
        {QStringLiteral("name"), name},
        {QStringLiteral("kind"), kind},
        {QStringLiteral("category"), category},
        {QStringLiteral("signature"), signature},
        {QStringLiteral("summary"), summary},
        {QStringLiteral("source"), source},
    };
}

QVariantMap makeLookupResult(bool curated, const QString &name, const QString &kind, const QString &category,
                             const QStringList &signatures, const QStringList &params,
                             const QString &summary, const QString &details,
                             const QStringList &examples, const QStringList &seeAlso, const QString &source)
{
    return {
        {QStringLiteral("found"), true},
        {QStringLiteral("curated"), curated},
        {QStringLiteral("name"), name},
        {QStringLiteral("kind"), kind},
        {QStringLiteral("category"), category},
        {QStringLiteral("signatures"), signatures},
        {QStringLiteral("params"), params},
        {QStringLiteral("summary"), summary},
        {QStringLiteral("details"), details},
        {QStringLiteral("examples"), examples},
        {QStringLiteral("seeAlso"), seeAlso},
        {QStringLiteral("source"), source},
    };
}

} // namespace

MaximaReference::MaximaReference(QObject *parent)
    : QObject(parent)
{
    m_executable = QStandardPaths::findExecutable(QStringLiteral("maxima"));
    initCatalog();
}

MaximaReference::~MaximaReference()
{
    QProcess *manualProc = m_manualProcess;
    m_manualProcess = nullptr;
    reapProcessSync(manualProc);

    QProcess *indexProc = m_indexProcess;
    m_indexProcess = nullptr;
    reapProcessSync(indexProc);

    const auto children = findChildren<QProcess *>();
    for (QProcess *proc : children) {
        reapProcessSync(proc);
    }
}

void MaximaReference::setMaximaExecutable(const QString &path)
{
    if (m_executable == path) {
        return;
    }
    m_executable = path;
    m_manualCache.clear();

    if (m_manualProcess) {
        QProcess *prev = m_manualProcess;
        m_manualProcess = nullptr;
        reapProcessAsync(prev);
        if (m_manualLoading) {
            m_manualLoading = false;
            Q_EMIT manualStateChanged();
        }
    }

    if (m_indexProcess) {
        QProcess *prev = m_indexProcess;
        m_indexProcess = nullptr;
        reapProcessAsync(prev);
    }

    const bool hadSymbols = !m_indexedSymbols.isEmpty();
    m_indexedSymbols.clear();
    if (hadSymbols) {
        Q_EMIT indexedSymbolsChanged();
    }

    if (!m_executable.trimmed().isEmpty()) {
        refreshSymbolIndex();
    }
}

QStringList MaximaReference::categories() const
{
    return {
        QStringLiteral("All"),
        QStringLiteral("Session"),
        QStringLiteral("Calculus"),
        QStringLiteral("Algebra"),
        QStringLiteral("Simplification"),
        QStringLiteral("Matrices"),
        QStringLiteral("Functions"),
        QStringLiteral("Plotting"),
        QStringLiteral("Programming"),
        QStringLiteral("Constants"),
    };
}

bool MaximaReference::isIdentChar(QChar ch)
{
    return ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('%');
}

bool MaximaReference::isIdentStart(QChar ch)
{
    return ch.isLetter() || ch == QLatin1Char('_') || ch == QLatin1Char('%');
}

MaximaToken MaximaReference::extractTokenAtCursor(const QString &text, int cursorPos)
{
    MaximaToken tok;
    const int n = text.size();
    const int pos = std::clamp(cursorPos, 0, n);

    // Scan from beginning up to pos to determine if cursor is inside a string or /* */ comment
    bool inString = false;
    int commentDepth = 0;
    for (int i = 0; i < pos; ++i) {
        stepStringOrComment(text, pos, i, inString, commentDepth);
    }

    tok.inStringOrComment = inString || commentDepth > 0;

    int start = pos;
    while (start > 0 && isIdentChar(text.at(start - 1))) {
        --start;
    }
    int end = pos;
    while (end < n && isIdentChar(text.at(end))) {
        ++end;
    }

    // Do not treat numeric literals (e.g. "123") as identifiers
    if (start < end && !isIdentStart(text.at(start))) {
        start = pos;
        end = pos;
    }

    tok.startPos = start;
    tok.endPos = pos; // Replacement stops at cursor unless fullWord is inspected
    tok.prefix = text.mid(start, pos - start);
    tok.fullWord = text.mid(start, end - start);
    tok.nextCharIsIdent = (pos < n) && isIdentChar(text.at(pos));
    tok.nextCharIsOpenParen = (pos < n) && (text.at(pos) == QLatin1Char('('));

    // Check whether the remainder of the current visual/logical line contains any non-whitespace
    bool restEmpty = true;
    for (int i = pos; i < n; ++i) {
        const QChar ch = text.at(i);
        if (ch == QLatin1Char('\n') || ch == QLatin1Char('\r')) {
            break;
        }
        if (!ch.isSpace()) {
            restEmpty = false;
            break;
        }
    }
    tok.restOfLineEmpty = restEmpty;
    return tok;
}

MaximaHelpQuery MaximaReference::parseHelpQuery(const QString &input)
{
    MaximaHelpQuery q;
    QString trimmed = input.trimmed();
    while (trimmed.endsWith(QLatin1Char(';')) || trimmed.endsWith(QLatin1Char('$'))) {
        trimmed.chop(1);
        trimmed = trimmed.trimmed();
    }
    if (trimmed.startsWith(QStringLiteral("??"))) {
        q.isHelpQuery = true;
        q.exact = false;
        q.topic = trimmed.mid(2).trimmed();
    } else if (trimmed.startsWith(QLatin1Char('?'))) {
        q.isHelpQuery = true;
        q.exact = true;
        q.topic = trimmed.mid(1).trimmed();
    }
    // Strip optional quotes around topic
    if (q.topic.size() >= 2 && q.topic.startsWith(QLatin1Char('"')) && q.topic.endsWith(QLatin1Char('"'))) {
        q.topic = q.topic.mid(1, q.topic.size() - 2).trimmed();
    }
    return q;
}

void MaximaReference::parseUserFunctionSpec(const QString &rawName, QString *outBaseName, QStringList *outParams)
{
    const QString trimmed = rawName.trimmed();
    const int openParen = trimmed.indexOf(QLatin1Char('('));
    const int closeParen = trimmed.lastIndexOf(QLatin1Char(')'));
    if (openParen > 0) {
        if (outBaseName) {
            *outBaseName = trimmed.left(openParen).trimmed();
        }
        if (outParams) {
            outParams->clear();
            if (closeParen > openParen) {
                const QString inner = trimmed.mid(openParen + 1, closeParen - openParen - 1).trimmed();
                if (!inner.isEmpty()) {
                    const QStringList parts = inner.split(QLatin1Char(','), Qt::SkipEmptyParts);
                    for (const QString &p : parts) {
                        outParams->append(p.trimmed());
                    }
                }
            }
        }
    } else {
        if (outBaseName) {
            *outBaseName = trimmed;
        }
        if (outParams) {
            outParams->clear();
        }
    }
}

QString MaximaReference::cleanDescribeOutput(const QString &rawStdout, const QString &topic)
{
    QString text = rawStdout;
    text.replace(QLatin1Char('\r'), QString());
    QStringList lines = text.split(QLatin1Char('\n'));

    auto stripLeadingNoise = [&lines]() {
        while (!lines.isEmpty()) {
            const QString t = lines.first().trimmed();
            if (t.isEmpty() || t.startsWith(QStringLiteral(";;;")) || t.startsWith(QStringLiteral("describe("))
                || t.startsWith(QStringLiteral(":lisp")) || t.startsWith(QStringLiteral("batch(\""))) {
                lines.removeFirst();
            } else {
                break;
            }
        }
    };

    // Strip Lisp loader diagnostics, echoed batch command line, or leading blank lines (preserving indentation of content lines)
    stripLeadingNoise();

    // If Maxima printed a leading interactive disambiguation menu ("0: diff ... Enter space-separated numbers..."),
    // drop everything up to and including the prompt line. Restrict this strictly to a leading numbered menu so
    // manual entries that quote "Enter space-separated numbers" inside examples (e.g. `describe`) are not truncated.
    static const QRegularExpression menuItemRe(QStringLiteral("^\\s*\\d+:\\s+"));
    int promptIdx = -1;
    bool sawMenuItem = false;
    for (int i = 0; i < lines.size(); ++i) {
        const QString &line = lines.at(i);
        const QString t = line.trimmed();
        if (t.isEmpty()) {
            continue;
        }
        if (menuItemRe.match(line).hasMatch()) {
            sawMenuItem = true;
            continue;
        }
        if (sawMenuItem && t.startsWith(QStringLiteral("Enter space-separated numbers"), Qt::CaseInsensitive)) {
            promptIdx = i;
            break;
        }
        if (sawMenuItem && line.startsWith(QStringLiteral("  ")) && !t.startsWith(QStringLiteral("-- "))) {
            // Wrapped continuation line of a long numbered menu entry
            continue;
        }
        break;
    }
    if (promptIdx >= 0) {
        lines = lines.mid(promptIdx + 1);
        stripLeadingNoise();
    }

    // Strip Maxima's trailing return value `true` / `false` / `done` / `T` / `NIL` and blank lines
    while (!lines.isEmpty()) {
        const QString t = lines.last().trimmed();
        if (t.isEmpty() || t == QStringLiteral("true") || t == QStringLiteral("false") || t == QStringLiteral("done")
            || t == QStringLiteral("T") || t == QStringLiteral("NIL")) {
            lines.removeLast();
        } else {
            break;
        }
    }

    // Drop trailing Lisp EOF diagnostics if any occurred
    for (int i = 0; i < lines.size(); ++i) {
        if (lines.at(i).startsWith(QStringLiteral("Maxima encountered a Lisp error"))) {
            lines = lines.mid(0, i);
            break;
        }
    }
    while (!lines.isEmpty() && lines.last().trimmed().isEmpty()) {
        lines.removeLast();
    }

    const QString joined = lines.join(QLatin1Char('\n'));
    if (joined.trimmed().isEmpty()
        || joined.contains(QStringLiteral("No exact match found for topic"), Qt::CaseInsensitive)
        || joined.contains(QStringLiteral("unable to find documentation"), Qt::CaseInsensitive)) {
        return {};
    }
    Q_UNUSED(topic);
    return joined;
}

QVariantList MaximaReference::parseManualBlocks(const QString &cleanedText)
{
    QVariantList blocks;
    if (cleanedText.trimmed().isEmpty()) {
        return blocks;
    }

    auto leadingSpaces = [](const QString &line) -> int {
        int n = 0;
        while (n < line.size() && line.at(n) == QLatin1Char(' ')) {
            ++n;
        }
        return n;
    };

    auto isHeadingLine = [](const QString &line) -> bool {
        const QString t = line.trimmed();
        return t.startsWith(QStringLiteral("-- ")) && t.contains(QLatin1Char(':'));
    };

    auto formatInlineRichText = [](const QString &plain) -> QString {
        QString s = plain.toHtmlEscaped();
        // Format Maxima Texinfo curly quotes ‘...’ as inline monospace code
        static const QRegularExpression curlyQuoteRe(QStringLiteral("\u2018([^\u2019]+)\u2019"));
        s.replace(curlyQuoteRe, QStringLiteral("<code>\\1</code>"));
        // Format ASCII Texinfo quotes `...' as inline monospace code
        static const QRegularExpression asciiQuoteRe(QStringLiteral("`([^']+)'"));
        s.replace(asciiQuoteRe, QStringLiteral("<code>\\1</code>"));
        // Format <param> placeholders as italic
        static const QRegularExpression paramRe(QStringLiteral("&lt;([A-Za-z0-9_]+)&gt;"));
        s.replace(paramRe, QStringLiteral("<i>&lt;\\1&gt;</i>"));
        // Clean up Texinfo cross-reference syntax `*note topic::`
        static const QRegularExpression noteRe(QStringLiteral("\\*note\\s+([^:]+)::?"));
        s.replace(noteRe, QStringLiteral("<b>\\1</b>"));
        return s;
    };

    auto stripCommonIndent = [&](QStringList lines) -> QString {
        int minIndent = 10000;
        for (const QString &l : lines) {
            if (!l.trimmed().isEmpty()) {
                minIndent = qMin(minIndent, leadingSpaces(l));
            }
        }
        if (minIndent > 0 && minIndent < 10000) {
            for (QString &l : lines) {
                if (l.size() >= minIndent) {
                    l.remove(0, minIndent);
                }
            }
        }
        return lines.join(QLatin1Char('\n'));
    };

    const QStringList lines = cleanedText.split(QLatin1Char('\n'));
    int i = 0;
    bool inExamples = false;

    while (i < lines.size()) {
        const int startIndex = i;
        const QString &line = lines.at(i);
        const QString trimmed = line.trimmed();
        if (trimmed.isEmpty()) {
            ++i;
            continue;
        }

        // 1. Section heading (" -- Function: diff", " -- Option variable: ...")
        if (isHeadingLine(line)) {
            inExamples = false;
            QVariantMap blk;
            blk.insert(QStringLiteral("type"), QStringLiteral("heading"));
            blk.insert(QStringLiteral("text"), trimmed.mid(3).trimmed());
            blocks.append(blk);
            ++i;

            // Collect immediate signature lines (indented >= 8 spaces directly after heading)
            QStringList sigLines;
            while (i < lines.size()) {
                const QString &sl = lines.at(i);
                if (sl.trimmed().isEmpty()) {
                    break;
                }
                if (leadingSpaces(sl) >= 8 && !isHeadingLine(sl)) {
                    sigLines.append(sl.trimmed());
                    ++i;
                } else {
                    break;
                }
            }
            if (!sigLines.isEmpty()) {
                QVariantMap sigBlk;
                sigBlk.insert(QStringLiteral("type"), QStringLiteral("signature"));
                sigBlk.insert(QStringLiteral("text"), sigLines.join(QLatin1Char('\n')));
                blocks.append(sigBlk);
            }
            continue;
        }

        const int indent = leadingSpaces(line);
        const bool isCodeStart = (indent >= 8)
                                 || trimmed.startsWith(QStringLiteral("(%i"))
                                 || trimmed.startsWith(QStringLiteral("(%o"))
                                 || (inExamples && indent >= 6);

        // 2. Preformatted code / 2D ASCII math example block
        if (isCodeStart) {
            const int minCodeIndent = inExamples ? 6 : 7;
            const int lookaheadCodeIndent = inExamples ? 6 : 8;
            QStringList codeLines;
            while (i < lines.size()) {
                const QString &cl = lines.at(i);
                const QString ct = cl.trimmed();
                if (isHeadingLine(cl)) {
                    break;
                }
                if (ct.isEmpty()) {
                    // Keep blank line inside code block only if next non-empty line is also code
                    int look = i + 1;
                    while (look < lines.size() && lines.at(look).trimmed().isEmpty()) {
                        ++look;
                    }
                    if (look < lines.size() && !isHeadingLine(lines.at(look))
                        && (leadingSpaces(lines.at(look)) >= lookaheadCodeIndent
                            || lines.at(look).trimmed().startsWith(QStringLiteral("(%i"))
                            || lines.at(look).trimmed().startsWith(QStringLiteral("(%o")))) {
                        codeLines.append(QString());
                        ++i;
                        continue;
                    }
                    break;
                }
                if (leadingSpaces(cl) < minCodeIndent
                    && !ct.startsWith(QStringLiteral("(%i"))
                    && !ct.startsWith(QStringLiteral("(%o"))) {
                    break;
                }
                codeLines.append(cl);
                ++i;
            }
            while (!codeLines.isEmpty() && codeLines.last().trimmed().isEmpty()) {
                codeLines.removeLast();
            }
            if (!codeLines.isEmpty()) {
                QVariantMap codeBlk;
                codeBlk.insert(QStringLiteral("type"), QStringLiteral("code"));
                codeBlk.insert(QStringLiteral("text"), stripCommonIndent(codeLines));
                blocks.append(codeBlk);
            }
            if (i == startIndex) {
                ++i;
            }
            continue;
        }

        // 3. Reflowed prose paragraph
        QStringList paraLines;
        while (i < lines.size()) {
            const QString &pl = lines.at(i);
            const QString pt = pl.trimmed();
            if (pt.isEmpty() || isHeadingLine(pl) || leadingSpaces(pl) >= 8
                || pt.startsWith(QStringLiteral("(%i")) || pt.startsWith(QStringLiteral("(%o"))) {
                break;
            }
            paraLines.append(pt);
            ++i;
        }
        if (!paraLines.isEmpty()) {
            const QString joinedPara = paraLines.join(QLatin1Char(' '));
            if (joinedPara.compare(QStringLiteral("Examples:"), Qt::CaseInsensitive) == 0
                || joinedPara.compare(QStringLiteral("Example:"), Qt::CaseInsensitive) == 0) {
                inExamples = true;
            } else {
                inExamples = false;
            }
            QVariantMap pBlk;
            pBlk.insert(QStringLiteral("type"), QStringLiteral("paragraph"));
            pBlk.insert(QStringLiteral("text"), formatInlineRichText(joinedPara));
            blocks.append(pBlk);
        }
        if (i == startIndex) {
            ++i;
        }
    }

    return blocks;
}

QStringList MaximaReference::parseAproposOutput(const QString &rawStdout)
{
    QString text = rawStdout;
    text.replace(QLatin1Char('\r'), QString());
    const int openBracket = text.indexOf(QLatin1Char('['));
    const int closeBracket = text.lastIndexOf(QLatin1Char(']'));
    if (openBracket < 0 || closeBracket <= openBracket) {
        return {};
    }

    const QString inside = text.mid(openBracket + 1, closeBracket - openBracket - 1);
    const QStringList rawItems = inside.split(QLatin1Char(','), Qt::SkipEmptyParts);

    QSet<QString> seen;
    QStringList result;
    result.reserve(rawItems.size());
    for (QString item : rawItems) {
        item = item.trimmed();
        // Skip internal Lisp/Maxima symbols, operator strings, or empty items
        if (item.isEmpty()
            || item.startsWith(QStringLiteral("__smax_"))
            || item.startsWith(QLatin1Char('?'))
            || item.contains(QLatin1Char(' '))
            || item.contains(QLatin1Char('"'))
            || !isIdentStart(item.at(0))) {
            continue;
        }
        bool valid = true;
        for (const QChar ch : item) {
            if (!isIdentChar(ch)) {
                valid = false;
                break;
            }
        }
        if (!valid) {
            continue;
        }
        if (!seen.contains(item)) {
            seen.insert(item);
            result.append(item);
        }
    }
    std::sort(result.begin(), result.end(), [](const QString &a, const QString &b) {
        const int cmp = a.compare(b, Qt::CaseInsensitive);
        return cmp != 0 ? cmp < 0 : a < b;
    });
    return result;
}

QVariantMap MaximaReference::buildInsertionPayload(const CompletionCandidate &cand,
                                                   const MaximaToken &tok,
                                                   const QString &insertMode)
{
    QVariantMap out;
    out.insert(QStringLiteral("name"), cand.name);
    out.insert(QStringLiteral("kind"), cand.kind);
    out.insert(QStringLiteral("category"), cand.category);
    out.insert(QStringLiteral("signature"), cand.signature);
    out.insert(QStringLiteral("params"), cand.params);
    out.insert(QStringLiteral("summary"), cand.summary);
    out.insert(QStringLiteral("source"), cand.source);
    out.insert(QStringLiteral("replaceStart"), tok.startPos);
    out.insert(QStringLiteral("replaceEnd"), tok.endPos);
    out.insert(QStringLiteral("restOfLineEmpty"), tok.restOfLineEmpty);

    const bool isFunction = (cand.kind == QStringLiteral("function"));
    const bool appendParens = isFunction && !tok.nextCharIsOpenParen && (insertMode != QStringLiteral("name"));

    QString replacement = cand.name;
    int cursorOffset = cand.name.size();
    int selectionStart = -1;
    int selectionLength = 0;

    if (appendParens) {
        if (insertMode == QStringLiteral("params") && !cand.params.isEmpty()) {
            const QString paramList = cand.params.join(QStringLiteral(", "));
            replacement = cand.name + QLatin1Char('(') + paramList + QLatin1Char(')');
            selectionStart = cand.name.size() + 1;
            selectionLength = cand.params.first().size();
            cursorOffset = selectionStart + selectionLength;
        } else {
            replacement = cand.name + QStringLiteral("()");
            cursorOffset = cand.name.size() + 1;
        }
    }

    QString ghostSuffix;
    if (replacement.startsWith(tok.prefix, Qt::CaseInsensitive)) {
        ghostSuffix = replacement.mid(tok.prefix.size());
    }

    out.insert(QStringLiteral("replacementText"), replacement);
    out.insert(QStringLiteral("ghostSuffix"), ghostSuffix);
    out.insert(QStringLiteral("cursorOffset"), cursorOffset);
    out.insert(QStringLiteral("selectionStart"), selectionStart);
    out.insert(QStringLiteral("selectionLength"), selectionLength);
    return out;
}

QVector<MaximaReference::CompletionCandidate> MaximaReference::collectCandidates(
    const QString &prefix,
    bool allowSubstring,
    const QVariantList &userVariables,
    const QVariantList &userFunctions,
    const QStringList &sessionSymbols,
    int maxResults) const
{
    QVector<CompletionCandidate> results;
    results.reserve(maxResults > 0 ? maxResults : 64);
    const auto betterValues = [](int prioA, QStringView nameA, int prioB, QStringView nameB) {
        if (prioA != prioB) {
            return prioA > prioB;
        }
        if (nameA.size() != nameB.size()) {
            return nameA.size() < nameB.size();
        }
        const int cmp = compareCaseInsensitiveFast(nameA, nameB);
        return cmp != 0 ? cmp < 0 : nameA < nameB;
    };
    const auto better = [&betterValues](const CompletionCandidate &a, const CompletionCandidate &b) {
        return betterValues(a.priority, a.name, b.priority, b.name);
    };
    QSet<QString> seen;
    const QString prefixLower = prefix.toLower();
    const bool prefixIsAscii = isAllAscii(prefixLower);

    auto matchScore = [&](QStringView name) -> int {
        if (prefixLower.isEmpty()) {
            return 1;
        }
        if (startsWithCaseInsensitiveFast(name, prefixLower, prefixIsAscii)) {
            return name.size() == prefixLower.size() ? 0 : 2;
        }
        if (allowSubstring && containsCaseInsensitiveFast(name, prefixLower, prefixIsAscii)) {
            return 1; // Substring match
        }
        return -1;
    };

    // 1. User-defined session functions (highest priority)
    for (const QVariant &v : userFunctions) {
        const QVariantMap map = v.toMap();
        QString baseName;
        QStringList params;
        parseUserFunctionSpec(map.value(QStringLiteral("name")).toString(), &baseName, &params);
        if (baseName.isEmpty()) {
            continue;
        }
        const int m = matchScore(baseName);
        if (m < 0) {
            continue;
        }
        if (seen.contains(baseName)) {
            continue;
        }
        seen.insert(baseName);

        CompletionCandidate c;
        c.name = baseName;
        c.kind = QStringLiteral("function");
        c.category = QStringLiteral("Session");
        c.signature = map.value(QStringLiteral("name")).toString();
        c.params = params;
        c.summary = map.value(QStringLiteral("definition")).toString();
        c.source = QStringLiteral("session");
        c.priority = 300 + m * 10;
        appendRanked(results, std::move(c), maxResults, better);
    }

    // 2. User-defined session variables
    for (const QVariant &v : userVariables) {
        const QVariantMap map = v.toMap();
        const QString name = map.value(QStringLiteral("name")).toString().trimmed();
        if (name.isEmpty()) {
            continue;
        }
        const int m = matchScore(name);
        if (m < 0) {
            continue;
        }
        if (seen.contains(name)) {
            continue;
        }
        seen.insert(name);

        CompletionCandidate c;
        c.name = name;
        c.kind = QStringLiteral("variable");
        c.category = QStringLiteral("Session");
        c.signature = name;
        c.summary = QStringLiteral("%1 : %2").arg(name, map.value(QStringLiteral("value")).toString());
        c.source = QStringLiteral("session");
        c.priority = 290 + m * 10;
        appendRanked(results, std::move(c), maxResults, better);
    }

    // 3. Curated Maxima catalog
    for (const MaximaDocEntry &entry : m_catalog) {
        const int m = matchScore(entry.name);
        if (m < 0) {
            continue;
        }
        if (seen.contains(entry.name)) {
            continue;
        }
        seen.insert(entry.name);

        CompletionCandidate c;
        c.name = entry.name;
        c.kind = entry.kind;
        c.category = entry.category;
        c.signature = entry.signatures.isEmpty() ? entry.name : entry.signatures.first();
        c.params = entry.params;
        c.summary = entry.summary;
        c.source = QStringLiteral("builtin");
        c.priority = 200 + m * 10;
        appendRanked(results, std::move(c), maxResults, better);
    }

    // 4. Per-session discovered symbols (e.g. after load()) & global Maxima apropos index
    static const QString kSymbolKind = QStringLiteral("symbol");
    static const QString kMaximaCategory = QStringLiteral("Maxima");
    static const QString kIndexedSummary = QStringLiteral("Maxima built-in / loaded symbol (press F1 for manual)");
    auto addIndexedList = [&](const QStringList &list, int basePriority, const QString &sourceTag) {
        // Each subsequent source ranks below every match from earlier sources.
        const bool heapFullAtStart = (maxResults > 0 && results.size() >= maxResults);
        if (heapFullAtStart) {
            const int maxPossiblePriority = basePriority + (prefixLower.isEmpty() ? 10 : 20);
            if (maxPossiblePriority < results.constFirst().priority) {
                return;
            }
        }
        for (const QString &sym : list) {
            const bool full = (maxResults > 0 && results.size() >= maxResults);
            int m = -1;
            if (prefixLower.isEmpty()) {
                m = 1;
            } else if (startsWithCaseInsensitiveFast(sym, prefixLower, prefixIsAscii)) {
                m = (sym.size() == prefixLower.size()) ? 0 : 2;
            } else if (allowSubstring) {
                if (!full || basePriority + 10 >= results.constFirst().priority) {
                    if (containsCaseInsensitiveFast(sym, prefixLower, prefixIsAscii)) {
                        m = 1;
                    }
                }
            }
            if (m < 0) {
                continue;
            }
            const int prio = basePriority + m * 10;
            if (full && !betterValues(prio, sym, results.constFirst().priority, results.constFirst().name)) {
                continue;
            }
            if (seen.contains(sym)) {
                continue;
            }
            if (full) {
                seen.remove(results.constFirst().name);
            }
            seen.insert(sym);

            CompletionCandidate c;
            c.name = sym;
            c.source = sourceTag;
            c.priority = prio;
            appendRanked(results, std::move(c), maxResults, better);
        }
    };

    addIndexedList(sessionSymbols, 140, QStringLiteral("session"));
    addIndexedList(m_indexedSymbols, 100, QStringLiteral("indexed"));

    std::sort(results.begin(), results.end(), better);
    for (CompletionCandidate &c : results) {
        if (c.kind.isEmpty()) {
            c.kind = kSymbolKind;
            c.category = kMaximaCategory;
            c.signature = c.name;
            c.summary = kIndexedSummary;
        }
    }
    return results;
}

QVariantMap MaximaReference::ghostCompletion(const QString &text,
                                             int cursorPos,
                                             const QVariantList &userVariables,
                                             const QVariantList &userFunctions,
                                             const QStringList &sessionSymbols,
                                             int minPrefixLength,
                                             const QString &insertMode) const
{
    QVariantMap empty;
    empty.insert(QStringLiteral("available"), false);

    const MaximaToken tok = extractTokenAtCursor(text, cursorPos);
    if (tok.inStringOrComment || tok.nextCharIsIdent || tok.prefix.isEmpty()) {
        return empty;
    }

    const int requiredLen = tok.prefix.startsWith(QLatin1Char('%'))
                                ? 2 // '%' + 1 character (e.g. "%p" -> "%pi")
                                : std::clamp(minPrefixLength, 1, 4);
    if (tok.prefix.size() < requiredLen) {
        return empty;
    }

    const auto cands = collectCandidates(tok.prefix, false, userVariables, userFunctions, sessionSymbols, 8);
    for (const CompletionCandidate &cand : cands) {
        // Require strict prefix match for ghost text
        if (!cand.name.startsWith(tok.prefix, Qt::CaseInsensitive)) {
            continue;
        }
        QVariantMap payload = buildInsertionPayload(cand, tok, insertMode);
        const QString ghostSuffix = payload.value(QStringLiteral("ghostSuffix")).toString();
        if (ghostSuffix.isEmpty()) {
            continue;
        }
        payload.insert(QStringLiteral("available"), true);
        return payload;
    }

    return empty;
}

QVariantList MaximaReference::completions(const QString &text,
                                          int cursorPos,
                                          const QVariantList &userVariables,
                                          const QVariantList &userFunctions,
                                          const QStringList &sessionSymbols,
                                          const QString &insertMode,
                                          int maxResults) const
{
    const MaximaToken tok = extractTokenAtCursor(text, cursorPos);
    if (tok.inStringOrComment) {
        return {};
    }

    const auto cands = collectCandidates(tok.prefix, true, userVariables, userFunctions, sessionSymbols, maxResults);
    QVariantList out;
    out.reserve(cands.size());
    for (const CompletionCandidate &cand : cands) {
        out.append(buildInsertionPayload(cand, tok, insertMode));
    }
    return out;
}

QVariantMap MaximaReference::calltipContext(const QString &text,
                                            int cursorPos,
                                            const QVariantList &userFunctions) const
{
    QVariantMap empty;
    empty.insert(QStringLiteral("active"), false);

    const int n = text.size();
    const int pos = std::clamp(cursorPos, 0, n);
    if (pos == 0) {
        return empty;
    }

    // Forward scan from 0 to pos tracking string/comment state and call stack
    struct CallFrame {
        QString funcName;
        int argIndex = 0;
        int openParenPos = -1;
    };
    QVector<CallFrame> stack;

    bool inString = false;
    int commentDepth = 0;
    int bracketDepth = 0;

    for (int i = 0; i < pos; ++i) {
        if (stepStringOrComment(text, pos, i, inString, commentDepth)) {
            continue;
        }
        const QChar ch = text.at(i);
        if (ch == QLatin1Char('[')) {
            ++bracketDepth;
            continue;
        }
        if (ch == QLatin1Char(']')) {
            bracketDepth = qMax(0, bracketDepth - 1);
            continue;
        }
        if (ch == QLatin1Char('(')) {
            // Look backward for an identifier immediately preceding '(' (allowing spaces)
            int j = i - 1;
            while (j >= 0 && text.at(j).isSpace()) {
                --j;
            }
            int endId = j + 1;
            while (j >= 0 && isIdentChar(text.at(j))) {
                --j;
            }
            int startId = j + 1;
            QString fname;
            if (startId < endId && isIdentStart(text.at(startId))) {
                fname = text.mid(startId, endId - startId);
            }
            stack.append(CallFrame{fname, 0, i});
            continue;
        }
        if (ch == QLatin1Char(')')) {
            if (!stack.isEmpty()) {
                stack.removeLast();
            }
            continue;
        }
        if (ch == QLatin1Char(',') && bracketDepth == 0 && !stack.isEmpty()) {
            stack.last().argIndex++;
        }
    }

    if (inString || commentDepth > 0) {
        return empty;
    }

    // Find innermost frame that has a known function name
    for (int idx = stack.size() - 1; idx >= 0; --idx) {
        const CallFrame &frame = stack.at(idx);
        if (frame.funcName.isEmpty()) {
            continue;
        }

        // Check user-defined functions first
        for (const QVariant &v : userFunctions) {
            const QVariantMap map = v.toMap();
            QString baseName;
            QStringList params;
            parseUserFunctionSpec(map.value(QStringLiteral("name")).toString(), &baseName, &params);
            if (baseName.compare(frame.funcName, Qt::CaseInsensitive) == 0) {
                QVariantMap out;
                out.insert(QStringLiteral("active"), true);
                out.insert(QStringLiteral("name"), baseName);
                out.insert(QStringLiteral("signatures"), QStringList{map.value(QStringLiteral("name")).toString()});
                out.insert(QStringLiteral("params"), params);
                out.insert(QStringLiteral("argIndex"), frame.argIndex);
                out.insert(QStringLiteral("summary"), map.value(QStringLiteral("definition")).toString());
                out.insert(QStringLiteral("openParenPos"), frame.openParenPos);
                return out;
            }
        }

        // Check curated catalog
        const auto it = m_catalogIndex.constFind(frame.funcName.toLower());
        if (it != m_catalogIndex.constEnd()) {
            const MaximaDocEntry &entry = m_catalog.at(it.value());
            if (entry.kind == QStringLiteral("function") && !entry.signatures.isEmpty()) {
                // Pick best-fitting signature overload for current argIndex
                QString bestSig = entry.signatures.first();
                QStringList bestParams = entry.params;
                for (const QString &sig : entry.signatures) {
                    QString unusedBase;
                    QStringList sigParams;
                    parseUserFunctionSpec(sig, &unusedBase, &sigParams);
                    if (frame.argIndex < sigParams.size()) {
                        bestSig = sig;
                        bestParams = sigParams;
                        break;
                    }
                    // If user typed more args than primary overload, promote to longer overload
                    if (sigParams.size() > bestParams.size()) {
                        bestSig = sig;
                        bestParams = sigParams;
                    }
                }

                QVariantMap out;
                out.insert(QStringLiteral("active"), true);
                out.insert(QStringLiteral("name"), entry.name);
                out.insert(QStringLiteral("signatures"), entry.signatures);
                out.insert(QStringLiteral("activeSignature"), bestSig);
                out.insert(QStringLiteral("params"), bestParams);
                out.insert(QStringLiteral("argIndex"), frame.argIndex);
                out.insert(QStringLiteral("summary"), entry.summary);
                out.insert(QStringLiteral("openParenPos"), frame.openParenPos);
                return out;
            }
        }
    }

    return empty;
}

QString MaximaReference::symbolForHelpLookup(const QString &text, int cursorPos) const
{
    const MaximaToken tok = extractTokenAtCursor(text, cursorPos);
    if (!tok.inStringOrComment && !tok.fullWord.isEmpty()) {
        return tok.fullWord;
    }

    // Fallback: if cursor is inside a function's arguments on whitespace/comma, use the enclosing function
    const QVariantMap ctx = calltipContext(text, cursorPos, {});
    if (ctx.value(QStringLiteral("active")).toBool()) {
        return ctx.value(QStringLiteral("name")).toString();
    }
    return {};
}

QVariantList MaximaReference::searchReference(const QString &query,
                                              const QString &category,
                                              const QVariantList &userVariables,
                                              const QVariantList &userFunctions,
                                              const QStringList &sessionSymbols,
                                              int maxResults) const
{
    const QString q = query.trimmed().toLower();
    const bool filterCat = !category.isEmpty() && category != QStringLiteral("All");

    struct ScoredEntry {
        QVariantMap data;
        int score = 0;
        QString name;
        QString indexedSource;
    };
    QVector<ScoredEntry> scored;
    scored.reserve(maxResults > 0 ? maxResults : 64);
    const bool qIsAscii = isAllAscii(q);
    const auto betterValues = [](int scoreA, QStringView nameA, int scoreB, QStringView nameB) {
        if (scoreA != scoreB) {
            return scoreA > scoreB;
        }
        const int cmp = compareCaseInsensitiveFast(nameA, nameB);
        return cmp != 0 ? cmp < 0 : nameA < nameB;
    };
    const auto better = [&betterValues](const ScoredEntry &a, const ScoredEntry &b) {
        return betterValues(a.score, a.name, b.score, b.name);
    };
    QSet<QString> seen;

    auto scoreMatch = [&](QStringView name, QStringView summary, QStringView cat) -> int {
        if (q.isEmpty()) {
            return 10;
        }
        if (startsWithCaseInsensitiveFast(name, q, qIsAscii)) {
            return name.size() == q.size() ? 1000 : 700;
        }
        if (containsCaseInsensitiveFast(name, q, qIsAscii)) return 400;
        if (containsCaseInsensitiveFast(summary, q, qIsAscii)) return 200;
        if (containsCaseInsensitiveFast(cat, q, qIsAscii)) return 100;
        return -1;
    };

    // Session functions & variables
    if (!filterCat || category == QStringLiteral("Session")) {
        for (const QVariant &v : userFunctions) {
            const QVariantMap map = v.toMap();
            QString baseName;
            QStringList params;
            parseUserFunctionSpec(map.value(QStringLiteral("name")).toString(), &baseName, &params);
            if (baseName.isEmpty()) continue;
            const QString def = map.value(QStringLiteral("definition")).toString();
            const int sc = scoreMatch(baseName, def, QStringLiteral("Session"));
            if (sc < 0) continue;
            seen.insert(baseName);

            appendRanked(scored, {makeSearchItem(baseName, QStringLiteral("function"), QStringLiteral("Session"),
                                                 map.value(QStringLiteral("name")).toString(), def, QStringLiteral("session")),
                                  sc + 50, baseName, {}}, maxResults, better);
        }
        for (const QVariant &v : userVariables) {
            const QVariantMap map = v.toMap();
            const QString name = map.value(QStringLiteral("name")).toString().trimmed();
            if (name.isEmpty()) continue;
            const QString val = map.value(QStringLiteral("value")).toString();
            const int sc = scoreMatch(name, val, QStringLiteral("Session"));
            if (sc < 0) continue;
            seen.insert(name);
            appendRanked(scored, {makeSearchItem(name, QStringLiteral("variable"), QStringLiteral("Session"),
                                                 name, QStringLiteral("%1 : %2").arg(name, val), QStringLiteral("session")),
                                  sc + 40, name, {}}, maxResults, better);
        }
    }

    // Curated catalog
    for (const MaximaDocEntry &entry : m_catalog) {
        if (filterCat && entry.category != category) continue;
        const int sc = scoreMatch(entry.name, entry.summary + QLatin1Char(' ') + entry.details, entry.category);
        if (sc < 0 || seen.contains(entry.name)) continue;
        seen.insert(entry.name);
        appendRanked(scored, {makeSearchItem(entry.name, entry.kind, entry.category,
                                             entry.signatures.isEmpty() ? entry.name : entry.signatures.first(),
                                             entry.summary, QStringLiteral("builtin")),
                              sc + 20, entry.name, {}}, maxResults, better);
    }

    // Indexed / loaded Maxima symbols (shown when searching or under All/Session)
    if (!q.isEmpty() && (!filterCat || category == QStringLiteral("Session"))) {
        auto addIndexed = [&](const QStringList &list, const QString &srcTag, int bonus) {
            for (const QString &sym : list) {
                const bool full = (maxResults > 0 && scored.size() >= maxResults);
                int sc = -1;
                if (startsWithCaseInsensitiveFast(sym, q, qIsAscii)) {
                    sc = (sym.size() == q.size()) ? 950 : 650;
                } else if (!full || 350 + bonus >= scored.constFirst().score) {
                    if (containsCaseInsensitiveFast(sym, q, qIsAscii)) {
                        sc = 350;
                    }
                }
                if (sc < 0) continue;
                const int totalScore = sc + bonus;
                if (full && !betterValues(totalScore, sym, scored.constFirst().score, scored.constFirst().name)) {
                    continue;
                }
                if (seen.contains(sym)) continue;
                if (full) {
                    seen.remove(scored.constFirst().name);
                }
                seen.insert(sym);

                // Materialize the QML map only for symbols in the final result.
                appendRanked(scored, {{}, totalScore, sym, srcTag}, maxResults, better);
            }
        };
        addIndexed(sessionSymbols, QStringLiteral("session"), 10);
        if (!filterCat) {
            addIndexed(m_indexedSymbols, QStringLiteral("indexed"), 0);
        }
    }

    std::sort(scored.begin(), scored.end(), better);
    QVariantList out;
    out.reserve(scored.size());
    for (const auto &entry : std::as_const(scored)) {
        if (entry.indexedSource.isEmpty()) {
            out.append(entry.data);
        } else {
            out.append(makeSearchItem(entry.name, QStringLiteral("symbol"), QStringLiteral("Maxima Manual"),
                                      entry.name, QStringLiteral("Official Maxima manual topic"), entry.indexedSource));
        }
    }
    return out;
}

QVariantMap MaximaReference::lookupEntry(const QString &name,
                                         const QVariantList &userVariables,
                                         const QVariantList &userFunctions) const
{
    const QString trimmed = name.trimmed();
    QVariantMap out;
    if (trimmed.isEmpty()) {
        out.insert(QStringLiteral("found"), false);
        return out;
    }

    const auto it = m_catalogIndex.constFind(trimmed.toLower());
    if (it != m_catalogIndex.constEnd()) {
        const MaximaDocEntry &e = m_catalog.at(it.value());
        return makeLookupResult(true, e.name, e.kind, e.category, e.signatures, e.params,
                                e.summary, e.details, e.examples, e.seeAlso, QStringLiteral("builtin"));
    }

    for (const QVariant &v : userFunctions) {
        const QVariantMap map = v.toMap();
        QString baseName;
        QStringList params;
        parseUserFunctionSpec(map.value(QStringLiteral("name")).toString(), &baseName, &params);
        if (baseName.compare(trimmed, Qt::CaseInsensitive) == 0) {
            const QString sig = map.value(QStringLiteral("name")).toString();
            return makeLookupResult(false, baseName, QStringLiteral("function"), QStringLiteral("Session"),
                                    {sig}, params, QStringLiteral("User-defined function in the active Maxima session."),
                                    map.value(QStringLiteral("definition")).toString(), {sig}, {}, QStringLiteral("session"));
        }
    }

    for (const QVariant &v : userVariables) {
        const QVariantMap map = v.toMap();
        const QString varName = map.value(QStringLiteral("name")).toString().trimmed();
        if (varName.compare(trimmed, Qt::CaseInsensitive) == 0) {
            return makeLookupResult(false, varName, QStringLiteral("variable"), QStringLiteral("Session"),
                                    {varName}, {}, QStringLiteral("User-defined variable in the active Maxima session."),
                                    QStringLiteral("%1 : %2").arg(varName, map.value(QStringLiteral("value")).toString()),
                                    {varName}, {}, QStringLiteral("session"));
        }
    }

    return makeLookupResult(false, trimmed, QStringLiteral("symbol"), QStringLiteral("Maxima Manual"),
                            {trimmed}, {}, QStringLiteral("Maxima manual reference topic."), {}, {}, {},
                            QStringLiteral("indexed"));
}

void MaximaReference::setManualFailure(const QString &error)
{
    m_manualLoading = false;
    m_currentManualText.clear();
    m_currentManualBlocks.clear();
    m_currentManualError = error;
    Q_EMIT manualStateChanged();
}

template <typename OnFinished>
void MaximaReference::startSubprocess(QProcess *&slot, const QStringList &args, OnFinished &&onFinished,
                                      std::function<void()> onTimeout, std::function<void()> onStartFailed)
{
    auto *proc = new QProcess(this);
    auto *timer = new QTimer(proc);
    timer->setSingleShot(true);
    slot = proc;
    proc->setProcessChannelMode(QProcess::SeparateChannels);

    connect(timer, &QTimer::timeout, this, [this, &slot, proc, onTimeout = std::move(onTimeout)]() {
        if (slot != proc) return;
        slot = nullptr;
        reapProcessAsync(proc);
        if (onTimeout) onTimeout();
    });
    connect(proc, &QProcess::finished, this,
            [this, &slot, proc, timer, fn = std::forward<OnFinished>(onFinished)](int exitCode, QProcess::ExitStatus exitStatus) {
                timer->stop();
                if (slot != proc) {
                    proc->deleteLater();
                    return;
                }
                const QString stdoutText = QString::fromUtf8(proc->readAllStandardOutput());
                slot = nullptr;
                proc->deleteLater();
                fn(stdoutText, exitCode, exitStatus);
            });
    connect(proc, &QProcess::errorOccurred, this, [this, &slot, proc, timer, onStartFailed = std::move(onStartFailed)](QProcess::ProcessError err) {
        if (err != QProcess::FailedToStart) return;
        timer->stop();
        if (slot != proc) {
            proc->deleteLater();
            return;
        }
        slot = nullptr;
        proc->deleteLater();
        if (onStartFailed) onStartFailed();
    });

    timer->start(m_processTimeoutMs);
    proc->start(m_executable, args);
}

QString MaximaReference::buildManualLookupScript(const QString &topic)
{
    const QString escaped = MaximaSession::escapeForMaximaString(topic.trimmed());
    // Bind *standard-input* and *query-io* to in-memory string streams containing "all\n"
    // so multi-entry describe() prompts work reliably across all Lisp backends (including ECL,
    // where clear-input flushes buffered OS pipe stdin and would otherwise cause EOF).
    return QStringLiteral(
               ":lisp (let ((*standard-input* (make-string-input-stream (format nil \"all~%\"))) "
               "(*query-io* (make-two-way-stream (make-string-input-stream (format nil \"all~%\")) *standard-output*))) "
               "(meval (list (quote ($describe)) \"%1\" (quote $exact))) (values))\n")
        .arg(escaped);
}

void MaximaReference::fetchManualEntry(const QString &topic)
{
    const QString trimmed = topic.trimmed();
    m_currentManualTopic = trimmed;
    m_currentManualError.clear();

    if (trimmed.isEmpty()) {
        setManualFailure({});
        return;
    }

    const QString cacheKey = trimmed;
    if (const QString *cached = m_manualCache.object(cacheKey)) {
        m_manualLoading = false;
        m_currentManualText = *cached;
        m_currentManualBlocks = parseManualBlocks(m_currentManualText);
        if (m_currentManualText.isEmpty()) {
            m_currentManualError = QStringLiteral("No exact Maxima manual entry found for \"%1\".").arg(trimmed);
        }
        Q_EMIT manualStateChanged();
        return;
    }

    if (m_executable.trimmed().isEmpty()) {
        setManualFailure(QStringLiteral("Maxima executable not available for live manual lookup."));
        return;
    }

    if (m_manualProcess) {
        reapProcessAsync(std::exchange(m_manualProcess, nullptr));
    }

    m_manualLoading = true;
    m_currentManualText.clear();
    m_currentManualBlocks.clear();
    Q_EMIT manualStateChanged();

    const QString escaped = MaximaSession::escapeForMaximaString(trimmed);
    // Bind *standard-input* and *query-io* to in-memory string streams containing "all\n"
    // so multi-entry describe() prompts work reliably across all Lisp backends (including ECL,
    // where clear-input flushes buffered OS pipe stdin and would otherwise cause EOF).
    const QString batchExpr = QStringLiteral(
        ":lisp (let ((*standard-input* (make-string-input-stream (format nil \"all~%\"))) "
        "(*query-io* (make-two-way-stream (make-string-input-stream (format nil \"all~%\")) *standard-output*))) "
        "(meval (list (quote ($describe)) \"%1\" (quote $exact))) (values))")
                                  .arg(escaped);
    startSubprocess(
        m_manualProcess,
        {QStringLiteral("--very-quiet"), QStringLiteral("--batch-string=%1").arg(batchExpr)},
        [this, trimmed, cacheKey](const QString &stdoutText, int exitCode, QProcess::ExitStatus exitStatus) {
            const bool ok = (exitStatus == QProcess::NormalExit && exitCode == 0);
            const QString cleaned = ok ? cleanDescribeOutput(stdoutText, trimmed) : QString();
            if (ok) {
                const qsizetype cost = (cacheKey.size() + cleaned.size()) * sizeof(QChar) + sizeof(QString) * 2;
                m_manualCache.insert(cacheKey, new QString(cleaned), cost);
            }
            if (m_currentManualTopic != trimmed) return;
            m_manualLoading = false;
            m_currentManualText = cleaned;
            m_currentManualBlocks = parseManualBlocks(cleaned);
            if (!ok) m_currentManualError = QStringLiteral("Failed to run Maxima manual lookup.");
            else if (cleaned.isEmpty()) m_currentManualError = QStringLiteral("No exact Maxima manual entry found for \"%1\".").arg(trimmed);
            else m_currentManualError.clear();
            Q_EMIT manualStateChanged();
        },
        [this, trimmed]() {
            if (m_currentManualTopic == trimmed) setManualFailure(QStringLiteral("Maxima manual lookup timed out."));
        },
        [this, trimmed]() {
            if (m_currentManualTopic == trimmed) setManualFailure(QStringLiteral("Failed to run Maxima manual lookup."));
        });
}

QString MaximaReference::symbolCacheFilePath()
{
    const QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (cacheDir.isEmpty()) {
        return {};
    }
    return cacheDir + QStringLiteral("/maxima-symbols-v1.cache");
}

QString MaximaReference::symbolCacheHeader(const QString &executablePath)
{
    const QString trimmed = executablePath.trimmed();
    if (trimmed.isEmpty()) {
        return {};
    }
    const QFileInfo fi(trimmed);
    if (!fi.exists() || !fi.isFile()) {
        return {};
    }
    return QStringLiteral("v1\t%1\t%2\t%3")
        .arg(fi.canonicalFilePath())
        .arg(fi.size())
        .arg(fi.lastModified().toMSecsSinceEpoch());
}

void MaximaReference::refreshSymbolIndex()
{
    if (m_executable.trimmed().isEmpty()) {
        return;
    }
    if (m_indexProcess && m_indexProcess->state() != QProcess::NotRunning) {
        return;
    }
    if (m_indexProcess) {
        QProcess *prev = m_indexProcess;
        m_indexProcess = nullptr;
        reapProcessAsync(prev);
    }

    const QString cachePath = symbolCacheFilePath();
    const QString cacheHeader = symbolCacheHeader(m_executable);
    QStringList cachedSymbols;
    if (!cachePath.isEmpty() && readSymbolCache(cachePath, cacheHeader, &cachedSymbols)) {
        m_indexedSymbols = std::move(cachedSymbols);
        Q_EMIT indexedSymbolsChanged();
        return;
    }

    startSubprocess(
        m_indexProcess,
        {QStringLiteral("--very-quiet"), QStringLiteral("--batch-string=linel:10000$ display2d:false$ apropos(\"\");")},
        [this, cachePath, cacheHeader](const QString &stdoutText, int, QProcess::ExitStatus) {
            const QStringList parsed = parseAproposOutput(stdoutText);
            if (!parsed.isEmpty()) {
                writeSymbolCache(cachePath, cacheHeader, parsed);
                m_indexedSymbols = parsed;
                Q_EMIT indexedSymbolsChanged();
            }
        });
}

void MaximaReference::initCatalog()
{
    struct FuncRow {
        const char *name, *kind, *category, *sigs, *paramsOverride, *summary, *details, *examples, *seeAlso;
    };
    struct UnaryRow { const char *name, *summary, *example, *seeAlso; };
    struct ValueRow { const char *name, *kind, *summary, *details, *examples, *seeAlso; };

    static constexpr FuncRow kFunctions[] = {
        {"diff", nullptr, "Calculus", "diff(expr, x)|diff(expr, x, n)|diff(expr, x1, n1, x2, n2)", nullptr, "Computes symbolic derivatives of an expression.", "Differentiates expr with respect to x (optionally n times, or mixed partials with multiple variable/order pairs).", "diff(sin(x) * exp(x), x)|diff(x^4 + 3*x^2, x, 2)", "integrate|at|gradef"},
        {"integrate", nullptr, "Calculus", "integrate(expr, x)|integrate(expr, x, a, b)", nullptr, "Computes indefinite or definite symbolic integrals.", "With two arguments computes an antiderivative of expr with respect to x. With four arguments evaluates the definite integral from a to b (including inf and minf).", "integrate(x^2 / (1 + x^2), x)|integrate(exp(-x^2), x, 0, inf)", "diff|quad_qags|residue"},
        {"limit", nullptr, "Calculus", "limit(expr, x, val)|limit(expr, x, val, dir)", nullptr, "Evaluates the limit of an expression as a variable approaches a value.", "Optional fourth argument dir may be plus (from above) or minus (from below). Target val can be finite, inf, or minf.", "limit(sin(x)/x, x, 0)|limit((1 + 1/n)^n, n, inf)|limit(1/x, x, 0, plus)", "taylor|inf|minf"},
        {"taylor", nullptr, "Calculus", "taylor(expr, x, a, n)", nullptr, "Expands an expression as a Taylor or Laurent series.", "Computes the truncated Taylor series of expr in variable x around point a up to degree n.", "taylor(sin(x)/x, x, 0, 8)|taylor(exp(x), x, 0, 5)", "limit|ratsimp|sum"},
        {"sum", nullptr, "Calculus", "sum(expr, i, i0, i1)", nullptr, "Represents or evaluates a finite or infinite summation.", "Sums expr as index i runs from i0 to i1. Pair with simpsum:true or ev(..., simpsum) to simplify closed-form sums.", "sum(k^2, k, 1, n), simpsum|sum(1/2^k, k, 0, inf), simpsum", "product|simpsum|lsum"},
        {"product", nullptr, "Calculus", "product(expr, i, i0, i1)", nullptr, "Represents or evaluates a finite or infinite product.", "Multiplies expr as index i runs from i0 to i1. Use simpproduct:true to evaluate symbolic products.", "product(k, k, 1, 6)|product(1 - 1/k^2, k, 2, n), simpproduct", "sum|factorial"},
        {"laplace", nullptr, "Calculus", "laplace(expr, t, s)", nullptr, "Computes the symbolic Laplace transform.", "Transforms expr from time variable t to frequency variable s.", "laplace(sin(w*t) * exp(-a*t), t, s)", "ilt|desolve"},
        {"ilt", nullptr, "Calculus", "ilt(expr, s, t)", nullptr, "Computes the inverse Laplace transform.", "Inverts a rational function expr in s back to the time domain variable t.", "ilt(1 / (s^2 + w^2), s, t)", "laplace|desolve"},
        {"ode2", nullptr, "Calculus", "ode2(eqn, y, x)", nullptr, "Solves first- and second-order ordinary differential equations.", "Use 'diff(y, x) (quoted diff) inside eqn. Combine with ic1, ic2, or bc2 to apply initial or boundary conditions.", "ode2('diff(y, x) + 2*x*y = x, y, x)|ode2('diff(y, x, 2) + y = 0, y, x)", "ic1|ic2|bc2|desolve"},
        {"desolve", nullptr, "Calculus", "desolve(eqn, y(x))|desolve([eqn1, eqn2], [y(x), z(x)])", nullptr, "Solves linear ODEs or systems of ODEs via Laplace transforms.", "Requires explicit functional dependence like y(x) and 'diff(y(x), x).", "desolve('diff(y(x), x) = 2*y(x) + 1, y(x))", "ode2|laplace|atvalue"},
        {"ic1", nullptr, "Calculus", "ic1(soln, x = x0, y = y0)", nullptr, "Applies an initial condition to a first-order ODE solution from ode2.", "Determines the integration constant %c in soln so that y(x0) = y0.", "ic1(ode2('diff(y, x) = y, y, x), x = 0, y = 3)", "ode2|ic2|bc2"},
        {"ic2", nullptr, "Calculus", "ic2(soln, x = x0, y = y0, 'diff(y, x) = dy0)", nullptr, "Applies initial conditions to a second-order ODE solution from ode2.", "Solves for %k1 and %k2 given y(x0) and y'(x0).", "ic2(ode2('diff(y, x, 2) + y = 0, y, x), x = 0, y = 1, 'diff(y, x) = 0)", "ode2|ic1|bc2"},
        {"bc2", nullptr, "Calculus", "bc2(soln, x = x0, y = y0, x = x1, y = y1)", nullptr, "Applies two-point boundary conditions to a second-order ODE solution.", "Determines %k1 and %k2 in a solution produced by ode2.", "bc2(ode2('diff(y, x, 2) + y = 0, y, x), x = 0, y = 0, x = %pi/2, y = 1)", "ode2|ic2"},
        {"quad_qags", nullptr, "Calculus", "quad_qags(expr, x, a, b)", nullptr, "Adaptive numerical quadrature on a finite interval [a, b].", "Returns [value, abserr, neval, ier] using QUADPACK's adaptive Gauss-Kronrod rule.", "quad_qags(exp(-x^2), x, 0, 1)", "integrate|quad_qagi|quad_qag"},
        {"quad_qagi", nullptr, "Calculus", "quad_qagi(expr, x, a, b)", nullptr, "Adaptive numerical quadrature over a semi-infinite or infinite interval.", "Accepts minf and inf as endpoints; returns [value, abserr, neval, ier].", "quad_qagi(exp(-x^2), x, 0, inf)", "quad_qags|integrate"},
        {"quad_qag", nullptr, "Calculus", "quad_qag(expr, x, a, b, key)", nullptr, "Adaptive Gauss-Kronrod numerical integration with selectable rule key (1–6).", "Key selects 15-, 21-, 31-, 41-, 51-, or 61-point Gauss-Kronrod quadrature.", "quad_qag(sin(x)/x, x, 0, %pi, 3)", "quad_qags|quad_qagi"},
        {"residue", nullptr, "Calculus", "residue(expr, z, z0)", nullptr, "Computes the complex residue of expr at pole z = z0.", "Returns the coefficient of (z - z0)^(-1) in the Laurent expansion around z0.", "residue(1 / (z^2 + 1), z, %i)", "integrate|taylor"},
        {"at", nullptr, "Calculus", "at(expr, x = val)|at(expr, [x = x0, y = y0])", "expr|eqn", "Evaluates an expression (including derivatives) at specified values.", "Unlike subst, at properly preserves noun-form derivatives before evaluating.", "at(diff(x^3, x), x = 2)", "subst|ev|diff"},
        {"gradef", nullptr, "Calculus", "gradef(f(x), expr)", nullptr, "Defines the symbolic partial derivative rule for a function.", "Tells diff() how to differentiate an abstract function f with respect to its arguments.", "gradef(myf(x), 2*x); diff(myf(sin(t)), t)", "diff"},
        {"lsum", nullptr, "Calculus", "lsum(expr, x, list)", nullptr, "Sums expr as x ranges over the elements of list.", "Evaluates expr for each item in list and adds the results together.", "lsum(x^2, x, [1, 2, 3, 4])", "sum|makelist"},
        {"solve", nullptr, "Algebra", "solve(eqn, x)|solve([eqn1, eqn2], [x, y])", nullptr, "Symbolically solves an algebraic equation or system of equations.", "Returns a list of solutions of the form [x = ...]. If an expression without '=' is given, it is set equal to 0.", "solve(a*x^2 + b*x + c = 0, x)|solve([x + y = 5, 2*x - y = 1], [x, y])", "linsolve|algsys|find_root|allroots"},
        {"linsolve", nullptr, "Algebra", "linsolve([eqn1, eqn2], [x, y])", "eqns|vars", "Solves a system of linear equations symbolically.", "Faster and more predictable than solve() for purely linear systems.", "linsolve([2*x + 3*y = 7, x - y = 1], [x, y])", "solve|algsys|invert"},
        {"algsys", nullptr, "Algebra", "algsys([eqn1, eqn2], [x, y])", "eqns|vars", "Solves a system of simultaneous polynomial equations.", "Returns a list of solution lists for the specified variables.", "algsys([x^2 + y^2 = 5, x*y = 2], [x, y])", "solve|linsolve|eliminate"},
        {"allroots", nullptr, "Algebra", "allroots(poly)", nullptr, "Finds all real and complex floating-point roots of a univariate polynomial.", "Uses the Jenkins-Traub algorithm in double-precision floating point.", "allroots(x^3 - 2*x - 5 = 0)", "realroots|bfallroots|find_root"},
        {"realroots", nullptr, "Algebra", "realroots(poly)|realroots(poly, bound)", nullptr, "Finds rational approximations to all real roots of a univariate polynomial.", "Uses Sturm sequences to isolate real roots within optional tolerance bound.", "realroots(x^3 - 2*x - 5 = 0, 1e-6)", "allroots|find_root"},
        {"bfallroots", nullptr, "Algebra", "bfallroots(poly)", nullptr, "Finds all polynomial roots using arbitrary-precision bigfloats (fpprec).", "Bigfloat counterpart to allroots().", "bfallroots(x^3 - 2 = 0)", "allroots|bfloat|fpprec"},
        {"find_root", nullptr, "Algebra", "find_root(expr, x, a, b)", nullptr, "Numerically finds a real root of expr in the interval [a, b].", "Requires expr to have opposite signs at a and b; uses binary search and interpolation.", "find_root(cos(x) - x, x, 0, 1)", "solve|allroots|realroots"},
        {"subst", nullptr, "Algebra", "subst(a, b, expr)|subst([x = val1, y = val2], expr)", "eqns|expr", "Substitutes values or subexpressions into an expression.", "Supports either subst(new, old, expr) or a list of equations subst([x = 2], expr).", "subst([x = 2, y = 3], x^2 + y^2)|subst(u, sin(x), sin(x)^2 + 1)", "ev|at"},
        {"ev", nullptr, "Algebra", "ev(expr, arg1, arg2, ...)", "expr|args", "Evaluates an expression under temporary bindings or simplification flags.", "Common flags include numer, float, expand, nouns, simpsum, and local assignments like x = 3.", "ev(x^2 + 1, x = 5)|ev(%pi^2 / 6, numer)", "subst|float|numer"},
        {"eliminate", nullptr, "Algebra", "eliminate([eqn1, eqn2, ...], [x1, ...])", "eqns|vars", "Eliminates variables from a system of polynomial equations using resultants.", "Returns a list of equations free of the eliminated variables.", "eliminate([x^2 + y^2 - 1, x - y - t], [x])", "resultant|algsys|solve"},
        {"resultant", nullptr, "Algebra", "resultant(p1, p2, x)", nullptr, "Computes the Sylvester resultant of two polynomials with respect to x.", "The resultant vanishes if and only if p1 and p2 share a common root.", "resultant(x^2 - a, x^3 - b, x)", "eliminate|gcd"},
        {"gcd", nullptr, "Algebra", "gcd(p1, p2)", nullptr, "Computes the greatest common divisor of integers or polynomials.", "Works on both integer and multivariate polynomial arguments.", "gcd(48, 18)|gcd(x^2 - 1, x^2 - 2*x + 1)", "lcm|divide|factor"},
        {"lcm", nullptr, "Algebra", "lcm(a, b)", nullptr, "Computes the least common multiple (requires functs or integer usage).", "Use load(functs) for polynomial/integer lcm.", "load(functs); lcm(12, 18)", "gcd"},
        {"divide", nullptr, "Algebra", "divide(p1, p2)|divide(p1, p2, x)", nullptr, "Computes the polynomial quotient and remainder [q, r].", "Returns a two-element list [quotient, remainder] such that p1 = q*p2 + r.", "divide(x^3 - 1, x - 2, x)", "quotient|remainder|gcd"},
        {"quotient", nullptr, "Algebra", "quotient(p1, p2)|quotient(p1, p2, x)", nullptr, "Returns the polynomial quotient of p1 divided by p2.", "Equivalent to first(divide(p1, p2)).", "quotient(x^3 - 1, x - 1)", "divide|remainder"},
        {"remainder", nullptr, "Algebra", "remainder(p1, p2)|remainder(p1, p2, x)", nullptr, "Returns the polynomial remainder of p1 divided by p2.", "Equivalent to second(divide(p1, p2)).", "remainder(x^3 + 2, x - 1)", "divide|quotient|mod"},
        {"realpart", nullptr, "Algebra", "realpart(expr)", nullptr, "Returns the real part of a complex expression.", "Assumes unknown variables are real unless declared complex.", "realpart((2 + 3*%i) / (1 - %i))", "imagpart|rectform|polarform|conjugate"},
        {"imagpart", nullptr, "Algebra", "imagpart(expr)", nullptr, "Returns the imaginary part of a complex expression.", "Extracts the real coefficient of %i in expr.", "imagpart(exp(%i * x))", "realpart|rectform|cabs"},
        {"rectform", nullptr, "Algebra", "rectform(expr)", nullptr, "Writes a complex expression in rectangular form a + b*%i.", "Separates real and imaginary parts explicitly.", "rectform((1 + %i)^5)", "polarform|realpart|imagpart"},
        {"polarform", nullptr, "Algebra", "polarform(expr)", nullptr, "Writes a complex expression in polar form r * exp(%i * theta).", "Computes modulus and argument symbolically.", "polarform(1 + %i)", "rectform|cabs|carg"},
        {"cabs", nullptr, "Algebra", "cabs(expr)", nullptr, "Computes the complex absolute value (modulus) of an expression.", "Unlike abs(), always computes sqrt(realpart^2 + imagpart^2).", "cabs(3 + 4*%i)", "carg|abs|polarform"},
        {"carg", nullptr, "Algebra", "carg(expr)", nullptr, "Computes the principal complex argument (phase angle) in (-%pi, %pi].", "Returns the angle of expr in the complex plane.", "carg(-1 + %i)", "cabs|polarform|atan2"},
        {"conjugate", nullptr, "Algebra", "conjugate(expr)", nullptr, "Returns the complex conjugate of an expression.", "Replaces %i with -%i for real variables and preserves symbolic conjugates for declared complex symbols.", "conjugate(a + b*%i)", "realpart|imagpart|declare"},
        {"lhs", nullptr, "Algebra", "lhs(eqn)", nullptr, "Returns the left-hand side of an equation or relational expression.", "Useful for extracting expressions from solve() results.", "lhs(x^2 + 1 = 5)", "rhs|solve"},
        {"rhs", nullptr, "Algebra", "rhs(eqn)", nullptr, "Returns the right-hand side of an equation or relational expression.", "Commonly used to extract values from solve() output like rhs(first(sol)).", "rhs(x = 42)", "lhs|solve"},
        {"ratsimp", nullptr, "Simplification", "ratsimp(expr)|ratsimp(expr, v1, v2, ...)", nullptr, "Simplifies a rational expression by putting terms over a common denominator.", "Cancels common polynomial factors and collects like terms.", "ratsimp(1/(x - 1) - 1/(x + 1))", "fullratsimp|radcan|factor|expand"},
        {"fullratsimp", nullptr, "Simplification", "fullratsimp(expr)", nullptr, "Repeatedly applies ratsimp until the expression no longer changes.", "Useful for nested rational expressions where a single ratsimp pass is not enough.", "fullratsimp((x^(a/2) + 1)^2 * (x^(a/2) - 1)^2 / (x^a - 1))", "ratsimp|radcan"},
        {"radcan", nullptr, "Simplification", "radcan(expr)", nullptr, "Simplifies expressions containing radicals, logarithms, and exponentials.", "Converts radicals and logs into a canonical form for aggressive cancellation.", "radcan(sqrt(x^2 - 2*x + 1))|radcan(log(x^2 - 1) - log(x - 1))", "ratsimp|rootscontract|logcontract"},
        {"expand", nullptr, "Simplification", "expand(expr)", nullptr, "Expands products of sums and integer powers of sums.", "Distributes multiplication over addition across the expression.", "expand((x + y)^4)", "factor|ratexpand|multthru"},
        {"factor", nullptr, "Simplification", "factor(expr)", nullptr, "Factors integers or multivariate polynomials over the integers.", "Returns prime factorization for integers and irreducible polynomial factors for polynomials.", "factor(x^4 - 1)|factor(2026)", "expand|gfactor|ifactors"},
        {"gfactor", nullptr, "Simplification", "gfactor(expr)", nullptr, "Factors a polynomial over the Gaussian integers (allowing %i).", "Useful when polynomials split over the complex numbers.", "gfactor(x^2 + 1)", "factor|%i"},
        {"partfrac", nullptr, "Simplification", "partfrac(expr, x)", nullptr, "Computes the partial fraction decomposition of a rational function.", "Decomposes expr into simpler fractions with respect to variable x.", "partfrac(1 / (x^3 - x), x)", "ratsimp|factor|xthru"},
        {"trigsimp", nullptr, "Simplification", "trigsimp(expr)", nullptr, "Simplifies trigonometric and hyperbolic expressions using Pythagorean identities.", "Applies sin(x)^2 + cos(x)^2 = 1 and hyperbolic equivalents.", "trigsimp(sin(x)^2 + cos(x)^2 + tan(x)*cos(x))", "trigexpand|trigreduce|trigrat"},
        {"trigexpand", nullptr, "Simplification", "trigexpand(expr)", nullptr, "Expands trigonometric and hyperbolic functions of sums and multiples of angles.", "Uses angle-addition and double/multiple-angle formulas.", "trigexpand(sin(2*x + y))", "trigsimp|trigreduce"},
        {"trigreduce", nullptr, "Simplification", "trigreduce(expr)", nullptr, "Converts products and powers of trig functions into sums of single trig functions.", "Useful before integration or Fourier analysis.", "trigreduce(sin(x)^3 * cos(x))", "trigsimp|trigexpand|trigrat"},
        {"trigrat", nullptr, "Simplification", "trigrat(expr)", nullptr, "Computes a canonical simplified form for rational trigonometric expressions.", "Stronger than trigsimp for complicated ratios of trig functions.", "trigrat(sin(3*x) / sin(x))", "trigsimp|exponentialize|demoivre"},
        {"exponentialize", nullptr, "Simplification", "exponentialize(expr)", nullptr, "Rewrites trigonometric and hyperbolic functions in terms of complex exponentials.", "Inverse of demoivre().", "exponentialize(cos(x))", "demoivre|trigrat"},
        {"demoivre", nullptr, "Simplification", "demoivre(expr)", nullptr, "Rewrites complex exponentials exp(%i*x) into cos(x) + %i*sin(x).", "Inverse of exponentialize().", "demoivre(exp(%i * x))", "exponentialize|rectform"},
        {"logcontract", nullptr, "Simplification", "logcontract(expr)", nullptr, "Combines sums and multiples of logarithms into a single logarithm.", "Transforms a*log(x) + b*log(y) into log(x^a * y^b).", "logcontract(2*log(x) - log(y))", "radcan|log"},
        {"rootscontract", nullptr, "Simplification", "rootscontract(expr)", nullptr, "Combines products of roots into a single radical.", "Transforms sqrt(a)*sqrt(b) into sqrt(a*b) when valid.", "rootscontract(sqrt(x) * sqrt(y))", "radcan|sqrt"},
        {"float", nullptr, "Simplification", "float(expr)", nullptr, "Converts exact numbers and constants into IEEE double-precision floats.", "Evaluates constants like %pi and %e numerically.", "float(%pi^2 / 6)", "bfloat|numer|fpprec"},
        {"bfloat", nullptr, "Simplification", "bfloat(expr)", nullptr, "Converts numbers and constants to arbitrary-precision bigfloats.", "Precision in decimal digits is controlled by fpprec (Settings → Floating-point precision).", "bfloat(%pi)", "float|fpprec"},
        {"num", nullptr, "Simplification", "num(expr)", nullptr, "Returns the numerator of a rational expression.", "Pair with denom() or ratsimp() to inspect fractions.", "num((x^2 - 1)/(x + 3))", "denom|ratsimp"},
        {"denom", nullptr, "Simplification", "denom(expr)", nullptr, "Returns the denominator of a rational expression.", "Returns 1 if expr is not a quotient.", "denom((x^2 - 1)/(x + 3))", "num|ratsimp"},
        {"xthru", nullptr, "Simplification", "xthru(expr)", nullptr, "Combines all terms of a sum over a common denominator without expanding.", "Preserves factored structure better than ratsimp().", "xthru(1/(x+1)^2 + 1/(x+1))", "ratsimp|combine|partfrac"},
        {"combine", nullptr, "Simplification", "combine(expr)", nullptr, "Combines fractions that already share the same denominator.", "Lighter-weight alternative to xthru() and ratsimp().", "combine(a/d + b/d)", "xthru|ratsimp"},
        {"multthru", nullptr, "Simplification", "multthru(expr)|multthru(factor, expr)", nullptr, "Distributes a factor across a sum without expanding nested subexpressions.", "Useful for selective expansion.", "multthru(x, (a + b) + (c + d)^2)", "expand"},
        {"ratexpand", nullptr, "Simplification", "ratexpand(expr)", nullptr, "Fast canonical polynomial expansion.", "Significantly faster than expand() on large polynomials.", "ratexpand((x + y + z)^3)", "expand|ratsimp"},
        {"rat", nullptr, "Simplification", "rat(expr)|rat(expr, x1, ...)", nullptr, "Converts an expression into Canonical Rational Expression (CRE) form.", "Speeds up large polynomial manipulations.", "rat((x + 1)^5)", "ratsimp|ratexpand"},
        {"matrix", nullptr, "Matrices", "matrix(row1, row2, ...)", "row1|row2", "Constructs a matrix from row lists.", "Use '.' for matrix multiplication and '^^' for matrix powers (A^^2, A^^(-1)).", "matrix([2, 1], [1, 3])|A : matrix([1, 2], [3, 4]); A . A", "invert|determinant|transpose|eigenvalues"},
        {"invert", nullptr, "Matrices", "invert(M)", nullptr, "Computes the inverse of a square matrix.", "Equivalent to M^^(-1).", "invert(matrix([2, 1], [1, 3]))", "matrix|determinant|adjoint"},
        {"determinant", nullptr, "Matrices", "determinant(M)", nullptr, "Computes the determinant of a square matrix.", "Supports symbolic and numeric matrix entries.", "determinant(matrix([a, b], [c, d]))", "matrix|invert|charpoly"},
        {"transpose", nullptr, "Matrices", "transpose(M)", nullptr, "Returns the transpose of matrix M.", "Swaps rows and columns of M.", "transpose(matrix([1, 2, 3], [4, 5, 6]))", "matrix|invert"},
        {"ident", nullptr, "Matrices", "ident(n)", nullptr, "Creates an n × n identity matrix.", "Diagonal entries are 1 and off-diagonal entries are 0.", "ident(3)", "zeromatrix|diagmatrix|matrix"},
        {"zeromatrix", nullptr, "Matrices", "zeromatrix(m, n)", nullptr, "Creates an m × n matrix filled with zeros.", "Useful for initializing matrices before element assignment.", "zeromatrix(2, 3)", "ident|ematrix"},
        {"diagmatrix", nullptr, "Matrices", "diagmatrix(n, x)", nullptr, "Creates an n × n diagonal matrix with x on the diagonal.", "Equivalent to x * ident(n).", "diagmatrix(3, lambda)", "ident|matrix"},
        {"genmatrix", nullptr, "Matrices", "genmatrix(f, m, n)", nullptr, "Generates an m × n matrix using a function or lambda of (i, j).", "Calls f(i, j) for each entry 1 <= i <= m, 1 <= j <= n.", "genmatrix(lambda([i, j], 1 / (i + j - 1)), 4, 4)", "matrix|lambda"},
        {"rank", nullptr, "Matrices", "rank(M)", nullptr, "Computes the rank of matrix M.", "Counts linearly independent rows/columns.", "rank(matrix([1, 2], [2, 4]))", "echelon|determinant"},
        {"charpoly", nullptr, "Matrices", "charpoly(M, x)", nullptr, "Computes the characteristic polynomial det(M - x*I) in variable x.", "Roots of charpoly(M, x) are the eigenvalues of M.", "charpoly(matrix([2, 1], [1, 3]), lambda)", "eigenvalues|eigenvectors|determinant"},
        {"eigenvalues", nullptr, "Matrices", "eigenvalues(M)", nullptr, "Computes the eigenvalues and their algebraic multiplicities.", "Returns [[val1, val2, ...], [mult1, mult2, ...]]. Automatically loads the eigen package.", "eigenvalues(matrix([2, 1], [1, 3]))", "eigenvectors|charpoly"},
        {"eigenvectors", nullptr, "Matrices", "eigenvectors(M)", nullptr, "Computes both eigenvalues and corresponding eigenvectors of M.", "Returns [eigenvalues_result, [eigenvectors_list]].", "eigenvectors(matrix([2, 1], [1, 3]))", "eigenvalues|charpoly"},
        {"echelon", nullptr, "Matrices", "echelon(M)", nullptr, "Reduces matrix M to row echelon form by Gaussian elimination.", "Leading nonzero entries in each row are normalized to 1.", "echelon(matrix([2, 4, 6], [1, 3, 5]))", "triangularize|rank"},
        {"triangularize", nullptr, "Matrices", "triangularize(M)", nullptr, "Returns an upper triangular form of matrix M.", "Performs fraction-free Gaussian elimination without normalizing pivots to 1.", "triangularize(matrix([2, 4], [1, 3]))", "echelon|determinant"},
        {"adjoint", nullptr, "Matrices", "adjoint(M)", nullptr, "Computes the adjugate (classical adjoint) matrix of square matrix M.", "Satisfies M . adjoint(M) = determinant(M) * I.", "adjoint(matrix([a, b], [c, d]))", "invert|determinant"},
        {"mat_trace", nullptr, "Matrices", "mat_trace(M)", nullptr, "Computes the trace (sum of diagonal entries) of a square matrix.", "Part of the linearalgebra package (auto-loaded in Maxima).", "mat_trace(matrix([2, 1], [1, 3]))", "determinant|eigenvalues"},
        {"row", nullptr, "Matrices", "row(M, i)", nullptr, "Extracts the i-th row of matrix M as a 1 × n matrix.", "Row indices are 1-based.", "row(matrix([1, 2], [3, 4]), 2)", "col|submatrix|addrow"},
        {"col", nullptr, "Matrices", "col(M, j)", nullptr, "Extracts the j-th column of matrix M as an m × 1 matrix.", "Column indices are 1-based.", "col(matrix([1, 2], [3, 4]), 1)", "row|submatrix|addcol"},
        {"addrow", nullptr, "Matrices", "addrow(M, row1, ...)", "M|row", "Appends one or more rows to matrix M.", "Returns a new matrix without mutating M.", "addrow(matrix([1, 2]), [3, 4])", "addcol|submatrix"},
        {"addcol", nullptr, "Matrices", "addcol(M, col1, ...)", "M|col", "Appends one or more columns to matrix M.", "Returns a new matrix without mutating M.", "addcol(matrix([1], [2]), [3, 4])", "addrow|submatrix"},
        {"submatrix", nullptr, "Matrices", "submatrix(i1, ..., M, j1, ...)", "i|M|j", "Deletes specified rows (before M) and columns (after M) from matrix M.", "Returns the resulting submatrix.", "submatrix(1, matrix([1, 2, 3], [4, 5, 6], [7, 8, 9]), 2)", "row|col"},
        {"atan2", nullptr, "Functions", "atan2(y, x)", nullptr, "Two-argument arctangent returning the angle in (-%pi, %pi] of point (x, y).", "Correctly determines the quadrant using the signs of both y and x.", "atan2(1, -1)", "atan|carg"},
        {"binomial", nullptr, "Functions", "binomial(n, k)", nullptr, "Binomial coefficient C(n, k) = n! / (k! (n - k)!).", "Supports symbolic and numeric arguments.", "binomial(10, 3)|binomial(n, 2)", "factorial|gamma"},
        {"beta", nullptr, "Functions", "beta(a, b)", nullptr, "Euler beta function B(a, b) = gamma(a)*gamma(b)/gamma(a + b).", "Evaluates symbolically when arguments are integers or half-integers.", "beta(2, 3)", "gamma"},
        {"bessel_j", nullptr, "Functions", "bessel_j(order, z)", nullptr, "Bessel function of the first kind J_v(z).", "Supports symbolic differentiation, integration, and numerical evaluation.", "bessel_j(0, 1.5)|diff(bessel_j(0, x), x)", "bessel_y|bessel_i|bessel_k"},
        {"bessel_y", nullptr, "Functions", "bessel_y(order, z)", nullptr, "Bessel function of the second kind Y_v(z).", "Linearly independent second solution to Bessel's differential equation.", "bessel_y(0, 1.5)", "bessel_j|bessel_i|bessel_k"},
        {"mod", nullptr, "Functions", "mod(x, y)", nullptr, "Computes x modulo y (remainder with same sign as y).", "Works for integers and real numbers.", "mod(17, 5)", "remainder|floor"},
        {"min", nullptr, "Functions", "min(x1, x2, ...)", "x1|x2", "Returns the minimum of its arguments.", "Simplifies symbolic comparisons using active assumptions.", "min(3, -2, 7)", "max|assume"},
        {"max", nullptr, "Functions", "max(x1, x2, ...)", "x1|x2", "Returns the maximum of its arguments.", "Simplifies symbolic comparisons using active assumptions.", "max(3, -2, 7)", "min|assume"},
        {"kron_delta", nullptr, "Functions", "kron_delta(i, j)", nullptr, "Kronecker delta: 1 when i = j, 0 otherwise.", "Useful in sums and matrix definitions.", "kron_delta(2, 2)", "unit_step"},
        {"unit_step", nullptr, "Functions", "unit_step(x)", nullptr, "Heaviside unit step function (0 for x <= 0, 1 for x > 0).", "Common in piecewise functions and Laplace transforms.", "unit_step(x - 2)", "signum|laplace"},
        {"plot2d", nullptr, "Plotting", "plot2d(expr, [x, xmin, xmax])|plot2d([expr1, expr2], [x, xmin, xmax], options...)", nullptr, "Plots 2D functions or parametric curves (captured inline via Gnuplot in SMaxPlus).", "SMaxPlus automatically captures the Gnuplot output of plot2d() and renders it inline with Breeze styling.", "plot2d([sin(x), cos(x)], [x, -%pi, %pi])|plot2d([parametric, cos(t), sin(t), [t, 0, 2*%pi]])", "plot3d|contour_plot|set_plot_option"},
        {"plot3d", nullptr, "Plotting", "plot3d(expr, [x, xmin, xmax], [y, ymin, ymax])", nullptr, "Plots a 3D surface z = f(x, y) (captured inline via Gnuplot in SMaxPlus).", "Supports explicit surfaces and parametric 3D surfaces.", "plot3d(sin(sqrt(x^2 + y^2)) / sqrt(x^2 + y^2 + 0.01), [x, -8, 8], [y, -8, 8])", "plot2d|contour_plot"},
        {"contour_plot", nullptr, "Plotting", "contour_plot(expr, [x, xmin, xmax], [y, ymin, ymax])", nullptr, "Plots level curves (contours) of a two-variable function.", "Captured inline by SMaxPlus just like plot2d and plot3d.", "contour_plot(x^2 - y^2, [x, -4, 4], [y, -4, 4])", "plot2d|plot3d"},
        {"set_plot_option", nullptr, "Plotting", "set_plot_option([option, value])", nullptr, "Sets a persistent default option for plot2d/plot3d.", "For example [nticks, 100] or [grid, 40, 40].", "set_plot_option([grid, 40, 40])", "plot2d|plot3d"},
        {"makelist", nullptr, "Programming", "makelist(expr, i, i0, i1)|makelist(expr, x, list)", nullptr, "Constructs a list by evaluating expr across an index range or another list.", "One of the most versatile tools for generating tables and sequences in Maxima.", "makelist(k^2, k, 1, 8)|makelist(sin(x), x, [0, %pi/6, %pi/4, %pi/2])", "map|create_list|sublist"},
        {"map", nullptr, "Programming", "map(f, list)|map(f, list1, list2, ...)", nullptr, "Applies function f to each element of a list or top-level subexpression.", "Accepts named functions or lambda expressions.", "map(factor, [x^2 - 1, x^2 - 4, x^3 - 1])", "apply|makelist|lambda"},
        {"apply", nullptr, "Programming", "apply(f, list)", nullptr, "Calls function f with the elements of list as its arguments.", "Useful for reducing lists, e.g. apply(\"+\", L) or apply(matrix, rows).", "apply(\"+\", [1, 2, 3, 4, 5])", "map|lambda"},
        {"append", nullptr, "Programming", "append(list1, list2, ...)", "list1|list2", "Concatenates two or more lists into a single list.", "Returns a new list without modifying its inputs.", "append([1, 2], [3, 4])", "cons|endcons|flatten"},
        {"cons", nullptr, "Programming", "cons(elem, list)", nullptr, "Prepends elem to the front of list.", "Returns a new list.", "cons(0, [1, 2, 3])", "endcons|append|first"},
        {"endcons", nullptr, "Programming", "endcons(elem, list)", nullptr, "Appends elem to the end of list.", "Returns a new list.", "endcons(4, [1, 2, 3])", "cons|append|last"},
        {"first", nullptr, "Programming", "first(expr)", nullptr, "Returns the first element of a list or first operand of an expression.", "Pair with rest() and last().", "first([10, 20, 30])", "rest|last|length"},
        {"rest", nullptr, "Programming", "rest(expr)|rest(expr, n)", nullptr, "Returns a list or expression with the first (or first n) elements removed.", "Negative n drops from the end instead.", "rest([10, 20, 30])", "first|last"},
        {"last", nullptr, "Programming", "last(expr)", nullptr, "Returns the last element of a list or expression.", "Counterpart to first().", "last([10, 20, 30])", "first|rest"},
        {"length", nullptr, "Programming", "length(expr)", nullptr, "Returns the number of elements in a list, set, or matrix rows.", "Also returns the number of operands of a compound expression.", "length([a, b, c, d])", "first|last"},
        {"reverse", nullptr, "Programming", "reverse(list)", nullptr, "Reverses the order of elements in a list.", "Returns a new reversed list.", "reverse([1, 2, 3, 4])", "sort"},
        {"sort", nullptr, "Programming", "sort(list)|sort(list, predicate)", nullptr, "Sorts a list in ascending order or by a custom comparator.", "Default comparator is orderlessp.", "sort([5, 2, 9, 1])|sort([5, 2, 9, 1], \">\")", "reverse|unique"},
        {"sublist", nullptr, "Programming", "sublist(list, predicate)", nullptr, "Filters a list, keeping elements for which predicate returns true.", "Accepts a named predicate or lambda.", "sublist([1, 2, 3, 4, 5, 6, 7], primep)", "makelist|map|lambda"},
        {"unique", nullptr, "Programming", "unique(list)", nullptr, "Removes duplicate elements from a list.", "Returns a sorted list of unique elements.", "unique([3, 1, 2, 1, 3])", "setify|sort"},
        {"flatten", nullptr, "Programming", "flatten(expr)", nullptr, "Flattens nested lists into a single flat list.", "Recursively removes nested occurrences of the main operator.", "flatten([[1, 2], [3, [4, 5]]])", "append"},
        {"setify", nullptr, "Programming", "setify(list)", nullptr, "Converts a list into a mathematical set.", "Use union(), intersection(), and setdifference() on sets.", "setify([1, 2, 2, 3])", "union|intersection|setdifference"},
        {"union", nullptr, "Programming", "union(s1, s2, ...)", "s1|s2", "Returns the union of two or more sets.", "Sets can be written as {1, 2, 3} or created with setify().", "union({1, 2}, {2, 3})", "intersection|setdifference|setify"},
        {"intersection", nullptr, "Programming", "intersection(s1, s2, ...)", "s1|s2", "Returns the intersection of two or more sets.", "Elements present in every input set.", "intersection({1, 2, 3}, {2, 3, 4})", "union|setdifference"},
        {"setdifference", nullptr, "Programming", "setdifference(s1, s2)", nullptr, "Returns elements in set s1 that are not in set s2.", "Set complement s1 \\ s2.", "setdifference({1, 2, 3}, {2})", "union|intersection"},
        {"block", nullptr, "Programming", "block([v1, v2], expr1, expr2, ...)", "[vars]|expr1", "Groups statements with optional local variables and returns the last value.", "Use return(val) inside a block to exit early.", "block([s : 0], for k:1 thru 5 do s : s + k^2, s)", "return|local|lambda"},
        {"lambda", nullptr, "Programming", "lambda([x1, x2], expr)", "[args]|expr", "Defines an anonymous function.", "Useful with map(), sublist(), genmatrix(), and sort().", "map(lambda([x], x^2 + 1), [1, 2, 3, 4])", "map|define|block"},
        {"define", nullptr, "Programming", "define(f(x), expr)", nullptr, "Defines a function while evaluating its right-hand side immediately.", "Unlike := (which quotes its body), define() evaluates expr first — essential when defining a function from diff() or integrate().", "define(df(x), diff(sin(x^2), x)); df(1)", "fundef|lambda"},
        {"fundef", nullptr, "Programming", "fundef(f)", nullptr, "Returns the definition of a user-defined function f.", "Pass the function name without parentheses.", "f(x) := x^2 + 1; fundef(f)", "define|functions"},
        {"assume", nullptr, "Programming", "assume(pred1, pred2, ...)", "pred", "Adds mathematical assumptions (like x > 0) to Maxima's facts database.", "Prevents Maxima from asking interactive sign questions during integrate() or limit().", "assume(a > 0); integrate(exp(-a*x), x, 0, inf)", "forget|facts|declare|is"},
        {"forget", nullptr, "Programming", "forget(pred1, ...)", "pred", "Removes previously added assumptions from the facts database.", "Use forget(facts()) to clear all assumptions.", "forget(a > 0)", "assume|facts"},
        {"facts", nullptr, "Programming", "facts()|facts(var)", nullptr, "Lists active assumptions and declarations in the current session.", "With a variable argument, shows only facts relevant to that symbol.", "facts()", "assume|forget|declare"},
        {"declare", nullptr, "Programming", "declare(sym, feature)", nullptr, "Declares mathematical properties of a symbol (integer, real, complex, constant, even, odd, etc.).", "Used by simplification, integration, and complex arithmetic routines.", "declare(n, integer); sin(n * %pi)", "assume|featurep|facts"},
        {"featurep", nullptr, "Programming", "featurep(sym, feature)", nullptr, "Tests whether a symbol has a declared or deduced property.", "Returns true or false.", "featurep(4, even)", "declare|is"},
        {"is", nullptr, "Programming", "is(pred)", nullptr, "Evaluates a boolean predicate using current assumptions and facts.", "Returns true, false, or unknown.", "is(equal((x + 1)^2, x^2 + 2*x + 1))", "equal|assume"},
        {"equal", nullptr, "Programming", "equal(a, b)", nullptr, "Represents mathematical equivalence (as opposed to syntactic '=').", "Evaluate with is(equal(a, b)).", "is(equal(sin(x)^2 + cos(x)^2, 1))", "is|notequal"},
        {"kill", nullptr, "Programming", "kill(sym1, ...)|kill(all)", "sym", "Removes variable bindings, function definitions, or all session state.", "Use kill(x) to clear one symbol, kill(values) for variables, or kill(all) to reset everything.", "kill(x)|kill(all)", "remvalue|remfunction|values|functions"},
        {"load", nullptr, "Programming", "load(package)", nullptr, "Loads a Maxima share package (e.g., eigen, vect, draw, functs, stats).", "After load(), SMaxPlus automatically indexes newly loaded package symbols for completion.", "load(functs)|load(vect)", "apropos|describe"},
        {"print", nullptr, "Programming", "print(expr1, expr2, ...)", "expr", "Displays expressions and returns the last argument.", "Useful for debugging inside blocks and loops.", "print(\"Result =\", 42)", "disp|string"},
        {"tex1", nullptr, "Programming", "tex1(expr)", nullptr, "Returns the LaTeX representation of expr as a string.", "Used internally by SMaxPlus to render native 2D math.", "tex1(integrate(x^2, x))", "string"},
        {"string", nullptr, "Programming", "string(expr)", nullptr, "Converts an expression into its linear 1D Maxima string representation.", "Useful for string manipulation and inspection.", "string(x^2 / (x + 1))", "tex1|eval_string"},
        {"describe", nullptr, "Programming", "describe(topic)|describe(topic, exact)", nullptr, "Looks up documentation in the Maxima manual (tip: use ? topic or F1 in SMaxPlus).", "In SMaxPlus you can also type ? topic or ?? topic in a Math cell to open the Reference panel directly.", "? integrate|?? trig", "apropos"},
        {"apropos", nullptr, "Programming", "apropos(substring)", nullptr, "Lists all Maxima symbols whose names contain the given substring.", "Helpful for discovering package functions and option flags.", "apropos(\"trig\")", "describe"},
        {"errcatch", nullptr, "Programming", "errcatch(expr)", nullptr, "Evaluates expr and catches Maxima errors, returning [result] or [].", "Prevents errors from aborting a block or loop.", "errcatch(1 / 0)", "block"},
        {"return", nullptr, "Programming", "return(val)", nullptr, "Exits the enclosing block() or loop immediately with value val.", "Only valid inside block() or a do-loop.", "block([x : 5], if x > 3 then return(x^2), 0)", "block"},
        {"local", nullptr, "Programming", "local(sym1, sym2, ...)", "sym", "Localizes symbol properties and function definitions within a block().", "Must appear as the first expression inside block().", "block(local(f), f(x) := x + 1, f(5))", "block"},
        {"if", "keyword", "Programming", "if cond then expr1 else expr2", nullptr, "Conditional branching expression.", "Supports elseif clauses: if c1 then e1 elseif c2 then e2 else e3.", "if 5 > 3 then \"yes\" else \"no\"", "is|block"},
        {"for", "keyword", "Programming", "for i : start thru stop do expr|for x in list do expr", nullptr, "Loop construct supporting numeric ranges, steps, while/unless, and list iteration.", "Returns done unless exited early with return().", "block([s : 0], for i : 1 thru 10 do s : s + i, s)", "block|makelist"},
    };
    static constexpr UnaryRow kUnaryFunctions[] = {
        {"sin", "Sine function (argument in radians).", "sin(%pi / 6)", "cos|asin|trigsimp"},
        {"cos", "Cosine function (argument in radians).", "cos(%pi / 3)", "sin|acos|trigsimp"},
        {"tan", "Tangent function sin(x)/cos(x).", "tan(%pi / 4)", "sin|cos|atan"},
        {"cot", "Cotangent function cos(x)/sin(x).", "cot(%pi / 4)", "tan"},
        {"sec", "Secant function 1/cos(x).", "sec(%pi / 3)", "cos"},
        {"csc", "Cosecant function 1/sin(x).", "csc(%pi / 6)", "sin"},
        {"asin", "Inverse sine (arcsine) returning values in [-%pi/2, %pi/2].", "asin(1/2)", "sin|acos"},
        {"acos", "Inverse cosine (arccosine) returning values in [0, %pi].", "acos(1/2)", "cos|asin"},
        {"atan", "Inverse tangent (arctangent) returning values in (-%pi/2, %pi/2).", "atan(1)", "tan|atan2"},
        {"sinh", "Hyperbolic sine (exp(x) - exp(-x))/2.", "sinh(x)", "cosh|asinh"},
        {"cosh", "Hyperbolic cosine (exp(x) + exp(-x))/2.", "cosh(x)", "sinh|acosh"},
        {"tanh", "Hyperbolic tangent sinh(x)/cosh(x).", "tanh(x)", "sinh|cosh|atanh"},
        {"asinh", "Inverse hyperbolic sine.", "asinh(1)", "sinh"},
        {"acosh", "Inverse hyperbolic cosine.", "acosh(2)", "cosh"},
        {"atanh", "Inverse hyperbolic tangent.", "atanh(1/2)", "tanh"},
        {"exp", "Exponential function %e^x.", "exp(%i * %pi)", "log|%e"},
        {"log", "Natural logarithm (base %e).", "log(%e^3)", "exp|logcontract"},
        {"sqrt", "Principal square root x^(1/2).", "sqrt(72)", "radcan|rootscontract"},
        {"abs", "Absolute value |x|.", "abs(-7)", "cabs|signum"},
        {"signum", "Sign function (-1, 0, or 1).", "signum(-5)", "abs|unit_step"},
        {"floor", "Largest integer less than or equal to x.", "floor(%pi)", "ceiling|round"},
        {"ceiling", "Smallest integer greater than or equal to x.", "ceiling(%pi)", "floor|round"},
        {"round", "Rounds x to the nearest integer.", "round(3.7)", "floor|ceiling"},
        {"factorial", "Factorial function n! (also written n!).", "factorial(10)", "gamma|binomial"},
        {"gamma", "Euler gamma function Γ(x).", "gamma(1/2)", "factorial|beta"},
        {"erf", "Gauss error function (2/sqrt(%pi)) * integrate(exp(-t^2), t, 0, x).", "erf(1.0)", "erfc|integrate"},
        {"erfc", "Complementary error function 1 - erf(x).", "erfc(1.0)", "erf"},
        {"zeta", "Riemann zeta function ζ(s).", "zeta(2)", "sum|%pi"},
        {"lambert_w", "Principal branch of the Lambert W function (inverse of w*exp(w)).", "lambert_w(1.0)", "exp|log"},
        {"primep", "Tests whether an integer is prime.", "primep(104729)", "next_prime|ifactors"},
        {"next_prime", "Returns the smallest prime strictly greater than n.", "next_prime(100)", "prev_prime|primep"},
        {"prev_prime", "Returns the largest prime strictly less than n.", "prev_prime(100)", "next_prime|primep"},
        {"ifactors", "Computes the prime factorization of an integer as [[p, e], ...].", "ifactors(360)", "factor|divisors"},
        {"divisors", "Returns the set of positive divisors of integer n.", "divisors(24)", "ifactors|totient"},
        {"totient", "Euler's totient function φ(n).", "totient(36)", "divisors|primep"},
        {"fib", "Computes the n-th Fibonacci number.", "fib(20)", "binomial"},
    };
    static constexpr ValueRow kValues[] = {
        {"%pi", "constant", "The mathematical constant π ≈ 3.141592653589793.", "Exact symbolic constant; convert numerically with float(%pi) or bfloat(%pi).", "float(%pi)|sin(%pi / 4)", "%e|%i|float"},
        {"%e", "constant", "Euler's number e ≈ 2.718281828459045 (base of natural logarithms).", "Equivalent to exp(1).", "log(%e)|float(%e)", "exp|log|%pi"},
        {"%i", "constant", "Imaginary unit i = sqrt(-1).", "Use with rectform(), polarform(), realpart(), imagpart().", "%e^(%i * %pi) + 1|(1 + %i)^2", "rectform|polarform|conjugate"},
        {"%phi", "constant", "Golden ratio φ = (1 + sqrt(5)) / 2 ≈ 1.6180339887.", "Satisfies %phi^2 = %phi + 1.", "float(%phi)|tellrat(%phi^2 - %phi - 1)", "fib|%pi"},
        {"%gamma", "constant", "Euler-Mascheroni constant γ ≈ 0.5772156649.", "Appears in limits and derivatives of the gamma function.", "float(%gamma)", "gamma|zeta"},
        {"inf", "constant", "Positive real infinity (+∞).", "Used in limit(), integrate(), and sum().", "limit(1/x, x, inf)|integrate(exp(-x), x, 0, inf)", "minf|infinity|limit"},
        {"minf", "constant", "Negative real infinity (−∞).", "Used as lower bound in integrate() and limit().", "integrate(exp(-x^2), x, minf, inf)", "inf|limit"},
        {"infinity", "constant", "Complex infinity (infinite magnitude, undefined direction).", "Returned by two-sided limits like limit(1/x, x, 0).", "limit(1/x, x, 0)", "inf|minf|und"},
        {"und", "constant", "Undefined result (e.g., non-existent limit).", "Returned when a limit does not exist and is not bounded.", "limit(x * sin(x), x, inf)", "ind|infinity"},
        {"ind", "constant", "Indefinite but bounded result (e.g., limit(sin(x), x, inf)).", "Indicates oscillation within finite bounds.", "limit(sin(x), x, inf)", "und|limit"},
        {"true", "constant", "Boolean truth value.", "Used with predicates and option variables.", "is(2 + 2 = 4)", "false|is"},
        {"false", "constant", "Boolean false value.", "Used with predicates and option variables.", "is(2 + 2 = 5)", "true|is"},
        {"numer", "variable", "Option variable: when true, evaluates symbolic expressions numerically.", "Often passed as a flag to ev() or after a comma, e.g. sqrt(2), numer.", "sin(1) + %pi, numer", "float|ev|fpprec"},
        {"fpprec", "variable", "Option variable controlling the decimal precision of bigfloat (bfloat) arithmetic.", "Can also be configured in SMaxPlus Settings.", "fpprec : 40; bfloat(%pi)", "bfloat|float"},
        {"simpsum", "variable", "Option variable: when true, simplifies symbolic sum() expressions into closed forms.", "Pass after a comma: sum(k, k, 1, n), simpsum.", "sum(k^2, k, 1, n), simpsum", "sum"},
        {"algebraic", "variable", "Option variable: when true, rationalizes algebraic integers in denominators.", "Useful with ratsimp() when denominators contain square roots.", "ratsimp(1 / (1 + sqrt(2))), algebraic : true", "ratsimp|radcan"},
        {"domain", "variable", "Option variable ('real' or 'complex') controlling radical simplification rules.", "In complex domain, sqrt(x^2) is not simplified to abs(x).", "domain : complex; sqrt(x^2)", "radcan|declare"},
        {"values", "variable", "System list of all currently bound user variables in the Maxima session.", "Also mirrored live in the SMaxPlus Symbols panel.", "values", "functions|kill"},
        {"functions", "variable", "System list of all currently defined user functions in the Maxima session.", "Also mirrored live in the SMaxPlus Symbols panel.", "functions", "values|fundef|kill"},
        {"all", "constant", "Special argument used with kill(all) or reset() to target all session definitions.", "Example: kill(all) clears all user variables, functions, and assumptions.", "kill(all)", "kill|values|functions"},
    };

    struct CatalogData {
        QVector<MaximaDocEntry> entries;
        QHash<QString, int> index;
    };
    static const CatalogData kData = [] {
        auto splitPipe = [](const char *s) -> QStringList {
            return (s && *s) ? QString::fromUtf8(s).split(QLatin1Char('|')) : QStringList{};
        };
        auto parseSigParams = [](const QString &sig) -> QStringList {
            const int open = sig.indexOf(QLatin1Char('('));
            const int close = sig.lastIndexOf(QLatin1Char(')'));
            if (open < 0 || close <= open) return {};
            const QString inner = sig.mid(open + 1, close - open - 1).trimmed();
            if (inner.isEmpty()) return {};
            QStringList params;
            int depth = 0, start = 0;
            for (int i = 0; i <= inner.size(); ++i) {
                const QChar ch = (i < inner.size()) ? inner.at(i) : QChar();
                if (ch == QLatin1Char('(') || ch == QLatin1Char('[')) ++depth;
                else if (ch == QLatin1Char(')') || ch == QLatin1Char(']')) --depth;
                else if (i == inner.size() || (ch == QLatin1Char(',') && depth == 0)) {
                    const QString p = inner.mid(start, i - start).trimmed();
                    if (!p.isEmpty()) params.append(p);
                    start = i + 1;
                }
            }
            return params;
        };

        CatalogData data;
        data.entries.reserve(std::size(kFunctions) + std::size(kUnaryFunctions) + std::size(kValues));
        auto push = [&](MaximaDocEntry e) {
            data.index.insert(e.name.toLower(), data.entries.size());
            data.entries.append(std::move(e));
        };
        for (const auto &r : kFunctions) {
            QStringList sigs = splitPipe(r.sigs);
            QStringList params = r.paramsOverride ? splitPipe(r.paramsOverride)
                                                  : (sigs.isEmpty() ? QStringList{} : parseSigParams(sigs.first()));
            push({QString::fromUtf8(r.name),
                  r.kind ? QString::fromUtf8(r.kind) : QStringLiteral("function"),
                  QString::fromUtf8(r.category), std::move(sigs), std::move(params),
                  QString::fromUtf8(r.summary), QString::fromUtf8(r.details),
                  splitPipe(r.examples), splitPipe(r.seeAlso)});
        }
        const QString fn = QStringLiteral("function");
        const QString fnCat = QStringLiteral("Functions");
        for (const auto &r : kUnaryFunctions) {
            const QString name = QString::fromUtf8(r.name);
            const QString summary = QString::fromUtf8(r.summary);
            push({name, fn, fnCat, {name + QStringLiteral("(x)")}, {QStringLiteral("x")},
                  summary, summary, {QString::fromUtf8(r.example)}, splitPipe(r.seeAlso)});
        }
        const QString constCat = QStringLiteral("Constants");
        for (const auto &r : kValues) {
            const QString name = QString::fromUtf8(r.name);
            push({name, QString::fromUtf8(r.kind), constCat, {name}, {},
                  QString::fromUtf8(r.summary), QString::fromUtf8(r.details),
                  splitPipe(r.examples), splitPipe(r.seeAlso)});
        }
        return data;
    }();

    m_catalog = kData.entries;
    m_catalogIndex = kData.index;
}
