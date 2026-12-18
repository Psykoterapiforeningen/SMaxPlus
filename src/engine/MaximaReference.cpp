#include "MaximaReference.h"
#include "MaximaSession.h"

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

QString MaximaReference::maximaExecutable() const
{
    return m_executable;
}

void MaximaReference::setProcessTimeoutMs(int timeoutMs)
{
    m_processTimeoutMs = qMax(50, timeoutMs);
}

int MaximaReference::processTimeoutMs() const
{
    return m_processTimeoutMs;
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

int MaximaReference::indexedSymbolCount() const
{
    return m_indexedSymbols.size();
}

bool MaximaReference::manualLoading() const { return m_manualLoading; }
QString MaximaReference::currentManualTopic() const { return m_currentManualTopic; }
QString MaximaReference::currentManualText() const { return m_currentManualText; }
QVariantList MaximaReference::currentManualBlocks() const { return m_currentManualBlocks; }
QString MaximaReference::currentManualError() const { return m_currentManualError; }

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
        const QChar ch = text.at(i);
        const QChar next = (i + 1 < pos) ? text.at(i + 1) : QChar();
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
            if (ch == QLatin1Char('\\') && i + 1 < pos) {
                ++i;
            } else if (ch == QLatin1Char('"')) {
                inString = false;
            }
            continue;
        }
        if (ch == QLatin1Char('/') && next == QLatin1Char('*')) {
            commentDepth = 1;
            ++i;
        } else if (ch == QLatin1Char('"')) {
            inString = true;
        }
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
            if (t.isEmpty() || t.startsWith(QStringLiteral(";;;")) || t.startsWith(QStringLiteral("describe(")) || t.startsWith(QStringLiteral(":lisp"))) {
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
        const QChar ch = text.at(i);
        const QChar next = (i + 1 < pos) ? text.at(i + 1) : QChar();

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
            if (ch == QLatin1Char('\\') && i + 1 < pos) {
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

            QVariantMap item;
            item.insert(QStringLiteral("name"), baseName);
            item.insert(QStringLiteral("kind"), QStringLiteral("function"));
            item.insert(QStringLiteral("category"), QStringLiteral("Session"));
            item.insert(QStringLiteral("signature"), map.value(QStringLiteral("name")).toString());
            item.insert(QStringLiteral("summary"), def);
            item.insert(QStringLiteral("source"), QStringLiteral("session"));
            appendRanked(scored, {std::move(item), sc + 50, baseName, {}}, maxResults, better);
        }
        for (const QVariant &v : userVariables) {
            const QVariantMap map = v.toMap();
            const QString name = map.value(QStringLiteral("name")).toString().trimmed();
            if (name.isEmpty()) continue;
            const QString val = map.value(QStringLiteral("value")).toString();
            const int sc = scoreMatch(name, val, QStringLiteral("Session"));
            if (sc < 0) continue;
            seen.insert(name);

            QVariantMap item;
            item.insert(QStringLiteral("name"), name);
            item.insert(QStringLiteral("kind"), QStringLiteral("variable"));
            item.insert(QStringLiteral("category"), QStringLiteral("Session"));
            item.insert(QStringLiteral("signature"), name);
            item.insert(QStringLiteral("summary"), QStringLiteral("%1 : %2").arg(name, val));
            item.insert(QStringLiteral("source"), QStringLiteral("session"));
            appendRanked(scored, {std::move(item), sc + 40, name, {}}, maxResults, better);
        }
    }

    // Curated catalog
    for (const MaximaDocEntry &entry : m_catalog) {
        if (filterCat && entry.category != category) {
            continue;
        }
        const int sc = scoreMatch(entry.name, entry.summary + QLatin1Char(' ') + entry.details, entry.category);
        if (sc < 0) {
            continue;
        }
        if (seen.contains(entry.name)) {
            continue;
        }
        seen.insert(entry.name);

        QVariantMap item;
        item.insert(QStringLiteral("name"), entry.name);
        item.insert(QStringLiteral("kind"), entry.kind);
        item.insert(QStringLiteral("category"), entry.category);
        item.insert(QStringLiteral("signature"), entry.signatures.isEmpty() ? entry.name : entry.signatures.first());
        item.insert(QStringLiteral("summary"), entry.summary);
        item.insert(QStringLiteral("source"), QStringLiteral("builtin"));
        appendRanked(scored, {std::move(item), sc + 20, entry.name, {}}, maxResults, better);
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
            continue;
        }
        QVariantMap item;
        item.insert(QStringLiteral("name"), entry.name);
        item.insert(QStringLiteral("kind"), QStringLiteral("symbol"));
        item.insert(QStringLiteral("category"), QStringLiteral("Maxima Manual"));
        item.insert(QStringLiteral("signature"), entry.name);
        item.insert(QStringLiteral("summary"), QStringLiteral("Official Maxima manual topic"));
        item.insert(QStringLiteral("source"), entry.indexedSource);
        out.append(item);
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

    // 1. Check curated catalog
    const auto it = m_catalogIndex.constFind(trimmed.toLower());
    if (it != m_catalogIndex.constEnd()) {
        const MaximaDocEntry &e = m_catalog.at(it.value());
        out.insert(QStringLiteral("found"), true);
        out.insert(QStringLiteral("curated"), true);
        out.insert(QStringLiteral("name"), e.name);
        out.insert(QStringLiteral("kind"), e.kind);
        out.insert(QStringLiteral("category"), e.category);
        out.insert(QStringLiteral("signatures"), e.signatures);
        out.insert(QStringLiteral("params"), e.params);
        out.insert(QStringLiteral("summary"), e.summary);
        out.insert(QStringLiteral("details"), e.details);
        out.insert(QStringLiteral("examples"), e.examples);
        out.insert(QStringLiteral("seeAlso"), e.seeAlso);
        out.insert(QStringLiteral("source"), QStringLiteral("builtin"));
        return out;
    }

    // 2. Check user-defined functions
    for (const QVariant &v : userFunctions) {
        const QVariantMap map = v.toMap();
        QString baseName;
        QStringList params;
        parseUserFunctionSpec(map.value(QStringLiteral("name")).toString(), &baseName, &params);
        if (baseName.compare(trimmed, Qt::CaseInsensitive) == 0) {
            out.insert(QStringLiteral("found"), true);
            out.insert(QStringLiteral("curated"), false);
            out.insert(QStringLiteral("name"), baseName);
            out.insert(QStringLiteral("kind"), QStringLiteral("function"));
            out.insert(QStringLiteral("category"), QStringLiteral("Session"));
            out.insert(QStringLiteral("signatures"), QStringList{map.value(QStringLiteral("name")).toString()});
            out.insert(QStringLiteral("params"), params);
            out.insert(QStringLiteral("summary"), QStringLiteral("User-defined function in the active Maxima session."));
            out.insert(QStringLiteral("details"), map.value(QStringLiteral("definition")).toString());
            out.insert(QStringLiteral("examples"), QStringList{map.value(QStringLiteral("name")).toString()});
            out.insert(QStringLiteral("seeAlso"), QStringList{});
            out.insert(QStringLiteral("source"), QStringLiteral("session"));
            return out;
        }
    }

    // 3. Check user-defined variables
    for (const QVariant &v : userVariables) {
        const QVariantMap map = v.toMap();
        const QString varName = map.value(QStringLiteral("name")).toString().trimmed();
        if (varName.compare(trimmed, Qt::CaseInsensitive) == 0) {
            out.insert(QStringLiteral("found"), true);
            out.insert(QStringLiteral("curated"), false);
            out.insert(QStringLiteral("name"), varName);
            out.insert(QStringLiteral("kind"), QStringLiteral("variable"));
            out.insert(QStringLiteral("category"), QStringLiteral("Session"));
            out.insert(QStringLiteral("signatures"), QStringList{varName});
            out.insert(QStringLiteral("params"), QStringList{});
            out.insert(QStringLiteral("summary"), QStringLiteral("User-defined variable in the active Maxima session."));
            out.insert(QStringLiteral("details"), QStringLiteral("%1 : %2").arg(varName, map.value(QStringLiteral("value")).toString()));
            out.insert(QStringLiteral("examples"), QStringList{varName});
            out.insert(QStringLiteral("seeAlso"), QStringList{});
            out.insert(QStringLiteral("source"), QStringLiteral("session"));
            return out;
        }
    }

    // 4. Fallback topic entry (to be populated asynchronously by Maxima describe())
    out.insert(QStringLiteral("found"), true);
    out.insert(QStringLiteral("curated"), false);
    out.insert(QStringLiteral("name"), trimmed);
    out.insert(QStringLiteral("kind"), QStringLiteral("symbol"));
    out.insert(QStringLiteral("category"), QStringLiteral("Maxima Manual"));
    out.insert(QStringLiteral("signatures"), QStringList{trimmed});
    out.insert(QStringLiteral("params"), QStringList{});
    out.insert(QStringLiteral("summary"), QStringLiteral("Maxima manual reference topic."));
    out.insert(QStringLiteral("details"), QString());
    out.insert(QStringLiteral("examples"), QStringList{});
    out.insert(QStringLiteral("seeAlso"), QStringList{});
    out.insert(QStringLiteral("source"), QStringLiteral("indexed"));
    return out;
}

void MaximaReference::fetchManualEntry(const QString &topic)
{
    const QString trimmed = topic.trimmed();
    m_currentManualTopic = trimmed;
    m_currentManualError.clear();

    if (trimmed.isEmpty()) {
        m_manualLoading = false;
        m_currentManualText.clear();
        m_currentManualBlocks.clear();
        Q_EMIT manualStateChanged();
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
        m_manualLoading = false;
        m_currentManualText.clear();
        m_currentManualBlocks.clear();
        m_currentManualError = QStringLiteral("Maxima executable not available for live manual lookup.");
        Q_EMIT manualStateChanged();
        return;
    }

    // Cancel any previous in-flight lookup
    if (m_manualProcess) {
        QProcess *prev = m_manualProcess;
        m_manualProcess = nullptr;
        reapProcessAsync(prev);
    }

    m_manualLoading = true;
    m_currentManualText.clear();
    m_currentManualBlocks.clear();
    Q_EMIT manualStateChanged();

    auto *proc = new QProcess(this);
    auto *timer = new QTimer(proc);
    timer->setSingleShot(true);
    m_manualProcess = proc;
    proc->setProcessChannelMode(QProcess::SeparateChannels);

    connect(timer, &QTimer::timeout, this, [this, proc, trimmed]() {
        if (m_manualProcess != proc) {
            return;
        }
        m_manualProcess = nullptr;
        reapProcessAsync(proc);
        if (m_currentManualTopic == trimmed) {
            m_manualLoading = false;
            m_currentManualText.clear();
            m_currentManualBlocks.clear();
            m_currentManualError = QStringLiteral("Maxima manual lookup timed out.");
            Q_EMIT manualStateChanged();
        }
    });

    connect(proc, &QProcess::finished, this, [this, proc, timer, trimmed, cacheKey](int exitCode, QProcess::ExitStatus exitStatus) {
        timer->stop();
        if (m_manualProcess != proc) {
            proc->deleteLater();
            return;
        }
        const QString stdoutText = QString::fromUtf8(proc->readAllStandardOutput());
        const bool ok = (exitStatus == QProcess::NormalExit && exitCode == 0);
        const QString cleaned = ok ? cleanDescribeOutput(stdoutText, trimmed) : QString();
        if (ok) {
            const qsizetype cost = (cacheKey.size() + cleaned.size()) * sizeof(QChar) + sizeof(QString) * 2;
            m_manualCache.insert(cacheKey, new QString(cleaned), cost);
        }

        m_manualProcess = nullptr;
        proc->deleteLater();

        if (m_currentManualTopic == trimmed) {
            m_manualLoading = false;
            m_currentManualText = cleaned;
            m_currentManualBlocks = parseManualBlocks(cleaned);
            if (!ok) {
                m_currentManualError = QStringLiteral("Failed to run Maxima manual lookup.");
            } else if (cleaned.isEmpty()) {
                m_currentManualError = QStringLiteral("No exact Maxima manual entry found for \"%1\".").arg(trimmed);
            } else {
                m_currentManualError.clear();
            }
            Q_EMIT manualStateChanged();
        }
    });

    connect(proc, &QProcess::errorOccurred, this, [this, proc, timer, trimmed](QProcess::ProcessError err) {
        if (err != QProcess::FailedToStart) {
            return;
        }
        timer->stop();
        if (m_manualProcess != proc) {
            proc->deleteLater();
            return;
        }
        m_manualProcess = nullptr;
        proc->deleteLater();
        if (m_currentManualTopic == trimmed) {
            m_manualLoading = false;
            m_currentManualText.clear();
            m_currentManualBlocks.clear();
            m_currentManualError = QStringLiteral("Failed to run Maxima manual lookup.");
            Q_EMIT manualStateChanged();
        }
    });

    const QString escaped = MaximaSession::escapeForMaximaString(trimmed);
    // Bind *standard-input* and *query-io* to in-memory string streams containing "all\n"
    // so multi-entry describe() prompts work reliably across all Lisp backends (including ECL,
    // where clear-input flushes buffered OS pipe stdin and would otherwise cause EOF).
    const QString batchExpr = QStringLiteral(
        ":lisp (let ((*standard-input* (make-string-input-stream (format nil \"all~%\"))) "
        "(*query-io* (make-two-way-stream (make-string-input-stream (format nil \"all~%\")) *standard-output*))) "
        "(meval (list (quote ($describe)) \"%1\" (quote $exact))) (values))")
                                  .arg(escaped);
    timer->start(m_processTimeoutMs);
    proc->start(m_executable, {QStringLiteral("--very-quiet"), QStringLiteral("--batch-string=%1").arg(batchExpr)});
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

    auto *proc = new QProcess(this);
    auto *timer = new QTimer(proc);
    timer->setSingleShot(true);
    m_indexProcess = proc;
    proc->setProcessChannelMode(QProcess::SeparateChannels);

    connect(timer, &QTimer::timeout, this, [this, proc]() {
        if (m_indexProcess != proc) {
            return;
        }
        m_indexProcess = nullptr;
        reapProcessAsync(proc);
    });

    connect(proc, &QProcess::finished, this, [this, proc, timer, cachePath, cacheHeader](int, QProcess::ExitStatus) {
        timer->stop();
        if (m_indexProcess != proc) {
            proc->deleteLater();
            return;
        }
        const QString stdoutText = QString::fromUtf8(proc->readAllStandardOutput());
        const QStringList parsed = parseAproposOutput(stdoutText);
        m_indexProcess = nullptr;
        proc->deleteLater();

        if (!parsed.isEmpty()) {
            writeSymbolCache(cachePath, cacheHeader, parsed);
            m_indexedSymbols = parsed;
            Q_EMIT indexedSymbolsChanged();
        }
    });

    connect(proc, &QProcess::errorOccurred, this, [this, proc, timer](QProcess::ProcessError err) {
        if (err != QProcess::FailedToStart) {
            return;
        }
        timer->stop();
        if (m_indexProcess != proc) {
            proc->deleteLater();
            return;
        }
        m_indexProcess = nullptr;
        proc->deleteLater();
    });

    timer->start(m_processTimeoutMs);
    proc->start(m_executable, {QStringLiteral("--very-quiet"), QStringLiteral("--batch-string=linel:10000$ display2d:false$ apropos(\"\");")});
}

void MaximaReference::initCatalog()
{
    m_catalog.clear();
    m_catalogIndex.clear();

    auto add = [&](const QString &name,
                   const QString &kind,
                   const QString &category,
                   const QStringList &signatures,
                   const QStringList &params,
                   const QString &summary,
                   const QString &details,
                   const QStringList &examples,
                   const QStringList &seeAlso = {}) {
        MaximaDocEntry e;
        e.name = name;
        e.kind = kind;
        e.category = category;
        e.signatures = signatures;
        e.params = params;
        e.summary = summary;
        e.details = details;
        e.examples = examples;
        e.seeAlso = seeAlso;
        m_catalogIndex.insert(name.toLower(), m_catalog.size());
        m_catalog.append(std::move(e));
    };

    const QString fn = QStringLiteral("function");
    const QString ct = QStringLiteral("constant");
    const QString vr = QStringLiteral("variable");
    const QString kw = QStringLiteral("keyword");

    // ── Calculus ────────────────────────────────────────────────────────────
    add(QStringLiteral("diff"), fn, QStringLiteral("Calculus"),
        {QStringLiteral("diff(expr, x)"), QStringLiteral("diff(expr, x, n)"), QStringLiteral("diff(expr, x1, n1, x2, n2)")},
        {QStringLiteral("expr"), QStringLiteral("x")},
        QStringLiteral("Computes symbolic derivatives of an expression."),
        QStringLiteral("Differentiates expr with respect to x (optionally n times, or mixed partials with multiple variable/order pairs)."),
        {QStringLiteral("diff(sin(x) * exp(x), x)"), QStringLiteral("diff(x^4 + 3*x^2, x, 2)")},
        {QStringLiteral("integrate"), QStringLiteral("at"), QStringLiteral("gradef")});

    add(QStringLiteral("integrate"), fn, QStringLiteral("Calculus"),
        {QStringLiteral("integrate(expr, x)"), QStringLiteral("integrate(expr, x, a, b)")},
        {QStringLiteral("expr"), QStringLiteral("x")},
        QStringLiteral("Computes indefinite or definite symbolic integrals."),
        QStringLiteral("With two arguments computes an antiderivative of expr with respect to x. With four arguments evaluates the definite integral from a to b (including inf and minf)."),
        {QStringLiteral("integrate(x^2 / (1 + x^2), x)"), QStringLiteral("integrate(exp(-x^2), x, 0, inf)")},
        {QStringLiteral("diff"), QStringLiteral("quad_qags"), QStringLiteral("residue")});

    add(QStringLiteral("limit"), fn, QStringLiteral("Calculus"),
        {QStringLiteral("limit(expr, x, val)"), QStringLiteral("limit(expr, x, val, dir)")},
        {QStringLiteral("expr"), QStringLiteral("x"), QStringLiteral("val")},
        QStringLiteral("Evaluates the limit of an expression as a variable approaches a value."),
        QStringLiteral("Optional fourth argument dir may be plus (from above) or minus (from below). Target val can be finite, inf, or minf."),
        {QStringLiteral("limit(sin(x)/x, x, 0)"), QStringLiteral("limit((1 + 1/n)^n, n, inf)"), QStringLiteral("limit(1/x, x, 0, plus)")},
        {QStringLiteral("taylor"), QStringLiteral("inf"), QStringLiteral("minf")});

    add(QStringLiteral("taylor"), fn, QStringLiteral("Calculus"),
        {QStringLiteral("taylor(expr, x, a, n)")},
        {QStringLiteral("expr"), QStringLiteral("x"), QStringLiteral("a"), QStringLiteral("n")},
        QStringLiteral("Expands an expression as a Taylor or Laurent series."),
        QStringLiteral("Computes the truncated Taylor series of expr in variable x around point a up to degree n."),
        {QStringLiteral("taylor(sin(x)/x, x, 0, 8)"), QStringLiteral("taylor(exp(x), x, 0, 5)")},
        {QStringLiteral("limit"), QStringLiteral("ratsimp"), QStringLiteral("sum")});

    add(QStringLiteral("sum"), fn, QStringLiteral("Calculus"),
        {QStringLiteral("sum(expr, i, i0, i1)")},
        {QStringLiteral("expr"), QStringLiteral("i"), QStringLiteral("i0"), QStringLiteral("i1")},
        QStringLiteral("Represents or evaluates a finite or infinite summation."),
        QStringLiteral("Sums expr as index i runs from i0 to i1. Pair with simpsum:true or ev(..., simpsum) to simplify closed-form sums."),
        {QStringLiteral("sum(k^2, k, 1, n), simpsum"), QStringLiteral("sum(1/2^k, k, 0, inf), simpsum")},
        {QStringLiteral("product"), QStringLiteral("simpsum"), QStringLiteral("lsum")});

    add(QStringLiteral("product"), fn, QStringLiteral("Calculus"),
        {QStringLiteral("product(expr, i, i0, i1)")},
        {QStringLiteral("expr"), QStringLiteral("i"), QStringLiteral("i0"), QStringLiteral("i1")},
        QStringLiteral("Represents or evaluates a finite or infinite product."),
        QStringLiteral("Multiplies expr as index i runs from i0 to i1. Use simpproduct:true to evaluate symbolic products."),
        {QStringLiteral("product(k, k, 1, 6)"), QStringLiteral("product(1 - 1/k^2, k, 2, n), simpproduct")},
        {QStringLiteral("sum"), QStringLiteral("factorial")});

    add(QStringLiteral("laplace"), fn, QStringLiteral("Calculus"),
        {QStringLiteral("laplace(expr, t, s)")},
        {QStringLiteral("expr"), QStringLiteral("t"), QStringLiteral("s")},
        QStringLiteral("Computes the symbolic Laplace transform."),
        QStringLiteral("Transforms expr from time variable t to frequency variable s."),
        {QStringLiteral("laplace(sin(w*t) * exp(-a*t), t, s)")},
        {QStringLiteral("ilt"), QStringLiteral("desolve")});

    add(QStringLiteral("ilt"), fn, QStringLiteral("Calculus"),
        {QStringLiteral("ilt(expr, s, t)")},
        {QStringLiteral("expr"), QStringLiteral("s"), QStringLiteral("t")},
        QStringLiteral("Computes the inverse Laplace transform."),
        QStringLiteral("Inverts a rational function expr in s back to the time domain variable t."),
        {QStringLiteral("ilt(1 / (s^2 + w^2), s, t)")},
        {QStringLiteral("laplace"), QStringLiteral("desolve")});

    add(QStringLiteral("ode2"), fn, QStringLiteral("Calculus"),
        {QStringLiteral("ode2(eqn, y, x)")},
        {QStringLiteral("eqn"), QStringLiteral("y"), QStringLiteral("x")},
        QStringLiteral("Solves first- and second-order ordinary differential equations."),
        QStringLiteral("Use 'diff(y, x) (quoted diff) inside eqn. Combine with ic1, ic2, or bc2 to apply initial or boundary conditions."),
        {QStringLiteral("ode2('diff(y, x) + 2*x*y = x, y, x)"), QStringLiteral("ode2('diff(y, x, 2) + y = 0, y, x)")},
        {QStringLiteral("ic1"), QStringLiteral("ic2"), QStringLiteral("bc2"), QStringLiteral("desolve")});

    add(QStringLiteral("desolve"), fn, QStringLiteral("Calculus"),
        {QStringLiteral("desolve(eqn, y(x))"), QStringLiteral("desolve([eqn1, eqn2], [y(x), z(x)])")},
        {QStringLiteral("eqn"), QStringLiteral("y(x)")},
        QStringLiteral("Solves linear ODEs or systems of ODEs via Laplace transforms."),
        QStringLiteral("Requires explicit functional dependence like y(x) and 'diff(y(x), x)."),
        {QStringLiteral("desolve('diff(y(x), x) = 2*y(x) + 1, y(x))")},
        {QStringLiteral("ode2"), QStringLiteral("laplace"), QStringLiteral("atvalue")});

    add(QStringLiteral("ic1"), fn, QStringLiteral("Calculus"),
        {QStringLiteral("ic1(soln, x = x0, y = y0)")},
        {QStringLiteral("soln"), QStringLiteral("x = x0"), QStringLiteral("y = y0")},
        QStringLiteral("Applies an initial condition to a first-order ODE solution from ode2."),
        QStringLiteral("Determines the integration constant %c in soln so that y(x0) = y0."),
        {QStringLiteral("ic1(ode2('diff(y, x) = y, y, x), x = 0, y = 3)")},
        {QStringLiteral("ode2"), QStringLiteral("ic2"), QStringLiteral("bc2")});

    add(QStringLiteral("ic2"), fn, QStringLiteral("Calculus"),
        {QStringLiteral("ic2(soln, x = x0, y = y0, 'diff(y, x) = dy0)")},
        {QStringLiteral("soln"), QStringLiteral("x = x0"), QStringLiteral("y = y0"), QStringLiteral("'diff(y, x) = dy0")},
        QStringLiteral("Applies initial conditions to a second-order ODE solution from ode2."),
        QStringLiteral("Solves for %k1 and %k2 given y(x0) and y'(x0)."),
        {QStringLiteral("ic2(ode2('diff(y, x, 2) + y = 0, y, x), x = 0, y = 1, 'diff(y, x) = 0)")},
        {QStringLiteral("ode2"), QStringLiteral("ic1"), QStringLiteral("bc2")});

    add(QStringLiteral("bc2"), fn, QStringLiteral("Calculus"),
        {QStringLiteral("bc2(soln, x = x0, y = y0, x = x1, y = y1)")},
        {QStringLiteral("soln"), QStringLiteral("x = x0"), QStringLiteral("y = y0"), QStringLiteral("x = x1"), QStringLiteral("y = y1")},
        QStringLiteral("Applies two-point boundary conditions to a second-order ODE solution."),
        QStringLiteral("Determines %k1 and %k2 in a solution produced by ode2."),
        {QStringLiteral("bc2(ode2('diff(y, x, 2) + y = 0, y, x), x = 0, y = 0, x = %pi/2, y = 1)")},
        {QStringLiteral("ode2"), QStringLiteral("ic2")});

    add(QStringLiteral("quad_qags"), fn, QStringLiteral("Calculus"),
        {QStringLiteral("quad_qags(expr, x, a, b)")},
        {QStringLiteral("expr"), QStringLiteral("x"), QStringLiteral("a"), QStringLiteral("b")},
        QStringLiteral("Adaptive numerical quadrature on a finite interval [a, b]."),
        QStringLiteral("Returns [value, abserr, neval, ier] using QUADPACK's adaptive Gauss-Kronrod rule."),
        {QStringLiteral("quad_qags(exp(-x^2), x, 0, 1)")},
        {QStringLiteral("integrate"), QStringLiteral("quad_qagi"), QStringLiteral("quad_qag")});

    add(QStringLiteral("quad_qagi"), fn, QStringLiteral("Calculus"),
        {QStringLiteral("quad_qagi(expr, x, a, b)")},
        {QStringLiteral("expr"), QStringLiteral("x"), QStringLiteral("a"), QStringLiteral("b")},
        QStringLiteral("Adaptive numerical quadrature over a semi-infinite or infinite interval."),
        QStringLiteral("Accepts minf and inf as endpoints; returns [value, abserr, neval, ier]."),
        {QStringLiteral("quad_qagi(exp(-x^2), x, 0, inf)")},
        {QStringLiteral("quad_qags"), QStringLiteral("integrate")});

    add(QStringLiteral("quad_qag"), fn, QStringLiteral("Calculus"),
        {QStringLiteral("quad_qag(expr, x, a, b, key)")},
        {QStringLiteral("expr"), QStringLiteral("x"), QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("key")},
        QStringLiteral("Adaptive Gauss-Kronrod numerical integration with selectable rule key (1–6)."),
        QStringLiteral("Key selects 15-, 21-, 31-, 41-, 51-, or 61-point Gauss-Kronrod quadrature."),
        {QStringLiteral("quad_qag(sin(x)/x, x, 0, %pi, 3)")},
        {QStringLiteral("quad_qags"), QStringLiteral("quad_qagi")});

    add(QStringLiteral("residue"), fn, QStringLiteral("Calculus"),
        {QStringLiteral("residue(expr, z, z0)")},
        {QStringLiteral("expr"), QStringLiteral("z"), QStringLiteral("z0")},
        QStringLiteral("Computes the complex residue of expr at pole z = z0."),
        QStringLiteral("Returns the coefficient of (z - z0)^(-1) in the Laurent expansion around z0."),
        {QStringLiteral("residue(1 / (z^2 + 1), z, %i)")},
        {QStringLiteral("integrate"), QStringLiteral("taylor")});

    add(QStringLiteral("at"), fn, QStringLiteral("Calculus"),
        {QStringLiteral("at(expr, x = val)"), QStringLiteral("at(expr, [x = x0, y = y0])")},
        {QStringLiteral("expr"), QStringLiteral("eqn")},
        QStringLiteral("Evaluates an expression (including derivatives) at specified values."),
        QStringLiteral("Unlike subst, at properly preserves noun-form derivatives before evaluating."),
        {QStringLiteral("at(diff(x^3, x), x = 2)")},
        {QStringLiteral("subst"), QStringLiteral("ev"), QStringLiteral("diff")});

    add(QStringLiteral("gradef"), fn, QStringLiteral("Calculus"),
        {QStringLiteral("gradef(f(x), expr)")},
        {QStringLiteral("f(x)"), QStringLiteral("expr")},
        QStringLiteral("Defines the symbolic partial derivative rule for a function."),
        QStringLiteral("Tells diff() how to differentiate an abstract function f with respect to its arguments."),
        {QStringLiteral("gradef(myf(x), 2*x); diff(myf(sin(t)), t)")},
        {QStringLiteral("diff")});

    add(QStringLiteral("lsum"), fn, QStringLiteral("Calculus"),
        {QStringLiteral("lsum(expr, x, list)")},
        {QStringLiteral("expr"), QStringLiteral("x"), QStringLiteral("list")},
        QStringLiteral("Sums expr as x ranges over the elements of list."),
        QStringLiteral("Evaluates expr for each item in list and adds the results together."),
        {QStringLiteral("lsum(x^2, x, [1, 2, 3, 4])")},
        {QStringLiteral("sum"), QStringLiteral("makelist")});

    // ── Algebra & Equations ────────────────────────────────────────────────
    add(QStringLiteral("solve"), fn, QStringLiteral("Algebra"),
        {QStringLiteral("solve(eqn, x)"), QStringLiteral("solve([eqn1, eqn2], [x, y])")},
        {QStringLiteral("eqn"), QStringLiteral("x")},
        QStringLiteral("Symbolically solves an algebraic equation or system of equations."),
        QStringLiteral("Returns a list of solutions of the form [x = ...]. If an expression without '=' is given, it is set equal to 0."),
        {QStringLiteral("solve(a*x^2 + b*x + c = 0, x)"), QStringLiteral("solve([x + y = 5, 2*x - y = 1], [x, y])")},
        {QStringLiteral("linsolve"), QStringLiteral("algsys"), QStringLiteral("find_root"), QStringLiteral("allroots")});

    add(QStringLiteral("linsolve"), fn, QStringLiteral("Algebra"),
        {QStringLiteral("linsolve([eqn1, eqn2], [x, y])")},
        {QStringLiteral("eqns"), QStringLiteral("vars")},
        QStringLiteral("Solves a system of linear equations symbolically."),
        QStringLiteral("Faster and more predictable than solve() for purely linear systems."),
        {QStringLiteral("linsolve([2*x + 3*y = 7, x - y = 1], [x, y])")},
        {QStringLiteral("solve"), QStringLiteral("algsys"), QStringLiteral("invert")});

    add(QStringLiteral("algsys"), fn, QStringLiteral("Algebra"),
        {QStringLiteral("algsys([eqn1, eqn2], [x, y])")},
        {QStringLiteral("eqns"), QStringLiteral("vars")},
        QStringLiteral("Solves a system of simultaneous polynomial equations."),
        QStringLiteral("Returns a list of solution lists for the specified variables."),
        {QStringLiteral("algsys([x^2 + y^2 = 5, x*y = 2], [x, y])")},
        {QStringLiteral("solve"), QStringLiteral("linsolve"), QStringLiteral("eliminate")});

    add(QStringLiteral("allroots"), fn, QStringLiteral("Algebra"),
        {QStringLiteral("allroots(poly)")},
        {QStringLiteral("poly")},
        QStringLiteral("Finds all real and complex floating-point roots of a univariate polynomial."),
        QStringLiteral("Uses the Jenkins-Traub algorithm in double-precision floating point."),
        {QStringLiteral("allroots(x^3 - 2*x - 5 = 0)")},
        {QStringLiteral("realroots"), QStringLiteral("bfallroots"), QStringLiteral("find_root")});

    add(QStringLiteral("realroots"), fn, QStringLiteral("Algebra"),
        {QStringLiteral("realroots(poly)"), QStringLiteral("realroots(poly, bound)")},
        {QStringLiteral("poly")},
        QStringLiteral("Finds rational approximations to all real roots of a univariate polynomial."),
        QStringLiteral("Uses Sturm sequences to isolate real roots within optional tolerance bound."),
        {QStringLiteral("realroots(x^3 - 2*x - 5 = 0, 1e-6)")},
        {QStringLiteral("allroots"), QStringLiteral("find_root")});

    add(QStringLiteral("bfallroots"), fn, QStringLiteral("Algebra"),
        {QStringLiteral("bfallroots(poly)")},
        {QStringLiteral("poly")},
        QStringLiteral("Finds all polynomial roots using arbitrary-precision bigfloats (fpprec)."),
        QStringLiteral("Bigfloat counterpart to allroots()."),
        {QStringLiteral("bfallroots(x^3 - 2 = 0)")},
        {QStringLiteral("allroots"), QStringLiteral("bfloat"), QStringLiteral("fpprec")});

    add(QStringLiteral("find_root"), fn, QStringLiteral("Algebra"),
        {QStringLiteral("find_root(expr, x, a, b)")},
        {QStringLiteral("expr"), QStringLiteral("x"), QStringLiteral("a"), QStringLiteral("b")},
        QStringLiteral("Numerically finds a real root of expr in the interval [a, b]."),
        QStringLiteral("Requires expr to have opposite signs at a and b; uses binary search and interpolation."),
        {QStringLiteral("find_root(cos(x) - x, x, 0, 1)")},
        {QStringLiteral("solve"), QStringLiteral("allroots"), QStringLiteral("realroots")});

    add(QStringLiteral("subst"), fn, QStringLiteral("Algebra"),
        {QStringLiteral("subst(a, b, expr)"), QStringLiteral("subst([x = val1, y = val2], expr)")},
        {QStringLiteral("eqns"), QStringLiteral("expr")},
        QStringLiteral("Substitutes values or subexpressions into an expression."),
        QStringLiteral("Supports either subst(new, old, expr) or a list of equations subst([x = 2], expr)."),
        {QStringLiteral("subst([x = 2, y = 3], x^2 + y^2)"), QStringLiteral("subst(u, sin(x), sin(x)^2 + 1)")},
        {QStringLiteral("ev"), QStringLiteral("at")});

    add(QStringLiteral("ev"), fn, QStringLiteral("Algebra"),
        {QStringLiteral("ev(expr, arg1, arg2, ...)")},
        {QStringLiteral("expr"), QStringLiteral("args")},
        QStringLiteral("Evaluates an expression under temporary bindings or simplification flags."),
        QStringLiteral("Common flags include numer, float, expand, nouns, simpsum, and local assignments like x = 3."),
        {QStringLiteral("ev(x^2 + 1, x = 5)"), QStringLiteral("ev(%pi^2 / 6, numer)")},
        {QStringLiteral("subst"), QStringLiteral("float"), QStringLiteral("numer")});

    add(QStringLiteral("eliminate"), fn, QStringLiteral("Algebra"),
        {QStringLiteral("eliminate([eqn1, eqn2, ...], [x1, ...])")},
        {QStringLiteral("eqns"), QStringLiteral("vars")},
        QStringLiteral("Eliminates variables from a system of polynomial equations using resultants."),
        QStringLiteral("Returns a list of equations free of the eliminated variables."),
        {QStringLiteral("eliminate([x^2 + y^2 - 1, x - y - t], [x])")},
        {QStringLiteral("resultant"), QStringLiteral("algsys"), QStringLiteral("solve")});

    add(QStringLiteral("resultant"), fn, QStringLiteral("Algebra"),
        {QStringLiteral("resultant(p1, p2, x)")},
        {QStringLiteral("p1"), QStringLiteral("p2"), QStringLiteral("x")},
        QStringLiteral("Computes the Sylvester resultant of two polynomials with respect to x."),
        QStringLiteral("The resultant vanishes if and only if p1 and p2 share a common root."),
        {QStringLiteral("resultant(x^2 - a, x^3 - b, x)")},
        {QStringLiteral("eliminate"), QStringLiteral("gcd")});

    add(QStringLiteral("gcd"), fn, QStringLiteral("Algebra"),
        {QStringLiteral("gcd(p1, p2)")},
        {QStringLiteral("p1"), QStringLiteral("p2")},
        QStringLiteral("Computes the greatest common divisor of integers or polynomials."),
        QStringLiteral("Works on both integer and multivariate polynomial arguments."),
        {QStringLiteral("gcd(48, 18)"), QStringLiteral("gcd(x^2 - 1, x^2 - 2*x + 1)")},
        {QStringLiteral("lcm"), QStringLiteral("divide"), QStringLiteral("factor")});

    add(QStringLiteral("lcm"), fn, QStringLiteral("Algebra"),
        {QStringLiteral("lcm(a, b)")},
        {QStringLiteral("a"), QStringLiteral("b")},
        QStringLiteral("Computes the least common multiple (requires functs or integer usage)."),
        QStringLiteral("Use load(functs) for polynomial/integer lcm."),
        {QStringLiteral("load(functs); lcm(12, 18)")},
        {QStringLiteral("gcd")});

    add(QStringLiteral("divide"), fn, QStringLiteral("Algebra"),
        {QStringLiteral("divide(p1, p2)"), QStringLiteral("divide(p1, p2, x)")},
        {QStringLiteral("p1"), QStringLiteral("p2")},
        QStringLiteral("Computes the polynomial quotient and remainder [q, r]."),
        QStringLiteral("Returns a two-element list [quotient, remainder] such that p1 = q*p2 + r."),
        {QStringLiteral("divide(x^3 - 1, x - 2, x)")},
        {QStringLiteral("quotient"), QStringLiteral("remainder"), QStringLiteral("gcd")});

    add(QStringLiteral("quotient"), fn, QStringLiteral("Algebra"),
        {QStringLiteral("quotient(p1, p2)"), QStringLiteral("quotient(p1, p2, x)")},
        {QStringLiteral("p1"), QStringLiteral("p2")},
        QStringLiteral("Returns the polynomial quotient of p1 divided by p2."),
        QStringLiteral("Equivalent to first(divide(p1, p2))."),
        {QStringLiteral("quotient(x^3 - 1, x - 1)")},
        {QStringLiteral("divide"), QStringLiteral("remainder")});

    add(QStringLiteral("remainder"), fn, QStringLiteral("Algebra"),
        {QStringLiteral("remainder(p1, p2)"), QStringLiteral("remainder(p1, p2, x)")},
        {QStringLiteral("p1"), QStringLiteral("p2")},
        QStringLiteral("Returns the polynomial remainder of p1 divided by p2."),
        QStringLiteral("Equivalent to second(divide(p1, p2))."),
        {QStringLiteral("remainder(x^3 + 2, x - 1)")},
        {QStringLiteral("divide"), QStringLiteral("quotient"), QStringLiteral("mod")});

    add(QStringLiteral("realpart"), fn, QStringLiteral("Algebra"),
        {QStringLiteral("realpart(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Returns the real part of a complex expression."),
        QStringLiteral("Assumes unknown variables are real unless declared complex."),
        {QStringLiteral("realpart((2 + 3*%i) / (1 - %i))")},
        {QStringLiteral("imagpart"), QStringLiteral("rectform"), QStringLiteral("polarform"), QStringLiteral("conjugate")});

    add(QStringLiteral("imagpart"), fn, QStringLiteral("Algebra"),
        {QStringLiteral("imagpart(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Returns the imaginary part of a complex expression."),
        QStringLiteral("Extracts the real coefficient of %i in expr."),
        {QStringLiteral("imagpart(exp(%i * x))")},
        {QStringLiteral("realpart"), QStringLiteral("rectform"), QStringLiteral("cabs")});

    add(QStringLiteral("rectform"), fn, QStringLiteral("Algebra"),
        {QStringLiteral("rectform(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Writes a complex expression in rectangular form a + b*%i."),
        QStringLiteral("Separates real and imaginary parts explicitly."),
        {QStringLiteral("rectform((1 + %i)^5)")},
        {QStringLiteral("polarform"), QStringLiteral("realpart"), QStringLiteral("imagpart")});

    add(QStringLiteral("polarform"), fn, QStringLiteral("Algebra"),
        {QStringLiteral("polarform(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Writes a complex expression in polar form r * exp(%i * theta)."),
        QStringLiteral("Computes modulus and argument symbolically."),
        {QStringLiteral("polarform(1 + %i)")},
        {QStringLiteral("rectform"), QStringLiteral("cabs"), QStringLiteral("carg")});

    add(QStringLiteral("cabs"), fn, QStringLiteral("Algebra"),
        {QStringLiteral("cabs(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Computes the complex absolute value (modulus) of an expression."),
        QStringLiteral("Unlike abs(), always computes sqrt(realpart^2 + imagpart^2)."),
        {QStringLiteral("cabs(3 + 4*%i)")},
        {QStringLiteral("carg"), QStringLiteral("abs"), QStringLiteral("polarform")});

    add(QStringLiteral("carg"), fn, QStringLiteral("Algebra"),
        {QStringLiteral("carg(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Computes the principal complex argument (phase angle) in (-%pi, %pi]."),
        QStringLiteral("Returns the angle of expr in the complex plane."),
        {QStringLiteral("carg(-1 + %i)")},
        {QStringLiteral("cabs"), QStringLiteral("polarform"), QStringLiteral("atan2")});

    add(QStringLiteral("conjugate"), fn, QStringLiteral("Algebra"),
        {QStringLiteral("conjugate(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Returns the complex conjugate of an expression."),
        QStringLiteral("Replaces %i with -%i for real variables and preserves symbolic conjugates for declared complex symbols."),
        {QStringLiteral("conjugate(a + b*%i)")},
        {QStringLiteral("realpart"), QStringLiteral("imagpart"), QStringLiteral("declare")});

    add(QStringLiteral("lhs"), fn, QStringLiteral("Algebra"),
        {QStringLiteral("lhs(eqn)")},
        {QStringLiteral("eqn")},
        QStringLiteral("Returns the left-hand side of an equation or relational expression."),
        QStringLiteral("Useful for extracting expressions from solve() results."),
        {QStringLiteral("lhs(x^2 + 1 = 5)")},
        {QStringLiteral("rhs"), QStringLiteral("solve")});

    add(QStringLiteral("rhs"), fn, QStringLiteral("Algebra"),
        {QStringLiteral("rhs(eqn)")},
        {QStringLiteral("eqn")},
        QStringLiteral("Returns the right-hand side of an equation or relational expression."),
        QStringLiteral("Commonly used to extract values from solve() output like rhs(first(sol))."),
        {QStringLiteral("rhs(x = 42)")},
        {QStringLiteral("lhs"), QStringLiteral("solve")});

    // ── Simplification ─────────────────────────────────────────────────────
    add(QStringLiteral("ratsimp"), fn, QStringLiteral("Simplification"),
        {QStringLiteral("ratsimp(expr)"), QStringLiteral("ratsimp(expr, v1, v2, ...)")},
        {QStringLiteral("expr")},
        QStringLiteral("Simplifies a rational expression by putting terms over a common denominator."),
        QStringLiteral("Cancels common polynomial factors and collects like terms."),
        {QStringLiteral("ratsimp(1/(x - 1) - 1/(x + 1))")},
        {QStringLiteral("fullratsimp"), QStringLiteral("radcan"), QStringLiteral("factor"), QStringLiteral("expand")});

    add(QStringLiteral("fullratsimp"), fn, QStringLiteral("Simplification"),
        {QStringLiteral("fullratsimp(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Repeatedly applies ratsimp until the expression no longer changes."),
        QStringLiteral("Useful for nested rational expressions where a single ratsimp pass is not enough."),
        {QStringLiteral("fullratsimp((x^(a/2) + 1)^2 * (x^(a/2) - 1)^2 / (x^a - 1))")},
        {QStringLiteral("ratsimp"), QStringLiteral("radcan")});

    add(QStringLiteral("radcan"), fn, QStringLiteral("Simplification"),
        {QStringLiteral("radcan(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Simplifies expressions containing radicals, logarithms, and exponentials."),
        QStringLiteral("Converts radicals and logs into a canonical form for aggressive cancellation."),
        {QStringLiteral("radcan(sqrt(x^2 - 2*x + 1))"), QStringLiteral("radcan(log(x^2 - 1) - log(x - 1))")},
        {QStringLiteral("ratsimp"), QStringLiteral("rootscontract"), QStringLiteral("logcontract")});

    add(QStringLiteral("expand"), fn, QStringLiteral("Simplification"),
        {QStringLiteral("expand(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Expands products of sums and integer powers of sums."),
        QStringLiteral("Distributes multiplication over addition across the expression."),
        {QStringLiteral("expand((x + y)^4)")},
        {QStringLiteral("factor"), QStringLiteral("ratexpand"), QStringLiteral("multthru")});

    add(QStringLiteral("factor"), fn, QStringLiteral("Simplification"),
        {QStringLiteral("factor(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Factors integers or multivariate polynomials over the integers."),
        QStringLiteral("Returns prime factorization for integers and irreducible polynomial factors for polynomials."),
        {QStringLiteral("factor(x^4 - 1)"), QStringLiteral("factor(2026)")},
        {QStringLiteral("expand"), QStringLiteral("gfactor"), QStringLiteral("ifactors")});

    add(QStringLiteral("gfactor"), fn, QStringLiteral("Simplification"),
        {QStringLiteral("gfactor(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Factors a polynomial over the Gaussian integers (allowing %i)."),
        QStringLiteral("Useful when polynomials split over the complex numbers."),
        {QStringLiteral("gfactor(x^2 + 1)")},
        {QStringLiteral("factor"), QStringLiteral("%i")});

    add(QStringLiteral("partfrac"), fn, QStringLiteral("Simplification"),
        {QStringLiteral("partfrac(expr, x)")},
        {QStringLiteral("expr"), QStringLiteral("x")},
        QStringLiteral("Computes the partial fraction decomposition of a rational function."),
        QStringLiteral("Decomposes expr into simpler fractions with respect to variable x."),
        {QStringLiteral("partfrac(1 / (x^3 - x), x)")},
        {QStringLiteral("ratsimp"), QStringLiteral("factor"), QStringLiteral("xthru")});

    add(QStringLiteral("trigsimp"), fn, QStringLiteral("Simplification"),
        {QStringLiteral("trigsimp(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Simplifies trigonometric and hyperbolic expressions using Pythagorean identities."),
        QStringLiteral("Applies sin(x)^2 + cos(x)^2 = 1 and hyperbolic equivalents."),
        {QStringLiteral("trigsimp(sin(x)^2 + cos(x)^2 + tan(x)*cos(x))")},
        {QStringLiteral("trigexpand"), QStringLiteral("trigreduce"), QStringLiteral("trigrat")});

    add(QStringLiteral("trigexpand"), fn, QStringLiteral("Simplification"),
        {QStringLiteral("trigexpand(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Expands trigonometric and hyperbolic functions of sums and multiples of angles."),
        QStringLiteral("Uses angle-addition and double/multiple-angle formulas."),
        {QStringLiteral("trigexpand(sin(2*x + y))")},
        {QStringLiteral("trigsimp"), QStringLiteral("trigreduce")});

    add(QStringLiteral("trigreduce"), fn, QStringLiteral("Simplification"),
        {QStringLiteral("trigreduce(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Converts products and powers of trig functions into sums of single trig functions."),
        QStringLiteral("Useful before integration or Fourier analysis."),
        {QStringLiteral("trigreduce(sin(x)^3 * cos(x))")},
        {QStringLiteral("trigsimp"), QStringLiteral("trigexpand"), QStringLiteral("trigrat")});

    add(QStringLiteral("trigrat"), fn, QStringLiteral("Simplification"),
        {QStringLiteral("trigrat(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Computes a canonical simplified form for rational trigonometric expressions."),
        QStringLiteral("Stronger than trigsimp for complicated ratios of trig functions."),
        {QStringLiteral("trigrat(sin(3*x) / sin(x))")},
        {QStringLiteral("trigsimp"), QStringLiteral("exponentialize"), QStringLiteral("demoivre")});

    add(QStringLiteral("exponentialize"), fn, QStringLiteral("Simplification"),
        {QStringLiteral("exponentialize(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Rewrites trigonometric and hyperbolic functions in terms of complex exponentials."),
        QStringLiteral("Inverse of demoivre()."),
        {QStringLiteral("exponentialize(cos(x))")},
        {QStringLiteral("demoivre"), QStringLiteral("trigrat")});

    add(QStringLiteral("demoivre"), fn, QStringLiteral("Simplification"),
        {QStringLiteral("demoivre(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Rewrites complex exponentials exp(%i*x) into cos(x) + %i*sin(x)."),
        QStringLiteral("Inverse of exponentialize()."),
        {QStringLiteral("demoivre(exp(%i * x))")},
        {QStringLiteral("exponentialize"), QStringLiteral("rectform")});

    add(QStringLiteral("logcontract"), fn, QStringLiteral("Simplification"),
        {QStringLiteral("logcontract(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Combines sums and multiples of logarithms into a single logarithm."),
        QStringLiteral("Transforms a*log(x) + b*log(y) into log(x^a * y^b)."),
        {QStringLiteral("logcontract(2*log(x) - log(y))")},
        {QStringLiteral("radcan"), QStringLiteral("log")});

    add(QStringLiteral("rootscontract"), fn, QStringLiteral("Simplification"),
        {QStringLiteral("rootscontract(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Combines products of roots into a single radical."),
        QStringLiteral("Transforms sqrt(a)*sqrt(b) into sqrt(a*b) when valid."),
        {QStringLiteral("rootscontract(sqrt(x) * sqrt(y))")},
        {QStringLiteral("radcan"), QStringLiteral("sqrt")});

    add(QStringLiteral("float"), fn, QStringLiteral("Simplification"),
        {QStringLiteral("float(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Converts exact numbers and constants into IEEE double-precision floats."),
        QStringLiteral("Evaluates constants like %pi and %e numerically."),
        {QStringLiteral("float(%pi^2 / 6)")},
        {QStringLiteral("bfloat"), QStringLiteral("numer"), QStringLiteral("fpprec")});

    add(QStringLiteral("bfloat"), fn, QStringLiteral("Simplification"),
        {QStringLiteral("bfloat(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Converts numbers and constants to arbitrary-precision bigfloats."),
        QStringLiteral("Precision in decimal digits is controlled by fpprec (Settings → Floating-point precision)."),
        {QStringLiteral("bfloat(%pi)")},
        {QStringLiteral("float"), QStringLiteral("fpprec")});

    add(QStringLiteral("num"), fn, QStringLiteral("Simplification"),
        {QStringLiteral("num(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Returns the numerator of a rational expression."),
        QStringLiteral("Pair with denom() or ratsimp() to inspect fractions."),
        {QStringLiteral("num((x^2 - 1)/(x + 3))")},
        {QStringLiteral("denom"), QStringLiteral("ratsimp")});

    add(QStringLiteral("denom"), fn, QStringLiteral("Simplification"),
        {QStringLiteral("denom(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Returns the denominator of a rational expression."),
        QStringLiteral("Returns 1 if expr is not a quotient."),
        {QStringLiteral("denom((x^2 - 1)/(x + 3))")},
        {QStringLiteral("num"), QStringLiteral("ratsimp")});

    add(QStringLiteral("xthru"), fn, QStringLiteral("Simplification"),
        {QStringLiteral("xthru(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Combines all terms of a sum over a common denominator without expanding."),
        QStringLiteral("Preserves factored structure better than ratsimp()."),
        {QStringLiteral("xthru(1/(x+1)^2 + 1/(x+1))")},
        {QStringLiteral("ratsimp"), QStringLiteral("combine"), QStringLiteral("partfrac")});

    add(QStringLiteral("combine"), fn, QStringLiteral("Simplification"),
        {QStringLiteral("combine(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Combines fractions that already share the same denominator."),
        QStringLiteral("Lighter-weight alternative to xthru() and ratsimp()."),
        {QStringLiteral("combine(a/d + b/d)")},
        {QStringLiteral("xthru"), QStringLiteral("ratsimp")});

    add(QStringLiteral("multthru"), fn, QStringLiteral("Simplification"),
        {QStringLiteral("multthru(expr)"), QStringLiteral("multthru(factor, expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Distributes a factor across a sum without expanding nested subexpressions."),
        QStringLiteral("Useful for selective expansion."),
        {QStringLiteral("multthru(x, (a + b) + (c + d)^2)")},
        {QStringLiteral("expand")});

    add(QStringLiteral("ratexpand"), fn, QStringLiteral("Simplification"),
        {QStringLiteral("ratexpand(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Fast canonical polynomial expansion."),
        QStringLiteral("Significantly faster than expand() on large polynomials."),
        {QStringLiteral("ratexpand((x + y + z)^3)")},
        {QStringLiteral("expand"), QStringLiteral("ratsimp")});

    add(QStringLiteral("rat"), fn, QStringLiteral("Simplification"),
        {QStringLiteral("rat(expr)"), QStringLiteral("rat(expr, x1, ...)")},
        {QStringLiteral("expr")},
        QStringLiteral("Converts an expression into Canonical Rational Expression (CRE) form."),
        QStringLiteral("Speeds up large polynomial manipulations."),
        {QStringLiteral("rat((x + 1)^5)")},
        {QStringLiteral("ratsimp"), QStringLiteral("ratexpand")});

    // ── Matrices & Linear Algebra ──────────────────────────────────────────
    add(QStringLiteral("matrix"), fn, QStringLiteral("Matrices"),
        {QStringLiteral("matrix(row1, row2, ...)")},
        {QStringLiteral("row1"), QStringLiteral("row2")},
        QStringLiteral("Constructs a matrix from row lists."),
        QStringLiteral("Use '.' for matrix multiplication and '^^' for matrix powers (A^^2, A^^(-1))."),
        {QStringLiteral("matrix([2, 1], [1, 3])"), QStringLiteral("A : matrix([1, 2], [3, 4]); A . A")},
        {QStringLiteral("invert"), QStringLiteral("determinant"), QStringLiteral("transpose"), QStringLiteral("eigenvalues")});

    add(QStringLiteral("invert"), fn, QStringLiteral("Matrices"),
        {QStringLiteral("invert(M)")},
        {QStringLiteral("M")},
        QStringLiteral("Computes the inverse of a square matrix."),
        QStringLiteral("Equivalent to M^^(-1)."),
        {QStringLiteral("invert(matrix([2, 1], [1, 3]))")},
        {QStringLiteral("matrix"), QStringLiteral("determinant"), QStringLiteral("adjoint")});

    add(QStringLiteral("determinant"), fn, QStringLiteral("Matrices"),
        {QStringLiteral("determinant(M)")},
        {QStringLiteral("M")},
        QStringLiteral("Computes the determinant of a square matrix."),
        QStringLiteral("Supports symbolic and numeric matrix entries."),
        {QStringLiteral("determinant(matrix([a, b], [c, d]))")},
        {QStringLiteral("matrix"), QStringLiteral("invert"), QStringLiteral("charpoly")});

    add(QStringLiteral("transpose"), fn, QStringLiteral("Matrices"),
        {QStringLiteral("transpose(M)")},
        {QStringLiteral("M")},
        QStringLiteral("Returns the transpose of matrix M."),
        QStringLiteral("Swaps rows and columns of M."),
        {QStringLiteral("transpose(matrix([1, 2, 3], [4, 5, 6]))")},
        {QStringLiteral("matrix"), QStringLiteral("invert")});

    add(QStringLiteral("ident"), fn, QStringLiteral("Matrices"),
        {QStringLiteral("ident(n)")},
        {QStringLiteral("n")},
        QStringLiteral("Creates an n × n identity matrix."),
        QStringLiteral("Diagonal entries are 1 and off-diagonal entries are 0."),
        {QStringLiteral("ident(3)")},
        {QStringLiteral("zeromatrix"), QStringLiteral("diagmatrix"), QStringLiteral("matrix")});

    add(QStringLiteral("zeromatrix"), fn, QStringLiteral("Matrices"),
        {QStringLiteral("zeromatrix(m, n)")},
        {QStringLiteral("m"), QStringLiteral("n")},
        QStringLiteral("Creates an m × n matrix filled with zeros."),
        QStringLiteral("Useful for initializing matrices before element assignment."),
        {QStringLiteral("zeromatrix(2, 3)")},
        {QStringLiteral("ident"), QStringLiteral("ematrix")});

    add(QStringLiteral("diagmatrix"), fn, QStringLiteral("Matrices"),
        {QStringLiteral("diagmatrix(n, x)")},
        {QStringLiteral("n"), QStringLiteral("x")},
        QStringLiteral("Creates an n × n diagonal matrix with x on the diagonal."),
        QStringLiteral("Equivalent to x * ident(n)."),
        {QStringLiteral("diagmatrix(3, lambda)")},
        {QStringLiteral("ident"), QStringLiteral("matrix")});

    add(QStringLiteral("genmatrix"), fn, QStringLiteral("Matrices"),
        {QStringLiteral("genmatrix(f, m, n)")},
        {QStringLiteral("f"), QStringLiteral("m"), QStringLiteral("n")},
        QStringLiteral("Generates an m × n matrix using a function or lambda of (i, j)."),
        QStringLiteral("Calls f(i, j) for each entry 1 <= i <= m, 1 <= j <= n."),
        {QStringLiteral("genmatrix(lambda([i, j], 1 / (i + j - 1)), 4, 4)")},
        {QStringLiteral("matrix"), QStringLiteral("lambda")});

    add(QStringLiteral("rank"), fn, QStringLiteral("Matrices"),
        {QStringLiteral("rank(M)")},
        {QStringLiteral("M")},
        QStringLiteral("Computes the rank of matrix M."),
        QStringLiteral("Counts linearly independent rows/columns."),
        {QStringLiteral("rank(matrix([1, 2], [2, 4]))")},
        {QStringLiteral("echelon"), QStringLiteral("determinant")});

    add(QStringLiteral("charpoly"), fn, QStringLiteral("Matrices"),
        {QStringLiteral("charpoly(M, x)")},
        {QStringLiteral("M"), QStringLiteral("x")},
        QStringLiteral("Computes the characteristic polynomial det(M - x*I) in variable x."),
        QStringLiteral("Roots of charpoly(M, x) are the eigenvalues of M."),
        {QStringLiteral("charpoly(matrix([2, 1], [1, 3]), lambda)")},
        {QStringLiteral("eigenvalues"), QStringLiteral("eigenvectors"), QStringLiteral("determinant")});

    add(QStringLiteral("eigenvalues"), fn, QStringLiteral("Matrices"),
        {QStringLiteral("eigenvalues(M)")},
        {QStringLiteral("M")},
        QStringLiteral("Computes the eigenvalues and their algebraic multiplicities."),
        QStringLiteral("Returns [[val1, val2, ...], [mult1, mult2, ...]]. Automatically loads the eigen package."),
        {QStringLiteral("eigenvalues(matrix([2, 1], [1, 3]))")},
        {QStringLiteral("eigenvectors"), QStringLiteral("charpoly")});

    add(QStringLiteral("eigenvectors"), fn, QStringLiteral("Matrices"),
        {QStringLiteral("eigenvectors(M)")},
        {QStringLiteral("M")},
        QStringLiteral("Computes both eigenvalues and corresponding eigenvectors of M."),
        QStringLiteral("Returns [eigenvalues_result, [eigenvectors_list]]."),
        {QStringLiteral("eigenvectors(matrix([2, 1], [1, 3]))")},
        {QStringLiteral("eigenvalues"), QStringLiteral("charpoly")});

    add(QStringLiteral("echelon"), fn, QStringLiteral("Matrices"),
        {QStringLiteral("echelon(M)")},
        {QStringLiteral("M")},
        QStringLiteral("Reduces matrix M to row echelon form by Gaussian elimination."),
        QStringLiteral("Leading nonzero entries in each row are normalized to 1."),
        {QStringLiteral("echelon(matrix([2, 4, 6], [1, 3, 5]))")},
        {QStringLiteral("triangularize"), QStringLiteral("rank")});

    add(QStringLiteral("triangularize"), fn, QStringLiteral("Matrices"),
        {QStringLiteral("triangularize(M)")},
        {QStringLiteral("M")},
        QStringLiteral("Returns an upper triangular form of matrix M."),
        QStringLiteral("Performs fraction-free Gaussian elimination without normalizing pivots to 1."),
        {QStringLiteral("triangularize(matrix([2, 4], [1, 3]))")},
        {QStringLiteral("echelon"), QStringLiteral("determinant")});

    add(QStringLiteral("adjoint"), fn, QStringLiteral("Matrices"),
        {QStringLiteral("adjoint(M)")},
        {QStringLiteral("M")},
        QStringLiteral("Computes the adjugate (classical adjoint) matrix of square matrix M."),
        QStringLiteral("Satisfies M . adjoint(M) = determinant(M) * I."),
        {QStringLiteral("adjoint(matrix([a, b], [c, d]))")},
        {QStringLiteral("invert"), QStringLiteral("determinant")});

    add(QStringLiteral("mat_trace"), fn, QStringLiteral("Matrices"),
        {QStringLiteral("mat_trace(M)")},
        {QStringLiteral("M")},
        QStringLiteral("Computes the trace (sum of diagonal entries) of a square matrix."),
        QStringLiteral("Part of the linearalgebra package (auto-loaded in Maxima)."),
        {QStringLiteral("mat_trace(matrix([2, 1], [1, 3]))")},
        {QStringLiteral("determinant"), QStringLiteral("eigenvalues")});

    add(QStringLiteral("row"), fn, QStringLiteral("Matrices"),
        {QStringLiteral("row(M, i)")},
        {QStringLiteral("M"), QStringLiteral("i")},
        QStringLiteral("Extracts the i-th row of matrix M as a 1 × n matrix."),
        QStringLiteral("Row indices are 1-based."),
        {QStringLiteral("row(matrix([1, 2], [3, 4]), 2)")},
        {QStringLiteral("col"), QStringLiteral("submatrix"), QStringLiteral("addrow")});

    add(QStringLiteral("col"), fn, QStringLiteral("Matrices"),
        {QStringLiteral("col(M, j)")},
        {QStringLiteral("M"), QStringLiteral("j")},
        QStringLiteral("Extracts the j-th column of matrix M as an m × 1 matrix."),
        QStringLiteral("Column indices are 1-based."),
        {QStringLiteral("col(matrix([1, 2], [3, 4]), 1)")},
        {QStringLiteral("row"), QStringLiteral("submatrix"), QStringLiteral("addcol")});

    add(QStringLiteral("addrow"), fn, QStringLiteral("Matrices"),
        {QStringLiteral("addrow(M, row1, ...)")},
        {QStringLiteral("M"), QStringLiteral("row")},
        QStringLiteral("Appends one or more rows to matrix M."),
        QStringLiteral("Returns a new matrix without mutating M."),
        {QStringLiteral("addrow(matrix([1, 2]), [3, 4])")},
        {QStringLiteral("addcol"), QStringLiteral("submatrix")});

    add(QStringLiteral("addcol"), fn, QStringLiteral("Matrices"),
        {QStringLiteral("addcol(M, col1, ...)")},
        {QStringLiteral("M"), QStringLiteral("col")},
        QStringLiteral("Appends one or more columns to matrix M."),
        QStringLiteral("Returns a new matrix without mutating M."),
        {QStringLiteral("addcol(matrix([1], [2]), [3, 4])")},
        {QStringLiteral("addrow"), QStringLiteral("submatrix")});

    add(QStringLiteral("submatrix"), fn, QStringLiteral("Matrices"),
        {QStringLiteral("submatrix(i1, ..., M, j1, ...)")},
        {QStringLiteral("i"), QStringLiteral("M"), QStringLiteral("j")},
        QStringLiteral("Deletes specified rows (before M) and columns (after M) from matrix M."),
        QStringLiteral("Returns the resulting submatrix."),
        {QStringLiteral("submatrix(1, matrix([1, 2, 3], [4, 5, 6], [7, 8, 9]), 2)")},
        {QStringLiteral("row"), QStringLiteral("col")});

    // ── Elementary & Special Functions ─────────────────────────────────────
    auto addUnary = [&](const QString &name, const QString &summary, const QString &example, const QStringList &see = {}) {
        add(name, fn, QStringLiteral("Functions"),
            {name + QStringLiteral("(x)")},
            {QStringLiteral("x")},
            summary, summary, {example}, see);
    };

    addUnary(QStringLiteral("sin"), QStringLiteral("Sine function (argument in radians)."), QStringLiteral("sin(%pi / 6)"), {QStringLiteral("cos"), QStringLiteral("asin"), QStringLiteral("trigsimp")});
    addUnary(QStringLiteral("cos"), QStringLiteral("Cosine function (argument in radians)."), QStringLiteral("cos(%pi / 3)"), {QStringLiteral("sin"), QStringLiteral("acos"), QStringLiteral("trigsimp")});
    addUnary(QStringLiteral("tan"), QStringLiteral("Tangent function sin(x)/cos(x)."), QStringLiteral("tan(%pi / 4)"), {QStringLiteral("sin"), QStringLiteral("cos"), QStringLiteral("atan")});
    addUnary(QStringLiteral("cot"), QStringLiteral("Cotangent function cos(x)/sin(x)."), QStringLiteral("cot(%pi / 4)"), {QStringLiteral("tan")});
    addUnary(QStringLiteral("sec"), QStringLiteral("Secant function 1/cos(x)."), QStringLiteral("sec(%pi / 3)"), {QStringLiteral("cos")});
    addUnary(QStringLiteral("csc"), QStringLiteral("Cosecant function 1/sin(x)."), QStringLiteral("csc(%pi / 6)"), {QStringLiteral("sin")});
    addUnary(QStringLiteral("asin"), QStringLiteral("Inverse sine (arcsine) returning values in [-%pi/2, %pi/2]."), QStringLiteral("asin(1/2)"), {QStringLiteral("sin"), QStringLiteral("acos")});
    addUnary(QStringLiteral("acos"), QStringLiteral("Inverse cosine (arccosine) returning values in [0, %pi]."), QStringLiteral("acos(1/2)"), {QStringLiteral("cos"), QStringLiteral("asin")});
    addUnary(QStringLiteral("atan"), QStringLiteral("Inverse tangent (arctangent) returning values in (-%pi/2, %pi/2)."), QStringLiteral("atan(1)"), {QStringLiteral("tan"), QStringLiteral("atan2")});
    add(QStringLiteral("atan2"), fn, QStringLiteral("Functions"),
        {QStringLiteral("atan2(y, x)")},
        {QStringLiteral("y"), QStringLiteral("x")},
        QStringLiteral("Two-argument arctangent returning the angle in (-%pi, %pi] of point (x, y)."),
        QStringLiteral("Correctly determines the quadrant using the signs of both y and x."),
        {QStringLiteral("atan2(1, -1)")},
        {QStringLiteral("atan"), QStringLiteral("carg")});

    addUnary(QStringLiteral("sinh"), QStringLiteral("Hyperbolic sine (exp(x) - exp(-x))/2."), QStringLiteral("sinh(x)"), {QStringLiteral("cosh"), QStringLiteral("asinh")});
    addUnary(QStringLiteral("cosh"), QStringLiteral("Hyperbolic cosine (exp(x) + exp(-x))/2."), QStringLiteral("cosh(x)"), {QStringLiteral("sinh"), QStringLiteral("acosh")});
    addUnary(QStringLiteral("tanh"), QStringLiteral("Hyperbolic tangent sinh(x)/cosh(x)."), QStringLiteral("tanh(x)"), {QStringLiteral("sinh"), QStringLiteral("cosh"), QStringLiteral("atanh")});
    addUnary(QStringLiteral("asinh"), QStringLiteral("Inverse hyperbolic sine."), QStringLiteral("asinh(1)"), {QStringLiteral("sinh")});
    addUnary(QStringLiteral("acosh"), QStringLiteral("Inverse hyperbolic cosine."), QStringLiteral("acosh(2)"), {QStringLiteral("cosh")});
    addUnary(QStringLiteral("atanh"), QStringLiteral("Inverse hyperbolic tangent."), QStringLiteral("atanh(1/2)"), {QStringLiteral("tanh")});

    addUnary(QStringLiteral("exp"), QStringLiteral("Exponential function %e^x."), QStringLiteral("exp(%i * %pi)"), {QStringLiteral("log"), QStringLiteral("%e")});
    addUnary(QStringLiteral("log"), QStringLiteral("Natural logarithm (base %e)."), QStringLiteral("log(%e^3)"), {QStringLiteral("exp"), QStringLiteral("logcontract")});
    addUnary(QStringLiteral("sqrt"), QStringLiteral("Principal square root x^(1/2)."), QStringLiteral("sqrt(72)"), {QStringLiteral("radcan"), QStringLiteral("rootscontract")});
    addUnary(QStringLiteral("abs"), QStringLiteral("Absolute value |x|."), QStringLiteral("abs(-7)"), {QStringLiteral("cabs"), QStringLiteral("signum")});
    addUnary(QStringLiteral("signum"), QStringLiteral("Sign function (-1, 0, or 1)."), QStringLiteral("signum(-5)"), {QStringLiteral("abs"), QStringLiteral("unit_step")});
    addUnary(QStringLiteral("floor"), QStringLiteral("Largest integer less than or equal to x."), QStringLiteral("floor(%pi)"), {QStringLiteral("ceiling"), QStringLiteral("round")});
    addUnary(QStringLiteral("ceiling"), QStringLiteral("Smallest integer greater than or equal to x."), QStringLiteral("ceiling(%pi)"), {QStringLiteral("floor"), QStringLiteral("round")});
    addUnary(QStringLiteral("round"), QStringLiteral("Rounds x to the nearest integer."), QStringLiteral("round(3.7)"), {QStringLiteral("floor"), QStringLiteral("ceiling")});
    addUnary(QStringLiteral("factorial"), QStringLiteral("Factorial function n! (also written n!)."), QStringLiteral("factorial(10)"), {QStringLiteral("gamma"), QStringLiteral("binomial")});
    addUnary(QStringLiteral("gamma"), QStringLiteral("Euler gamma function Γ(x)."), QStringLiteral("gamma(1/2)"), {QStringLiteral("factorial"), QStringLiteral("beta")});
    addUnary(QStringLiteral("erf"), QStringLiteral("Gauss error function (2/sqrt(%pi)) * integrate(exp(-t^2), t, 0, x)."), QStringLiteral("erf(1.0)"), {QStringLiteral("erfc"), QStringLiteral("integrate")});
    addUnary(QStringLiteral("erfc"), QStringLiteral("Complementary error function 1 - erf(x)."), QStringLiteral("erfc(1.0)"), {QStringLiteral("erf")});
    addUnary(QStringLiteral("zeta"), QStringLiteral("Riemann zeta function ζ(s)."), QStringLiteral("zeta(2)"), {QStringLiteral("sum"), QStringLiteral("%pi")});
    addUnary(QStringLiteral("lambert_w"), QStringLiteral("Principal branch of the Lambert W function (inverse of w*exp(w))."), QStringLiteral("lambert_w(1.0)"), {QStringLiteral("exp"), QStringLiteral("log")});
    addUnary(QStringLiteral("primep"), QStringLiteral("Tests whether an integer is prime."), QStringLiteral("primep(104729)"), {QStringLiteral("next_prime"), QStringLiteral("ifactors")});
    addUnary(QStringLiteral("next_prime"), QStringLiteral("Returns the smallest prime strictly greater than n."), QStringLiteral("next_prime(100)"), {QStringLiteral("prev_prime"), QStringLiteral("primep")});
    addUnary(QStringLiteral("prev_prime"), QStringLiteral("Returns the largest prime strictly less than n."), QStringLiteral("prev_prime(100)"), {QStringLiteral("next_prime"), QStringLiteral("primep")});
    addUnary(QStringLiteral("ifactors"), QStringLiteral("Computes the prime factorization of an integer as [[p, e], ...]."), QStringLiteral("ifactors(360)"), {QStringLiteral("factor"), QStringLiteral("divisors")});
    addUnary(QStringLiteral("divisors"), QStringLiteral("Returns the set of positive divisors of integer n."), QStringLiteral("divisors(24)"), {QStringLiteral("ifactors"), QStringLiteral("totient")});
    addUnary(QStringLiteral("totient"), QStringLiteral("Euler's totient function φ(n)."), QStringLiteral("totient(36)"), {QStringLiteral("divisors"), QStringLiteral("primep")});
    addUnary(QStringLiteral("fib"), QStringLiteral("Computes the n-th Fibonacci number."), QStringLiteral("fib(20)"), {QStringLiteral("binomial")});

    add(QStringLiteral("binomial"), fn, QStringLiteral("Functions"),
        {QStringLiteral("binomial(n, k)")},
        {QStringLiteral("n"), QStringLiteral("k")},
        QStringLiteral("Binomial coefficient C(n, k) = n! / (k! (n - k)!)."),
        QStringLiteral("Supports symbolic and numeric arguments."),
        {QStringLiteral("binomial(10, 3)"), QStringLiteral("binomial(n, 2)")},
        {QStringLiteral("factorial"), QStringLiteral("gamma")});

    add(QStringLiteral("beta"), fn, QStringLiteral("Functions"),
        {QStringLiteral("beta(a, b)")},
        {QStringLiteral("a"), QStringLiteral("b")},
        QStringLiteral("Euler beta function B(a, b) = gamma(a)*gamma(b)/gamma(a + b)."),
        QStringLiteral("Evaluates symbolically when arguments are integers or half-integers."),
        {QStringLiteral("beta(2, 3)")},
        {QStringLiteral("gamma")});

    add(QStringLiteral("bessel_j"), fn, QStringLiteral("Functions"),
        {QStringLiteral("bessel_j(order, z)")},
        {QStringLiteral("order"), QStringLiteral("z")},
        QStringLiteral("Bessel function of the first kind J_v(z)."),
        QStringLiteral("Supports symbolic differentiation, integration, and numerical evaluation."),
        {QStringLiteral("bessel_j(0, 1.5)"), QStringLiteral("diff(bessel_j(0, x), x)")},
        {QStringLiteral("bessel_y"), QStringLiteral("bessel_i"), QStringLiteral("bessel_k")});

    add(QStringLiteral("bessel_y"), fn, QStringLiteral("Functions"),
        {QStringLiteral("bessel_y(order, z)")},
        {QStringLiteral("order"), QStringLiteral("z")},
        QStringLiteral("Bessel function of the second kind Y_v(z)."),
        QStringLiteral("Linearly independent second solution to Bessel's differential equation."),
        {QStringLiteral("bessel_y(0, 1.5)")},
        {QStringLiteral("bessel_j"), QStringLiteral("bessel_i"), QStringLiteral("bessel_k")});

    add(QStringLiteral("mod"), fn, QStringLiteral("Functions"),
        {QStringLiteral("mod(x, y)")},
        {QStringLiteral("x"), QStringLiteral("y")},
        QStringLiteral("Computes x modulo y (remainder with same sign as y)."),
        QStringLiteral("Works for integers and real numbers."),
        {QStringLiteral("mod(17, 5)")},
        {QStringLiteral("remainder"), QStringLiteral("floor")});

    add(QStringLiteral("min"), fn, QStringLiteral("Functions"),
        {QStringLiteral("min(x1, x2, ...)")},
        {QStringLiteral("x1"), QStringLiteral("x2")},
        QStringLiteral("Returns the minimum of its arguments."),
        QStringLiteral("Simplifies symbolic comparisons using active assumptions."),
        {QStringLiteral("min(3, -2, 7)")},
        {QStringLiteral("max"), QStringLiteral("assume")});

    add(QStringLiteral("max"), fn, QStringLiteral("Functions"),
        {QStringLiteral("max(x1, x2, ...)")},
        {QStringLiteral("x1"), QStringLiteral("x2")},
        QStringLiteral("Returns the maximum of its arguments."),
        QStringLiteral("Simplifies symbolic comparisons using active assumptions."),
        {QStringLiteral("max(3, -2, 7)")},
        {QStringLiteral("min"), QStringLiteral("assume")});

    add(QStringLiteral("kron_delta"), fn, QStringLiteral("Functions"),
        {QStringLiteral("kron_delta(i, j)")},
        {QStringLiteral("i"), QStringLiteral("j")},
        QStringLiteral("Kronecker delta: 1 when i = j, 0 otherwise."),
        QStringLiteral("Useful in sums and matrix definitions."),
        {QStringLiteral("kron_delta(2, 2)")},
        {QStringLiteral("unit_step")});

    add(QStringLiteral("unit_step"), fn, QStringLiteral("Functions"),
        {QStringLiteral("unit_step(x)")},
        {QStringLiteral("x")},
        QStringLiteral("Heaviside unit step function (0 for x <= 0, 1 for x > 0)."),
        QStringLiteral("Common in piecewise functions and Laplace transforms."),
        {QStringLiteral("unit_step(x - 2)")},
        {QStringLiteral("signum"), QStringLiteral("laplace")});

    // ── Plotting ───────────────────────────────────────────────────────────
    add(QStringLiteral("plot2d"), fn, QStringLiteral("Plotting"),
        {QStringLiteral("plot2d(expr, [x, xmin, xmax])"), QStringLiteral("plot2d([expr1, expr2], [x, xmin, xmax], options...)")},
        {QStringLiteral("expr"), QStringLiteral("[x, xmin, xmax]")},
        QStringLiteral("Plots 2D functions or parametric curves (captured inline via Gnuplot in SMaxPlus)."),
        QStringLiteral("SMaxPlus automatically captures the Gnuplot output of plot2d() and renders it inline with Breeze styling."),
        {QStringLiteral("plot2d([sin(x), cos(x)], [x, -%pi, %pi])"), QStringLiteral("plot2d([parametric, cos(t), sin(t), [t, 0, 2*%pi]])")},
        {QStringLiteral("plot3d"), QStringLiteral("contour_plot"), QStringLiteral("set_plot_option")});

    add(QStringLiteral("plot3d"), fn, QStringLiteral("Plotting"),
        {QStringLiteral("plot3d(expr, [x, xmin, xmax], [y, ymin, ymax])")},
        {QStringLiteral("expr"), QStringLiteral("[x, xmin, xmax]"), QStringLiteral("[y, ymin, ymax]")},
        QStringLiteral("Plots a 3D surface z = f(x, y) (captured inline via Gnuplot in SMaxPlus)."),
        QStringLiteral("Supports explicit surfaces and parametric 3D surfaces."),
        {QStringLiteral("plot3d(sin(sqrt(x^2 + y^2)) / sqrt(x^2 + y^2 + 0.01), [x, -8, 8], [y, -8, 8])")},
        {QStringLiteral("plot2d"), QStringLiteral("contour_plot")});

    add(QStringLiteral("contour_plot"), fn, QStringLiteral("Plotting"),
        {QStringLiteral("contour_plot(expr, [x, xmin, xmax], [y, ymin, ymax])")},
        {QStringLiteral("expr"), QStringLiteral("[x, xmin, xmax]"), QStringLiteral("[y, ymin, ymax]")},
        QStringLiteral("Plots level curves (contours) of a two-variable function."),
        QStringLiteral("Captured inline by SMaxPlus just like plot2d and plot3d."),
        {QStringLiteral("contour_plot(x^2 - y^2, [x, -4, 4], [y, -4, 4])")},
        {QStringLiteral("plot2d"), QStringLiteral("plot3d")});

    add(QStringLiteral("set_plot_option"), fn, QStringLiteral("Plotting"),
        {QStringLiteral("set_plot_option([option, value])")},
        {QStringLiteral("[option, value]")},
        QStringLiteral("Sets a persistent default option for plot2d/plot3d."),
        QStringLiteral("For example [nticks, 100] or [grid, 40, 40]."),
        {QStringLiteral("set_plot_option([grid, 40, 40])")},
        {QStringLiteral("plot2d"), QStringLiteral("plot3d")});

    // ── Lists, Sets & Programming ──────────────────────────────────────────
    add(QStringLiteral("makelist"), fn, QStringLiteral("Programming"),
        {QStringLiteral("makelist(expr, i, i0, i1)"), QStringLiteral("makelist(expr, x, list)")},
        {QStringLiteral("expr"), QStringLiteral("i"), QStringLiteral("i0"), QStringLiteral("i1")},
        QStringLiteral("Constructs a list by evaluating expr across an index range or another list."),
        QStringLiteral("One of the most versatile tools for generating tables and sequences in Maxima."),
        {QStringLiteral("makelist(k^2, k, 1, 8)"), QStringLiteral("makelist(sin(x), x, [0, %pi/6, %pi/4, %pi/2])")},
        {QStringLiteral("map"), QStringLiteral("create_list"), QStringLiteral("sublist")});

    add(QStringLiteral("map"), fn, QStringLiteral("Programming"),
        {QStringLiteral("map(f, list)"), QStringLiteral("map(f, list1, list2, ...)")},
        {QStringLiteral("f"), QStringLiteral("list")},
        QStringLiteral("Applies function f to each element of a list or top-level subexpression."),
        QStringLiteral("Accepts named functions or lambda expressions."),
        {QStringLiteral("map(factor, [x^2 - 1, x^2 - 4, x^3 - 1])")},
        {QStringLiteral("apply"), QStringLiteral("makelist"), QStringLiteral("lambda")});

    add(QStringLiteral("apply"), fn, QStringLiteral("Programming"),
        {QStringLiteral("apply(f, list)")},
        {QStringLiteral("f"), QStringLiteral("list")},
        QStringLiteral("Calls function f with the elements of list as its arguments."),
        QStringLiteral("Useful for reducing lists, e.g. apply(\"+\", L) or apply(matrix, rows)."),
        {QStringLiteral("apply(\"+\", [1, 2, 3, 4, 5])")},
        {QStringLiteral("map"), QStringLiteral("lambda")});

    add(QStringLiteral("append"), fn, QStringLiteral("Programming"),
        {QStringLiteral("append(list1, list2, ...)")},
        {QStringLiteral("list1"), QStringLiteral("list2")},
        QStringLiteral("Concatenates two or more lists into a single list."),
        QStringLiteral("Returns a new list without modifying its inputs."),
        {QStringLiteral("append([1, 2], [3, 4])")},
        {QStringLiteral("cons"), QStringLiteral("endcons"), QStringLiteral("flatten")});

    add(QStringLiteral("cons"), fn, QStringLiteral("Programming"),
        {QStringLiteral("cons(elem, list)")},
        {QStringLiteral("elem"), QStringLiteral("list")},
        QStringLiteral("Prepends elem to the front of list."),
        QStringLiteral("Returns a new list."),
        {QStringLiteral("cons(0, [1, 2, 3])")},
        {QStringLiteral("endcons"), QStringLiteral("append"), QStringLiteral("first")});

    add(QStringLiteral("endcons"), fn, QStringLiteral("Programming"),
        {QStringLiteral("endcons(elem, list)")},
        {QStringLiteral("elem"), QStringLiteral("list")},
        QStringLiteral("Appends elem to the end of list."),
        QStringLiteral("Returns a new list."),
        {QStringLiteral("endcons(4, [1, 2, 3])")},
        {QStringLiteral("cons"), QStringLiteral("append"), QStringLiteral("last")});

    add(QStringLiteral("first"), fn, QStringLiteral("Programming"),
        {QStringLiteral("first(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Returns the first element of a list or first operand of an expression."),
        QStringLiteral("Pair with rest() and last()."),
        {QStringLiteral("first([10, 20, 30])")},
        {QStringLiteral("rest"), QStringLiteral("last"), QStringLiteral("length")});

    add(QStringLiteral("rest"), fn, QStringLiteral("Programming"),
        {QStringLiteral("rest(expr)"), QStringLiteral("rest(expr, n)")},
        {QStringLiteral("expr")},
        QStringLiteral("Returns a list or expression with the first (or first n) elements removed."),
        QStringLiteral("Negative n drops from the end instead."),
        {QStringLiteral("rest([10, 20, 30])")},
        {QStringLiteral("first"), QStringLiteral("last")});

    add(QStringLiteral("last"), fn, QStringLiteral("Programming"),
        {QStringLiteral("last(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Returns the last element of a list or expression."),
        QStringLiteral("Counterpart to first()."),
        {QStringLiteral("last([10, 20, 30])")},
        {QStringLiteral("first"), QStringLiteral("rest")});

    add(QStringLiteral("length"), fn, QStringLiteral("Programming"),
        {QStringLiteral("length(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Returns the number of elements in a list, set, or matrix rows."),
        QStringLiteral("Also returns the number of operands of a compound expression."),
        {QStringLiteral("length([a, b, c, d])")},
        {QStringLiteral("first"), QStringLiteral("last")});

    add(QStringLiteral("reverse"), fn, QStringLiteral("Programming"),
        {QStringLiteral("reverse(list)")},
        {QStringLiteral("list")},
        QStringLiteral("Reverses the order of elements in a list."),
        QStringLiteral("Returns a new reversed list."),
        {QStringLiteral("reverse([1, 2, 3, 4])")},
        {QStringLiteral("sort")});

    add(QStringLiteral("sort"), fn, QStringLiteral("Programming"),
        {QStringLiteral("sort(list)"), QStringLiteral("sort(list, predicate)")},
        {QStringLiteral("list")},
        QStringLiteral("Sorts a list in ascending order or by a custom comparator."),
        QStringLiteral("Default comparator is orderlessp."),
        {QStringLiteral("sort([5, 2, 9, 1])"), QStringLiteral("sort([5, 2, 9, 1], \">\")")},
        {QStringLiteral("reverse"), QStringLiteral("unique")});

    add(QStringLiteral("sublist"), fn, QStringLiteral("Programming"),
        {QStringLiteral("sublist(list, predicate)")},
        {QStringLiteral("list"), QStringLiteral("predicate")},
        QStringLiteral("Filters a list, keeping elements for which predicate returns true."),
        QStringLiteral("Accepts a named predicate or lambda."),
        {QStringLiteral("sublist([1, 2, 3, 4, 5, 6, 7], primep)")},
        {QStringLiteral("makelist"), QStringLiteral("map"), QStringLiteral("lambda")});

    add(QStringLiteral("unique"), fn, QStringLiteral("Programming"),
        {QStringLiteral("unique(list)")},
        {QStringLiteral("list")},
        QStringLiteral("Removes duplicate elements from a list."),
        QStringLiteral("Returns a sorted list of unique elements."),
        {QStringLiteral("unique([3, 1, 2, 1, 3])")},
        {QStringLiteral("setify"), QStringLiteral("sort")});

    add(QStringLiteral("flatten"), fn, QStringLiteral("Programming"),
        {QStringLiteral("flatten(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Flattens nested lists into a single flat list."),
        QStringLiteral("Recursively removes nested occurrences of the main operator."),
        {QStringLiteral("flatten([[1, 2], [3, [4, 5]]])")},
        {QStringLiteral("append")});

    add(QStringLiteral("setify"), fn, QStringLiteral("Programming"),
        {QStringLiteral("setify(list)")},
        {QStringLiteral("list")},
        QStringLiteral("Converts a list into a mathematical set."),
        QStringLiteral("Use union(), intersection(), and setdifference() on sets."),
        {QStringLiteral("setify([1, 2, 2, 3])")},
        {QStringLiteral("union"), QStringLiteral("intersection"), QStringLiteral("setdifference")});

    add(QStringLiteral("union"), fn, QStringLiteral("Programming"),
        {QStringLiteral("union(s1, s2, ...)")},
        {QStringLiteral("s1"), QStringLiteral("s2")},
        QStringLiteral("Returns the union of two or more sets."),
        QStringLiteral("Sets can be written as {1, 2, 3} or created with setify()."),
        {QStringLiteral("union({1, 2}, {2, 3})")},
        {QStringLiteral("intersection"), QStringLiteral("setdifference"), QStringLiteral("setify")});

    add(QStringLiteral("intersection"), fn, QStringLiteral("Programming"),
        {QStringLiteral("intersection(s1, s2, ...)")},
        {QStringLiteral("s1"), QStringLiteral("s2")},
        QStringLiteral("Returns the intersection of two or more sets."),
        QStringLiteral("Elements present in every input set."),
        {QStringLiteral("intersection({1, 2, 3}, {2, 3, 4})")},
        {QStringLiteral("union"), QStringLiteral("setdifference")});

    add(QStringLiteral("setdifference"), fn, QStringLiteral("Programming"),
        {QStringLiteral("setdifference(s1, s2)")},
        {QStringLiteral("s1"), QStringLiteral("s2")},
        QStringLiteral("Returns elements in set s1 that are not in set s2."),
        QStringLiteral("Set complement s1 \\ s2."),
        {QStringLiteral("setdifference({1, 2, 3}, {2})")},
        {QStringLiteral("union"), QStringLiteral("intersection")});

    add(QStringLiteral("block"), fn, QStringLiteral("Programming"),
        {QStringLiteral("block([v1, v2], expr1, expr2, ...)")},
        {QStringLiteral("[vars]"), QStringLiteral("expr1")},
        QStringLiteral("Groups statements with optional local variables and returns the last value."),
        QStringLiteral("Use return(val) inside a block to exit early."),
        {QStringLiteral("block([s : 0], for k:1 thru 5 do s : s + k^2, s)")},
        {QStringLiteral("return"), QStringLiteral("local"), QStringLiteral("lambda")});

    add(QStringLiteral("lambda"), fn, QStringLiteral("Programming"),
        {QStringLiteral("lambda([x1, x2], expr)")},
        {QStringLiteral("[args]"), QStringLiteral("expr")},
        QStringLiteral("Defines an anonymous function."),
        QStringLiteral("Useful with map(), sublist(), genmatrix(), and sort()."),
        {QStringLiteral("map(lambda([x], x^2 + 1), [1, 2, 3, 4])")},
        {QStringLiteral("map"), QStringLiteral("define"), QStringLiteral("block")});

    add(QStringLiteral("define"), fn, QStringLiteral("Programming"),
        {QStringLiteral("define(f(x), expr)")},
        {QStringLiteral("f(x)"), QStringLiteral("expr")},
        QStringLiteral("Defines a function while evaluating its right-hand side immediately."),
        QStringLiteral("Unlike := (which quotes its body), define() evaluates expr first — essential when defining a function from diff() or integrate()."),
        {QStringLiteral("define(df(x), diff(sin(x^2), x)); df(1)")},
        {QStringLiteral("fundef"), QStringLiteral("lambda")});

    add(QStringLiteral("fundef"), fn, QStringLiteral("Programming"),
        {QStringLiteral("fundef(f)")},
        {QStringLiteral("f")},
        QStringLiteral("Returns the definition of a user-defined function f."),
        QStringLiteral("Pass the function name without parentheses."),
        {QStringLiteral("f(x) := x^2 + 1; fundef(f)")},
        {QStringLiteral("define"), QStringLiteral("functions")});

    add(QStringLiteral("assume"), fn, QStringLiteral("Programming"),
        {QStringLiteral("assume(pred1, pred2, ...)")},
        {QStringLiteral("pred")},
        QStringLiteral("Adds mathematical assumptions (like x > 0) to Maxima's facts database."),
        QStringLiteral("Prevents Maxima from asking interactive sign questions during integrate() or limit()."),
        {QStringLiteral("assume(a > 0); integrate(exp(-a*x), x, 0, inf)")},
        {QStringLiteral("forget"), QStringLiteral("facts"), QStringLiteral("declare"), QStringLiteral("is")});

    add(QStringLiteral("forget"), fn, QStringLiteral("Programming"),
        {QStringLiteral("forget(pred1, ...)")},
        {QStringLiteral("pred")},
        QStringLiteral("Removes previously added assumptions from the facts database."),
        QStringLiteral("Use forget(facts()) to clear all assumptions."),
        {QStringLiteral("forget(a > 0)")},
        {QStringLiteral("assume"), QStringLiteral("facts")});

    add(QStringLiteral("facts"), fn, QStringLiteral("Programming"),
        {QStringLiteral("facts()"), QStringLiteral("facts(var)")},
        {},
        QStringLiteral("Lists active assumptions and declarations in the current session."),
        QStringLiteral("With a variable argument, shows only facts relevant to that symbol."),
        {QStringLiteral("facts()")},
        {QStringLiteral("assume"), QStringLiteral("forget"), QStringLiteral("declare")});

    add(QStringLiteral("declare"), fn, QStringLiteral("Programming"),
        {QStringLiteral("declare(sym, feature)")},
        {QStringLiteral("sym"), QStringLiteral("feature")},
        QStringLiteral("Declares mathematical properties of a symbol (integer, real, complex, constant, even, odd, etc.)."),
        QStringLiteral("Used by simplification, integration, and complex arithmetic routines."),
        {QStringLiteral("declare(n, integer); sin(n * %pi)")},
        {QStringLiteral("assume"), QStringLiteral("featurep"), QStringLiteral("facts")});

    add(QStringLiteral("featurep"), fn, QStringLiteral("Programming"),
        {QStringLiteral("featurep(sym, feature)")},
        {QStringLiteral("sym"), QStringLiteral("feature")},
        QStringLiteral("Tests whether a symbol has a declared or deduced property."),
        QStringLiteral("Returns true or false."),
        {QStringLiteral("featurep(4, even)")},
        {QStringLiteral("declare"), QStringLiteral("is")});

    add(QStringLiteral("is"), fn, QStringLiteral("Programming"),
        {QStringLiteral("is(pred)")},
        {QStringLiteral("pred")},
        QStringLiteral("Evaluates a boolean predicate using current assumptions and facts."),
        QStringLiteral("Returns true, false, or unknown."),
        {QStringLiteral("is(equal((x + 1)^2, x^2 + 2*x + 1))")},
        {QStringLiteral("equal"), QStringLiteral("assume")});

    add(QStringLiteral("equal"), fn, QStringLiteral("Programming"),
        {QStringLiteral("equal(a, b)")},
        {QStringLiteral("a"), QStringLiteral("b")},
        QStringLiteral("Represents mathematical equivalence (as opposed to syntactic '=')."),
        QStringLiteral("Evaluate with is(equal(a, b))."),
        {QStringLiteral("is(equal(sin(x)^2 + cos(x)^2, 1))")},
        {QStringLiteral("is"), QStringLiteral("notequal")});

    add(QStringLiteral("kill"), fn, QStringLiteral("Programming"),
        {QStringLiteral("kill(sym1, ...)"), QStringLiteral("kill(all)")},
        {QStringLiteral("sym")},
        QStringLiteral("Removes variable bindings, function definitions, or all session state."),
        QStringLiteral("Use kill(x) to clear one symbol, kill(values) for variables, or kill(all) to reset everything."),
        {QStringLiteral("kill(x)"), QStringLiteral("kill(all)")},
        {QStringLiteral("remvalue"), QStringLiteral("remfunction"), QStringLiteral("values"), QStringLiteral("functions")});

    add(QStringLiteral("load"), fn, QStringLiteral("Programming"),
        {QStringLiteral("load(package)")},
        {QStringLiteral("package")},
        QStringLiteral("Loads a Maxima share package (e.g., eigen, vect, draw, functs, stats)."),
        QStringLiteral("After load(), SMaxPlus automatically indexes newly loaded package symbols for completion."),
        {QStringLiteral("load(functs)"), QStringLiteral("load(vect)")},
        {QStringLiteral("apropos"), QStringLiteral("describe")});

    add(QStringLiteral("print"), fn, QStringLiteral("Programming"),
        {QStringLiteral("print(expr1, expr2, ...)")},
        {QStringLiteral("expr")},
        QStringLiteral("Displays expressions and returns the last argument."),
        QStringLiteral("Useful for debugging inside blocks and loops."),
        {QStringLiteral("print(\"Result =\", 42)")},
        {QStringLiteral("disp"), QStringLiteral("string")});

    add(QStringLiteral("tex1"), fn, QStringLiteral("Programming"),
        {QStringLiteral("tex1(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Returns the LaTeX representation of expr as a string."),
        QStringLiteral("Used internally by SMaxPlus to render native 2D math."),
        {QStringLiteral("tex1(integrate(x^2, x))")},
        {QStringLiteral("string")});

    add(QStringLiteral("string"), fn, QStringLiteral("Programming"),
        {QStringLiteral("string(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Converts an expression into its linear 1D Maxima string representation."),
        QStringLiteral("Useful for string manipulation and inspection."),
        {QStringLiteral("string(x^2 / (x + 1))")},
        {QStringLiteral("tex1"), QStringLiteral("eval_string")});

    add(QStringLiteral("describe"), fn, QStringLiteral("Programming"),
        {QStringLiteral("describe(topic)"), QStringLiteral("describe(topic, exact)")},
        {QStringLiteral("topic")},
        QStringLiteral("Looks up documentation in the Maxima manual (tip: use ? topic or F1 in SMaxPlus)."),
        QStringLiteral("In SMaxPlus you can also type ? topic or ?? topic in a Math cell to open the Reference panel directly."),
        {QStringLiteral("? integrate"), QStringLiteral("?? trig")},
        {QStringLiteral("apropos")});

    add(QStringLiteral("apropos"), fn, QStringLiteral("Programming"),
        {QStringLiteral("apropos(substring)")},
        {QStringLiteral("substring")},
        QStringLiteral("Lists all Maxima symbols whose names contain the given substring."),
        QStringLiteral("Helpful for discovering package functions and option flags."),
        {QStringLiteral("apropos(\"trig\")")},
        {QStringLiteral("describe")});

    add(QStringLiteral("errcatch"), fn, QStringLiteral("Programming"),
        {QStringLiteral("errcatch(expr)")},
        {QStringLiteral("expr")},
        QStringLiteral("Evaluates expr and catches Maxima errors, returning [result] or []."),
        QStringLiteral("Prevents errors from aborting a block or loop."),
        {QStringLiteral("errcatch(1 / 0)")},
        {QStringLiteral("block")});

    add(QStringLiteral("return"), fn, QStringLiteral("Programming"),
        {QStringLiteral("return(val)")},
        {QStringLiteral("val")},
        QStringLiteral("Exits the enclosing block() or loop immediately with value val."),
        QStringLiteral("Only valid inside block() or a do-loop."),
        {QStringLiteral("block([x : 5], if x > 3 then return(x^2), 0)")},
        {QStringLiteral("block")});

    add(QStringLiteral("local"), fn, QStringLiteral("Programming"),
        {QStringLiteral("local(sym1, sym2, ...)")},
        {QStringLiteral("sym")},
        QStringLiteral("Localizes symbol properties and function definitions within a block()."),
        QStringLiteral("Must appear as the first expression inside block()."),
        {QStringLiteral("block(local(f), f(x) := x + 1, f(5))")},
        {QStringLiteral("block")});

    add(QStringLiteral("if"), kw, QStringLiteral("Programming"),
        {QStringLiteral("if cond then expr1 else expr2")},
        {},
        QStringLiteral("Conditional branching expression."),
        QStringLiteral("Supports elseif clauses: if c1 then e1 elseif c2 then e2 else e3."),
        {QStringLiteral("if 5 > 3 then \"yes\" else \"no\"")},
        {QStringLiteral("is"), QStringLiteral("block")});

    add(QStringLiteral("for"), kw, QStringLiteral("Programming"),
        {QStringLiteral("for i : start thru stop do expr"), QStringLiteral("for x in list do expr")},
        {},
        QStringLiteral("Loop construct supporting numeric ranges, steps, while/unless, and list iteration."),
        QStringLiteral("Returns done unless exited early with return()."),
        {QStringLiteral("block([s : 0], for i : 1 thru 10 do s : s + i, s)")},
        {QStringLiteral("block"), QStringLiteral("makelist")});

    // ── Constants & Option Variables ───────────────────────────────────────
    add(QStringLiteral("%pi"), ct, QStringLiteral("Constants"),
        {QStringLiteral("%pi")}, {},
        QStringLiteral("The mathematical constant π ≈ 3.141592653589793."),
        QStringLiteral("Exact symbolic constant; convert numerically with float(%pi) or bfloat(%pi)."),
        {QStringLiteral("float(%pi)"), QStringLiteral("sin(%pi / 4)")},
        {QStringLiteral("%e"), QStringLiteral("%i"), QStringLiteral("float")});

    add(QStringLiteral("%e"), ct, QStringLiteral("Constants"),
        {QStringLiteral("%e")}, {},
        QStringLiteral("Euler's number e ≈ 2.718281828459045 (base of natural logarithms)."),
        QStringLiteral("Equivalent to exp(1)."),
        {QStringLiteral("log(%e)"), QStringLiteral("float(%e)")},
        {QStringLiteral("exp"), QStringLiteral("log"), QStringLiteral("%pi")});

    add(QStringLiteral("%i"), ct, QStringLiteral("Constants"),
        {QStringLiteral("%i")}, {},
        QStringLiteral("Imaginary unit i = sqrt(-1)."),
        QStringLiteral("Use with rectform(), polarform(), realpart(), imagpart()."),
        {QStringLiteral("%e^(%i * %pi) + 1"), QStringLiteral("(1 + %i)^2")},
        {QStringLiteral("rectform"), QStringLiteral("polarform"), QStringLiteral("conjugate")});

    add(QStringLiteral("%phi"), ct, QStringLiteral("Constants"),
        {QStringLiteral("%phi")}, {},
        QStringLiteral("Golden ratio φ = (1 + sqrt(5)) / 2 ≈ 1.6180339887."),
        QStringLiteral("Satisfies %phi^2 = %phi + 1."),
        {QStringLiteral("float(%phi)"), QStringLiteral("tellrat(%phi^2 - %phi - 1)")},
        {QStringLiteral("fib"), QStringLiteral("%pi")});

    add(QStringLiteral("%gamma"), ct, QStringLiteral("Constants"),
        {QStringLiteral("%gamma")}, {},
        QStringLiteral("Euler-Mascheroni constant γ ≈ 0.5772156649."),
        QStringLiteral("Appears in limits and derivatives of the gamma function."),
        {QStringLiteral("float(%gamma)")},
        {QStringLiteral("gamma"), QStringLiteral("zeta")});

    add(QStringLiteral("inf"), ct, QStringLiteral("Constants"),
        {QStringLiteral("inf")}, {},
        QStringLiteral("Positive real infinity (+∞)."),
        QStringLiteral("Used in limit(), integrate(), and sum()."),
        {QStringLiteral("limit(1/x, x, inf)"), QStringLiteral("integrate(exp(-x), x, 0, inf)")},
        {QStringLiteral("minf"), QStringLiteral("infinity"), QStringLiteral("limit")});

    add(QStringLiteral("minf"), ct, QStringLiteral("Constants"),
        {QStringLiteral("minf")}, {},
        QStringLiteral("Negative real infinity (−∞)."),
        QStringLiteral("Used as lower bound in integrate() and limit()."),
        {QStringLiteral("integrate(exp(-x^2), x, minf, inf)")},
        {QStringLiteral("inf"), QStringLiteral("limit")});

    add(QStringLiteral("infinity"), ct, QStringLiteral("Constants"),
        {QStringLiteral("infinity")}, {},
        QStringLiteral("Complex infinity (infinite magnitude, undefined direction)."),
        QStringLiteral("Returned by two-sided limits like limit(1/x, x, 0)."),
        {QStringLiteral("limit(1/x, x, 0)")},
        {QStringLiteral("inf"), QStringLiteral("minf"), QStringLiteral("und")});

    add(QStringLiteral("und"), ct, QStringLiteral("Constants"),
        {QStringLiteral("und")}, {},
        QStringLiteral("Undefined result (e.g., non-existent limit)."),
        QStringLiteral("Returned when a limit does not exist and is not bounded."),
        {QStringLiteral("limit(x * sin(x), x, inf)")},
        {QStringLiteral("ind"), QStringLiteral("infinity")});

    add(QStringLiteral("ind"), ct, QStringLiteral("Constants"),
        {QStringLiteral("ind")}, {},
        QStringLiteral("Indefinite but bounded result (e.g., limit(sin(x), x, inf))."),
        QStringLiteral("Indicates oscillation within finite bounds."),
        {QStringLiteral("limit(sin(x), x, inf)")},
        {QStringLiteral("und"), QStringLiteral("limit")});

    add(QStringLiteral("true"), ct, QStringLiteral("Constants"),
        {QStringLiteral("true")}, {},
        QStringLiteral("Boolean truth value."),
        QStringLiteral("Used with predicates and option variables."),
        {QStringLiteral("is(2 + 2 = 4)")},
        {QStringLiteral("false"), QStringLiteral("is")});

    add(QStringLiteral("false"), ct, QStringLiteral("Constants"),
        {QStringLiteral("false")}, {},
        QStringLiteral("Boolean false value."),
        QStringLiteral("Used with predicates and option variables."),
        {QStringLiteral("is(2 + 2 = 5)")},
        {QStringLiteral("true"), QStringLiteral("is")});

    add(QStringLiteral("numer"), vr, QStringLiteral("Constants"),
        {QStringLiteral("numer")}, {},
        QStringLiteral("Option variable: when true, evaluates symbolic expressions numerically."),
        QStringLiteral("Often passed as a flag to ev() or after a comma, e.g. sqrt(2), numer."),
        {QStringLiteral("sin(1) + %pi, numer")},
        {QStringLiteral("float"), QStringLiteral("ev"), QStringLiteral("fpprec")});

    add(QStringLiteral("fpprec"), vr, QStringLiteral("Constants"),
        {QStringLiteral("fpprec")}, {},
        QStringLiteral("Option variable controlling the decimal precision of bigfloat (bfloat) arithmetic."),
        QStringLiteral("Can also be configured in SMaxPlus Settings."),
        {QStringLiteral("fpprec : 40; bfloat(%pi)")},
        {QStringLiteral("bfloat"), QStringLiteral("float")});

    add(QStringLiteral("simpsum"), vr, QStringLiteral("Constants"),
        {QStringLiteral("simpsum")}, {},
        QStringLiteral("Option variable: when true, simplifies symbolic sum() expressions into closed forms."),
        QStringLiteral("Pass after a comma: sum(k, k, 1, n), simpsum."),
        {QStringLiteral("sum(k^2, k, 1, n), simpsum")},
        {QStringLiteral("sum")});

    add(QStringLiteral("algebraic"), vr, QStringLiteral("Constants"),
        {QStringLiteral("algebraic")}, {},
        QStringLiteral("Option variable: when true, rationalizes algebraic integers in denominators."),
        QStringLiteral("Useful with ratsimp() when denominators contain square roots."),
        {QStringLiteral("ratsimp(1 / (1 + sqrt(2))), algebraic : true")},
        {QStringLiteral("ratsimp"), QStringLiteral("radcan")});

    add(QStringLiteral("domain"), vr, QStringLiteral("Constants"),
        {QStringLiteral("domain")}, {},
        QStringLiteral("Option variable ('real' or 'complex') controlling radical simplification rules."),
        QStringLiteral("In complex domain, sqrt(x^2) is not simplified to abs(x)."),
        {QStringLiteral("domain : complex; sqrt(x^2)")},
        {QStringLiteral("radcan"), QStringLiteral("declare")});

    add(QStringLiteral("values"), vr, QStringLiteral("Constants"),
        {QStringLiteral("values")}, {},
        QStringLiteral("System list of all currently bound user variables in the Maxima session."),
        QStringLiteral("Also mirrored live in the SMaxPlus Symbols panel."),
        {QStringLiteral("values")},
        {QStringLiteral("functions"), QStringLiteral("kill")});

    add(QStringLiteral("functions"), vr, QStringLiteral("Constants"),
        {QStringLiteral("functions")}, {},
        QStringLiteral("System list of all currently defined user functions in the Maxima session."),
        QStringLiteral("Also mirrored live in the SMaxPlus Symbols panel."),
        {QStringLiteral("functions")},
        {QStringLiteral("values"), QStringLiteral("fundef"), QStringLiteral("kill")});

    add(QStringLiteral("all"), ct, QStringLiteral("Constants"),
        {QStringLiteral("all")}, {},
        QStringLiteral("Special argument used with kill(all) or reset() to target all session definitions."),
        QStringLiteral("Example: kill(all) clears all user variables, functions, and assumptions."),
        {QStringLiteral("kill(all)")},
        {QStringLiteral("kill"), QStringLiteral("values"), QStringLiteral("functions")});
}
