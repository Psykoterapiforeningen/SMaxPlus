#include "NotebookExporter.h"
#include "NotebookDocument.h"
#include "engine/LatexEngine.h"
#include "math/LatexParser.h"
#include "math/MathFormulaRenderer.h"

#include <QAbstractTextDocumentLayout>
#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QMarginsF>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSvgRenderer>
#include <QTemporaryDir>
#include <QTextDocument>
#include <QTextFormat>
#include <QTextObjectInterface>
#include <QThread>
#include <QUrl>
#include <QtMath>

#include <KSyntaxHighlighting/AbstractHighlighter>
#include <KSyntaxHighlighting/Definition>
#include <KSyntaxHighlighting/Format>
#include <KSyntaxHighlighting/Repository>
#include <KSyntaxHighlighting/State>
#include <KSyntaxHighlighting/Theme>

#include <algorithm>
#include <cmath>
#include <memory>

namespace {

constexpr qreal kMathExportFontSize = 18.0;
constexpr qreal kMathExportScale = 5.0;
constexpr qreal kPdfMaxImageWidthPx = 560.0;
constexpr qreal kTexMaxFormulaWidthPt = 430.0;
constexpr int kMaxMarkdownRecursionDepth = 32;
constexpr qint64 kMaxExportImageBytes = 25LL * 1024 * 1024;
constexpr int kMaxRasterDimensionPx = 8192;
constexpr qint64 kMaxRasterPixels = 16LL * 1024 * 1024; // 16 MP (~64 MiB ARGB32)

bool writeUtf8File(const QString &path, const QString &text, QString *errorOut)
{
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (errorOut) {
            *errorOut = QStringLiteral("Could not write to %1: %2").arg(path, f.errorString());
        }
        return false;
    }
    const QByteArray bytes = text.toUtf8();
    if (f.write(bytes) != bytes.size()) {
        f.cancelWriting();
        if (errorOut) {
            *errorOut = QStringLiteral("Failed writing to %1: %2").arg(path, f.errorString());
        }
        return false;
    }
    if (!f.commit()) {
        if (errorOut) {
            *errorOut = QStringLiteral("Failed saving %1: %2").arg(path, f.errorString());
        }
        return false;
    }
    return true;
}

QString escapeHtml(const QString &s)
{
    return s.toHtmlEscaped();
}

QString escapeLatexChar(QChar ch)
{
    switch (ch.unicode()) {
    case '\\': return QStringLiteral("\\textbackslash{}");
    case '&':  return QStringLiteral("\\&");
    case '%':  return QStringLiteral("\\%");
    case '$':  return QStringLiteral("\\$");
    case '#':  return QStringLiteral("\\#");
    case '_':  return QStringLiteral("\\_");
    case '{':  return QStringLiteral("\\{");
    case '}':  return QStringLiteral("\\}");
    case '~':  return QStringLiteral("\\textasciitilde{}");
    case '^':  return QStringLiteral("\\textasciicircum{}");
    default:   return QString(ch);
    }
}

QString escapeLatexProse(const QString &s)
{
    QString out;
    out.reserve(s.size() + s.size() / 8);
    for (const QChar ch : s) {
        out += escapeLatexChar(ch);
    }
    return out;
}

QString escapeLatexUrl(const QString &url)
{
    const QString trimmed = url.trimmed();
    QString out;
    out.reserve(trimmed.size() + trimmed.size() / 4);
    for (const QChar ch : trimmed) {
        switch (ch.unicode()) {
        case '%':  out += QStringLiteral("\\%"); break;
        case '#':  out += QStringLiteral("\\#"); break;
        case '{':  out += QStringLiteral("\\%7B"); break;
        case '}':  out += QStringLiteral("\\%7D"); break;
        case '\\': out += QStringLiteral("\\%5C"); break;
        case '~':  out += QStringLiteral("\\%7E"); break;
        case '^':  out += QStringLiteral("\\%5E"); break;
        default:
            if (ch.isSpace()) {
                const QByteArray utf8 = QString(ch).toUtf8();
                for (unsigned char byte : utf8) {
                    out += QStringLiteral("\\%%1").arg(byte, 2, 16, QLatin1Char('0')).toUpper();
                }
            } else {
                out += ch;
            }
            break;
        }
    }
    return out;
}

QString normalizeOutputViewMode(const QString &mode)
{
    if (mode == QStringLiteral("unicode2d")
        || mode == QStringLiteral("linear")
        || mode == QStringLiteral("latex")
        || mode == QStringLiteral("maxima")) {
        return mode;
    }
    return QStringLiteral("math2d");
}

QSet<QString> collectExtractedMathCellIds(const QVector<NotebookCell> &cells)
{
    QSet<QString> ids;
    for (const NotebookCell &c : cells) {
        if (c.type == CellType::Plot && !c.boundMathCellId.isEmpty()) {
            ids.insert(c.boundMathCellId);
        }
    }
    return ids;
}

QSet<QString> collectExtractedMathCellIds(const QVector<ExportPage> &pages)
{
    QSet<QString> ids;
    for (const ExportPage &page : pages) {
        for (const NotebookCell &c : page.cells) {
            if (c.type == CellType::Plot && !c.boundMathCellId.isEmpty()) {
                ids.insert(c.boundMathCellId);
            }
        }
    }
    return ids;
}

bool isWordChar(QChar ch)
{
    return ch.isLetterOrNumber();
}

QString convertMarkdownInlineToLatex(const QString &text, int depth = 0)
{
    if (depth >= kMaxMarkdownRecursionDepth) {
        return escapeLatexProse(text);
    }
    QString out;
    out.reserve(text.size() + text.size() / 4);
    const int n = text.size();
    int i = 0;

    while (i < n) {
        const QChar ch = text.at(i);

        // Backslash escape of ASCII punctuation (e.g. \*, \_, \$, \`, \\)
        if (ch == QLatin1Char('\\') && i + 1 < n) {
            const QChar next = text.at(i + 1);
            if (QStringLiteral("\\`*_{}[]()#+-.!$~^&%").contains(next)) {
                out += escapeLatexChar(next);
                i += 2;
                continue;
            }
        }

        // Inline code spans: `...` or ``...``
        if (ch == QLatin1Char('`')) {
            int tickCount = 0;
            while (i + tickCount < n && text.at(i + tickCount) == QLatin1Char('`')) {
                ++tickCount;
            }
            const QString delim(tickCount, QLatin1Char('`'));
            const int end = text.indexOf(delim, i + tickCount);
            if (end != -1) {
                QString code = text.mid(i + tickCount, end - (i + tickCount));
                if (tickCount > 1 && code.startsWith(QLatin1Char(' ')) && code.endsWith(QLatin1Char(' ')) && code.size() >= 2) {
                    code = code.mid(1, code.size() - 2);
                }
                out += QStringLiteral("\\texttt{%1}").arg(escapeLatexProse(code));
                i = end + tickCount;
                continue;
            }
        }

        // Inline display math $$...$$
        if (ch == QLatin1Char('$') && i + 1 < n && text.at(i + 1) == QLatin1Char('$')) {
            const int end = text.indexOf(QStringLiteral("$$"), i + 2);
            if (end != -1 && end > i + 2) {
                const QString mathBody = text.mid(i + 2, end - (i + 2)).trimmed();
                out += QStringLiteral("\\[%1\\]").arg(mathBody);
                i = end + 2;
                continue;
            }
        }

        // Inline math $...$
        if (ch == QLatin1Char('$') && i + 1 < n && !text.at(i + 1).isSpace()) {
            int end = -1;
            for (int j = i + 1; j < n; ++j) {
                if (text.at(j) == QLatin1Char('\\') && j + 1 < n) {
                    ++j;
                    continue;
                }
                if (text.at(j) == QLatin1Char('$')) {
                    if (j > i + 1 && !text.at(j - 1).isSpace()) {
                        end = j;
                    }
                    break;
                }
            }
            if (end != -1) {
                out += text.mid(i, end - i + 1);
                i = end + 1;
                continue;
            }
        }

        // Markdown link: [label](url)
        if (ch == QLatin1Char('[')) {
            int closeBracket = -1;
            int bracketDepth = 0;
            for (int j = i; j < n; ++j) {
                if (text.at(j) == QLatin1Char('\\') && j + 1 < n) {
                    ++j;
                    continue;
                }
                if (text.at(j) == QLatin1Char('[')) {
                    ++bracketDepth;
                } else if (text.at(j) == QLatin1Char(']')) {
                    --bracketDepth;
                    if (bracketDepth == 0) {
                        closeBracket = j;
                        break;
                    }
                }
            }
            if (closeBracket != -1 && closeBracket + 1 < n && text.at(closeBracket + 1) == QLatin1Char('(')) {
                const int closeParen = text.indexOf(QLatin1Char(')'), closeBracket + 2);
                if (closeParen != -1) {
                    const QString label = text.mid(i + 1, closeBracket - (i + 1));
                    const QString url = text.mid(closeBracket + 2, closeParen - (closeBracket + 2)).trimmed();
                    out += QStringLiteral("\\href{%1}{%2}")
                               .arg(escapeLatexUrl(url), convertMarkdownInlineToLatex(label, depth + 1));
                    i = closeParen + 1;
                    continue;
                }
            }
        }

        // Bold+italic: ***...***
        if (ch == QLatin1Char('*') && i + 2 < n && text.at(i + 1) == QLatin1Char('*') && text.at(i + 2) == QLatin1Char('*')) {
            const int end = text.indexOf(QStringLiteral("***"), i + 3);
            if (end != -1 && end > i + 3) {
                out += QStringLiteral("\\textbf{\\textit{%1}}")
                           .arg(convertMarkdownInlineToLatex(text.mid(i + 3, end - (i + 3)), depth + 1));
                i = end + 3;
                continue;
            }
        }

        // Bold: **...** or __...__
        if ((ch == QLatin1Char('*') || ch == QLatin1Char('_')) && i + 1 < n && text.at(i + 1) == ch) {
            const bool underscore = (ch == QLatin1Char('_'));
            const bool okStart = !underscore || (i == 0 || !isWordChar(text.at(i - 1)));
            if (okStart) {
                const QString delim(2, ch);
                int searchFrom = i + 2;
                int end = -1;
                while (searchFrom < n) {
                    const int pos = text.indexOf(delim, searchFrom);
                    if (pos == -1) break;
                    const bool okEnd = !underscore || (pos + 2 >= n || !isWordChar(text.at(pos + 2)));
                    if (pos > i + 2 && okEnd) {
                        end = pos;
                        break;
                    }
                    searchFrom = pos + 1;
                }
                if (end != -1) {
                    out += QStringLiteral("\\textbf{%1}")
                               .arg(convertMarkdownInlineToLatex(text.mid(i + 2, end - (i + 2)), depth + 1));
                    i = end + 2;
                    continue;
                }
            }
        }

        // Italic: *...* or _..._
        if ((ch == QLatin1Char('*') || ch == QLatin1Char('_')) && i + 1 < n && !text.at(i + 1).isSpace()) {
            const bool underscore = (ch == QLatin1Char('_'));
            const bool okStart = !underscore || (i == 0 || !isWordChar(text.at(i - 1)));
            if (okStart) {
                int end = -1;
                for (int j = i + 1; j < n; ++j) {
                    if (text.at(j) == QLatin1Char('\\') && j + 1 < n) {
                        ++j;
                        continue;
                    }
                    if (text.at(j) == ch && (j + 1 >= n || text.at(j + 1) != ch) && !text.at(j - 1).isSpace()) {
                        const bool okEnd = !underscore || (j + 1 >= n || !isWordChar(text.at(j + 1)));
                        if (okEnd) {
                            end = j;
                            break;
                        }
                    }
                }
                if (end != -1) {
                    out += QStringLiteral("\\textit{%1}")
                               .arg(convertMarkdownInlineToLatex(text.mid(i + 1, end - (i + 1)), depth + 1));
                    i = end + 1;
                    continue;
                }
            }
        }

        out += escapeLatexChar(ch);
        ++i;
    }

    return out;
}

bool isHorizontalRuleLine(const QString &trimmed)
{
    if (trimmed.size() < 3) {
        return false;
    }
    QChar ruleChar;
    int count = 0;
    for (const QChar ch : trimmed) {
        if (ch.isSpace()) continue;
        if (ch != QLatin1Char('-') && ch != QLatin1Char('*') && ch != QLatin1Char('_')) {
            return false;
        }
        if (ruleChar.isNull()) {
            ruleChar = ch;
        } else if (ch != ruleChar) {
            return false;
        }
        ++count;
    }
    return count >= 3;
}

QString extractBodyHtml(const QString &fullHtml)
{
    static const QRegularExpression kBodyRe(
        QStringLiteral(R"(<body[^>]*>([\s\S]*?)</body>)"),
        QRegularExpression::CaseInsensitiveOption);
    const auto m = kBodyRe.match(fullHtml);
    if (m.hasMatch()) {
        return m.captured(1).trimmed();
    }
    return fullHtml;
}

QString resolveLocalImagePath(const QString &name)
{
    if (name.startsWith(QStringLiteral("file://"), Qt::CaseInsensitive)) {
        const QString local = QUrl(name).toLocalFile();
        if (!local.isEmpty()) {
            return local;
        }
    }
    return name;
}

QSizeF intrinsicImageSize(const QString &localPath)
{
    if (localPath.isEmpty() || !QFileInfo::exists(localPath)) {
        return {};
    }
    if (localPath.endsWith(QStringLiteral(".svg"), Qt::CaseInsensitive)) {
        QSvgRenderer renderer(localPath);
        if (renderer.isValid()) {
            const QRectF vb = renderer.viewBoxF();
            if (vb.width() > 0.0 && vb.height() > 0.0) {
                return vb.size();
            }
            const QSize def = renderer.defaultSize();
            if (def.isValid()) {
                return QSizeF(def);
            }
        }
        return {};
    }
    QImageReader reader(localPath);
    const QSize sz = reader.size();
    return sz.isValid() ? QSizeF(sz) : QSizeF();
}

QString buildImageTag(const ExportAssetRef &asset, qreal maxWidthPx, qreal defaultWidthPx = 0.0)
{
    QString src = asset.path;
    if (!src.startsWith(QStringLiteral("file://"), Qt::CaseInsensitive)) {
        src = QUrl::fromLocalFile(src).toString(QUrl::FullyEncoded);
    }

    qreal targetWidth = asset.logicalWidth;
    qreal targetHeight = asset.logicalHeight;
    const QSizeF nativeSize = intrinsicImageSize(resolveLocalImagePath(asset.path));

    if ((targetWidth <= 0.0 || targetHeight <= 0.0) && nativeSize.width() > 0.0 && nativeSize.height() > 0.0) {
        targetWidth = nativeSize.width();
        targetHeight = nativeSize.height();
    }
    if (targetWidth <= 0.0 && defaultWidthPx > 0.0) {
        targetWidth = defaultWidthPx;
        if (nativeSize.width() > 0.0 && nativeSize.height() > 0.0) {
            targetHeight = targetWidth * (nativeSize.height() / nativeSize.width());
        }
    }
    if (targetWidth > maxWidthPx && targetWidth > 0.0) {
        const qreal ratio = maxWidthPx / targetWidth;
        targetWidth = maxWidthPx;
        if (targetHeight > 0.0) {
            targetHeight *= ratio;
        }
    }

    if (targetWidth > 0.0 && targetHeight > 0.0) {
        return QStringLiteral("<img src=\"%1\" width=\"%2\" height=\"%3\"/>")
            .arg(escapeHtml(src),
                 QString::number(qMax(1, qRound(targetWidth))),
                 QString::number(qMax(1, qRound(targetHeight))));
    }
    if (targetWidth > 0.0) {
        return QStringLiteral("<img src=\"%1\" width=\"%2\"/>")
            .arg(escapeHtml(src),
                 QString::number(qMax(1, qRound(targetWidth))));
    }
    return QStringLiteral("<img src=\"%1\"/>").arg(escapeHtml(src));
}

QString formatMarkdownDestination(const QString &path)
{
    bool needsAngleBrackets = false;
    for (const QChar ch : path) {
        if (ch.isSpace()
            || ch == QLatin1Char('(')
            || ch == QLatin1Char(')')
            || ch == QLatin1Char('<')
            || ch == QLatin1Char('>')
            || ch == QLatin1Char('\\')) {
            needsAngleBrackets = true;
            break;
        }
    }
    if (!needsAngleBrackets) {
        return path;
    }
    QString safe = path;
    safe.replace(QLatin1Char('\\'), QStringLiteral("%5C"));
    safe.replace(QLatin1Char('<'), QStringLiteral("%3C"));
    safe.replace(QLatin1Char('>'), QStringLiteral("%3E"));
    return QLatin1Char('<') + safe + QLatin1Char('>');
}

QString sanitizeMaximaComment(QString text)
{
    text.replace(QStringLiteral("/*"), QStringLiteral("/ *"));
    text.replace(QStringLiteral("*/"), QStringLiteral("* /"));
    return text;
}

QString texSafeVerbatimBody(const QString &text)
{
    QString s = text;
    s.replace(QStringLiteral("\\end{verbatim}"), QStringLiteral("\\end {verbatim}"));
    return s;
}

QString texSafeMintedBody(const QString &text)
{
    QString s = text;
    s.replace(QStringLiteral("\\end{minted}"), QStringLiteral("\\end {minted}"));
    return s;
}

QString stripLatexComments(const QString &text)
{
    QStringList lines = text.split(QLatin1Char('\n'));
    for (QString &line : lines) {
        for (qsizetype i = 0; i < line.size(); ++i) {
            if (line.at(i) != QLatin1Char('%')) {
                continue;
            }
            qsizetype backslashes = 0;
            for (qsizetype j = i - 1; j >= 0 && line.at(j) == QLatin1Char('\\'); --j) {
                ++backslashes;
            }
            if (backslashes % 2 == 0) {
                line.truncate(i);
                break;
            }
        }
    }
    return lines.join(QLatin1Char('\n'));
}

bool latexPreambleLoadsPackage(const QString &preamble, const QString &package)
{
    static const QRegularExpression kUsePackageRe(
        QStringLiteral(R"(\\(?:usepackage|RequirePackage)\s*(?:\[[^\]]*\]\s*)?\{([^}]*)\})"));
    const QString code = stripLatexComments(preamble);
    auto it = kUsePackageRe.globalMatch(code);
    while (it.hasNext()) {
        const QStringList packages = it.next().captured(1).split(QLatin1Char(','));
        for (const QString &name : packages) {
            if (name.trimmed() == package) {
                return true;
            }
        }
    }
    return false;
}

QString markdownFenceLanguage(const QString &trimmedLine)
{
    QString info;
    if (trimmedLine.startsWith(QStringLiteral("```"))) {
        info = trimmedLine.mid(3).trimmed();
    } else if (trimmedLine.startsWith(QStringLiteral("~~~"))) {
        info = trimmedLine.mid(3).trimmed();
    } else {
        return {};
    }
    if (info.startsWith(QLatin1Char('{')) && info.endsWith(QLatin1Char('}')) && info.size() >= 2) {
        info = info.mid(1, info.size() - 2).trimmed();
        if (info.startsWith(QLatin1Char('.'))) {
            info.remove(0, 1);
        }
    }
    qsizetype end = 0;
    while (end < info.size() && !info.at(end).isSpace()) {
        ++end;
    }
    return info.left(end).toLower();
}

QString stripMarkdownBlockquotePrefix(QString line)
{
    line = line.trimmed();
    while (line.startsWith(QLatin1Char('>'))) {
        line.remove(0, 1);
        if (line.startsWith(QLatin1Char(' '))) {
            line.remove(0, 1);
        }
        line = line.trimmed();
    }
    return line;
}

bool markdownUsesLuaMintedBlock(const QString &markdown)
{
    const QStringList lines = markdown.split(QLatin1Char('\n'));
    QString fence;
    for (const QString &rawLine : lines) {
        // Markdown blockquotes recurse through markdownToLatex(), so detect
        // fenced Lua blocks inside them as well.
        const QString trimmed = stripMarkdownBlockquotePrefix(rawLine);
        if (fence.isEmpty()) {
            if (trimmed.startsWith(QStringLiteral("```")) || trimmed.startsWith(QStringLiteral("~~~"))) {
                fence = trimmed.startsWith(QStringLiteral("```"))
                            ? QStringLiteral("```")
                            : QStringLiteral("~~~");
                if (markdownFenceLanguage(trimmed) == QStringLiteral("lua")) {
                    return true;
                }
            }
        } else if (trimmed.startsWith(fence)) {
            fence.clear();
        }
    }
    return false;
}

class LuaCodeHtmlHighlighter : public KSyntaxHighlighting::AbstractHighlighter
{
public:
    LuaCodeHtmlHighlighter()
    {
        m_definition = m_repository.definitionForName(QStringLiteral("Lua"));
        m_theme = m_repository.defaultTheme(KSyntaxHighlighting::Repository::LightTheme);
        if (m_definition.isValid()) {
            setDefinition(m_definition);
        }
        setTheme(m_theme);
    }

    QString highlight(const QString &code)
    {
        if (!m_definition.isValid()) {
            return escapeHtml(code);
        }
        const QStringList lines = code.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
        QStringList highlightedLines;
        highlightedLines.reserve(lines.size());
        KSyntaxHighlighting::State state;
        for (const QString &line : lines) {
            m_spans.clear();
            state = highlightLine(QStringView(line), state);
            highlightedLines.append(renderLine(line));
        }
        return highlightedLines.join(QLatin1Char('\n'));
    }

protected:
    void applyFormat(int offset, int length, const KSyntaxHighlighting::Format &format) override
    {
        if (length <= 0) {
            return;
        }
        QString style;
        if (format.hasTextColor(m_theme)) {
            const QColor color = format.textColor(m_theme);
            if (color.isValid()) {
                style += QStringLiteral("color:") + color.name() + QLatin1Char(';');
            }
        }
        if (format.hasBackgroundColor(m_theme)) {
            const QColor background = format.backgroundColor(m_theme);
            if (background.isValid() && background.alpha() > 0) {
                style += QStringLiteral("background-color:") + background.name() + QLatin1Char(';');
            }
        }
        if (format.isBold(m_theme)) {
            style += QStringLiteral("font-weight:bold;");
        }
        if (format.isItalic(m_theme)) {
            style += QStringLiteral("font-style:italic;");
        }
        if (format.isUnderline(m_theme)) {
            style += QStringLiteral("text-decoration:underline;");
        }
        if (format.isStrikeThrough(m_theme)) {
            style += QStringLiteral("text-decoration:line-through;");
        }
        if (!style.isEmpty()) {
            m_spans.append({offset, offset + length, style});
        }
    }

private:
    struct Span {
        int start = 0;
        int end = 0;
        QString style;
    };

    QString renderLine(const QString &line) const
    {
        if (line.isEmpty() || m_spans.isEmpty()) {
            return escapeHtml(line);
        }
        const int lineLength = static_cast<int>(line.size());
        QVector<int> styleAt(lineLength, -1);
        for (int spanIndex = 0; spanIndex < m_spans.size(); ++spanIndex) {
            const Span &span = m_spans.at(spanIndex);
            const int start = std::clamp(span.start, 0, lineLength);
            const int end = std::clamp(span.end, 0, lineLength);
            for (int pos = start; pos < end; ++pos) {
                styleAt[pos] = spanIndex;
            }
        }
        QString out;
        int pos = 0;
        while (pos < line.size()) {
            const int spanIndex = styleAt.at(pos);
            int next = pos + 1;
            while (next < line.size() && styleAt.at(next) == spanIndex) {
                ++next;
            }
            const QString chunk = escapeHtml(line.mid(pos, next - pos));
            if (spanIndex < 0) {
                out += chunk;
            } else {
                out += QStringLiteral("<span style=\"%1\">%2</span>")
                           .arg(m_spans.at(spanIndex).style, chunk);
            }
            pos = next;
        }
        return out;
    }

    KSyntaxHighlighting::Repository m_repository;
    KSyntaxHighlighting::Definition m_definition;
    KSyntaxHighlighting::Theme m_theme;
    QVector<Span> m_spans;
};

// Preserves leading horizontal spaces on the first line (critical for 2D ASCII/Unicode math alignment)
// while trimming leading/trailing empty lines.
QString trimBlankLinesPreserveIndent(const QString &text)
{
    QString s = text;
    s.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    QStringList lines = s.split(QLatin1Char('\n'));
    while (!lines.isEmpty() && lines.first().trimmed().isEmpty()) {
        lines.removeFirst();
    }
    while (!lines.isEmpty() && lines.last().trimmed().isEmpty()) {
        lines.removeLast();
    }
    for (QString &line : lines) {
        while (!line.isEmpty() && line.back().isSpace()) {
            line.chop(1);
        }
    }
    return lines.join(QLatin1Char('\n'));
}

bool computeBoundedRasterSize(qreal rawW, qreal rawH, qreal scale, int *outW, int *outH)
{
    if (!outW || !outH) {
        return false;
    }
    if (!std::isfinite(rawW) || !std::isfinite(rawH) || !std::isfinite(scale)
        || rawW <= 0.0 || rawH <= 0.0 || scale <= 0.0) {
        return false;
    }
    qreal w = rawW * scale;
    qreal h = rawH * scale;
    if (!std::isfinite(w) || !std::isfinite(h) || w <= 0.0 || h <= 0.0) {
        return false;
    }
    // Downscale proportionally if either dimension or total pixel count exceeds limits.
    const qreal maxDim = static_cast<qreal>(kMaxRasterDimensionPx);
    if (w > maxDim) {
        const qreal ratio = maxDim / w;
        w = maxDim;
        h *= ratio;
    }
    if (h > maxDim) {
        const qreal ratio = maxDim / h;
        h = maxDim;
        w *= ratio;
    }
    const qreal maxPx = static_cast<qreal>(kMaxRasterPixels);
    if (w * h > maxPx) {
        const qreal ratio = std::sqrt(maxPx / (w * h));
        w *= ratio;
        h *= ratio;
    }
    const int iw = qMax(1, static_cast<int>(std::ceil(w)));
    const int ih = qMax(1, static_cast<int>(std::ceil(h)));
    if (iw <= 0 || ih <= 0
        || iw > kMaxRasterDimensionPx || ih > kMaxRasterDimensionPx
        || static_cast<qint64>(iw) * static_cast<qint64>(ih) > kMaxRasterPixels) {
        return false;
    }
    *outW = iw;
    *outH = ih;
    return true;
}

QImage rasterizeSvgRenderer(QSvgRenderer &renderer, const QSizeF &targetSize, qreal scale)
{
    int imgW = 0;
    int imgH = 0;
    if (!computeBoundedRasterSize(targetSize.width(), targetSize.height(), scale, &imgW, &imgH)) {
        return {};
    }
    QImage img(imgW, imgH, QImage::Format_ARGB32_Premultiplied);
    if (img.isNull()) {
        return {};
    }
    img.fill(Qt::transparent);
    QPainter imgPainter(&img);
    if (!imgPainter.isActive()) {
        return {};
    }
    imgPainter.setRenderHint(QPainter::Antialiasing, true);
    imgPainter.setRenderHint(QPainter::TextAntialiasing, true);
    imgPainter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    renderer.render(&imgPainter, QRectF(0.0, 0.0, imgW, imgH));
    imgPainter.end();
    return img;
}

bool validateImagePayload(const QByteArray &bytes, const QString &mimeType)
{
    if (bytes.isEmpty() || bytes.size() > kMaxExportImageBytes) {
        return false;
    }
    if (!NotebookDocument::isSupportedImageMimeType(mimeType)) {
        return false;
    }
    if (mimeType == QStringLiteral("image/svg+xml")) {
        QSvgRenderer svg(bytes);
        return svg.isValid();
    }
    QBuffer buf;
    buf.setData(bytes);
    if (!buf.open(QIODevice::ReadOnly)) {
        return false;
    }
    QImageReader reader(&buf);
    if (!reader.canRead()) {
        return false;
    }
    const QSize sz = reader.size();
    if (sz.isValid() && (sz.width() <= 0 || sz.height() <= 0
                         || static_cast<qint64>(sz.width()) * static_cast<qint64>(sz.height()) > kMaxRasterPixels * 4)) {
        return false;
    }
    return true;
}

QSet<QString> collectAllowedPdfAssetPaths(const NotebookExportAssets &assets)
{
    QSet<QString> allowed;
    auto insertRefMap = [&allowed](const QHash<int, ExportAssetRef> &map) {
        for (const ExportAssetRef &ref : map) {
            const QString local = resolveLocalImagePath(ref.path);
            if (local.isEmpty()) {
                continue;
            }
            const QFileInfo fi(local);
            if (fi.exists() && fi.isFile() && !fi.isSymLink()) {
                const QString canon = fi.canonicalFilePath();
                if (!canon.isEmpty()) {
                    allowed.insert(canon);
                }
            }
        }
    };
    insertRefMap(assets.mathGraphics);
    insertRefMap(assets.latexGraphics);
    insertRefMap(assets.plotGraphics);
    insertRefMap(assets.capturedPlotGraphics);
    insertRefMap(assets.imageGraphics);
    return allowed;
}

class PdfVectorImageHandler : public QObject, public QTextObjectInterface
{
    Q_OBJECT
    Q_INTERFACES(QTextObjectInterface)

public:
    explicit PdfVectorImageHandler(QSet<QString> allowedCanonicalPaths, QObject *parent = nullptr)
        : QObject(parent)
        , m_allowedCanonicalPaths(std::move(allowedCanonicalPaths))
    {
    }

    QSizeF intrinsicSize(QTextDocument * /*doc*/, int /*posInDocument*/, const QTextFormat &format) override
    {
        const QTextImageFormat imgFmt = format.toImageFormat();
        qreal w = imgFmt.hasProperty(QTextFormat::ImageWidth) ? imgFmt.width() : 0.0;
        qreal h = imgFmt.hasProperty(QTextFormat::ImageHeight) ? imgFmt.height() : 0.0;
        if (w > 0.0 && h > 0.0) {
            return QSizeF(w, h);
        }
        const QString allowedPath = resolveAllowedPath(imgFmt.name());
        if (allowedPath.isEmpty()) {
            return QSizeF(qMax(1.0, w), qMax(1.0, h));
        }
        const QSizeF nativeSz = intrinsicImageSize(allowedPath);
        if (nativeSz.width() > 0.0 && nativeSz.height() > 0.0) {
            if (w > 0.0) {
                return QSizeF(w, w * (nativeSz.height() / nativeSz.width()));
            }
            if (h > 0.0) {
                return QSizeF(h * (nativeSz.width() / nativeSz.height()), h);
            }
            return nativeSz;
        }
        return QSizeF(qMax(1.0, w), qMax(1.0, h));
    }

    void drawObject(QPainter *painter,
                    const QRectF &rect,
                    QTextDocument * /*doc*/,
                    int /*posInDocument*/,
                    const QTextFormat &format) override
    {
        if (!painter || !rect.isValid()) {
            return;
        }
        const QTextImageFormat imgFmt = format.toImageFormat();
        const QString localPath = resolveAllowedPath(imgFmt.name());
        if (localPath.isEmpty()) {
            return;
        }

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setRenderHint(QPainter::TextAntialiasing, true);
        painter->setRenderHint(QPainter::SmoothPixmapTransform, true);

        if (localPath.endsWith(QStringLiteral(".svg"), Qt::CaseInsensitive)) {
            QFile svgFile(localPath);
            QByteArray svgBytes;
            if (svgFile.open(QIODevice::ReadOnly) && svgFile.size() <= kMaxExportImageBytes) {
                svgBytes = svgFile.read(kMaxExportImageBytes + 1);
                if (svgBytes.size() > kMaxExportImageBytes) {
                    svgBytes.clear();
                }
            }
            QSvgRenderer renderer;
            const bool loaded = !svgBytes.isEmpty() && renderer.load(svgBytes);
            if (loaded) {
                // dvisvgm emits filled glyph <use> paths without stroke attributes; Qt's PDF paint engine
                // inflates default strokes on those paths at high printer DPI, making math glyphs look bold.
                // Rasterize dvisvgm SVGs at 6x (576 DPI) for razor-thin authentic Computer Modern glyphs,
                // while keeping other SVGs (such as Gnuplot plots) as direct vector paths.
                if (svgBytes.contains("dvisvgm")) {
                    constexpr qreal kSvgRasterScale = 6.0;
                    const QImage img = rasterizeSvgRenderer(renderer, rect.size(), kSvgRasterScale);
                    if (!img.isNull()) {
                        painter->drawImage(rect, img);
                    }
                } else {
                    painter->setPen(Qt::NoPen);
                    painter->setBrush(Qt::NoBrush);
                    renderer.render(painter, rect);
                }
                painter->restore();
                return;
            }
        }

        QImage image(localPath);
        if (!image.isNull()) {
            painter->drawImage(rect, image);
        }
        painter->restore();
    }

private:
    QString resolveAllowedPath(const QString &name) const
    {
        const QString localPath = resolveLocalImagePath(name);
        if (localPath.isEmpty()) {
            return {};
        }
        const QFileInfo fi(localPath);
        if (!fi.exists() || !fi.isFile() || fi.isSymLink()) {
            return {};
        }
        const QString canon = fi.canonicalFilePath();
        if (canon.isEmpty() || !m_allowedCanonicalPaths.contains(canon)) {
            return {};
        }
        return canon;
    }

    QSet<QString> m_allowedCanonicalPaths;
};

bool readImageCellBytes(const NotebookCell &c, QByteArray *bytesOut, QString *mimeOut)
{
    if (!bytesOut || !mimeOut || c.type != CellType::Image) {
        return false;
    }
    if (c.image.embedded) {
        if (c.image.data.isEmpty() || c.image.data.size() > kMaxExportImageBytes) {
            return false;
        }
        const QString detectedMime = NotebookDocument::detectImageMimeType(QString(), c.image.data);
        if (!validateImagePayload(c.image.data, detectedMime)) {
            return false;
        }
        *bytesOut = c.image.data;
        *mimeOut = detectedMime;
        return true;
    }
    // Security (H-01): Never fall back to unvalidated c.image.filePath. Only read
    // the resolved/cached c.imagePreviewPath after verifying it is a regular
    // non-symlink file within bounds containing a valid supported image payload.
    const QString srcPath = c.imagePreviewPath;
    if (srcPath.isEmpty()) {
        return false;
    }
    const QFileInfo fi(srcPath);
    if (!fi.exists() || !fi.isFile() || fi.isSymLink()) {
        return false;
    }
    const QString canonPath = fi.canonicalFilePath();
    const QString canonDir = fi.dir().canonicalPath();
    if (canonPath.isEmpty() || canonDir.isEmpty()) {
        return false;
    }
    const QString dirPrefix = canonDir.endsWith(QLatin1Char('/')) ? canonDir : (canonDir + QLatin1Char('/'));
    if (!canonPath.startsWith(dirPrefix)) {
        return false;
    }
    if (fi.size() <= 0 || fi.size() > kMaxExportImageBytes) {
        return false;
    }
    QFile f(canonPath);
    if (!f.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QByteArray data = f.read(kMaxExportImageBytes + 1);
    if (data.isEmpty() || data.size() > kMaxExportImageBytes) {
        return false;
    }
    const QString detectedMime = NotebookDocument::detectImageMimeType(QString(), data);
    if (!validateImagePayload(data, detectedMime)) {
        return false;
    }
    *bytesOut = data;
    *mimeOut = detectedMime;
    return true;
}

bool writeLatexCompatibleImageFile(const QByteArray &bytes,
                                   const QString &mimeType,
                                   const QString &dirAbs,
                                   const QString &baseName,
                                   QString *writtenFileNameOut)
{
    if (bytes.isEmpty() || !writtenFileNameOut) {
        return false;
    }
    if (mimeType == QStringLiteral("image/png") || mimeType == QStringLiteral("image/jpeg")) {
        const QString ext = NotebookDocument::extensionForMimeType(mimeType);
        const QString fileName = baseName + QLatin1Char('.') + ext;
        QSaveFile f(QDir(dirAbs).filePath(fileName));
        if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size() || !f.commit()) {
            f.cancelWriting();
            return false;
        }
        *writtenFileNameOut = fileName;
        return true;
    }

    // Convert SVG, WebP, GIF, BMP to PNG for pdflatex compatibility
    const QString fileName = baseName + QStringLiteral(".png");
    const QString absPath = QDir(dirAbs).filePath(fileName);
    if (mimeType == QStringLiteral("image/svg+xml")) {
        QSvgRenderer svg(bytes);
        if (!svg.isValid()) {
            return false;
        }
        QSize sz = svg.defaultSize();
        if (!sz.isValid() || sz.isEmpty()) {
            sz = QSize(800, 600);
        }
        constexpr qreal kSvgScale = 3.0;
        const QImage img = rasterizeSvgRenderer(svg, QSizeF(sz), kSvgScale);
        if (img.isNull() || !img.save(absPath, "PNG")) {
            return false;
        }
        *writtenFileNameOut = fileName;
        return true;
    }

    QImage img;
    if (!img.loadFromData(bytes) || img.isNull() || !img.save(absPath, "PNG")) {
        return false;
    }
    *writtenFileNameOut = fileName;
    return true;
}

} // namespace

bool NotebookExporter::isCapturedPlotArtifactOutput(const NotebookCell &cell)
{
    if (cell.type != CellType::Math || cell.capturedPlotScript.trimmed().isEmpty()) {
        return false;
    }
    const QString lin = cell.outputLinear.trimmed();
    const QString tex = cell.outputLatex.trimmed();
    const QString t2d = cell.output2D.trimmed();
    return lin.contains(QStringLiteral("maxima_plot.gp"), Qt::CaseInsensitive)
        || tex.contains(QStringLiteral("maxima\\_plot.gp"), Qt::CaseInsensitive)
        || tex.contains(QStringLiteral("maxima_plot.gp"), Qt::CaseInsensitive)
        || t2d.contains(QStringLiteral("maxima_plot.gp"), Qt::CaseInsensitive);
}

int NotebookExporter::countUnevaluatedMathCells(const QVector<NotebookCell> &cells)
{
    int count = 0;
    for (const NotebookCell &c : cells) {
        if (c.type != CellType::Math) {
            continue;
        }
        if (c.input.trimmed().isEmpty()) {
            continue;
        }
        if (normalizeOutputViewMode(c.outputViewMode) == QStringLiteral("maxima")) {
            continue;
        }
        const bool hasOutput = !c.outputLatex.trimmed().isEmpty()
            || !c.outputLinear.trimmed().isEmpty()
            || !c.output2D.trimmed().isEmpty()
            || !c.errorMessage.trimmed().isEmpty()
            || !c.capturedPlotScript.trimmed().isEmpty();
        if (!hasOutput) {
            ++count;
        }
    }
    return count;
}

int NotebookExporter::countUnevaluatedMathCells(const QVector<ExportPage> &pages)
{
    int count = 0;
    for (const ExportPage &page : pages) {
        count += countUnevaluatedMathCells(page.cells);
    }
    return count;
}

int NotebookExporter::countUnevaluatedLuaCells(const QVector<NotebookCell> &cells)
{
    int count = 0;
    for (const NotebookCell &c : cells) {
        if (c.type != CellType::Lua || c.input.trimmed().isEmpty()) {
            continue;
        }
        if (c.executionCount == 0 && !c.luaHasValue && c.luaOutput.isEmpty()
            && c.errorMessage.trimmed().isEmpty()) {
            ++count;
        }
    }
    return count;
}

int NotebookExporter::countUnevaluatedLuaCells(const QVector<ExportPage> &pages)
{
    int count = 0;
    for (const ExportPage &page : pages) {
        count += countUnevaluatedLuaCells(page.cells);
    }
    return count;
}

QString NotebookExporter::latexAssetDirName(const QString &filePath)
{
    const QString base = QFileInfo(filePath).completeBaseName();
    QString safe;
    safe.reserve(base.size());
    bool lastWasUnderscore = false;
    for (const QChar ch : base) {
        const bool isAsciiAlnum = (ch >= QLatin1Char('a') && ch <= QLatin1Char('z'))
                                  || (ch >= QLatin1Char('A') && ch <= QLatin1Char('Z'))
                                  || (ch >= QLatin1Char('0') && ch <= QLatin1Char('9'));
        if (isAsciiAlnum || ch == QLatin1Char('-')) {
            safe.append(ch);
            lastWasUnderscore = false;
        } else if (ch == QLatin1Char('_')) {
            safe.append(ch);
            lastWasUnderscore = true;
        } else {
            if (!lastWasUnderscore && !safe.isEmpty()) {
                safe.append(QLatin1Char('_'));
                lastWasUnderscore = true;
            }
        }
    }
    while (safe.endsWith(QLatin1Char('_'))) {
        safe.chop(1);
    }
    if (safe.isEmpty()) {
        safe = QStringLiteral("notebook");
    }
    return safe + QStringLiteral("_assets");
}

QString NotebookExporter::escapeLatexUrl(const QString &url)
{
    return ::escapeLatexUrl(url);
}

QImage NotebookExporter::rasterizeSvgBounded(const QByteArray &svgBytes, const QSizeF &targetSize, qreal scale)
{
    if (svgBytes.isEmpty() || svgBytes.size() > kMaxExportImageBytes) {
        return {};
    }
    QSvgRenderer renderer(svgBytes);
    if (!renderer.isValid()) {
        return {};
    }
    QSizeF effectiveSize = targetSize;
    if (!effectiveSize.isValid() || effectiveSize.isEmpty()) {
        const QSize def = renderer.defaultSize();
        effectiveSize = (def.isValid() && !def.isEmpty()) ? QSizeF(def) : QSizeF(800.0, 600.0);
    }
    return rasterizeSvgRenderer(renderer, effectiveSize, scale);
}

bool NotebookExporter::isOnGuiThread()
{
    const QCoreApplication *app = QCoreApplication::instance();
    return !app || QThread::currentThread() == app->thread();
}

namespace {
QString markdownToLatexImpl(const QString &markdown, bool numberedHeadings, int depth)
{
    if (depth >= kMaxMarkdownRecursionDepth) {
        const QString trimmed = markdown.trimmed();
        return trimmed.isEmpty() ? QString() : escapeLatexProse(trimmed) + QStringLiteral("\n\n");
    }
    const QStringList lines = markdown.split(QLatin1Char('\n'));
    QString out;
    const QString star = numberedHeadings ? QString() : QStringLiteral("*");

    static const QRegularExpression kHeadingRe(QStringLiteral(R"(^(#{1,6})\s+(.*)$)"));
    static const QRegularExpression kUnorderedRe(QStringLiteral(R"(^(\s*)[-*+]\s+(.*)$)"));
    static const QRegularExpression kOrderedRe(QStringLiteral(R"(^(\s*)\d+[.)]\s+(.*)$)"));

    QStringList paragraphLines;
    auto flushParagraph = [&]() {
        if (paragraphLines.isEmpty()) return;
        const QString joined = paragraphLines.join(QLatin1Char(' ')).trimmed();
        if (!joined.isEmpty()) {
            out += convertMarkdownInlineToLatex(joined) + QStringLiteral("\n\n");
        }
        paragraphLines.clear();
    };

    int i = 0;
    const int total = lines.size();
    while (i < total) {
        const QString &rawLine = lines.at(i);
        const QString trimmed = rawLine.trimmed();

        // Blank line flushes paragraph
        if (trimmed.isEmpty()) {
            flushParagraph();
            ++i;
            continue;
        }

        // Fenced code block ``` or ~~~
        if (trimmed.startsWith(QStringLiteral("```")) || trimmed.startsWith(QStringLiteral("~~~"))) {
            flushParagraph();
            const QString fence = trimmed.startsWith(QStringLiteral("```"))
                                      ? QStringLiteral("```")
                                      : QStringLiteral("~~~");
            QStringList codeLines;
            ++i;
            while (i < total && !lines.at(i).trimmed().startsWith(fence)) {
                codeLines.append(lines.at(i));
                ++i;
            }
            if (i < total) {
                ++i; // skip closing fence
            }
            const QString body = codeLines.join(QLatin1Char('\n'));
            if (markdownFenceLanguage(trimmed) == QStringLiteral("lua")) {
                out += QStringLiteral("\\begin{minted}{lua}\n%1\n\\end{minted}\n\n")
                           .arg(texSafeMintedBody(body));
            } else {
                out += QStringLiteral("\\begin{verbatim}\n%1\n\\end{verbatim}\n\n")
                           .arg(texSafeVerbatimBody(body));
            }
            continue;
        }

        // Display math block $$...$$
        if (trimmed.startsWith(QStringLiteral("$$"))) {
            const int closePos = trimmed.indexOf(QStringLiteral("$$"), 2);
            if (closePos != -1) {
                const QString trailing = trimmed.mid(closePos + 2).trimmed();
                if (closePos > 2 && trailing.isEmpty()) {
                    flushParagraph();
                    const QString body = trimmed.mid(2, closePos - 2).trimmed();
                    out += QStringLiteral("\\[\n%1\n\\]\n\n").arg(body);
                    ++i;
                    continue;
                }
                // Single-line $$...$$ followed by text (or multiple $$...$$ on one line):
                // treat as paragraph content so convertMarkdownInlineToLatex() handles it
                // without swallowing subsequent lines.
                paragraphLines.append(trimmed);
                ++i;
                continue;
            }
            flushParagraph();
            QStringList mathLines;
            const QString afterOpen = trimmed.mid(2).trimmed();
            if (!afterOpen.isEmpty()) {
                mathLines.append(afterOpen);
            }
            ++i;
            while (i < total) {
                const QString t = lines.at(i).trimmed();
                if (t == QStringLiteral("$$")) {
                    ++i;
                    break;
                }
                const int endPos = t.indexOf(QStringLiteral("$$"));
                if (endPos != -1) {
                    const QString beforeClose = t.left(endPos).trimmed();
                    if (!beforeClose.isEmpty()) {
                        mathLines.append(beforeClose);
                    }
                    const QString afterClose = t.mid(endPos + 2).trimmed();
                    ++i;
                    out += QStringLiteral("\\[\n%1\n\\]\n\n").arg(mathLines.join(QLatin1Char('\n')).trimmed());
                    if (!afterClose.isEmpty()) {
                        paragraphLines.append(afterClose);
                    }
                    goto next_line;
                }
                mathLines.append(lines.at(i));
                ++i;
            }
            out += QStringLiteral("\\[\n%1\n\\]\n\n").arg(mathLines.join(QLatin1Char('\n')).trimmed());
            next_line:
            continue;
        }

        // ATX heading
        if (const auto hm = kHeadingRe.match(trimmed); hm.hasMatch()) {
            flushParagraph();
            const int level = hm.captured(1).size();
            const QString headingText = convertMarkdownInlineToLatex(hm.captured(2).trimmed());
            if (level == 1) {
                out += QStringLiteral("\\section%1{%2}\n\n").arg(star, headingText);
            } else if (level == 2) {
                out += QStringLiteral("\\subsection%1{%2}\n\n").arg(star, headingText);
            } else if (level == 3) {
                out += QStringLiteral("\\subsubsection%1{%2}\n\n").arg(star, headingText);
            } else {
                out += QStringLiteral("\\paragraph%1{%2}\n\n").arg(star, headingText);
            }
            ++i;
            continue;
        }

        // Horizontal rule
        if (isHorizontalRuleLine(trimmed)) {
            flushParagraph();
            out += QStringLiteral("\\noindent\\rule{\\linewidth}{0.4pt}\n\n");
            ++i;
            continue;
        }

        // Blockquote
        if (trimmed.startsWith(QLatin1Char('>'))) {
            flushParagraph();
            QStringList quoteLines;
            while (i < total && lines.at(i).trimmed().startsWith(QLatin1Char('>'))) {
                QString q = lines.at(i).trimmed().mid(1);
                if (q.startsWith(QLatin1Char(' '))) {
                    q.remove(0, 1);
                }
                quoteLines.append(q);
                ++i;
            }
            const QString innerTex = markdownToLatexImpl(quoteLines.join(QLatin1Char('\n')), numberedHeadings, depth + 1).trimmed();
            out += QStringLiteral("\\begin{quote}\n%1\n\\end{quote}\n\n").arg(innerTex);
            continue;
        }

        // Unordered list
        if (kUnorderedRe.match(rawLine).hasMatch()) {
            flushParagraph();
            out += QStringLiteral("\\begin{itemize}\n");
            while (i < total) {
                const auto um = kUnorderedRe.match(lines.at(i));
                if (!um.hasMatch()) break;
                out += QStringLiteral("\\item %1\n").arg(convertMarkdownInlineToLatex(um.captured(2).trimmed()));
                ++i;
            }
            out += QStringLiteral("\\end{itemize}\n\n");
            continue;
        }

        // Ordered list
        if (kOrderedRe.match(rawLine).hasMatch()) {
            flushParagraph();
            out += QStringLiteral("\\begin{enumerate}\n");
            while (i < total) {
                const auto om = kOrderedRe.match(lines.at(i));
                if (!om.hasMatch()) break;
                out += QStringLiteral("\\item %1\n").arg(convertMarkdownInlineToLatex(om.captured(2).trimmed()));
                ++i;
            }
            out += QStringLiteral("\\end{enumerate}\n\n");
            continue;
        }

        paragraphLines.append(trimmed);
        ++i;
    }

    flushParagraph();
    return out;
}
} // namespace

QString NotebookExporter::markdownToLatex(const QString &markdown, bool numberedHeadings)
{
    return markdownToLatexImpl(markdown, numberedHeadings, 0);
}

QString NotebookExporter::toMarkdown(const QString &title,
                                     const QVector<NotebookCell> &cells,
                                     const NotebookExportOptions &options,
                                     const NotebookExportAssets &assets)
{
    return toMarkdown(title, QVector<ExportPage>{ExportPage{QString(), cells}}, options, assets);
}

QString NotebookExporter::toMarkdown(const QString &title,
                                     const QVector<ExportPage> &pages,
                                     const NotebookExportOptions &options,
                                     const NotebookExportAssets &assets)
{
    const bool multiPage = pages.size() > 1;
    const QSet<QString> extractedMathIds = collectExtractedMathCellIds(pages);

    QString out;
    out += QStringLiteral("# %1\n\n").arg(title);

    int globalIndex = 0;
    for (int pageIndex = 0; pageIndex < pages.size(); ++pageIndex) {
        const ExportPage &page = pages.at(pageIndex);
        if (multiPage) {
            if (pageIndex > 0) {
                out += QStringLiteral("---\n\n");
            }
            out += QStringLiteral("## %1\n\n").arg(page.title);
        }
        for (const NotebookCell &c : page.cells) {
            const int i = globalIndex++;

            if (c.type == CellType::Markdown) {
                const QString body = c.input.trimmed();
                if (!body.isEmpty()) {
                    out += body + QStringLiteral("\n\n");
                }
            } else if (c.type == CellType::Latex) {
                const QString body = c.input.trimmed();
                if (!body.isEmpty()) {
                    if (LatexEngine::isLikelyBareMath(body)) {
                        out += QStringLiteral("$$\n%1\n$$\n\n").arg(body);
                    } else {
                        out += QStringLiteral("```latex\n%1\n```\n\n").arg(body);
                    }
                }
            } else if (c.type == CellType::Math) {
                const QString mode = normalizeOutputViewMode(c.outputViewMode);
                const bool suppressPlotArtifact = isCapturedPlotArtifactOutput(c);
                const QString latexOut = suppressPlotArtifact ? QString() : LatexParser::preprocessMaximaLatex(c.outputLatex).trimmed();
                const QString rawLatexOut = suppressPlotArtifact ? QString() : c.outputLatex.trimmed();
                const QString linearOut = suppressPlotArtifact ? QString() : c.outputLinear.trimmed();
                const QString text2dOut = suppressPlotArtifact ? QString() : trimBlankLinesPreserveIndent(c.output2D);
                const QString errOut = c.errorMessage.trimmed();
                const bool hasCapturedPlot = !c.capturedPlotScript.trimmed().isEmpty()
                                             && !extractedMathIds.contains(c.id);

                if (mode == QStringLiteral("maxima")) {
                    const QString code = c.input.trimmed();
                    if (!code.isEmpty()) {
                        out += QStringLiteral("```maxima\n%1\n```\n\n").arg(code);
                    }
                } else {
                    const bool hasAnyOutput = !rawLatexOut.isEmpty() || !linearOut.isEmpty() || !text2dOut.isEmpty();
                    if (!hasAnyOutput && errOut.isEmpty() && !hasCapturedPlot) {
                        continue;
                    }

                    if (mode == QStringLiteral("math2d")) {
                        if (options.math2dAsLatex) {
                            if (!latexOut.isEmpty()) {
                                out += QStringLiteral("$$\n%1\n$$\n\n").arg(latexOut);
                            } else if (!linearOut.isEmpty()) {
                                out += linearOut + QStringLiteral("\n\n");
                            }
                        } else if (assets.mathGraphics.contains(i)) {
                            out += QStringLiteral("![Math Result](%1)\n\n")
                                       .arg(formatMarkdownDestination(assets.mathGraphics.value(i).path));
                        } else if (!latexOut.isEmpty()) {
                            out += QStringLiteral("$$\n%1\n$$\n\n").arg(latexOut);
                        } else if (!linearOut.isEmpty()) {
                            out += linearOut + QStringLiteral("\n\n");
                        }
                    } else if (mode == QStringLiteral("unicode2d")) {
                        const QString block = !text2dOut.isEmpty() ? text2dOut : linearOut;
                        if (!block.isEmpty()) {
                            out += QStringLiteral("```\n%1\n```\n\n").arg(block);
                        }
                    } else if (mode == QStringLiteral("linear")) {
                        const QString plain = !linearOut.isEmpty() ? linearOut : text2dOut;
                        if (!plain.isEmpty()) {
                            out += plain + QStringLiteral("\n\n");
                        }
                    } else if (mode == QStringLiteral("latex")) {
                        if (!rawLatexOut.isEmpty()) {
                            out += QStringLiteral("```latex\n%1\n```\n\n").arg(rawLatexOut);
                        }
                    }
                }

                if (!errOut.isEmpty()) {
                    out += QStringLiteral("> **Error:** `%1`\n\n").arg(errOut);
                }

                if (hasCapturedPlot && assets.capturedPlotGraphics.contains(i)) {
                    out += QStringLiteral("![Plot](%1)\n\n")
                               .arg(formatMarkdownDestination(assets.capturedPlotGraphics.value(i).path));
                }
            } else if (c.type == CellType::Lua) {
                const QString code = c.input.trimmed();
                if (!code.isEmpty()) {
                    out += QStringLiteral("```lua\n%1\n```\n\n").arg(code);
                }
                const QString luaOutputText = trimBlankLinesPreserveIndent(c.luaOutput);
                if (c.luaHasValue && !luaOutputText.isEmpty()) {
                    out += QStringLiteral("```text\n%1\n```\n\n").arg(luaOutputText);
                }
                const QString err = c.errorMessage.trimmed();
                if (!err.isEmpty()) {
                    out += QStringLiteral("> **Error:** `%1`\n\n").arg(err);
                }
            } else if (c.type == CellType::Plot) {
                const QString plotTitle = c.plot.title.trimmed();
                if (assets.plotGraphics.contains(i)) {
                    QString alt = plotTitle.isEmpty() ? QStringLiteral("Plot") : plotTitle;
                    alt.replace(QLatin1Char('['), QStringLiteral("\\["));
                    alt.replace(QLatin1Char(']'), QStringLiteral("\\]"));
                    out += QStringLiteral("![%1](%2)\n\n")
                               .arg(alt, formatMarkdownDestination(assets.plotGraphics.value(i).path));
                } else {
                    const QString heading = plotTitle.isEmpty()
                                                ? QStringLiteral("Gnuplot (%1)").arg(c.plot.mode)
                                                : plotTitle;
                    out += QStringLiteral("### %1\n\n").arg(heading);
                    if (c.plot.mode == QStringLiteral("script")) {
                        out += QStringLiteral("```gnuplot\n%1\n```\n\n").arg(c.plot.rawScript.trimmed());
                    } else {
                        out += QStringLiteral("- **Mode:** `%1`\n- **Expressions:** `%2`\n- **X Range:** `[%3, %4]`\n\n")
                                   .arg(c.plot.mode,
                                        c.plot.expressions,
                                        QString::number(c.plot.xMin),
                                        QString::number(c.plot.xMax));
                    }
                }
            } else if (c.type == CellType::Image) {
                if (assets.imageGraphics.contains(i)) {
                    QString alt = c.image.caption.trimmed();
                    if (alt.isEmpty()) {
                        alt = QStringLiteral("Image");
                    }
                    alt.replace(QLatin1Char('['), QStringLiteral("\\["));
                    alt.replace(QLatin1Char(']'), QStringLiteral("\\]"));
                    out += QStringLiteral("![%1](%2)\n\n")
                               .arg(alt, formatMarkdownDestination(assets.imageGraphics.value(i).path));
                }
            }
        }
    }
    return out;
}

QString NotebookExporter::toLatex(const QString &title,
                                  const QVector<NotebookCell> &cells,
                                  const QString &latexPreamble,
                                  const NotebookExportOptions &options,
                                  const NotebookExportAssets &assets)
{
    return toLatex(title, QVector<ExportPage>{ExportPage{QString(), cells}}, latexPreamble, options, assets);
}

QString NotebookExporter::toLatex(const QString &title,
                                  const QVector<ExportPage> &pages,
                                  const QString &latexPreamble,
                                  const NotebookExportOptions &options,
                                  const NotebookExportAssets &assets)
{
    const bool multiPage = pages.size() > 1;
    const QString star = options.texNumberedHeadings ? QString() : QStringLiteral("*");
    const QSet<QString> extractedMathIds = collectExtractedMathCellIds(pages);
    bool usesMinted = false;
    for (const ExportPage &page : pages) {
        for (const NotebookCell &c : page.cells) {
            if ((c.type == CellType::Lua && !c.input.trimmed().isEmpty())
                || (c.type == CellType::Markdown && markdownUsesLuaMintedBlock(c.input))) {
                usesMinted = true;
                break;
            }
        }
        if (usesMinted) {
            break;
        }
    }

    QString out;
    out += QStringLiteral(
        "\\documentclass[11pt,a4paper]{article}\n"
        "\\usepackage[utf8]{inputenc}\n"
        "\\usepackage{amsmath,amssymb,mathtools,xcolor}\n"
        "\\usepackage{graphicx}\n"
        "\\usepackage[hidelinks]{hyperref}\n"
        "\\usepackage{geometry}\n"
        "\\geometry{margin=2.2cm}\n");
    if (!latexPreamble.trimmed().isEmpty()) {
        out += QStringLiteral("% Notebook LaTeX preamble\n") + latexPreamble.trimmed() + QLatin1Char('\n');
    }
    if (usesMinted && !latexPreambleLoadsPackage(latexPreamble, QStringLiteral("minted"))) {
        out += QStringLiteral("\\usepackage{minted}\n");
    }
    out += QStringLiteral(
        "\\title{%1}\n"
        "\\date{\\today}\n"
        "\\begin{document}\n"
        "\\maketitle\n\n").arg(escapeLatexProse(title));

    int globalIndex = 0;
    for (int pageIndex = 0; pageIndex < pages.size(); ++pageIndex) {
        const ExportPage &page = pages.at(pageIndex);
        if (multiPage) {
            if (pageIndex > 0) {
                out += QStringLiteral("\\clearpage\n\n");
            }
            out += QStringLiteral("\\section%1{%2}\n\n").arg(star, escapeLatexProse(page.title));
        }
        for (const NotebookCell &c : page.cells) {
            const int i = globalIndex++;

            if (c.type == CellType::Markdown) {
                out += markdownToLatex(c.input, options.texNumberedHeadings);
            } else if (c.type == CellType::Latex) {
                const QString body = c.input.trimmed();
                if (!body.isEmpty()) {
                    if (LatexEngine::isLikelyBareMath(body)) {
                        out += QStringLiteral("\\[\n%1\n\\]\n\n").arg(body);
                    } else {
                        out += body + QStringLiteral("\n\n");
                    }
                }
            } else if (c.type == CellType::Math) {
                const QString mode = normalizeOutputViewMode(c.outputViewMode);
                const bool suppressPlotArtifact = isCapturedPlotArtifactOutput(c);
                const QString latexOut = suppressPlotArtifact ? QString() : LatexParser::preprocessMaximaLatex(c.outputLatex).trimmed();
                const QString rawLatexOut = suppressPlotArtifact ? QString() : c.outputLatex.trimmed();
                const QString linearOut = suppressPlotArtifact ? QString() : c.outputLinear.trimmed();
                const QString text2dOut = suppressPlotArtifact ? QString() : trimBlankLinesPreserveIndent(c.output2D);
                const QString errOut = c.errorMessage.trimmed();
                const bool hasCapturedPlot = !c.capturedPlotScript.trimmed().isEmpty()
                                             && !extractedMathIds.contains(c.id);

                if (mode == QStringLiteral("maxima")) {
                    const QString code = c.input.trimmed();
                    if (!code.isEmpty()) {
                        out += QStringLiteral("\\begin{verbatim}\n%1\n\\end{verbatim}\n\n")
                                   .arg(texSafeVerbatimBody(code));
                    }
                } else {
                    const bool hasAnyOutput = !rawLatexOut.isEmpty() || !linearOut.isEmpty() || !text2dOut.isEmpty();
                    if (!hasAnyOutput && errOut.isEmpty() && !hasCapturedPlot) {
                        continue;
                    }

                    if (mode == QStringLiteral("math2d")) {
                        if (options.math2dAsLatex) {
                            if (!latexOut.isEmpty()) {
                                out += QStringLiteral("\\[\n%1\n\\]\n\n").arg(latexOut);
                            } else if (!linearOut.isEmpty()) {
                                out += escapeLatexProse(linearOut) + QStringLiteral("\n\n");
                            }
                        } else if (assets.mathGraphics.contains(i)) {
                            const ExportAssetRef &ref = assets.mathGraphics.value(i);
                            const QString widthSpec = (ref.logicalWidth > 0.0 && ref.logicalWidth <= kTexMaxFormulaWidthPt)
                                                          ? QStringLiteral("width=%1pt").arg(QString::number(ref.logicalWidth, 'f', 1))
                                                          : QStringLiteral("width=\\linewidth");
                            out += QStringLiteral("\\begin{center}\n\\includegraphics[%1]{%2}\n\\end{center}\n\n")
                                       .arg(widthSpec, ref.path);
                        } else if (!latexOut.isEmpty()) {
                            out += QStringLiteral("\\[\n%1\n\\]\n\n").arg(latexOut);
                        } else if (!linearOut.isEmpty()) {
                            out += escapeLatexProse(linearOut) + QStringLiteral("\n\n");
                        }
                    } else if (mode == QStringLiteral("unicode2d")) {
                        const QString block = !text2dOut.isEmpty() ? text2dOut : linearOut;
                        if (!block.isEmpty()) {
                            out += QStringLiteral("\\begin{verbatim}\n%1\n\\end{verbatim}\n\n")
                                       .arg(texSafeVerbatimBody(block));
                        }
                    } else if (mode == QStringLiteral("linear")) {
                        const QString plain = !linearOut.isEmpty() ? linearOut : text2dOut;
                        if (!plain.isEmpty()) {
                            out += escapeLatexProse(plain) + QStringLiteral("\n\n");
                        }
                    } else if (mode == QStringLiteral("latex")) {
                        if (!rawLatexOut.isEmpty()) {
                            out += QStringLiteral("\\begin{verbatim}\n%1\n\\end{verbatim}\n\n")
                                       .arg(texSafeVerbatimBody(rawLatexOut));
                        }
                    }
                }

                if (!errOut.isEmpty()) {
                    out += QStringLiteral("\\noindent\\textcolor{red}{\\texttt{%1}}\n\n")
                               .arg(escapeLatexProse(errOut));
                }

                if (hasCapturedPlot && assets.capturedPlotGraphics.contains(i)) {
                    const ExportAssetRef &ref = assets.capturedPlotGraphics.value(i);
                    out += QStringLiteral("\\begin{center}\n\\includegraphics[width=0.85\\linewidth]{%1}\n\\end{center}\n\n")
                               .arg(ref.path);
                }
            } else if (c.type == CellType::Lua) {
                if (!c.input.trimmed().isEmpty()) {
                    out += QStringLiteral("\\begin{minted}{lua}\n%1\n\\end{minted}\n\n")
                               .arg(texSafeMintedBody(c.input.trimmed()));
                }
                const QString luaOutputText = trimBlankLinesPreserveIndent(c.luaOutput);
                if (c.luaHasValue && !luaOutputText.isEmpty()) {
                    out += QStringLiteral("\\begin{verbatim}\n%1\n\\end{verbatim}\n\n")
                               .arg(texSafeVerbatimBody(luaOutputText));
                }
                const QString err = c.errorMessage.trimmed();
                if (!err.isEmpty()) {
                    out += QStringLiteral("\\noindent\\textcolor{red}{\\texttt{%1}}\n\n")
                               .arg(escapeLatexProse(err));
                }
            } else if (c.type == CellType::Plot) {
                const QString plotTitle = c.plot.title.trimmed();
                if (assets.plotGraphics.contains(i)) {
                    const ExportAssetRef &ref = assets.plotGraphics.value(i);
                    if (!plotTitle.isEmpty()) {
                        out += QStringLiteral(
                                   "\\begin{figure}[htbp]\n"
                                   "\\centering\n"
                                   "\\includegraphics[width=0.85\\linewidth]{%1}\n"
                                   "\\caption{%2}\n"
                                   "\\end{figure}\n\n")
                                   .arg(ref.path, escapeLatexProse(plotTitle));
                    } else {
                        out += QStringLiteral("\\begin{center}\n\\includegraphics[width=0.85\\linewidth]{%1}\n\\end{center}\n\n")
                                   .arg(ref.path);
                    }
                } else {
                    const QString heading = plotTitle.isEmpty() ? QStringLiteral("Plot") : plotTitle;
                    out += QStringLiteral("\\paragraph*{%1}\n").arg(escapeLatexProse(heading));
                    const QString script = c.plotGeneratedScript.trimmed().isEmpty()
                                               ? (c.plot.mode == QStringLiteral("script") ? c.plot.rawScript.trimmed() : c.plot.expressions)
                                               : c.plotGeneratedScript.trimmed();
                    out += QStringLiteral("\\begin{verbatim}\n%1\n\\end{verbatim}\n\n")
                               .arg(texSafeVerbatimBody(script));
                }
            } else if (c.type == CellType::Image) {
                if (assets.imageGraphics.contains(i)) {
                    const ExportAssetRef &ref = assets.imageGraphics.value(i);
                    const double frac = (c.image.widthPercent >= 10 && c.image.widthPercent <= 100)
                                            ? (static_cast<double>(c.image.widthPercent) / 100.0)
                                            : 0.85;
                    const QString widthSpec = QStringLiteral("width=%1\\linewidth").arg(QString::number(frac, 'f', 2));
                    const QString caption = c.image.caption.trimmed();
                    const QString align = c.image.alignment;
                    if (!caption.isEmpty()) {
                        const QString alignCmd = (align == QStringLiteral("left"))
                                                     ? QStringLiteral("\\raggedright")
                                                     : (align == QStringLiteral("right")
                                                            ? QStringLiteral("\\raggedleft")
                                                            : QStringLiteral("\\centering"));
                        out += QStringLiteral(
                                   "\\begin{figure}[htbp]\n"
                                   "%1\n"
                                   "\\includegraphics[%2]{%3}\n"
                                   "\\caption{%4}\n"
                                   "\\end{figure}\n\n")
                                   .arg(alignCmd, widthSpec, ref.path, escapeLatexProse(caption));
                    } else {
                        const QString env = (align == QStringLiteral("left"))
                                                ? QStringLiteral("flushleft")
                                                : (align == QStringLiteral("right")
                                                       ? QStringLiteral("flushright")
                                                       : QStringLiteral("center"));
                        out += QStringLiteral(
                                   "\\begin{%1}\n"
                                   "\\includegraphics[%2]{%3}\n"
                                   "\\end{%1}\n\n")
                                   .arg(env, widthSpec, ref.path);
                    }
                }
            }
        }
    }

    out += QStringLiteral("\\end{document}\n");
    return out;
}

QString NotebookExporter::toMaximaScript(const QString &title, const QVector<NotebookCell> &cells)
{
    return toMaximaScript(title, QVector<ExportPage>{ExportPage{QString(), cells}});
}

QString NotebookExporter::toMaximaScript(const QString &title, const QVector<ExportPage> &pages)
{
    const bool multiPage = pages.size() > 1;
    QString out;
    out += QStringLiteral("/* SMaxPlus Maxima Export: %1 */\n\n").arg(sanitizeMaximaComment(title));

    int omittedLua = 0;
    for (const ExportPage &page : pages) {
        for (const NotebookCell &cell : page.cells) {
            if (cell.type == CellType::Lua) {
                ++omittedLua;
            }
        }
    }
    if (omittedLua == 1) {
        out += QStringLiteral("/* Note: 1 Lua cell omitted (Maxima scripts cannot execute Lua code). */\n\n");
    } else if (omittedLua > 1) {
        out += QStringLiteral("/* Note: %1 Lua cells omitted (Maxima scripts cannot execute Lua code). */\n\n")
                   .arg(omittedLua);
    }

    for (const ExportPage &page : pages) {
        if (multiPage) {
            out += QStringLiteral("/* ===== Page: %1 ===== */\n\n").arg(sanitizeMaximaComment(page.title));
        }
        for (const NotebookCell &c : page.cells) {
            if (c.type == CellType::Markdown || c.type == CellType::Latex) {
                const QString safe = sanitizeMaximaComment(c.input.trimmed());
                out += QStringLiteral("/*\n%1\n*/\n\n").arg(safe);
            } else if (c.type == CellType::Math) {
                QString expr = c.input.trimmed();
                if (expr.isEmpty()) continue;
                if (!expr.endsWith(QLatin1Char(';')) && !expr.endsWith(QLatin1Char('$'))) {
                    expr.append(QLatin1Char(';'));
                }
                out += expr + QStringLiteral("\n\n");
            } else if (c.type == CellType::Plot && c.plot.mode != QStringLiteral("script")) {
                out += QStringLiteral("/* Plot Cell (%1): %2 */\n")
                           .arg(sanitizeMaximaComment(c.plot.mode),
                                sanitizeMaximaComment(c.plot.expressions));
                const QString expressions = GnuplotEngine::stripPlaceholderDelimiters(c.plot.expressions, true);
                auto rangeBoundForMac = [](const QString &expr, double num) {
                    const QString trimmed = expr.trimmed();
                    return trimmed.isEmpty()
                               ? QString::number(num)
                               : GnuplotEngine::stripPlaceholderDelimiters(trimmed, true);
                };
                if (c.plot.mode == QStringLiteral("plot2d")) {
                    out += QStringLiteral("plot2d([%1], [x, %2, %3]);\n\n")
                               .arg(expressions,
                                    rangeBoundForMac(c.plot.xMinExpr, c.plot.xMin),
                                    rangeBoundForMac(c.plot.xMaxExpr, c.plot.xMax));
                } else if (c.plot.mode == QStringLiteral("plot3d")) {
                    out += QStringLiteral("plot3d(%1, [x, %2, %3], [y, %4, %5]);\n\n")
                               .arg(expressions,
                                    rangeBoundForMac(c.plot.xMinExpr, c.plot.xMin),
                                    rangeBoundForMac(c.plot.xMaxExpr, c.plot.xMax),
                                    rangeBoundForMac(c.plot.yMinExpr, c.plot.yMin),
                                    rangeBoundForMac(c.plot.yMaxExpr, c.plot.yMax));
                }
            } else if (c.type == CellType::Image) {
                QString label = c.image.caption.trimmed();
                if (label.isEmpty() && !c.image.filePath.trimmed().isEmpty()) {
                    label = QFileInfo(c.image.filePath).fileName();
                }
                if (!label.isEmpty()) {
                    out += QStringLiteral("/* Image: %1 */\n\n").arg(sanitizeMaximaComment(label));
                }
            }
        }
    }
    return out;
}

QString NotebookExporter::buildPdfHtml(const QString &title,
                                       const QVector<NotebookCell> &cells,
                                       const NotebookExportOptions &options,
                                       const NotebookExportAssets &assets)
{
    return buildPdfHtml(title, QVector<ExportPage>{ExportPage{QString(), cells}}, options, assets);
}

QString NotebookExporter::buildPdfHtml(const QString &title,
                                       const QVector<ExportPage> &pages,
                                       const NotebookExportOptions &options,
                                       const NotebookExportAssets &assets)
{
    const bool multiPage = pages.size() > 1;
    const QSet<QString> extractedMathIds = collectExtractedMathCellIds(pages);
    const bool framed = options.pdfCellFrames;

    QString html;
    html += QStringLiteral(
        "<html><head><style>"
        "body { font-family: 'Noto Sans', 'DejaVu Sans', sans-serif; color: #232629; font-size: 10.5pt; line-height: 1.45; }"
        "h1.doc-title { color: #1d6fa5; border-bottom: 2px solid #3daee9; padding-bottom: 4px; margin-bottom: 14px; }"
        ".block { margin: 10px 0; }"
        ".cell { border: 1px solid #d3dae3; border-radius: 6px; padding: 10px; margin: 10px 0; background: #fcfcfc; }"
        ".badge { color: #3daee9; font-weight: bold; font-family: monospace; font-size: 9pt; margin-bottom: 6px; }"
        ".math-graphic { text-align: center; margin: 8px 0; line-height: 100%; }"
        ".plot-block { text-align: center; margin: 10px 0; line-height: 100%; }"
        ".caption { text-align: center; color: #555e66; font-size: 9.5pt; margin-top: 4px; }"
        ".linear-out { margin: 6px 0; }"
        "pre.code-out { background: #f4f5f7; padding: 8px 10px; border-radius: 4px; font-family: monospace; font-size: 9.5pt; white-space: pre-wrap; }"
        ".err { color: #da4453; font-family: monospace; font-size: 9.5pt; margin: 6px 0; }");
    if (multiPage) {
        html += QStringLiteral(
            ".page-heading { font-size: 16pt; font-weight: 700; color: #232629; margin: 0 0 10px 0; padding-bottom: 4px; border-bottom: 1px solid #d5d9dd; }"
            ".page-break { page-break-before: always; }");
    }
    html += QStringLiteral("</style></head><body>");
    html += QStringLiteral("<h1 class='doc-title'>%1</h1>").arg(escapeHtml(title));

    const QString containerClass = framed ? QStringLiteral("cell") : QStringLiteral("block");
    std::unique_ptr<LuaCodeHtmlHighlighter> luaHighlighter;

    int globalIndex = 0;
    for (int pageIndex = 0; pageIndex < pages.size(); ++pageIndex) {
        const ExportPage &page = pages.at(pageIndex);
        if (multiPage) {
            html += QStringLiteral("<h2 class='page-heading%1'>%2</h2>")
                        .arg(pageIndex > 0 ? QStringLiteral(" page-break") : QString(),
                             escapeHtml(page.title));
        }
        for (const NotebookCell &c : page.cells) {
            const int i = globalIndex++;

            if (c.type == CellType::Markdown) {
                if (c.input.trimmed().isEmpty()) {
                    continue;
                }
                QTextDocument mdDoc;
                mdDoc.setMarkdown(c.input);
                html += QStringLiteral("<div class='%1'>%2</div>").arg(containerClass, extractBodyHtml(mdDoc.toHtml()));
            } else if (c.type == CellType::Latex) {
                if (c.input.trimmed().isEmpty()) {
                    continue;
                }
                html += QStringLiteral("<div class='%1'>").arg(containerClass);
                if (assets.latexGraphics.contains(i) && QFile::exists(assets.latexGraphics.value(i).path)) {
                    html += QStringLiteral("<div class='math-graphic'>%1</div>")
                                .arg(buildImageTag(assets.latexGraphics.value(i), kPdfMaxImageWidthPx));
                } else if (!c.latexSvgPath.isEmpty() && QFile::exists(c.latexSvgPath)) {
                    ExportAssetRef ref;
                    ref.path = c.latexSvgPath;
                    html += QStringLiteral("<div class='math-graphic'>%1</div>")
                                .arg(buildImageTag(ref, kPdfMaxImageWidthPx));
                } else {
                    html += QStringLiteral("<pre class='code-out'>%1</pre>").arg(escapeHtml(c.input.trimmed()));
                }
                html += QStringLiteral("</div>");
            } else if (c.type == CellType::Math) {
                const QString mode = normalizeOutputViewMode(c.outputViewMode);
                const bool suppressPlotArtifact = isCapturedPlotArtifactOutput(c);
                const QString rawLatexOut = suppressPlotArtifact ? QString() : c.outputLatex.trimmed();
                const QString linearOut = suppressPlotArtifact ? QString() : c.outputLinear.trimmed();
                const QString text2dOut = suppressPlotArtifact ? QString() : trimBlankLinesPreserveIndent(c.output2D);
                const QString errOut = c.errorMessage.trimmed();
                const bool hasCapturedPlot = !c.capturedPlotScript.trimmed().isEmpty()
                                             && !extractedMathIds.contains(c.id);

                QString inner;
                if (mode == QStringLiteral("maxima")) {
                    const QString code = c.input.trimmed();
                    if (!code.isEmpty()) {
                        inner += QStringLiteral("<pre class='code-out'>%1</pre>").arg(escapeHtml(code));
                    }
                } else {
                    const bool hasAnyOutput = !rawLatexOut.isEmpty() || !linearOut.isEmpty() || !text2dOut.isEmpty();
                    if (!hasAnyOutput && errOut.isEmpty() && !hasCapturedPlot) {
                        continue;
                    }

                    if (mode == QStringLiteral("math2d")) {
                        if (assets.mathGraphics.contains(i) && QFile::exists(assets.mathGraphics.value(i).path)) {
                            inner += QStringLiteral("<div class='math-graphic'>%1</div>")
                                         .arg(buildImageTag(assets.mathGraphics.value(i), kPdfMaxImageWidthPx));
                        } else if (!text2dOut.isEmpty()) {
                            inner += QStringLiteral("<pre class='code-out'>%1</pre>").arg(escapeHtml(text2dOut));
                        } else if (!linearOut.isEmpty()) {
                            inner += QStringLiteral("<p class='linear-out'>%1</p>").arg(escapeHtml(linearOut));
                        }
                    } else if (mode == QStringLiteral("unicode2d")) {
                        const QString block = !text2dOut.isEmpty() ? text2dOut : linearOut;
                        if (!block.isEmpty()) {
                            inner += QStringLiteral("<pre class='code-out'>%1</pre>").arg(escapeHtml(block));
                        }
                    } else if (mode == QStringLiteral("linear")) {
                        const QString plain = !linearOut.isEmpty() ? linearOut : text2dOut;
                        if (!plain.isEmpty()) {
                            inner += QStringLiteral("<p class='linear-out'>%1</p>").arg(escapeHtml(plain));
                        }
                    } else if (mode == QStringLiteral("latex")) {
                        if (!rawLatexOut.isEmpty()) {
                            inner += QStringLiteral("<pre class='code-out'>%1</pre>").arg(escapeHtml(rawLatexOut));
                        }
                    }
                }

                if (!errOut.isEmpty()) {
                    inner += QStringLiteral("<div class='err'>%1</div>").arg(escapeHtml(errOut));
                }

                if (hasCapturedPlot) {
                    if (assets.capturedPlotGraphics.contains(i) && QFile::exists(assets.capturedPlotGraphics.value(i).path)) {
                        inner += QStringLiteral("<div class='plot-block'>%1</div>")
                                     .arg(buildImageTag(assets.capturedPlotGraphics.value(i), kPdfMaxImageWidthPx, 500.0));
                    } else if (!c.capturedPlotSvgPath.isEmpty() && QFile::exists(c.capturedPlotSvgPath)) {
                        ExportAssetRef ref;
                        ref.path = c.capturedPlotSvgPath;
                        inner += QStringLiteral("<div class='plot-block'>%1</div>")
                                     .arg(buildImageTag(ref, kPdfMaxImageWidthPx, 500.0));
                    }
                }

                if (inner.isEmpty()) {
                    continue;
                }

                html += QStringLiteral("<div class='%1'>").arg(containerClass);
                if (framed) {
                    html += QStringLiteral("<div class='badge'>[%1] Maxima</div>")
                                .arg(c.executionCount > 0 ? QString::number(c.executionCount) : QStringLiteral(" "));
                }
                html += inner;
                html += QStringLiteral("</div>");
            } else if (c.type == CellType::Lua) {
                QString inner;
                if (!c.input.trimmed().isEmpty()) {
                    if (!luaHighlighter) {
                        luaHighlighter = std::make_unique<LuaCodeHtmlHighlighter>();
                    }
                    inner += QStringLiteral("<pre class='code-out lua-out'>%1</pre>")
                                 .arg(luaHighlighter->highlight(c.input.trimmed()));
                }
                const QString luaOutputText = trimBlankLinesPreserveIndent(c.luaOutput);
                if (c.luaHasValue && !luaOutputText.isEmpty()) {
                    inner += QStringLiteral("<pre class='code-out lua-out'>%1</pre>")
                                 .arg(escapeHtml(luaOutputText));
                }
                const QString err = c.errorMessage.trimmed();
                if (!err.isEmpty()) {
                    inner += QStringLiteral("<div class='err'>%1</div>").arg(escapeHtml(err));
                }
                if (!inner.isEmpty()) {
                    html += QStringLiteral("<div class='%1'>").arg(containerClass);
                    if (framed) {
                        html += QStringLiteral("<div class='badge'>[%1] Lua</div>")
                                    .arg(c.executionCount > 0 ? QString::number(c.executionCount)
                                                              : QStringLiteral(" "));
                    }
                    html += inner;
                    html += QStringLiteral("</div>");
                }
            } else if (c.type == CellType::Plot) {
                html += QStringLiteral("<div class='%1'>").arg(containerClass);
                const QString plotTitle = c.plot.title.trimmed();
                if (framed) {
                    const QString heading = plotTitle.isEmpty() ? c.plot.expressions : plotTitle;
                    html += QStringLiteral("<div class='badge'>Gnuplot (%1) — %2</div>")
                                .arg(escapeHtml(c.plot.mode), escapeHtml(heading));
                }
                if (assets.plotGraphics.contains(i) && QFile::exists(assets.plotGraphics.value(i).path)) {
                    html += QStringLiteral("<div class='plot-block'>%1</div>")
                                .arg(buildImageTag(assets.plotGraphics.value(i), kPdfMaxImageWidthPx, 500.0));
                } else if (!c.plotSvgPath.isEmpty() && QFile::exists(c.plotSvgPath)) {
                    ExportAssetRef ref;
                    ref.path = c.plotSvgPath;
                    html += QStringLiteral("<div class='plot-block'>%1</div>")
                                .arg(buildImageTag(ref, kPdfMaxImageWidthPx, 500.0));
                } else {
                    html += QStringLiteral("<pre class='code-out'>%1</pre>")
                                .arg(escapeHtml(c.plot.mode == QStringLiteral("script") ? c.plot.rawScript : c.plot.expressions));
                }
                html += QStringLiteral("</div>");
            } else if (c.type == CellType::Image) {
                ExportAssetRef ref;
                if (assets.imageGraphics.contains(i) && QFile::exists(assets.imageGraphics.value(i).path)) {
                    ref = assets.imageGraphics.value(i);
                } else if (!c.imagePreviewPath.isEmpty() && QFile::exists(c.imagePreviewPath)) {
                    ref.path = c.imagePreviewPath;
                }
                if (!ref.path.isEmpty()) {
                    const QString align = (c.image.alignment == QStringLiteral("left") || c.image.alignment == QStringLiteral("right"))
                                              ? c.image.alignment
                                              : QStringLiteral("center");
                    qreal maxW = kPdfMaxImageWidthPx;
                    if (c.image.widthPercent >= 10 && c.image.widthPercent <= 100) {
                        const qreal targetW = kPdfMaxImageWidthPx * (static_cast<qreal>(c.image.widthPercent) / 100.0);
                        const QSizeF nativeSz = intrinsicImageSize(ref.path);
                        if (nativeSz.width() > 0.0 && nativeSz.height() > 0.0) {
                            ref.logicalWidth = targetW;
                            ref.logicalHeight = targetW * (nativeSz.height() / nativeSz.width());
                        } else {
                            ref.logicalWidth = targetW;
                        }
                        maxW = targetW;
                    }
                    html += QStringLiteral("<div class='%1'>").arg(containerClass);
                    html += QStringLiteral("<div style='text-align: %1; margin: 10px 0; line-height: 100%;'>%2</div>")
                                .arg(align, buildImageTag(ref, maxW, 650.0));
                    const QString caption = c.image.caption.trimmed();
                    if (!caption.isEmpty()) {
                        html += QStringLiteral("<div class='caption' style='text-align: %1;'>%2</div>")
                                    .arg(align, escapeHtml(caption));
                    }
                    html += QStringLiteral("</div>");
                }
            }
        }
    }
    html += QStringLiteral("</body></html>");
    return html;
}

bool NotebookExporter::exportMarkdown(const QString &filePath,
                                      const QString &title,
                                      const QVector<NotebookCell> &cells,
                                      QString *errorOut,
                                      const NotebookExportOptions &options,
                                      const NotebookExportAssets *preRenderedAssets)
{
    return exportMarkdown(filePath, title, QVector<ExportPage>{ExportPage{QString(), cells}},
                          errorOut, options, preRenderedAssets);
}

bool NotebookExporter::exportMarkdown(const QString &filePath,
                                      const QString &title,
                                      const QVector<ExportPage> &pages,
                                      QString *errorOut,
                                      const NotebookExportOptions &options,
                                      const NotebookExportAssets *preRenderedAssets)
{
    NotebookExportAssets assets = preRenderedAssets ? *preRenderedAssets : NotebookExportAssets{};

    const QFileInfo fi(filePath);
    const QString assetDirName = fi.completeBaseName() + QStringLiteral("_assets");
    const QString assetDirAbs = fi.dir().filePath(assetDirName);
    bool createdAssetDir = false;

    auto ensureAssetDir = [&]() -> bool {
        if (createdAssetDir) return true;
        QDir d(assetDirAbs);
        if (d.exists() || d.mkpath(QStringLiteral("."))) {
            createdAssetDir = true;
            return true;
        }
        return false;
    };

    int globalIndex = 0;
    for (const ExportPage &page : pages) {
        for (const NotebookCell &c : page.cells) {
            const int i = globalIndex++;
            if (!options.math2dAsLatex && c.type == CellType::Math && !assets.mathGraphics.contains(i)
                && normalizeOutputViewMode(c.outputViewMode) == QStringLiteral("math2d")
                && !isCapturedPlotArtifactOutput(c) && !c.outputLatex.trimmed().isEmpty()) {
                if (!ensureAssetDir()) {
                    continue;
                }
                const QString fileName = QStringLiteral("math_%1.png").arg(i + 1);
                const QString absPath = QDir(assetDirAbs).filePath(fileName);
                QSizeF logicalSize;
                if (MathFormulaRenderer::renderToPngFile(
                        c.outputLatex,
                        absPath,
                        kMathExportFontSize,
                        QColor(QStringLiteral("#232629")),
                        kMathExportScale,
                        &logicalSize)) {
                    ExportAssetRef ref;
                    ref.path = assetDirName + QLatin1Char('/') + fileName;
                    ref.logicalWidth = logicalSize.width();
                    ref.logicalHeight = logicalSize.height();
                    assets.mathGraphics.insert(i, ref);
                }
            }
            if (c.type == CellType::Image && !assets.imageGraphics.contains(i)) {
                QByteArray bytes;
                QString mime;
                if (!readImageCellBytes(c, &bytes, &mime) || !ensureAssetDir()) {
                    continue;
                }
                const QString ext = NotebookDocument::extensionForMimeType(mime);
                const QString fileName = QStringLiteral("image_%1.%2").arg(i + 1).arg(ext);
                QFile out(QDir(assetDirAbs).filePath(fileName));
                if (out.open(QIODevice::WriteOnly) && out.write(bytes) == bytes.size()) {
                    ExportAssetRef ref;
                    ref.path = assetDirName + QLatin1Char('/') + fileName;
                    assets.imageGraphics.insert(i, ref);
                }
            }
        }
    }

    return writeUtf8File(filePath, toMarkdown(title, pages, options, assets), errorOut);
}

bool NotebookExporter::exportLatex(const QString &filePath,
                                   const QString &title,
                                   const QVector<NotebookCell> &cells,
                                   QString *errorOut,
                                   const QString &latexPreamble,
                                   const NotebookExportOptions &options,
                                   const NotebookExportAssets *preRenderedAssets)
{
    return exportLatex(filePath, title, QVector<ExportPage>{ExportPage{QString(), cells}},
                       errorOut, latexPreamble, options, preRenderedAssets);
}

bool NotebookExporter::exportLatex(const QString &filePath,
                                   const QString &title,
                                   const QVector<ExportPage> &pages,
                                   QString *errorOut,
                                   const QString &latexPreamble,
                                   const NotebookExportOptions &options,
                                   const NotebookExportAssets *preRenderedAssets)
{
    NotebookExportAssets assets = preRenderedAssets ? *preRenderedAssets : NotebookExportAssets{};

    const QFileInfo fi(filePath);
    const QString assetDirName = latexAssetDirName(filePath);
    const QString assetDirAbs = fi.dir().filePath(assetDirName);
    bool createdAssetDir = false;

    auto ensureAssetDir = [&]() -> bool {
        if (createdAssetDir) return true;
        QDir d(assetDirAbs);
        if (d.exists() || d.mkpath(QStringLiteral("."))) {
            createdAssetDir = true;
            return true;
        }
        return false;
    };

    int globalIndex = 0;
    for (const ExportPage &page : pages) {
        for (const NotebookCell &c : page.cells) {
            const int i = globalIndex++;
            if (!options.math2dAsLatex && c.type == CellType::Math && !assets.mathGraphics.contains(i)
                && normalizeOutputViewMode(c.outputViewMode) == QStringLiteral("math2d")
                && !isCapturedPlotArtifactOutput(c) && !c.outputLatex.trimmed().isEmpty()) {
                if (!ensureAssetDir()) {
                    continue;
                }
                const QString fileName = QStringLiteral("math_%1.png").arg(i + 1);
                const QString absPath = QDir(assetDirAbs).filePath(fileName);
                QSizeF logicalSize;
                if (MathFormulaRenderer::renderToPngFile(
                        c.outputLatex,
                        absPath,
                        kMathExportFontSize,
                        QColor(QStringLiteral("#232629")),
                        kMathExportScale,
                        &logicalSize)) {
                    ExportAssetRef ref;
                    ref.path = assetDirName + QLatin1Char('/') + fileName;
                    ref.logicalWidth = logicalSize.width() * 0.75; // 96 px/in -> 72 pt/in
                    ref.logicalHeight = logicalSize.height() * 0.75;
                    assets.mathGraphics.insert(i, ref);
                }
            }
            if (c.type == CellType::Image && !assets.imageGraphics.contains(i)) {
                QByteArray bytes;
                QString mime;
                if (!readImageCellBytes(c, &bytes, &mime) || !ensureAssetDir()) {
                    continue;
                }
                QString writtenName;
                if (writeLatexCompatibleImageFile(bytes, mime, assetDirAbs, QStringLiteral("image_%1").arg(i + 1), &writtenName)) {
                    ExportAssetRef ref;
                    ref.path = assetDirName + QLatin1Char('/') + writtenName;
                    assets.imageGraphics.insert(i, ref);
                }
            }
        }
    }

    return writeUtf8File(filePath, toLatex(title, pages, latexPreamble, options, assets), errorOut);
}

bool NotebookExporter::exportMaximaScript(const QString &filePath,
                                          const QString &title,
                                          const QVector<NotebookCell> &cells,
                                          QString *errorOut)
{
    return exportMaximaScript(filePath, title, QVector<ExportPage>{ExportPage{QString(), cells}}, errorOut);
}

bool NotebookExporter::exportMaximaScript(const QString &filePath,
                                          const QString &title,
                                          const QVector<ExportPage> &pages,
                                          QString *errorOut)
{
    return writeUtf8File(filePath, toMaximaScript(title, pages), errorOut);
}

bool NotebookExporter::exportPdf(const QString &filePath,
                                 const QString &title,
                                 const QVector<NotebookCell> &cells,
                                 QString *errorOut,
                                 const NotebookExportOptions &options,
                                 const NotebookExportAssets *preRenderedAssets)
{
    return exportPdf(filePath, title, QVector<ExportPage>{ExportPage{QString(), cells}},
                     errorOut, options, preRenderedAssets);
}

bool NotebookExporter::exportPdf(const QString &filePath,
                                 const QString &title,
                                 const QVector<ExportPage> &pages,
                                 QString *errorOut,
                                 const NotebookExportOptions &options,
                                 const NotebookExportAssets *preRenderedAssets)
{
    NotebookExportAssets assets = preRenderedAssets ? *preRenderedAssets : NotebookExportAssets{};
    QTemporaryDir nativeAssetDir;

    if (nativeAssetDir.isValid()) {
        int globalIndex = 0;
        for (const ExportPage &page : pages) {
            for (const NotebookCell &c : page.cells) {
                const int i = globalIndex++;
                if (c.type == CellType::Math && !assets.mathGraphics.contains(i) && !isCapturedPlotArtifactOutput(c)) {
                    const QString mode = normalizeOutputViewMode(c.outputViewMode);
                    if (mode == QStringLiteral("math2d")
                        && !c.outputLatex.trimmed().isEmpty()) {
                        const QString pngPath = nativeAssetDir.filePath(QStringLiteral("math_%1.png").arg(i));
                        QSizeF logicalSize;
                        if (MathFormulaRenderer::renderToPngFile(
                                c.outputLatex,
                                pngPath,
                                kMathExportFontSize,
                                QColor(QStringLiteral("#232629")),
                                kMathExportScale,
                                &logicalSize)) {
                            assets.mathGraphics.insert(i, {pngPath, logicalSize.width(), logicalSize.height()});
                        }
                    }
                } else if (c.type == CellType::Latex
                           && !assets.latexGraphics.contains(i)
                           && (c.latexSvgPath.isEmpty() || !QFile::exists(c.latexSvgPath))
                           && !c.input.trimmed().isEmpty()) {
                    const QString stripped = LatexEngine::stripMathDelimitersForFallback(c.input);
                    if (LatexEngine::isLikelyBareMath(stripped)) {
                        const QString pngPath = nativeAssetDir.filePath(QStringLiteral("latex_fallback_%1.png").arg(i));
                        QSizeF logicalSize;
                        if (MathFormulaRenderer::renderToPngFile(
                                stripped,
                                pngPath,
                                kMathExportFontSize,
                                QColor(QStringLiteral("#232629")),
                                kMathExportScale,
                                &logicalSize)) {
                            assets.latexGraphics.insert(i, {pngPath, logicalSize.width(), logicalSize.height()});
                        }
                    }
                } else if (c.type == CellType::Image && !assets.imageGraphics.contains(i)) {
                    QByteArray bytes;
                    QString mime;
                    if (readImageCellBytes(c, &bytes, &mime)) {
                        const QString ext = NotebookDocument::extensionForMimeType(mime);
                        const QString tempPath = nativeAssetDir.filePath(QStringLiteral("image_%1.%2").arg(i).arg(ext));
                        QFile out(tempPath);
                        if (out.open(QIODevice::WriteOnly) && out.write(bytes) == bytes.size()) {
                            assets.imageGraphics.insert(i, {tempPath, 0.0, 0.0});
                        }
                    }
                }
            }
        }
    }

    if (!isOnGuiThread()) {
        qWarning("NotebookExporter::exportPdf() called from a non-GUI thread; "
                 "QPdfWriter/QTextDocument/QFontDatabase require the GUI thread.");
    }

    const QString html = buildPdfHtml(title, pages, options, assets);
    const QSet<QString> allowedImagePaths = collectAllowedPdfAssetPaths(assets);

    QSaveFile saveFile(filePath);
    if (!saveFile.open(QIODevice::WriteOnly)) {
        if (errorOut) {
            *errorOut = QStringLiteral("Could not write to %1: %2").arg(filePath, saveFile.errorString());
        }
        return false;
    }

    QPdfWriter pdfWriter(&saveFile);
    pdfWriter.setPageSize(QPageSize(QPageSize::A4));
    pdfWriter.setPageMargins(QMarginsF(14.0, 14.0, 14.0, 14.0), QPageLayout::Millimeter);
    pdfWriter.setResolution(600);
    pdfWriter.setTitle(title);

    QPainter painter(&pdfWriter);
    if (!painter.isActive()) {
        saveFile.cancelWriting();
        if (errorOut) {
            *errorOut = QStringLiteral("Failed to initialize PDF writer for %1.").arg(filePath);
        }
        return false;
    }

    const qreal scale = static_cast<qreal>(pdfWriter.resolution()) / 96.0;
    const QRectF paintRectPx = pdfWriter.pageLayout().paintRectPixels(pdfWriter.resolution());
    const QSizeF logicalPageSize(paintRectPx.width() / scale, paintRectPx.height() / scale);

    PdfVectorImageHandler imageHandler(allowedImagePaths);
    QTextDocument doc;
    doc.documentLayout()->registerHandler(QTextFormat::ImageObject, &imageHandler);
    doc.setPageSize(logicalPageSize);
    doc.setHtml(html);

    painter.scale(scale, scale);
    const int pageCount = qMax(1, doc.pageCount());
    bool pageOk = true;
    for (int page = 0; page < pageCount; ++page) {
        if (page > 0 && !pdfWriter.newPage()) {
            pageOk = false;
            break;
        }
        painter.save();
        const qreal yOffset = page * logicalPageSize.height();
        painter.translate(0.0, -yOffset);
        const QRectF clip(0.0, yOffset, logicalPageSize.width(), logicalPageSize.height());
        doc.drawContents(&painter, clip);
        painter.restore();
    }
    const bool painterEnded = painter.end();
    doc.documentLayout()->unregisterHandler(QTextFormat::ImageObject, &imageHandler);

    if (!pageOk || !painterEnded) {
        saveFile.cancelWriting();
        if (errorOut) {
            *errorOut = QStringLiteral("Failed rendering PDF pages for %1.").arg(filePath);
        }
        return false;
    }
    if (!saveFile.commit()) {
        if (errorOut) {
            *errorOut = QStringLiteral("Failed saving PDF file %1: %2").arg(filePath, saveFile.errorString());
        }
        return false;
    }
    return true;
}

#include "NotebookExporter.moc"
