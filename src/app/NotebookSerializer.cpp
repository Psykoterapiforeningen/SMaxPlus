#include "NotebookSerializer.h"
#include "LuaCellFileStore.h"

#include <KLocalizedString>
#include <QBuffer>
#include <QCryptographicHash>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

constexpr qint64 kMaxNotebookFileBytes = 256LL * 1024 * 1024; // 256 MiB
constexpr qsizetype kMaxPages = 1000;
constexpr qsizetype kMaxCellsPerPage = 50000;
constexpr qsizetype kMaxBase64Length = 64LL * 1024 * 1024; // 64 MiB base64 (~48 MiB binary)
constexpr int kMinSupportedVersion = 1;
constexpr int kMaxSupportedVersion = 2;
const QString kExpectedFormat = QStringLiteral("dk.insanitysmp.smaxplus.notebook");

QString sanitizeOrGenerateCellId(const QString &rawId,
                                 QSet<QString> *seenCellIds,
                                 QHash<QString, QString> *idRemap)
{
    const bool valid = LuaCellFileStore::isValidCellId(rawId);
    QString finalId = rawId;
    if (!valid || (seenCellIds && seenCellIds->contains(rawId))) {
        finalId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        while (seenCellIds && seenCellIds->contains(finalId)) {
            finalId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        }
        // Only record remap for the first occurrence of an invalid ID so
        // boundMathCellId references still point to the original target cell.
        if (idRemap && !rawId.isEmpty() && !idRemap->contains(rawId) && !valid) {
            idRemap->insert(rawId, finalId);
        }
    }
    if (seenCellIds) {
        seenCellIds->insert(finalId);
    }
    return finalId;
}

QString typeToJsonString(CellType t)
{
    switch (t) {
    case CellType::Math: return QStringLiteral("math");
    case CellType::Plot: return QStringLiteral("plot");
    case CellType::Markdown: return QStringLiteral("markdown");
    case CellType::Latex: return QStringLiteral("latex");
    case CellType::Image: return QStringLiteral("image");
    case CellType::Lua: return QStringLiteral("lua");
    }
    return QStringLiteral("math");
}

CellType typeFromJsonString(const QString &s)
{
    if (s == QStringLiteral("plot")) return CellType::Plot;
    if (s == QStringLiteral("markdown")) return CellType::Markdown;
    if (s == QStringLiteral("latex")) return CellType::Latex;
    if (s == QStringLiteral("image")) return CellType::Image;
    if (s == QStringLiteral("lua")) return CellType::Lua;
    return CellType::Math;
}

QString normalizePlotStyle(const QString &style)
{
    return (style == QStringLiteral("breeze_light")
            || style == QStringLiteral("breeze_dark")
            || style == QStringLiteral("breeze")
            || style == QStringLiteral("gnuplot"))
               ? style
               : QStringLiteral("auto");
}

QJsonObject exportOptionsToJson(const NotebookExportOptions &exportOptions)
{
    return {
        {QStringLiteral("math2dAsLatex"), exportOptions.math2dAsLatex},
        {QStringLiteral("pdfCellFrames"), exportOptions.pdfCellFrames},
        {QStringLiteral("texNumberedHeadings"), exportOptions.texNumberedHeadings},
    };
}

void remapBoundMathCellIds(QVector<SerializedPage> *pages, const QHash<QString, QString> &idRemap)
{
    if (!pages || idRemap.isEmpty()) {
        return;
    }
    for (SerializedPage &page : *pages) {
        for (NotebookCell &cell : page.cells) {
            if (cell.type == CellType::Plot && !cell.boundMathCellId.isEmpty()) {
                const auto it = idRemap.constFind(cell.boundMathCellId);
                if (it != idRemap.constEnd()) {
                    cell.boundMathCellId = it.value();
                }
            }
        }
    }
}

bool writeBytes(QIODevice &file, const QByteArray &bytes, QCryptographicHash *hash)
{
    if (file.write(bytes) != bytes.size()) return false;
    if (hash) hash->addData(bytes);
    return true;
}

bool writeBase64(QIODevice &file, const QByteArray &data, QCryptographicHash *hash)
{
    // A multiple of three ensures that only the last block can have padding.
    constexpr qsizetype blockSize = 48 * 1024;
    for (qsizetype offset = 0; offset < data.size(); offset += blockSize) {
        const qsizetype size = std::min(blockSize, data.size() - offset);
        const auto encoded = QByteArray::fromRawData(data.constData() + offset, size).toBase64();
        if (!writeBytes(file, encoded, hash)) return false;
    }
    return true;
}

void appendJsonString(QByteArray &out, QStringView text)
{
    out.append('"');
    const QByteArray utf8 = text.toUtf8();
    const char *data = utf8.constData();
    const qsizetype len = utf8.size();
    qsizetype runStart = 0;
    for (qsizetype i = 0; i < len; ++i) {
        const auto ch = static_cast<unsigned char>(data[i]);
        const char *esc = nullptr;
        switch (ch) {
        case '"': esc = "\\\""; break;
        case '\\': esc = "\\\\"; break;
        case '\b': esc = "\\b"; break;
        case '\f': esc = "\\f"; break;
        case '\n': esc = "\\n"; break;
        case '\r': esc = "\\r"; break;
        case '\t': esc = "\\t"; break;
        default:
            if (ch < 0x20) {
                if (i > runStart) out.append(data + runStart, i - runStart);
                static constexpr char hex[] = "0123456789abcdef";
                const char ubuf[6] = {'\\', 'u', '0', '0', hex[(ch >> 4) & 0xF], hex[ch & 0xF]};
                out.append(ubuf, 6);
                runStart = i + 1;
            }
            continue;
        }
        if (i > runStart) out.append(data + runStart, i - runStart);
        out.append(esc, 2);
        runStart = i + 1;
    }
    if (len > runStart) out.append(data + runStart, len - runStart);
    out.append('"');
}

void appendJsonDouble(QByteArray &out, double v)
{
    if (!std::isfinite(v)) {
        out.append("null", 4);
    } else {
        out.append(QByteArray::number(v, 'g', 16));
    }
}

struct JsonObjectWriter
{
    QByteArray &out;
    QByteArrayView indent;
    bool first = true;

    void key(QByteArrayView k)
    {
        if (!first) out.append(",\n", 2);
        first = false;
        out.append(indent.data(), indent.size());
        out.append('"');
        out.append(k.data(), k.size());
        out.append("\": ", 3);
    }
    void str(QByteArrayView k, QStringView v) { key(k); appendJsonString(out, v); }
    void optStr(QByteArrayView k, QStringView v) { if (!v.isEmpty()) str(k, v); }
    void boolean(QByteArrayView k, bool v) { key(k); out.append(v ? "true" : "false"); }
    void integer(QByteArrayView k, int v) { key(k); out.append(QByteArray::number(v)); }
    void number(QByteArrayView k, double v) { key(k); appendJsonDouble(out, v); }
};

void appendPlotSpecFields(QByteArray &out, const PlotSpec &plot, QByteArrayView indent)
{
    // Alphabetical key order matching QJsonDocument output.
    JsonObjectWriter w{out, indent};
    w.boolean("autoX", plot.autoX);
    w.boolean("autoY", plot.autoY);
    w.str("exportStyle", plot.exportStyle);
    w.str("expressions", plot.expressions);
    w.integer("height", plot.height);
    w.str("mode", plot.mode);
    w.str("rawScript", plot.rawScript);
    w.integer("samples", plot.samples);
    w.boolean("showGrid", plot.showGrid);
    w.boolean("showLegend", plot.showLegend);
    w.str("style", plot.style);
    w.number("tMax", plot.tMax);
    w.optStr("tMaxExpr", plot.tMaxExpr);
    w.number("tMin", plot.tMin);
    w.optStr("tMinExpr", plot.tMinExpr);
    w.str("title", plot.title);
    w.number("viewRotX", plot.viewRotX);
    w.number("viewRotZ", plot.viewRotZ);
    w.integer("width", plot.width);
    w.str("xLabel", plot.xLabel);
    w.number("xMax", plot.xMax);
    w.optStr("xMaxExpr", plot.xMaxExpr);
    w.number("xMin", plot.xMin);
    w.optStr("xMinExpr", plot.xMinExpr);
    w.str("yLabel", plot.yLabel);
    w.number("yMax", plot.yMax);
    w.optStr("yMaxExpr", plot.yMaxExpr);
    w.number("yMin", plot.yMin);
    w.optStr("yMinExpr", plot.yMinExpr);
    w.str("zLabel", plot.zLabel);
    out.append('\n');
}

void appendStringListJson(QByteArray &out, const QStringList &list, const char *elemIndent, const char *closeIndent)
{
    if (list.isEmpty()) {
        out.append("[]", 2);
        return;
    }
    out.append("[\n", 2);
    for (qsizetype i = 0; i < list.size(); ++i) {
        out.append(elemIndent);
        appendJsonString(out, list.at(i));
        if (i + 1 < list.size()) out.append(',');
        out.append('\n');
    }
    out.append(closeIndent);
    out.append(']');
}

bool appendCellJson(QIODevice &file,
                    QByteArray &buffer,
                    const NotebookCell &c,
                    QCryptographicHash *hash,
                    bool isLast)
{
    auto flush = [&]() {
        if (!writeBytes(file, buffer, hash)) return false;
        buffer.resize(0);
        return true;
    };
    auto writePlot = [&](JsonObjectWriter &w, const char *key) {
        w.key(key);
        buffer.append("{\n", 2);
        appendPlotSpecFields(buffer, c.plot, "                        ");
        buffer.append("                    }", 21);
    };
    auto writeCustomFields = [&](JsonObjectWriter &w) {
        if (!c.plotCustomFields.isEmpty()) {
            w.key("plotCustomFields");
            appendStringListJson(buffer, c.plotCustomFields, "                        ", "                    ");
        }
    };

    buffer.append("                {\n", 18);
    JsonObjectWriter w{buffer, "                    "};
    if (c.type == CellType::Plot) {
        if (!c.boundMathCellId.isEmpty()) {
            w.boolean("boundAutoUpdate", c.boundAutoUpdate);
            w.str("boundMathCellId", c.boundMathCellId);
            w.optStr("boundPlotScript", c.boundPlotScript);
        }
        if (c.collapsed) w.boolean("collapsed", true);
        w.str("id", c.id);
        w.str("input", c.input);
        if (c.outdated) w.boolean("outdated", true);
        writePlot(w, "plot");
        if (c.plotCollapsed) w.boolean("plotCollapsed", true);
        if (!c.boundMathCellId.isEmpty()) writeCustomFields(w);
        w.optStr("title", c.title);
        w.str("type", u"plot");
    } else if (c.type == CellType::Math) {
        if (!c.capturedPlotScript.isEmpty()) {
            writePlot(w, "capturedPlotConfig");
            w.str("capturedPlotScript", c.capturedPlotScript);
        }
        if (c.collapsed) w.boolean("collapsed", true);
        w.str("errorMessage", c.errorMessage);
        w.integer("executionCount", c.executionCount);
        w.str("id", c.id);
        w.str("input", c.input);
        if (c.outdated) w.boolean("outdated", true);
        w.str("output2D", c.output2D);
        w.str("outputLatex", c.outputLatex);
        w.str("outputLinear", c.outputLinear);
        w.str("outputViewMode", c.outputViewMode);
        if (!c.capturedPlotScript.isEmpty()) {
            if (c.plotCollapsed) w.boolean("plotCollapsed", true);
            writeCustomFields(w);
        }
        w.optStr("title", c.title);
        w.str("type", u"math");
    } else if (c.type == CellType::Image) {
        if (c.collapsed) w.boolean("collapsed", true);
        w.str("id", c.id);
        w.key("image");
        buffer.append("{\n", 2);
        JsonObjectWriter iw{buffer, "                        "};
        if (!c.image.alignment.isEmpty() && c.image.alignment != QLatin1StringView("center")) {
            iw.str("alignment", c.image.alignment);
        }
        iw.optStr("caption", c.image.caption);
        if (c.image.embedded && !c.image.data.isEmpty()) {
            iw.key("dataBase64");
            buffer.append('"');
            if (!flush() || !writeBase64(file, c.image.data, hash)) return false;
            buffer.append('"');
        }
        iw.boolean("embedded", c.image.embedded);
        iw.optStr("filePath", c.image.filePath);
        iw.optStr("mimeType", c.image.mimeType);
        if (c.image.widthPercent > 0) iw.integer("widthPercent", c.image.widthPercent);
        buffer.append("\n                    }", 22);
        w.str("input", c.input);
        if (c.outdated) w.boolean("outdated", true);
        w.optStr("title", c.title);
        w.str("type", u"image");
    } else if (c.type == CellType::Lua) {
        if (c.collapsed) w.boolean("collapsed", true);
        w.str("errorMessage", c.errorMessage);
        w.integer("executionCount", c.executionCount);
        w.str("id", c.id);
        w.str("input", c.input);
        w.boolean("luaHasValue", c.luaHasValue);
        w.str("luaOutput", c.luaOutput);
        if (c.outdated) w.boolean("outdated", true);
        w.optStr("title", c.title);
        w.str("type", u"lua");
    } else {
        if (c.collapsed) w.boolean("collapsed", true);
        w.str("id", c.id);
        w.str("input", c.input);
        if (c.outdated) w.boolean("outdated", true);
        w.optStr("title", c.title);
        w.str("type", typeToJsonString(c.type));
    }
    buffer.append(isLast ? "\n                }\n" : "\n                },\n");
    return true;
}

class JsonStreamReader
{
public:
    explicit JsonStreamReader(QByteArrayView data, QCryptographicHash *hash = nullptr)
        : m_memData(data)
        , m_hash(hash)
    {
        if (m_hash && !m_memData.isEmpty()) m_hash->addData(m_memData);
    }

    explicit JsonStreamReader(QIODevice *device, QCryptographicHash *hash = nullptr)
        : m_device(device)
        , m_hash(hash)
    {
        m_buf.resize(64 * 1024);
    }

    QString errorString() const { return m_error; }
    bool hasError() const { return !m_error.isEmpty(); }
    bool setError(const QString &msg)
    {
        if (m_error.isEmpty()) m_error = msg;
        return false;
    }

    void skipWs()
    {
        for (;;) {
            const int c = peek();
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                advance();
                continue;
            }
            return;
        }
    }

    int peek()
    {
        if (m_pos < m_len) return static_cast<unsigned char>(m_curPtr[m_pos]);
        if (!m_device) {
            if (!m_memLoaded) {
                m_memLoaded = true;
                m_curPtr = m_memData.constData();
                m_pos = 0;
                m_len = m_memData.size();
                if (m_len > 0) return static_cast<unsigned char>(m_curPtr[0]);
            }
            return -1;
        }
        const qint64 n = m_device->read(m_buf.data(), m_buf.size());
        if (n < 0) {
            setError(m_device->errorString());
            return -1;
        }
        if (n == 0) return -1;
        if (m_hash) m_hash->addData(QByteArrayView(m_buf.constData(), n));
        m_curPtr = m_buf.constData();
        m_pos = 0;
        m_len = static_cast<qsizetype>(n);
        return static_cast<unsigned char>(m_curPtr[0]);
    }

    int next()
    {
        const int c = peek();
        if (c >= 0) ++m_pos;
        return c;
    }

    void advance() noexcept
    {
        if (m_pos < m_len) ++m_pos;
    }

    bool expectChar(char expected)
    {
        skipWs();
        return next() == static_cast<unsigned char>(expected)
                   ? true
                   : setError(QStringLiteral("Expected '%1'").arg(QLatin1Char(expected)));
    }

    bool readLiteral(const char *lit)
    {
        for (const char *p = lit; *p; ++p) {
            if (next() != static_cast<unsigned char>(*p)) {
                return setError(QStringLiteral("Invalid JSON literal"));
            }
        }
        return true;
    }

    bool parseHex4(uint32_t *out)
    {
        uint32_t val = 0;
        for (int i = 0; i < 4; ++i) {
            const int c = next();
            val <<= 4;
            if (c >= '0' && c <= '9') val |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') val |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') val |= static_cast<uint32_t>(c - 'A' + 10);
            else return setError(QStringLiteral("Invalid \\u escape"));
        }
        *out = val;
        return true;
    }

    static void appendUtf8CodePoint(QByteArray &out, uint32_t cp)
    {
        if (cp <= 0x7F) {
            out.append(static_cast<char>(cp));
        } else if (cp <= 0x7FF) {
            out.append(static_cast<char>(0xC0 | (cp >> 6)));
            out.append(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp <= 0xFFFF) {
            out.append(static_cast<char>(0xE0 | (cp >> 12)));
            out.append(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.append(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.append(static_cast<char>(0xF0 | (cp >> 18)));
            out.append(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.append(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.append(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    bool readStringUtf8(QByteArray &out)
    {
        out.resize(0);
        skipWs();
        if (next() != '"') return setError(QStringLiteral("Expected string"));
        for (;;) {
            if (m_pos < m_len) {
                const char *start = m_curPtr + m_pos;
                const qsizetype avail = m_len - m_pos;
                qsizetype i = 0;
                for (; i < avail; ++i) {
                    const auto ch = static_cast<unsigned char>(start[i]);
                    if (ch == '"' || ch == '\\' || ch < 0x20) break;
                }
                if (i > 0) {
                    out.append(start, i);
                    m_pos += i;
                }
                if (i < avail) {
                    const auto ch = static_cast<unsigned char>(m_curPtr[m_pos]);
                    if (ch == '"') {
                        ++m_pos;
                        return true;
                    }
                    if (ch < 0x20) return setError(QStringLiteral("Unescaped control character in string"));
                    ++m_pos; // '\\'
                    const int esc = next();
                    if (esc < 0) return setError(QStringLiteral("Unterminated escape sequence"));
                    switch (esc) {
                    case '"': out.append('"'); break;
                    case '\\': out.append('\\'); break;
                    case '/': out.append('/'); break;
                    case 'b': out.append('\b'); break;
                    case 'f': out.append('\f'); break;
                    case 'n': out.append('\n'); break;
                    case 'r': out.append('\r'); break;
                    case 't': out.append('\t'); break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (!parseHex4(&cp)) return false;
                        if (cp >= 0xD800 && cp <= 0xDBFF) {
                            if (next() != '\\' || next() != 'u') return setError(QStringLiteral("Missing low surrogate"));
                            uint32_t low = 0;
                            if (!parseHex4(&low) || low < 0xDC00 || low > 0xDFFF) {
                                return setError(QStringLiteral("Invalid low surrogate"));
                            }
                            cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
                        }
                        appendUtf8CodePoint(out, cp);
                        break;
                    }
                    default:
                        return setError(QStringLiteral("Invalid escape character"));
                    }
                }
            } else if (peek() < 0) {
                return setError(QStringLiteral("Unterminated string"));
            }
        }
    }

    bool readString(QString *out)
    {
        if (!readStringUtf8(m_scratch)) return false;
        if (out) *out = QString::fromUtf8(m_scratch);
        return true;
    }

    bool readTrimmedString(QString *out)
    {
        if (!readOptionalString({}, out)) return false;
        if (out) *out = out->trimmed();
        return true;
    }

    bool readBase64String(QByteArray *out)
    {
        skipWs();
        if (next() != '"') return setError(QStringLiteral("Expected base64 string"));
        if (out) out->clear();
        QByteArray chunk;
        chunk.reserve(4096);
        qsizetype totalChars = 0;
        auto flushChunk = [&](bool finalChunk) {
            if (!out || chunk.isEmpty()) return;
            if (finalChunk) {
                out->append(QByteArray::fromBase64(chunk));
                chunk.resize(0);
            } else {
                const qsizetype usable = (chunk.size() / 4) * 4;
                if (usable > 0) {
                    out->append(QByteArray::fromBase64(QByteArray::fromRawData(chunk.constData(), usable)));
                    const qsizetype rem = chunk.size() - usable;
                    if (rem > 0) std::memmove(chunk.data(), chunk.constData() + usable, static_cast<size_t>(rem));
                    chunk.resize(rem);
                }
            }
        };
        for (;;) {
            const int c = next();
            if (c < 0) return setError(QStringLiteral("Unterminated base64 string"));
            if (c == '"') {
                flushChunk(true);
                return true;
            }
            if (c == '\\') {
                const int esc = next();
                if (esc == '/' || esc == '\\' || esc == '"') chunk.append(static_cast<char>(esc));
                else if (esc == 'n' || esc == 'r' || esc == 't') continue;
                else return setError(QStringLiteral("Invalid escape in base64 string"));
            } else if (c == ' ' || c == '\n' || c == '\r' || c == '\t') {
                continue;
            } else if (c < 0x20) {
                return setError(QStringLiteral("Control character in base64 string"));
            } else {
                chunk.append(static_cast<char>(c));
            }
            if (++totalChars > kMaxBase64Length) {
                return setError(QStringLiteral("Base64 image data is too large."));
            }
            if (chunk.size() >= 4096) flushChunk(false);
        }
    }

    bool readNumberRaw(QByteArray &out)
    {
        auto readDigits = [&]() {
            int c = peek();
            if (c < '0' || c > '9') return false;
            do {
                out.append(static_cast<char>(next()));
                c = peek();
            } while (c >= '0' && c <= '9');
            return true;
        };
        out.resize(0);
        skipWs();
        if (peek() == '-') out.append(static_cast<char>(next()));
        const int c = peek();
        if (c == '0') out.append(static_cast<char>(next()));
        else if (c >= '1' && c <= '9') readDigits();
        else return setError(QStringLiteral("Invalid number"));
        if (peek() == '.') {
            out.append(static_cast<char>(next()));
            if (!readDigits()) return setError(QStringLiteral("Invalid fraction"));
        }
        const int exp = peek();
        if (exp == 'e' || exp == 'E') {
            out.append(static_cast<char>(next()));
            const int sign = peek();
            if (sign == '+' || sign == '-') out.append(static_cast<char>(next()));
            if (!readDigits()) return setError(QStringLiteral("Invalid exponent"));
        }
        return true;
    }

    bool readDouble(double fallback, double *out)
    {
        skipWs();
        const int c = peek();
        if (c == '-' || (c >= '0' && c <= '9')) {
            if (!readNumberRaw(m_scratch)) return false;
            bool ok = false;
            const double v = m_scratch.toDouble(&ok);
            if (out) *out = ok ? v : fallback;
            return true;
        }
        if (!skipValue(0)) return false;
        if (out) *out = fallback;
        return true;
    }

    bool readInt(int fallback, int *out)
    {
        double d = fallback;
        if (!readDouble(fallback, &d)) return false;
        if (out) *out = std::isfinite(d) ? static_cast<int>(d) : fallback;
        return true;
    }

    bool readBool(bool fallback, bool *out)
    {
        skipWs();
        const int c = peek();
        if (c == 't') {
            if (!readLiteral("true")) return false;
            if (out) *out = true;
            return true;
        }
        if (c == 'f') {
            if (!readLiteral("false")) return false;
            if (out) *out = false;
            return true;
        }
        if (!skipValue(0)) return false;
        if (out) *out = fallback;
        return true;
    }

    bool readOptionalString(const QString &fallback, QString *out)
    {
        skipWs();
        if (peek() == '"') return readString(out);
        if (!skipValue(0)) return false;
        if (out) *out = fallback;
        return true;
    }

    template <typename Fn>
    bool readObject(Fn &&onField)
    {
        skipWs();
        if (next() != '{') return setError(QStringLiteral("Expected '{'"));
        skipWs();
        if (peek() == '}') {
            advance();
            return true;
        }
        QByteArray key;
        for (;;) {
            if (!readStringUtf8(key) || !expectChar(':')) return false;
            if (!onField(QByteArrayView(key))) return false;
            skipWs();
            const int sep = next();
            if (sep == '}') return true;
            if (sep != ',') return setError(QStringLiteral("Expected ',' or '}'"));
        }
    }

    template <typename Fn>
    bool readOptionalObject(Fn &&onField)
    {
        skipWs();
        return peek() == '{' ? readObject(std::forward<Fn>(onField)) : skipValue(0);
    }

    template <typename Fn>
    bool readArray(Fn &&onElement)
    {
        skipWs();
        if (next() != '[') return setError(QStringLiteral("Expected '['"));
        skipWs();
        if (peek() == ']') {
            advance();
            return true;
        }
        for (;;) {
            if (!onElement()) return false;
            skipWs();
            const int sep = next();
            if (sep == ']') return true;
            if (sep != ',') return setError(QStringLiteral("Expected ',' or ']'"));
        }
    }

    template <typename Fn>
    bool readOptionalArray(Fn &&onElement)
    {
        skipWs();
        return peek() == '[' ? readArray(std::forward<Fn>(onElement)) : skipValue(0);
    }

    bool skipValue(int depth)
    {
        if (depth > kMaxNestingDepth) return setError(QStringLiteral("JSON nesting depth exceeded"));
        skipWs();
        const int c = peek();
        if (c < 0) return setError(QStringLiteral("Unexpected end of JSON"));
        if (c == '"') return readStringUtf8(m_scratch);
        if (c == '{') return readObject([&](QByteArrayView) { return skipValue(depth + 1); });
        if (c == '[') return readArray([&]() { return skipValue(depth + 1); });
        if (c == 't') return readLiteral("true");
        if (c == 'f') return readLiteral("false");
        if (c == 'n') return readLiteral("null");
        if (c == '-' || (c >= '0' && c <= '9')) return readNumberRaw(m_scratch);
        return setError(QStringLiteral("Unexpected token in JSON"));
    }

    bool ensureEof()
    {
        skipWs();
        return peek() >= 0
                   ? setError(QStringLiteral("Unexpected trailing characters in JSON"))
                   : !hasError();
    }

    static constexpr int kMaxNestingDepth = 128;

private:
    QByteArrayView m_memData;
    QIODevice *m_device = nullptr;
    QCryptographicHash *m_hash = nullptr;
    QByteArray m_buf;
    QByteArray m_scratch;
    const char *m_curPtr = nullptr;
    qsizetype m_pos = 0;
    qsizetype m_len = 0;
    bool m_memLoaded = false;
    QString m_error;
};

bool readStringListStream(JsonStreamReader &r, QStringList *out)
{
    if (out) out->clear();
    return r.readOptionalArray([&]() {
        r.skipWs();
        if (r.peek() != '"') return r.skipValue(1);
        QString item;
        if (!r.readString(&item)) return false;
        if (out) out->append(std::move(item));
        return true;
    });
}

bool readPlotSpecStream(JsonStreamReader &r, PlotSpec *out)
{
    PlotSpec plot;
    if (!r.readOptionalObject([&](QByteArrayView key) {
            if (key == "mode") return r.readOptionalString(QStringLiteral("plot2d"), &plot.mode);
            if (key == "expressions") return r.readOptionalString({}, &plot.expressions);
            if (key == "title") return r.readOptionalString({}, &plot.title);
            if (key == "xLabel") return r.readOptionalString(QStringLiteral("x"), &plot.xLabel);
            if (key == "yLabel") return r.readOptionalString(QStringLiteral("y"), &plot.yLabel);
            if (key == "zLabel") return r.readOptionalString({}, &plot.zLabel);
            if (key == "xMin") return r.readDouble(-10.0, &plot.xMin);
            if (key == "xMax") return r.readDouble(10.0, &plot.xMax);
            if (key == "yMin") return r.readDouble(-2.0, &plot.yMin);
            if (key == "yMax") return r.readDouble(2.0, &plot.yMax);
            if (key == "tMin") return r.readDouble(0.0, &plot.tMin);
            if (key == "tMax") return r.readDouble(6.28318530718, &plot.tMax);
            if (key == "xMinExpr") return r.readTrimmedString(&plot.xMinExpr);
            if (key == "xMaxExpr") return r.readTrimmedString(&plot.xMaxExpr);
            if (key == "yMinExpr") return r.readTrimmedString(&plot.yMinExpr);
            if (key == "yMaxExpr") return r.readTrimmedString(&plot.yMaxExpr);
            if (key == "tMinExpr") return r.readTrimmedString(&plot.tMinExpr);
            if (key == "tMaxExpr") return r.readTrimmedString(&plot.tMaxExpr);
            if (key == "autoX") return r.readBool(false, &plot.autoX);
            if (key == "autoY") return r.readBool(true, &plot.autoY);
            if (key == "showGrid") return r.readBool(true, &plot.showGrid);
            if (key == "showLegend") return r.readBool(true, &plot.showLegend);
            if (key == "samples") {
                int samples = 1000;
                if (!r.readInt(1000, &samples)) return false;
                plot.samples = std::clamp(samples, 30, 20000);
                return true;
            }
            if (key == "viewRotX") return r.readDouble(60.0, &plot.viewRotX);
            if (key == "viewRotZ") return r.readDouble(30.0, &plot.viewRotZ);
            if (key == "width") {
                int width = 0;
                if (!r.readInt(0, &width)) return false;
                plot.width = (width <= 0) ? 0 : std::clamp(width, 200, 3000);
                return true;
            }
            if (key == "height") {
                int height = 0;
                if (!r.readInt(0, &height)) return false;
                plot.height = (height <= 0) ? 0 : std::clamp(height, 160, 2400);
                return true;
            }
            if (key == "style" || key == "exportStyle") {
                QString style;
                if (!r.readOptionalString(QStringLiteral("auto"), &style)) return false;
                (key == "style" ? plot.style : plot.exportStyle) = normalizePlotStyle(style);
                return true;
            }
            if (key == "rawScript") return r.readOptionalString({}, &plot.rawScript);
            return r.skipValue(1);
        })) {
        return false;
    }
    if (out) *out = std::move(plot);
    return true;
}

bool readImageSpecStream(JsonStreamReader &r, ImageSpec *out)
{
    ImageSpec img;
    if (!r.readOptionalObject([&](QByteArrayView key) {
            if (key == "embedded") return r.readBool(true, &img.embedded);
            if (key == "mimeType") return r.readOptionalString({}, &img.mimeType);
            if (key == "dataBase64") {
                r.skipWs();
                return r.peek() == '"' ? r.readBase64String(&img.data) : r.skipValue(1);
            }
            if (key == "filePath") return r.readOptionalString({}, &img.filePath);
            if (key == "caption") return r.readOptionalString({}, &img.caption);
            if (key == "widthPercent") {
                int wp = 0;
                if (!r.readInt(0, &wp)) return false;
                img.widthPercent = (wp <= 0) ? 0 : std::clamp(wp, 10, 100);
                return true;
            }
            if (key == "alignment") {
                QString align;
                if (!r.readOptionalString(QStringLiteral("center"), &align)) return false;
                img.alignment = (align == QStringLiteral("left") || align == QStringLiteral("right"))
                                    ? align
                                    : QStringLiteral("center");
                return true;
            }
            return r.skipValue(1);
        })) {
        return false;
    }
    if (!img.embedded) img.data.clear();
    if (out) *out = std::move(img);
    return true;
}

bool readExportOptionsStream(JsonStreamReader &r, NotebookExportOptions *out)
{
    NotebookExportOptions opts;
    if (!r.readOptionalObject([&](QByteArrayView key) {
            if (key == "math2dAsLatex") return r.readBool(true, &opts.math2dAsLatex);
            if (key == "pdfCellFrames") return r.readBool(false, &opts.pdfCellFrames);
            if (key == "texNumberedHeadings") return r.readBool(true, &opts.texNumberedHeadings);
            return r.skipValue(1);
        })) {
        return false;
    }
    if (out) *out = opts;
    return true;
}

bool readSlidersStream(JsonStreamReader &r, SliderSettings *out)
{
    return r.readOptionalArray([&]() {
        r.skipWs();
        if (r.peek() != '{') return r.skipValue(1);
        QString name;
        double minimum = qQNaN(), maximum = qQNaN(), step = 0.0, value = qQNaN();
        int speed = 10;
        if (!r.readObject([&](QByteArrayView key) {
                if (key == "name") return r.readOptionalString({}, &name);
                if (key == "minimum") return r.readDouble(qQNaN(), &minimum);
                if (key == "maximum") return r.readDouble(qQNaN(), &maximum);
                if (key == "step") return r.readDouble(0.0, &step);
                if (key == "value") return r.readDouble(qQNaN(), &value);
                if (key == "speed") return r.readInt(10, &speed);
                return r.skipValue(2);
            })) {
            return false;
        }
        if (out) out->configure({name, minimum, maximum, step, value, speed});
        return true;
    });
}

bool readCellsArrayStream(JsonStreamReader &r,
                          QVector<NotebookCell> *out,
                          QSet<QString> *seenCellIds = nullptr,
                          QHash<QString, QString> *idRemap = nullptr)
{
    r.skipWs();
    if (r.peek() != '[') return false;
    if (out) out->clear();
    return r.readArray([&]() {
        if (out && out->size() >= kMaxCellsPerPage) {
            return r.setError(i18n("Invalid notebook file: too many cells in a page (maximum %1).",
                                   kMaxCellsPerPage));
        }
        r.skipWs();
        if (r.peek() != '{') return r.skipValue(1);
        NotebookCell c;
        c.outputViewMode = QStringLiteral("math2d");
        c.boundAutoUpdate = true;
        PlotSpec capturedPlotConfig, plotSpec;
        bool hasCapturedPlotConfig = false, hasPlotSpec = false, hasImageSpec = false;
        QStringList plotCustomFields;
        ImageSpec imageSpec;
        int executionCount = 0;
        QString outputLatex, outputLinear, output2D, errorMessage, luaOutput, boundMathCellId, boundPlotScript;
        bool luaHasValue = false, plotCollapsed = false, boundAutoUpdate = true;

        auto readTypedObject = [&](auto fn) {
            r.skipWs();
            if (r.peek() == '{') return fn();
            return r.skipValue(1);
        };

        if (!r.readObject([&](QByteArrayView key) {
                if (key == "id") return r.readOptionalString({}, &c.id);
                if (key == "type") {
                    QString t;
                    if (!r.readOptionalString({}, &t)) return false;
                    c.type = typeFromJsonString(t);
                    return true;
                }
                if (key == "title") return r.readOptionalString({}, &c.title);
                if (key == "input") return r.readOptionalString({}, &c.input);
                if (key == "outdated") return r.readBool(false, &c.outdated);
                if (key == "collapsed") return r.readBool(false, &c.collapsed);
                if (key == "executionCount") return r.readInt(0, &executionCount);
                if (key == "outputLatex") return r.readOptionalString({}, &outputLatex);
                if (key == "outputLinear") return r.readOptionalString({}, &outputLinear);
                if (key == "output2D") return r.readOptionalString({}, &output2D);
                if (key == "errorMessage") return r.readOptionalString({}, &errorMessage);
                if (key == "outputViewMode") return r.readOptionalString(QStringLiteral("math2d"), &c.outputViewMode);
                if (key == "capturedPlotScript") return r.readOptionalString({}, &c.capturedPlotScript);
                if (key == "capturedPlotConfig") {
                    return readTypedObject([&]() {
                        hasCapturedPlotConfig = true;
                        return readPlotSpecStream(r, &capturedPlotConfig);
                    });
                }
                if (key == "plot") {
                    return readTypedObject([&]() {
                        hasPlotSpec = true;
                        return readPlotSpecStream(r, &plotSpec);
                    });
                }
                if (key == "plotCollapsed") return r.readBool(false, &plotCollapsed);
                if (key == "plotCustomFields") {
                    r.skipWs();
                    return r.peek() == '[' ? readStringListStream(r, &plotCustomFields) : r.skipValue(1);
                }
                if (key == "boundMathCellId") return r.readOptionalString({}, &boundMathCellId);
                if (key == "boundAutoUpdate") return r.readBool(true, &boundAutoUpdate);
                if (key == "boundPlotScript") return r.readOptionalString({}, &boundPlotScript);
                if (key == "image") {
                    return readTypedObject([&]() {
                        hasImageSpec = true;
                        return readImageSpecStream(r, &imageSpec);
                    });
                }
                if (key == "luaOutput") return r.readOptionalString({}, &luaOutput);
                if (key == "luaHasValue") return r.readBool(false, &luaHasValue);
                return r.skipValue(1);
            })) {
            return false;
        }

        c.id = sanitizeOrGenerateCellId(c.id, seenCellIds, idRemap);
        if (c.type == CellType::Math) {
            c.executionCount = executionCount;
            c.outputLatex = std::move(outputLatex);
            c.outputLinear = std::move(outputLinear);
            c.output2D = std::move(output2D);
            c.errorMessage = std::move(errorMessage);
            if (hasCapturedPlotConfig) c.plot = std::move(capturedPlotConfig);
            c.plotCollapsed = plotCollapsed;
            c.plotCustomFields = std::move(plotCustomFields);
        } else if (c.type == CellType::Plot) {
            c.plot = hasPlotSpec ? std::move(plotSpec) : PlotSpec{};
            c.plotCollapsed = plotCollapsed;
            c.boundMathCellId = std::move(boundMathCellId);
            c.boundAutoUpdate = boundAutoUpdate;
            c.boundPlotScript = std::move(boundPlotScript);
            c.plotCustomFields = std::move(plotCustomFields);
        } else if (c.type == CellType::Markdown || c.type == CellType::Latex) {
            c.editing = false;
        } else if (c.type == CellType::Image) {
            c.image = hasImageSpec ? std::move(imageSpec) : ImageSpec{};
        } else if (c.type == CellType::Lua) {
            c.executionCount = executionCount;
            c.luaOutput = std::move(luaOutput);
            c.luaHasValue = luaHasValue;
            c.errorMessage = std::move(errorMessage);
        }
        if (out) out->append(std::move(c));
        return true;
    });
}

bool readNotebookStream(JsonStreamReader &r, SerializedNotebook *out, QString *errorOut)
{
    auto failParse = [&]() {
        if (errorOut) *errorOut = i18n("Could not read notebook file: %1", r.errorString());
        return false;
    };

    r.skipWs();
    if (r.peek() < 0) {
        r.setError(QStringLiteral("Unexpected end of JSON"));
        return failParse();
    }
    if (r.peek() != '{') {
        if (!r.skipValue(0) || !r.ensureEof()) return failParse();
        if (errorOut) *errorOut = QStringLiteral("Invalid notebook file: root JSON value must be an object.");
        return false;
    }

    QString title = i18n("Untitled Notebook");
    QString latexPreamble, requestedActiveId;
    SliderSettings sliders;
    sliders.autoRecalculate = true;
    NotebookExportOptions exportOptions;
    bool hasPagesKey = false, pagesIsArray = false, pagesValid = true;
    bool hasCellsKey = false, cellsIsArray = false;
    bool hasFormatKey = false, formatOk = true;
    bool hasVersionKey = false, versionOk = true;
    bool tooManyPages = false;
    QSet<QString> seenCellIds;
    QHash<QString, QString> cellIdRemap;
    QVector<SerializedPage> pages;
    QVector<NotebookCell> legacyCells;

    const bool ok = r.readObject([&](QByteArrayView key) {
        if (key == "format") {
            hasFormatKey = true;
            QString formatId;
            if (!r.readOptionalString({}, &formatId)) return false;
            formatOk = (formatId == kExpectedFormat);
            return true;
        }
        if (key == "version") {
            hasVersionKey = true;
            double versionNum = qQNaN();
            if (!r.readDouble(qQNaN(), &versionNum)) return false;
            versionOk = std::isfinite(versionNum) && std::floor(versionNum) == versionNum
                        && versionNum >= kMinSupportedVersion && versionNum <= kMaxSupportedVersion;
            return true;
        }
        if (key == "title") return r.readOptionalString(i18n("Untitled Notebook"), &title);
        if (key == "latexPreamble") return r.readOptionalString({}, &latexPreamble);
        if (key == "sliderAutoRecalculate") return r.readBool(true, &sliders.autoRecalculate);
        if (key == "sliders") return readSlidersStream(r, &sliders);
        if (key == "exportOptions") return readExportOptionsStream(r, &exportOptions);
        if (key == "activePageId") return r.readOptionalString({}, &requestedActiveId);
        if (key == "pages") {
            hasPagesKey = true;
            r.skipWs();
            if (r.peek() != '[') {
                pagesIsArray = false;
                return r.skipValue(1);
            }
            pagesIsArray = true;
            QSet<QString> seenIds;
            return r.readArray([&]() {
                r.skipWs();
                if (r.peek() != '{') return r.skipValue(1);
                SerializedPage page;
                bool pageHasCellsArray = false;
                if (!r.readObject([&](QByteArrayView pkey) {
                        if (pkey == "id") return r.readTrimmedString(&page.id);
                        if (pkey == "title") return r.readTrimmedString(&page.title);
                        if (pkey == "cells") {
                            r.skipWs();
                            if (r.peek() != '[') return r.skipValue(2);
                            pageHasCellsArray = true;
                            return readCellsArrayStream(r, &page.cells, &seenCellIds, &cellIdRemap);
                        }
                        return r.skipValue(2);
                    })) {
                    return false;
                }
                if (!pageHasCellsArray) pagesValid = false;
                if (page.id.isEmpty() || seenIds.contains(page.id)) {
                    page.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
                }
                seenIds.insert(page.id);
                if (page.title.isEmpty()) page.title = i18n("Page %1", pages.size() + 1);
                pages.append(std::move(page));
                if (pages.size() > kMaxPages) {
                    tooManyPages = true;
                    return false;
                }
                return true;
            });
        }
        if (key == "cells") {
            hasCellsKey = true;
            r.skipWs();
            if (r.peek() != '[') {
                cellsIsArray = false;
                return r.skipValue(1);
            }
            cellsIsArray = true;
            return readCellsArrayStream(r, &legacyCells, &seenCellIds, &cellIdRemap);
        }
        return r.skipValue(1);
    });
    if (!ok || !r.ensureEof()) {
        if (tooManyPages) {
            if (errorOut) *errorOut = i18n("Invalid notebook file: too many pages (maximum %1).", kMaxPages);
            return false;
        }
        return failParse();
    }
    if (hasFormatKey && !formatOk) {
        if (errorOut) *errorOut = i18n("Invalid notebook file: unrecognized format identifier.");
        return false;
    }
    if (hasVersionKey && !versionOk) {
        if (errorOut) *errorOut = i18n("Unsupported notebook format version (supported: %1–%2).",
                                       kMinSupportedVersion, kMaxSupportedVersion);
        return false;
    }

    out->title = std::move(title);
    out->latexPreamble = std::move(latexPreamble);
    out->sliders = std::move(sliders);
    out->exportOptions = exportOptions;
    out->pages.clear();
    out->activePageId.clear();

    if (hasPagesKey) {
        if (!pagesIsArray) {
            if (errorOut) *errorOut = QStringLiteral("Invalid notebook file: \"pages\" must be an array.");
            return false;
        }
        if (!pagesValid) {
            if (errorOut) *errorOut = QStringLiteral("Invalid notebook file: each page must contain a \"cells\" array.");
            return false;
        }
        out->pages = std::move(pages);
        remapBoundMathCellIds(&out->pages, cellIdRemap);
        if (out->pages.isEmpty()) {
            out->pages.append(SerializedPage{QUuid::createUuid().toString(QUuid::WithoutBraces), i18n("Page 1"), {}});
        }
        const auto activeIt = std::find_if(out->pages.cbegin(), out->pages.cend(),
                                           [&requestedActiveId](const SerializedPage &page) {
                                               return page.id == requestedActiveId;
                                           });
        out->activePageId = activeIt != out->pages.cend() ? requestedActiveId : out->pages.first().id;
        return true;
    }

    if (hasCellsKey) {
        if (!cellsIsArray) {
            if (errorOut) *errorOut = QStringLiteral("Invalid notebook file: missing \"cells\" array.");
            return false;
        }
        SerializedPage page{QUuid::createUuid().toString(QUuid::WithoutBraces), i18n("Page 1"), std::move(legacyCells)};
        out->activePageId = page.id;
        out->pages.append(std::move(page));
        remapBoundMathCellIds(&out->pages, cellIdRemap);
        return true;
    }

    if (errorOut) *errorOut = QStringLiteral("Invalid notebook file: missing \"pages\" or \"cells\" array.");
    return false;
}

// Stream the notebook in Qt's indented format directly into a byte buffer.
// Avoids allocating a QJsonObject/QJsonDocument tree per cell.
bool writeNotebook(QIODevice &file,
                   const SerializedNotebook &notebook,
                   QString *internalError,
                   QCryptographicHash *hash = nullptr,
                   const QByteArray &preview = {})
{
    const QString internalFailure = QStringLiteral("Internal error while formatting notebook JSON.");
    QJsonObject before;
    if (!notebook.activePageId.isEmpty()) before.insert(QStringLiteral("activePageId"), notebook.activePageId);
    if (notebook.exportOptions != NotebookExportOptions{}) {
        before.insert(QStringLiteral("exportOptions"), exportOptionsToJson(notebook.exportOptions));
    }
    before.insert(QStringLiteral("format"), QStringLiteral("dk.insanitysmp.smaxplus.notebook"));
    if (!notebook.latexPreamble.isEmpty()) before.insert(QStringLiteral("latexPreamble"), notebook.latexPreamble);
    QJsonObject after;
    if (!notebook.sliders.items.isEmpty()) {
        QJsonArray items;
        for (const auto &slider : notebook.sliders.items) {
            items.append(QJsonObject::fromVariantMap(slider.toMap()));
        }
        after.insert(QStringLiteral("sliders"), items);
    }
    if (!notebook.sliders.autoRecalculate) after.insert(QStringLiteral("sliderAutoRecalculate"), false);
    after.insert(QStringLiteral("title"), notebook.title);
    after.insert(QStringLiteral("version"), 2);

    QByteArray buffer = "{\n";
    if (!preview.isEmpty()) buffer += "    \"recovery\": " + preview + ",\n";
    auto flush = [&] {
        if (!writeBytes(file, buffer, hash)) return false;
        buffer.resize(0);
        return true;
    };

    const QByteArray beforeJson = QJsonDocument(before).toJson(QJsonDocument::Indented);
    if (beforeJson.size() < 4 || beforeJson.at(0) != '{') {
        if (internalError) *internalError = internalFailure;
        return false;
    }
    QByteArray beforeBody = beforeJson.mid(2, beforeJson.size() - 4);
    if (beforeBody.endsWith('\n')) beforeBody.chop(1);
    buffer += beforeBody;
    buffer += ",\n    \"pages\": ";

    if (notebook.pages.isEmpty()) {
        buffer += "[],\n";
    } else {
        buffer += "[\n";
        for (qsizetype pageIndex = 0; pageIndex < notebook.pages.size(); ++pageIndex) {
            const SerializedPage &page = notebook.pages.at(pageIndex);
            buffer += "        {\n";
            if (page.cells.isEmpty()) {
                buffer += "            \"cells\": [],\n";
            } else {
                buffer += "            \"cells\": [\n";
                for (qsizetype i = 0; i < page.cells.size(); ++i) {
                    const bool isLast = (i + 1 == page.cells.size());
                    if (!appendCellJson(file, buffer, page.cells.at(i), hash, isLast)) return false;
                    if (buffer.size() >= 64 * 1024 && !flush()) return false;
                }
                buffer += "            ],\n";
            }
            buffer += "            \"id\": ";
            appendJsonString(buffer, page.id);
            buffer += ",\n            \"title\": ";
            appendJsonString(buffer, page.title);
            buffer += (pageIndex + 1 < notebook.pages.size()) ? "\n        },\n" : "\n        }\n";
        }
        buffer += "    ],\n";
    }

    const QByteArray afterJson = QJsonDocument(after).toJson(QJsonDocument::Indented);
    if (afterJson.size() < 2 || afterJson.at(0) != '{') {
        if (internalError) *internalError = internalFailure;
        return false;
    }
    buffer += QByteArrayView(afterJson).sliced(2);
    return flush();
}

SerializedNotebook makeSinglePageNotebook(const QString &title,
                                          const QVector<NotebookCell> &cells,
                                          const QString &latexPreamble,
                                          const NotebookExportOptions &exportOptions,
                                          const SliderSettings &sliders)
{
    SerializedNotebook notebook;
    notebook.title = title;
    notebook.latexPreamble = latexPreamble;
    notebook.exportOptions = exportOptions;
    notebook.sliders = sliders;
    notebook.activePageId = QStringLiteral("page-1");
    notebook.pages.append(SerializedPage{QStringLiteral("page-1"), i18n("Page 1"), cells});
    return notebook;
}

} // namespace

QVector<NotebookCell> SerializedNotebook::allCells() const
{
    QVector<NotebookCell> result;
    qsizetype total = 0;
    for (const SerializedPage &page : pages) total += page.cells.size();
    result.reserve(total);
    for (const SerializedPage &page : pages) {
        for (const NotebookCell &cell : page.cells) result.append(cell);
    }
    return result;
}

QByteArray NotebookSerializer::toJson(const SerializedNotebook &notebook)
{
    QBuffer buffer;
    buffer.open(QIODevice::WriteOnly);
    QString internalError;
    return writeNotebook(buffer, notebook, &internalError) ? buffer.data() : QByteArray{};
}

QByteArray NotebookSerializer::toJson(const QString &title,
                                      const QVector<NotebookCell> &cells,
                                      const QString &latexPreamble,
                                      const NotebookExportOptions &exportOptions,
                                      const SliderSettings &sliders)
{
    return toJson(makeSinglePageNotebook(title, cells, latexPreamble, exportOptions, sliders));
}

bool NotebookSerializer::fromJson(const QByteArray &data, SerializedNotebook *out, QString *errorOut)
{
    if (!out) return false;
    JsonStreamReader reader(QByteArrayView(data), nullptr);
    return readNotebookStream(reader, out, errorOut);
}

bool NotebookSerializer::saveToFile(const QString &filePath,
                                    const SerializedNotebook &notebook,
                                    QString *errorOut,
                                    QByteArray *fileHash)
{
    QSaveFile file(filePath);
    if (!file.open(QIODevice::WriteOnly)) {
        if (errorOut) *errorOut = QStringLiteral("Could not open %1 for writing: %2").arg(filePath, file.errorString());
        return false;
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QString internalError;
    if (!writeNotebook(file, notebook, &internalError, fileHash ? &hash : nullptr)) {
        file.cancelWriting();
        if (errorOut) {
            const QString detail = internalError.isEmpty() ? file.errorString() : internalError;
            *errorOut = QStringLiteral("Failed writing notebook to %1: %2").arg(filePath, detail);
        }
        return false;
    }
    if (fileHash && !fileHash->isEmpty()) {
        QFile original(filePath);
        QCryptographicHash current(QCryptographicHash::Sha256);
        if (!original.open(QIODevice::ReadOnly) || !current.addData(&original) || current.result() != *fileHash) {
            if (errorOut) {
                *errorOut = i18n("The original notebook changed or is no longer available. Use Save As to save your work to a different file.");
            }
            return false;
        }
    }
    if (!file.commit()) {
        if (errorOut) *errorOut = QStringLiteral("Failed saving notebook to %1: %2").arg(filePath, file.errorString());
        return false;
    }
    if (fileHash) *fileHash = hash.result();
    return true;
}

bool NotebookSerializer::saveToFile(const QString &filePath,
                                    const QString &title,
                                    const QVector<NotebookCell> &cells,
                                    QString *errorOut,
                                    const QString &latexPreamble,
                                    const NotebookExportOptions &exportOptions,
                                    QByteArray *fileHash,
                                    const SliderSettings &sliders)
{
    return saveToFile(filePath,
                      makeSinglePageNotebook(title, cells, latexPreamble, exportOptions, sliders),
                      errorOut,
                      fileHash);
}

bool NotebookSerializer::saveRecovery(const QString &path, const SerializedNotebook &notebook,
                                      const QString &source, QString *errorOut)
{
    // Keep a small, single-line preview so startup never decodes embedded images.
    const QJsonObject preview{
        {QStringLiteral("title"), notebook.title.left(256)},
        {QStringLiteral("source"), source.left(4096)},
        {QStringLiteral("count"), notebook.allCells().size()},
        {QStringLiteral("pageCount"), notebook.pages.size()},
    };
    QSaveFile file(path);
    QString detail;
    if (!file.open(QIODevice::WriteOnly)
#ifdef Q_OS_UNIX
        || !file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)
#endif
        || !writeNotebook(file, notebook, &detail, nullptr, QJsonDocument(preview).toJson(QJsonDocument::Compact))
        || !file.commit()) {
        if (errorOut) *errorOut = detail.isEmpty() ? file.errorString() : detail;
        return false;
    }
    return true;
}

QVariantMap NotebookSerializer::recoveryPreview(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.readLine(16) != "{\n") return {};
    QByteArray line = file.readLine(32 * 1024).trimmed();
    if (!line.endsWith(',')) return {};
    line.chop(1);
    const auto header = QJsonDocument::fromJson("{" + line + "}").object();
    return header.value(QStringLiteral("recovery")).toObject().toVariantMap();
}

bool NotebookSerializer::loadFromFile(const QString &filePath,
                                      SerializedNotebook *out,
                                      QString *errorOut,
                                      QByteArray *fileHash)
{
    if (!out) return false;
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        if (errorOut) *errorOut = QStringLiteral("Could not open %1: %2").arg(filePath, file.errorString());
        return false;
    }
    if (file.size() > kMaxNotebookFileBytes) {
        if (errorOut) {
            *errorOut = i18n("Notebook file is too large to open (maximum %1 MiB).",
                             kMaxNotebookFileBytes / (1024 * 1024));
        }
        return false;
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    JsonStreamReader reader(&file, fileHash ? &hash : nullptr);
    if (!readNotebookStream(reader, out, errorOut)) {
        if (file.error() != QFileDevice::NoError && errorOut) {
            *errorOut = i18n("Could not read %1: %2", filePath, file.errorString());
        }
        return false;
    }
    if (fileHash) *fileHash = hash.result();
    return true;
}
