#include "NotebookSerializer.h"

#include <KLocalizedString>
#include <QBuffer>
#include <QCryptographicHash>
#include <QFile>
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

QJsonObject plotSpecToJson(const PlotSpec &plot)
{
    QJsonObject p;
    p.insert(QStringLiteral("mode"), plot.mode);
    p.insert(QStringLiteral("expressions"), plot.expressions);
    p.insert(QStringLiteral("title"), plot.title);
    p.insert(QStringLiteral("xLabel"), plot.xLabel);
    p.insert(QStringLiteral("yLabel"), plot.yLabel);
    p.insert(QStringLiteral("zLabel"), plot.zLabel);
    p.insert(QStringLiteral("xMin"), plot.xMin);
    p.insert(QStringLiteral("xMax"), plot.xMax);
    p.insert(QStringLiteral("yMin"), plot.yMin);
    p.insert(QStringLiteral("yMax"), plot.yMax);
    p.insert(QStringLiteral("tMin"), plot.tMin);
    p.insert(QStringLiteral("tMax"), plot.tMax);
    if (!plot.xMinExpr.isEmpty()) p.insert(QStringLiteral("xMinExpr"), plot.xMinExpr);
    if (!plot.xMaxExpr.isEmpty()) p.insert(QStringLiteral("xMaxExpr"), plot.xMaxExpr);
    if (!plot.yMinExpr.isEmpty()) p.insert(QStringLiteral("yMinExpr"), plot.yMinExpr);
    if (!plot.yMaxExpr.isEmpty()) p.insert(QStringLiteral("yMaxExpr"), plot.yMaxExpr);
    if (!plot.tMinExpr.isEmpty()) p.insert(QStringLiteral("tMinExpr"), plot.tMinExpr);
    if (!plot.tMaxExpr.isEmpty()) p.insert(QStringLiteral("tMaxExpr"), plot.tMaxExpr);
    p.insert(QStringLiteral("autoX"), plot.autoX);
    p.insert(QStringLiteral("autoY"), plot.autoY);
    p.insert(QStringLiteral("showGrid"), plot.showGrid);
    p.insert(QStringLiteral("showLegend"), plot.showLegend);
    p.insert(QStringLiteral("samples"), plot.samples);
    p.insert(QStringLiteral("viewRotX"), plot.viewRotX);
    p.insert(QStringLiteral("viewRotZ"), plot.viewRotZ);
    p.insert(QStringLiteral("width"), plot.width);
    p.insert(QStringLiteral("height"), plot.height);
    p.insert(QStringLiteral("style"), plot.style);
    p.insert(QStringLiteral("exportStyle"), plot.exportStyle);
    p.insert(QStringLiteral("rawScript"), plot.rawScript);
    return p;
}

PlotSpec plotSpecFromJson(const QJsonObject &p)
{
    PlotSpec plot;
    plot.mode = p.value(QStringLiteral("mode")).toString(QStringLiteral("plot2d"));
    plot.expressions = p.value(QStringLiteral("expressions")).toString();
    plot.title = p.value(QStringLiteral("title")).toString();
    plot.xLabel = p.value(QStringLiteral("xLabel")).toString(QStringLiteral("x"));
    plot.yLabel = p.value(QStringLiteral("yLabel")).toString(QStringLiteral("y"));
    plot.zLabel = p.value(QStringLiteral("zLabel")).toString(QStringLiteral("z"));
    plot.xMin = p.value(QStringLiteral("xMin")).toDouble(-10.0);
    plot.xMax = p.value(QStringLiteral("xMax")).toDouble(10.0);
    plot.yMin = p.value(QStringLiteral("yMin")).toDouble(-2.0);
    plot.yMax = p.value(QStringLiteral("yMax")).toDouble(2.0);
    plot.tMin = p.value(QStringLiteral("tMin")).toDouble(0.0);
    plot.tMax = p.value(QStringLiteral("tMax")).toDouble(6.28318530718);
    plot.xMinExpr = p.value(QStringLiteral("xMinExpr")).toString().trimmed();
    plot.xMaxExpr = p.value(QStringLiteral("xMaxExpr")).toString().trimmed();
    plot.yMinExpr = p.value(QStringLiteral("yMinExpr")).toString().trimmed();
    plot.yMaxExpr = p.value(QStringLiteral("yMaxExpr")).toString().trimmed();
    plot.tMinExpr = p.value(QStringLiteral("tMinExpr")).toString().trimmed();
    plot.tMaxExpr = p.value(QStringLiteral("tMaxExpr")).toString().trimmed();
    plot.autoX = p.value(QStringLiteral("autoX")).toBool(false);
    plot.autoY = p.value(QStringLiteral("autoY")).toBool(true);
    plot.showGrid = p.value(QStringLiteral("showGrid")).toBool(true);
    plot.showLegend = p.value(QStringLiteral("showLegend")).toBool(true);
    plot.samples = p.value(QStringLiteral("samples")).toInt(1000);
    plot.viewRotX = p.value(QStringLiteral("viewRotX")).toDouble(60.0);
    plot.viewRotZ = p.value(QStringLiteral("viewRotZ")).toDouble(30.0);
    plot.width = p.value(QStringLiteral("width")).toInt(0);
    plot.height = p.value(QStringLiteral("height")).toInt(0);
    const QString style = p.value(QStringLiteral("style")).toString(QStringLiteral("auto"));
    plot.style = (style == QStringLiteral("breeze_light")
                  || style == QStringLiteral("breeze_dark")
                  || style == QStringLiteral("breeze")
                  || style == QStringLiteral("gnuplot"))
                     ? style
                     : QStringLiteral("auto");
    const QString exportStyle = p.value(QStringLiteral("exportStyle")).toString(QStringLiteral("auto"));
    plot.exportStyle = (exportStyle == QStringLiteral("breeze_light")
                        || exportStyle == QStringLiteral("breeze_dark")
                        || exportStyle == QStringLiteral("breeze")
                        || exportStyle == QStringLiteral("gnuplot"))
                           ? exportStyle
                           : QStringLiteral("auto");
    plot.rawScript = p.value(QStringLiteral("rawScript")).toString();
    return plot;
}

QJsonObject imageSpecToJson(const ImageSpec &img, bool streamImage)
{
    QJsonObject o;
    o.insert(QStringLiteral("embedded"), img.embedded);
    if (!img.mimeType.isEmpty()) {
        o.insert(QStringLiteral("mimeType"), img.mimeType);
    }
    if (img.embedded && !img.data.isEmpty()) {
        o.insert(QStringLiteral("dataBase64"), streamImage ? QJsonValue(QJsonValue::Null)
                                                          : QJsonValue(QLatin1StringView(img.data.toBase64())));
    }
    if (!img.filePath.isEmpty()) {
        o.insert(QStringLiteral("filePath"), img.filePath);
    }
    if (!img.caption.isEmpty()) {
        o.insert(QStringLiteral("caption"), img.caption);
    }
    if (img.widthPercent > 0) {
        o.insert(QStringLiteral("widthPercent"), img.widthPercent);
    }
    if (!img.alignment.isEmpty() && img.alignment != QStringLiteral("center")) {
        o.insert(QStringLiteral("alignment"), img.alignment);
    }
    return o;
}

ImageSpec imageSpecFromJson(const QJsonObject &o)
{
    ImageSpec img;
    img.embedded = o.value(QStringLiteral("embedded")).toBool(true);
    img.mimeType = o.value(QStringLiteral("mimeType")).toString();
    if (img.embedded) {
        const QString b64 = o.value(QStringLiteral("dataBase64")).toString();
        if (!b64.isEmpty()) {
            img.data = QByteArray::fromBase64(b64.toLatin1());
        }
    }
    img.filePath = o.value(QStringLiteral("filePath")).toString();
    img.caption = o.value(QStringLiteral("caption")).toString();
    const int wp = o.value(QStringLiteral("widthPercent")).toInt(0);
    img.widthPercent = (wp <= 0) ? 0 : std::clamp(wp, 10, 100);
    const QString align = o.value(QStringLiteral("alignment")).toString(QStringLiteral("center"));
    img.alignment = (align == QStringLiteral("left") || align == QStringLiteral("right"))
                        ? align
                        : QStringLiteral("center");
    return img;
}

QJsonArray stringListToJson(const QStringList &list)
{
    QJsonArray arr;
    for (const QString &s : list) {
        arr.append(s);
    }
    return arr;
}

QStringList stringListFromJson(const QJsonArray &arr)
{
    QStringList out;
    for (const QJsonValue &v : arr) {
        if (v.isString()) {
            out.append(v.toString());
        }
    }
    return out;
}

QJsonObject exportOptionsToJson(const NotebookExportOptions &exportOptions)
{
    QJsonObject expObj;
    expObj.insert(QStringLiteral("math2dAsLatex"), exportOptions.math2dAsLatex);
    expObj.insert(QStringLiteral("pdfCellFrames"), exportOptions.pdfCellFrames);
    expObj.insert(QStringLiteral("texNumberedHeadings"), exportOptions.texNumberedHeadings);
    return expObj;
}

NotebookExportOptions exportOptionsFromJson(const QJsonObject &root)
{
    NotebookExportOptions options;
    if (root.contains(QStringLiteral("exportOptions")) && root.value(QStringLiteral("exportOptions")).isObject()) {
        const QJsonObject expObj = root.value(QStringLiteral("exportOptions")).toObject();
        options.math2dAsLatex = expObj.value(QStringLiteral("math2dAsLatex")).toBool(true);
        options.pdfCellFrames = expObj.value(QStringLiteral("pdfCellFrames")).toBool(false);
        options.texNumberedHeadings = expObj.value(QStringLiteral("texNumberedHeadings")).toBool(true);
    }
    return options;
}

QJsonObject cellToJson(const NotebookCell &c, bool streamImage = false)
{
    QJsonObject obj;
    obj.insert(QStringLiteral("id"), c.id);
    obj.insert(QStringLiteral("type"), typeToJsonString(c.type));
    if (!c.title.isEmpty()) {
        obj.insert(QStringLiteral("title"), c.title);
    }
    obj.insert(QStringLiteral("input"), c.input);
    if (c.outdated) obj.insert(QStringLiteral("outdated"), true);
    if (c.collapsed) {
        obj.insert(QStringLiteral("collapsed"), true);
    }

    if (c.type == CellType::Math) {
        obj.insert(QStringLiteral("executionCount"), c.executionCount);
        obj.insert(QStringLiteral("outputLatex"), c.outputLatex);
        obj.insert(QStringLiteral("outputLinear"), c.outputLinear);
        obj.insert(QStringLiteral("output2D"), c.output2D);
        obj.insert(QStringLiteral("errorMessage"), c.errorMessage);
        obj.insert(QStringLiteral("outputViewMode"), c.outputViewMode);
        if (!c.capturedPlotScript.isEmpty()) {
            obj.insert(QStringLiteral("capturedPlotScript"), c.capturedPlotScript);
            obj.insert(QStringLiteral("capturedPlotConfig"), plotSpecToJson(c.plot));
            if (c.plotCollapsed) {
                obj.insert(QStringLiteral("plotCollapsed"), true);
            }
            if (!c.plotCustomFields.isEmpty()) {
                obj.insert(QStringLiteral("plotCustomFields"), stringListToJson(c.plotCustomFields));
            }
        }
    } else if (c.type == CellType::Plot) {
        obj.insert(QStringLiteral("plot"), plotSpecToJson(c.plot));
        if (c.plotCollapsed) {
            obj.insert(QStringLiteral("plotCollapsed"), true);
        }
        if (!c.boundMathCellId.isEmpty()) {
            obj.insert(QStringLiteral("boundMathCellId"), c.boundMathCellId);
            obj.insert(QStringLiteral("boundAutoUpdate"), c.boundAutoUpdate);
            if (!c.boundPlotScript.isEmpty()) {
                obj.insert(QStringLiteral("boundPlotScript"), c.boundPlotScript);
            }
            if (!c.plotCustomFields.isEmpty()) {
                obj.insert(QStringLiteral("plotCustomFields"), stringListToJson(c.plotCustomFields));
            }
        }
    } else if (c.type == CellType::Image) {
        obj.insert(QStringLiteral("image"), imageSpecToJson(c.image, streamImage));
    } else if (c.type == CellType::Lua) {
        obj.insert(QStringLiteral("executionCount"), c.executionCount);
        obj.insert(QStringLiteral("luaOutput"), c.luaOutput);
        obj.insert(QStringLiteral("luaHasValue"), c.luaHasValue);
        obj.insert(QStringLiteral("errorMessage"), c.errorMessage);
    }
    return obj;
}

void parseCells(const QJsonArray &arr, QVector<NotebookCell> *out)
{
    if (!out) {
        return;
    }
    out->clear();
    out->reserve(std::count_if(arr.cbegin(), arr.cend(), [](const auto &v) { return v.isObject(); }));
    for (const auto &val : arr) {
        if (!val.isObject()) {
            continue;
        }
        const QJsonObject obj = val.toObject();
        NotebookCell &c = out->emplaceBack();
        c.id = obj.value(QStringLiteral("id")).toString();
        if (c.id.isEmpty()) {
            c.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        }
        c.type = typeFromJsonString(obj.value(QStringLiteral("type")).toString());
        c.title = obj.value(QStringLiteral("title")).toString();
        c.input = obj.value(QStringLiteral("input")).toString();
        c.outdated = obj.value(QStringLiteral("outdated")).toBool();
        c.collapsed = obj.value(QStringLiteral("collapsed")).toBool(false);

        if (c.type == CellType::Math) {
            c.executionCount = obj.value(QStringLiteral("executionCount")).toInt(0);
            c.outputLatex = obj.value(QStringLiteral("outputLatex")).toString();
            c.outputLinear = obj.value(QStringLiteral("outputLinear")).toString();
            c.output2D = obj.value(QStringLiteral("output2D")).toString();
            c.errorMessage = obj.value(QStringLiteral("errorMessage")).toString();
            c.outputViewMode = obj.value(QStringLiteral("outputViewMode")).toString(QStringLiteral("math2d"));
            c.capturedPlotScript = obj.value(QStringLiteral("capturedPlotScript")).toString();
            if (obj.contains(QStringLiteral("capturedPlotConfig")) && obj.value(QStringLiteral("capturedPlotConfig")).isObject()) {
                c.plot = plotSpecFromJson(obj.value(QStringLiteral("capturedPlotConfig")).toObject());
            }
            c.plotCollapsed = obj.value(QStringLiteral("plotCollapsed")).toBool(false);
            if (obj.contains(QStringLiteral("plotCustomFields")) && obj.value(QStringLiteral("plotCustomFields")).isArray()) {
                c.plotCustomFields = stringListFromJson(obj.value(QStringLiteral("plotCustomFields")).toArray());
            }
        } else if (c.type == CellType::Plot) {
            c.plot = plotSpecFromJson(obj.value(QStringLiteral("plot")).toObject());
            c.plotCollapsed = obj.value(QStringLiteral("plotCollapsed")).toBool(false);
            c.boundMathCellId = obj.value(QStringLiteral("boundMathCellId")).toString();
            c.boundAutoUpdate = obj.value(QStringLiteral("boundAutoUpdate")).toBool(true);
            c.boundPlotScript = obj.value(QStringLiteral("boundPlotScript")).toString();
            if (obj.contains(QStringLiteral("plotCustomFields")) && obj.value(QStringLiteral("plotCustomFields")).isArray()) {
                c.plotCustomFields = stringListFromJson(obj.value(QStringLiteral("plotCustomFields")).toArray());
            }
        } else if (c.type == CellType::Markdown || c.type == CellType::Latex) {
            c.editing = false;
        } else if (c.type == CellType::Image) {
            c.image = imageSpecFromJson(obj.value(QStringLiteral("image")).toObject());
        } else if (c.type == CellType::Lua) {
            c.executionCount = obj.value(QStringLiteral("executionCount")).toInt(0);
            c.luaOutput = obj.value(QStringLiteral("luaOutput")).toString();
            c.luaHasValue = obj.value(QStringLiteral("luaHasValue")).toBool(false);
            c.errorMessage = obj.value(QStringLiteral("errorMessage")).toString();
        }
    }
}

QByteArray jsonString(const QString &value)
{
    QJsonArray array;
    array.append(value);
    const QByteArray encoded = QJsonDocument(array).toJson(QJsonDocument::Compact);
    return encoded.mid(1, encoded.size() - 2);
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
        if (!writeBytes(file, encoded, hash)) {
            return false;
        }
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
                if (i > runStart) {
                    out.append(data + runStart, i - runStart);
                }
                static constexpr char hex[] = "0123456789abcdef";
                const char ubuf[6] = {'\\', 'u', '0', '0', hex[(ch >> 4) & 0xF], hex[ch & 0xF]};
                out.append(ubuf, 6);
                runStart = i + 1;
            }
            continue;
        }
        if (i > runStart) {
            out.append(data + runStart, i - runStart);
        }
        out.append(esc, 2);
        runStart = i + 1;
    }
    if (len > runStart) {
        out.append(data + runStart, len - runStart);
    }
    out.append('"');
}

void appendJsonDouble(QByteArray &out, double v)
{
    if (!std::isfinite(v)) {
        out.append("null", 4);
        return;
    }
    out.append(QByteArray::number(v, 'g', 16));
}

void appendPlotSpecFields(QByteArray &out, const PlotSpec &plot, const char *indent)
{
    // Alphabetical key order matching QJsonDocument output.
    auto sep = [&](bool &first) {
        if (!first) {
            out.append(",\n", 2);
        }
        first = false;
    };
    auto kvStr = [&](bool &first, const char *key, QStringView val) {
        sep(first);
        out.append(indent);
        out.append('"');
        out.append(key);
        out.append("\": ", 3);
        appendJsonString(out, val);
    };
    auto kvBool = [&](bool &first, const char *key, bool val) {
        sep(first);
        out.append(indent);
        out.append('"');
        out.append(key);
        out.append("\": ", 3);
        out.append(val ? "true" : "false");
    };
    auto kvInt = [&](bool &first, const char *key, int val) {
        sep(first);
        out.append(indent);
        out.append('"');
        out.append(key);
        out.append("\": ", 3);
        out.append(QByteArray::number(val));
    };
    auto kvDbl = [&](bool &first, const char *key, double val) {
        sep(first);
        out.append(indent);
        out.append('"');
        out.append(key);
        out.append("\": ", 3);
        appendJsonDouble(out, val);
    };

    bool first = true;
    kvBool(first, "autoX", plot.autoX);
    kvBool(first, "autoY", plot.autoY);
    kvStr(first, "exportStyle", plot.exportStyle);
    kvStr(first, "expressions", plot.expressions);
    kvInt(first, "height", plot.height);
    kvStr(first, "mode", plot.mode);
    kvStr(first, "rawScript", plot.rawScript);
    kvInt(first, "samples", plot.samples);
    kvBool(first, "showGrid", plot.showGrid);
    kvBool(first, "showLegend", plot.showLegend);
    kvStr(first, "style", plot.style);
    kvDbl(first, "tMax", plot.tMax);
    if (!plot.tMaxExpr.isEmpty()) kvStr(first, "tMaxExpr", plot.tMaxExpr);
    kvDbl(first, "tMin", plot.tMin);
    if (!plot.tMinExpr.isEmpty()) kvStr(first, "tMinExpr", plot.tMinExpr);
    kvStr(first, "title", plot.title);
    kvDbl(first, "viewRotX", plot.viewRotX);
    kvDbl(first, "viewRotZ", plot.viewRotZ);
    kvInt(first, "width", plot.width);
    kvStr(first, "xLabel", plot.xLabel);
    kvDbl(first, "xMax", plot.xMax);
    if (!plot.xMaxExpr.isEmpty()) kvStr(first, "xMaxExpr", plot.xMaxExpr);
    kvDbl(first, "xMin", plot.xMin);
    if (!plot.xMinExpr.isEmpty()) kvStr(first, "xMinExpr", plot.xMinExpr);
    kvStr(first, "yLabel", plot.yLabel);
    kvDbl(first, "yMax", plot.yMax);
    if (!plot.yMaxExpr.isEmpty()) kvStr(first, "yMaxExpr", plot.yMaxExpr);
    kvDbl(first, "yMin", plot.yMin);
    if (!plot.yMinExpr.isEmpty()) kvStr(first, "yMinExpr", plot.yMinExpr);
    kvStr(first, "zLabel", plot.zLabel);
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
        if (i + 1 < list.size()) {
            out.append(',');
        }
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
        if (!writeBytes(file, buffer, hash)) {
            return false;
        }
        buffer.resize(0);
        return true;
    };
    auto startField = [&](bool &first, const char *key) {
        if (!first) {
            buffer.append(",\n", 2);
        }
        first = false;
        buffer.append("                    \"", 21);
        buffer.append(key);
        buffer.append("\": ", 3);
    };
    auto strField = [&](bool &first, const char *key, QStringView val) {
        startField(first, key);
        appendJsonString(buffer, val);
    };
    auto boolField = [&](bool &first, const char *key, bool val) {
        startField(first, key);
        buffer.append(val ? "true" : "false");
    };
    auto intField = [&](bool &first, const char *key, int val) {
        startField(first, key);
        buffer.append(QByteArray::number(val));
    };

    buffer.append("                {\n", 18);
    bool first = true;
    if (c.type == CellType::Plot) {
        if (!c.boundMathCellId.isEmpty()) {
            boolField(first, "boundAutoUpdate", c.boundAutoUpdate);
            strField(first, "boundMathCellId", c.boundMathCellId);
            if (!c.boundPlotScript.isEmpty()) {
                strField(first, "boundPlotScript", c.boundPlotScript);
            }
        }
        if (c.collapsed) {
            boolField(first, "collapsed", true);
        }
        strField(first, "id", c.id);
        strField(first, "input", c.input);
        if (c.outdated) {
            boolField(first, "outdated", true);
        }
        startField(first, "plot");
        buffer.append("{\n", 2);
        appendPlotSpecFields(buffer, c.plot, "                        ");
        buffer.append("                    }", 21);
        if (c.plotCollapsed) {
            boolField(first, "plotCollapsed", true);
        }
        if (!c.boundMathCellId.isEmpty() && !c.plotCustomFields.isEmpty()) {
            startField(first, "plotCustomFields");
            appendStringListJson(buffer, c.plotCustomFields, "                        ", "                    ");
        }
        if (!c.title.isEmpty()) {
            strField(first, "title", c.title);
        }
        strField(first, "type", u"plot");
    } else if (c.type == CellType::Math) {
        if (!c.capturedPlotScript.isEmpty()) {
            startField(first, "capturedPlotConfig");
            buffer.append("{\n", 2);
            appendPlotSpecFields(buffer, c.plot, "                        ");
            buffer.append("                    }", 21);
            strField(first, "capturedPlotScript", c.capturedPlotScript);
        }
        if (c.collapsed) {
            boolField(first, "collapsed", true);
        }
        strField(first, "errorMessage", c.errorMessage);
        intField(first, "executionCount", c.executionCount);
        strField(first, "id", c.id);
        strField(first, "input", c.input);
        if (c.outdated) {
            boolField(first, "outdated", true);
        }
        strField(first, "output2D", c.output2D);
        strField(first, "outputLatex", c.outputLatex);
        strField(first, "outputLinear", c.outputLinear);
        strField(first, "outputViewMode", c.outputViewMode);
        if (!c.capturedPlotScript.isEmpty()) {
            if (c.plotCollapsed) {
                boolField(first, "plotCollapsed", true);
            }
            if (!c.plotCustomFields.isEmpty()) {
                startField(first, "plotCustomFields");
                appendStringListJson(buffer, c.plotCustomFields, "                        ", "                    ");
            }
        }
        if (!c.title.isEmpty()) {
            strField(first, "title", c.title);
        }
        strField(first, "type", u"math");
    } else if (c.type == CellType::Image) {
        if (c.collapsed) {
            boolField(first, "collapsed", true);
        }
        strField(first, "id", c.id);
        startField(first, "image");
        buffer.append("{\n", 2);
        bool imgFirst = true;
        auto imgSep = [&]() {
            if (!imgFirst) {
                buffer.append(",\n", 2);
            }
            imgFirst = false;
        };
        if (!c.image.alignment.isEmpty() && c.image.alignment != QLatin1StringView("center")) {
            imgSep();
            buffer.append("                        \"alignment\": ");
            appendJsonString(buffer, c.image.alignment);
        }
        if (!c.image.caption.isEmpty()) {
            imgSep();
            buffer.append("                        \"caption\": ");
            appendJsonString(buffer, c.image.caption);
        }
        if (c.image.embedded && !c.image.data.isEmpty()) {
            imgSep();
            buffer.append("                        \"dataBase64\": \"");
            if (!flush() || !writeBase64(file, c.image.data, hash)) {
                return false;
            }
            buffer.append('"');
        }
        imgSep();
        buffer.append("                        \"embedded\": ");
        buffer.append(c.image.embedded ? "true" : "false");
        if (!c.image.filePath.isEmpty()) {
            imgSep();
            buffer.append("                        \"filePath\": ");
            appendJsonString(buffer, c.image.filePath);
        }
        if (!c.image.mimeType.isEmpty()) {
            imgSep();
            buffer.append("                        \"mimeType\": ");
            appendJsonString(buffer, c.image.mimeType);
        }
        if (c.image.widthPercent > 0) {
            imgSep();
            buffer.append("                        \"widthPercent\": ");
            buffer.append(QByteArray::number(c.image.widthPercent));
        }
        buffer.append("\n                    }", 22);
        strField(first, "input", c.input);
        if (c.outdated) {
            boolField(first, "outdated", true);
        }
        if (!c.title.isEmpty()) {
            strField(first, "title", c.title);
        }
        strField(first, "type", u"image");
    } else if (c.type == CellType::Lua) {
        if (c.collapsed) {
            boolField(first, "collapsed", true);
        }
        strField(first, "errorMessage", c.errorMessage);
        intField(first, "executionCount", c.executionCount);
        strField(first, "id", c.id);
        strField(first, "input", c.input);
        boolField(first, "luaHasValue", c.luaHasValue);
        strField(first, "luaOutput", c.luaOutput);
        if (c.outdated) {
            boolField(first, "outdated", true);
        }
        if (!c.title.isEmpty()) {
            strField(first, "title", c.title);
        }
        strField(first, "type", u"lua");
    } else {
        if (c.collapsed) {
            boolField(first, "collapsed", true);
        }
        strField(first, "id", c.id);
        strField(first, "input", c.input);
        if (c.outdated) {
            boolField(first, "outdated", true);
        }
        if (!c.title.isEmpty()) {
            strField(first, "title", c.title);
        }
        strField(first, "type", typeToJsonString(c.type));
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
        if (m_hash && !m_memData.isEmpty()) {
            m_hash->addData(m_memData);
        }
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
        if (m_error.isEmpty()) {
            m_error = msg;
        }
        return false;
    }

    bool skipWs()
    {
        for (;;) {
            const int c = peek();
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                advance();
                continue;
            }
            return true;
        }
    }

    int peek()
    {
        if (m_pos < m_len) {
            return static_cast<unsigned char>(m_curPtr[m_pos]);
        }
        if (!m_device) {
            if (!m_memLoaded) {
                m_memLoaded = true;
                m_curPtr = m_memData.constData();
                m_pos = 0;
                m_len = m_memData.size();
                if (m_len > 0) {
                    return static_cast<unsigned char>(m_curPtr[0]);
                }
            }
            return -1;
        }
        const qint64 n = m_device->read(m_buf.data(), m_buf.size());
        if (n < 0) {
            setError(m_device->errorString());
            return -1;
        }
        if (n == 0) {
            return -1;
        }
        if (m_hash) {
            m_hash->addData(QByteArrayView(m_buf.constData(), n));
        }
        m_curPtr = m_buf.constData();
        m_pos = 0;
        m_len = static_cast<qsizetype>(n);
        return static_cast<unsigned char>(m_curPtr[0]);
    }

    int next()
    {
        const int c = peek();
        if (c >= 0) {
            ++m_pos;
        }
        return c;
    }

    void advance() noexcept
    {
        if (m_pos < m_len) {
            ++m_pos;
        }
    }

    bool expectChar(char expected)
    {
        skipWs();
        if (next() != static_cast<unsigned char>(expected)) {
            return setError(QStringLiteral("Expected '%1'").arg(QLatin1Char(expected)));
        }
        return true;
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
        if (next() != '"') {
            return setError(QStringLiteral("Expected string"));
        }
        for (;;) {
            if (m_pos < m_len) {
                const char *start = m_curPtr + m_pos;
                const qsizetype avail = m_len - m_pos;
                qsizetype i = 0;
                for (; i < avail; ++i) {
                    const auto ch = static_cast<unsigned char>(start[i]);
                    if (ch == '"' || ch == '\\' || ch < 0x20) {
                        break;
                    }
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
                    if (ch < 0x20) {
                        return setError(QStringLiteral("Unescaped control character in string"));
                    }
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
                            if (next() != '\\' || next() != 'u') {
                                return setError(QStringLiteral("Missing low surrogate"));
                            }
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
            } else {
                if (peek() < 0) {
                    return setError(QStringLiteral("Unterminated string"));
                }
            }
        }
    }

    bool readString(QString *out)
    {
        if (!readStringUtf8(m_scratch)) {
            return false;
        }
        if (out) {
            *out = QString::fromUtf8(m_scratch);
        }
        return true;
    }

    bool readBase64String(QByteArray *out)
    {
        skipWs();
        if (next() != '"') {
            return setError(QStringLiteral("Expected base64 string"));
        }
        if (out) {
            out->clear();
        }
        QByteArray chunk;
        chunk.reserve(4096);
        auto flushChunk = [&](bool finalChunk) {
            if (!out || chunk.isEmpty()) {
                return;
            }
            if (finalChunk) {
                out->append(QByteArray::fromBase64(chunk));
                chunk.resize(0);
            } else {
                const qsizetype usable = (chunk.size() / 4) * 4;
                if (usable > 0) {
                    out->append(QByteArray::fromBase64(QByteArray::fromRawData(chunk.constData(), usable)));
                    const qsizetype rem = chunk.size() - usable;
                    if (rem > 0) {
                        std::memmove(chunk.data(), chunk.constData() + usable, static_cast<size_t>(rem));
                    }
                    chunk.resize(rem);
                }
            }
        };
        for (;;) {
            const int c = next();
            if (c < 0) {
                return setError(QStringLiteral("Unterminated base64 string"));
            }
            if (c == '"') {
                flushChunk(true);
                return true;
            }
            if (c == '\\') {
                const int esc = next();
                if (esc == '/' || esc == '\\' || esc == '"') {
                    chunk.append(static_cast<char>(esc));
                } else if (esc == 'n' || esc == 'r' || esc == 't') {
                    continue;
                } else {
                    return setError(QStringLiteral("Invalid escape in base64 string"));
                }
            } else if (c == ' ' || c == '\n' || c == '\r' || c == '\t') {
                continue;
            } else if (c < 0x20) {
                return setError(QStringLiteral("Control character in base64 string"));
            } else {
                chunk.append(static_cast<char>(c));
            }
            if (chunk.size() >= 4096) {
                flushChunk(false);
            }
        }
    }

    bool readNumberRaw(QByteArray &out)
    {
        out.resize(0);
        skipWs();
        if (peek() == '-') {
            out.append(static_cast<char>(next()));
        }
        int c = peek();
        if (c == '0') {
            out.append(static_cast<char>(next()));
        } else if (c >= '1' && c <= '9') {
            do {
                out.append(static_cast<char>(next()));
                c = peek();
            } while (c >= '0' && c <= '9');
        } else {
            return setError(QStringLiteral("Invalid number"));
        }
        if (peek() == '.') {
            out.append(static_cast<char>(next()));
            c = peek();
            if (c < '0' || c > '9') return setError(QStringLiteral("Invalid fraction"));
            do {
                out.append(static_cast<char>(next()));
                c = peek();
            } while (c >= '0' && c <= '9');
        }
        c = peek();
        if (c == 'e' || c == 'E') {
            out.append(static_cast<char>(next()));
            c = peek();
            if (c == '+' || c == '-') {
                out.append(static_cast<char>(next()));
                c = peek();
            }
            if (c < '0' || c > '9') return setError(QStringLiteral("Invalid exponent"));
            do {
                out.append(static_cast<char>(next()));
                c = peek();
            } while (c >= '0' && c <= '9');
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
        if (peek() == '"') {
            return readString(out);
        }
        if (!skipValue(0)) return false;
        if (out) *out = fallback;
        return true;
    }

    bool skipValue(int depth)
    {
        if (depth > kMaxNestingDepth) {
            return setError(QStringLiteral("JSON nesting depth exceeded"));
        }
        skipWs();
        const int c = peek();
        if (c < 0) {
            return setError(QStringLiteral("Unexpected end of JSON"));
        }
        if (c == '"') {
            return readStringUtf8(m_scratch);
        }
        if (c == '{') {
            advance();
            skipWs();
            if (peek() == '}') {
                advance();
                return true;
            }
            for (;;) {
                if (!readStringUtf8(m_scratch)) return false;
                if (!expectChar(':')) return false;
                if (!skipValue(depth + 1)) return false;
                skipWs();
                const int sep = next();
                if (sep == '}') return true;
                if (sep != ',') return setError(QStringLiteral("Expected ',' or '}'"));
            }
        }
        if (c == '[') {
            advance();
            skipWs();
            if (peek() == ']') {
                advance();
                return true;
            }
            for (;;) {
                if (!skipValue(depth + 1)) return false;
                skipWs();
                const int sep = next();
                if (sep == ']') return true;
                if (sep != ',') return setError(QStringLiteral("Expected ',' or ']'"));
            }
        }
        if (c == 't') return readLiteral("true");
        if (c == 'f') return readLiteral("false");
        if (c == 'n') return readLiteral("null");
        if (c == '-' || (c >= '0' && c <= '9')) return readNumberRaw(m_scratch);
        return setError(QStringLiteral("Unexpected token in JSON"));
    }

    bool ensureEof()
    {
        skipWs();
        if (peek() >= 0) {
            return setError(QStringLiteral("Unexpected trailing characters in JSON"));
        }
        return !hasError();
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
    r.skipWs();
    if (r.peek() != '[') {
        return r.skipValue(0);
    }
    r.advance();
    if (out) out->clear();
    r.skipWs();
    if (r.peek() == ']') {
        r.advance();
        return true;
    }
    for (;;) {
        r.skipWs();
        if (r.peek() == '"') {
            QString item;
            if (!r.readString(&item)) return false;
            if (out) out->append(std::move(item));
        } else {
            if (!r.skipValue(1)) return false;
        }
        r.skipWs();
        const int sep = r.next();
        if (sep == ']') return true;
        if (sep != ',') return r.setError(QStringLiteral("Expected ',' or ']'"));
    }
}

bool readPlotSpecStream(JsonStreamReader &r, PlotSpec *out)
{
    r.skipWs();
    if (r.peek() != '{') {
        return r.skipValue(0);
    }
    r.advance();
    PlotSpec plot;
    r.skipWs();
    if (r.peek() == '}') {
        r.advance();
        if (out) *out = std::move(plot);
        return true;
    }
    QByteArray key;
    for (;;) {
        if (!r.readStringUtf8(key) || !r.expectChar(':')) return false;
        if (key == "mode") { if (!r.readOptionalString(QStringLiteral("plot2d"), &plot.mode)) return false; }
        else if (key == "expressions") { if (!r.readOptionalString({}, &plot.expressions)) return false; }
        else if (key == "title") { if (!r.readOptionalString({}, &plot.title)) return false; }
        else if (key == "xLabel") { if (!r.readOptionalString(QStringLiteral("x"), &plot.xLabel)) return false; }
        else if (key == "yLabel") { if (!r.readOptionalString(QStringLiteral("y"), &plot.yLabel)) return false; }
        else if (key == "zLabel") { if (!r.readOptionalString(QStringLiteral("z"), &plot.zLabel)) return false; }
        else if (key == "xMin") { if (!r.readDouble(-10.0, &plot.xMin)) return false; }
        else if (key == "xMax") { if (!r.readDouble(10.0, &plot.xMax)) return false; }
        else if (key == "yMin") { if (!r.readDouble(-2.0, &plot.yMin)) return false; }
        else if (key == "yMax") { if (!r.readDouble(2.0, &plot.yMax)) return false; }
        else if (key == "tMin") { if (!r.readDouble(0.0, &plot.tMin)) return false; }
        else if (key == "tMax") { if (!r.readDouble(6.28318530718, &plot.tMax)) return false; }
        else if (key == "xMinExpr") { if (!r.readOptionalString({}, &plot.xMinExpr)) return false; plot.xMinExpr = plot.xMinExpr.trimmed(); }
        else if (key == "xMaxExpr") { if (!r.readOptionalString({}, &plot.xMaxExpr)) return false; plot.xMaxExpr = plot.xMaxExpr.trimmed(); }
        else if (key == "yMinExpr") { if (!r.readOptionalString({}, &plot.yMinExpr)) return false; plot.yMinExpr = plot.yMinExpr.trimmed(); }
        else if (key == "yMaxExpr") { if (!r.readOptionalString({}, &plot.yMaxExpr)) return false; plot.yMaxExpr = plot.yMaxExpr.trimmed(); }
        else if (key == "tMinExpr") { if (!r.readOptionalString({}, &plot.tMinExpr)) return false; plot.tMinExpr = plot.tMinExpr.trimmed(); }
        else if (key == "tMaxExpr") { if (!r.readOptionalString({}, &plot.tMaxExpr)) return false; plot.tMaxExpr = plot.tMaxExpr.trimmed(); }
        else if (key == "autoX") { if (!r.readBool(false, &plot.autoX)) return false; }
        else if (key == "autoY") { if (!r.readBool(true, &plot.autoY)) return false; }
        else if (key == "showGrid") { if (!r.readBool(true, &plot.showGrid)) return false; }
        else if (key == "showLegend") { if (!r.readBool(true, &plot.showLegend)) return false; }
        else if (key == "samples") { if (!r.readInt(1000, &plot.samples)) return false; }
        else if (key == "viewRotX") { if (!r.readDouble(60.0, &plot.viewRotX)) return false; }
        else if (key == "viewRotZ") { if (!r.readDouble(30.0, &plot.viewRotZ)) return false; }
        else if (key == "width") { if (!r.readInt(0, &plot.width)) return false; }
        else if (key == "height") { if (!r.readInt(0, &plot.height)) return false; }
        else if (key == "style") {
            QString style;
            if (!r.readOptionalString(QStringLiteral("auto"), &style)) return false;
            plot.style = (style == QStringLiteral("breeze_light")
                          || style == QStringLiteral("breeze_dark")
                          || style == QStringLiteral("breeze")
                          || style == QStringLiteral("gnuplot"))
                             ? style
                             : QStringLiteral("auto");
        } else if (key == "exportStyle") {
            QString exportStyle;
            if (!r.readOptionalString(QStringLiteral("auto"), &exportStyle)) return false;
            plot.exportStyle = (exportStyle == QStringLiteral("breeze_light")
                                || exportStyle == QStringLiteral("breeze_dark")
                                || exportStyle == QStringLiteral("breeze")
                                || exportStyle == QStringLiteral("gnuplot"))
                                   ? exportStyle
                                   : QStringLiteral("auto");
        } else if (key == "rawScript") {
            if (!r.readOptionalString({}, &plot.rawScript)) return false;
        } else {
            if (!r.skipValue(1)) return false;
        }

        r.skipWs();
        const int sep = r.next();
        if (sep == '}') break;
        if (sep != ',') return r.setError(QStringLiteral("Expected ',' or '}'"));
    }
    if (out) *out = std::move(plot);
    return true;
}

bool readImageSpecStream(JsonStreamReader &r, ImageSpec *out)
{
    r.skipWs();
    if (r.peek() != '{') {
        return r.skipValue(0);
    }
    r.advance();
    ImageSpec img;
    r.skipWs();
    if (r.peek() == '}') {
        r.advance();
        if (out) *out = std::move(img);
        return true;
    }
    QByteArray key;
    for (;;) {
        if (!r.readStringUtf8(key) || !r.expectChar(':')) return false;
        if (key == "embedded") { if (!r.readBool(true, &img.embedded)) return false; }
        else if (key == "mimeType") { if (!r.readOptionalString({}, &img.mimeType)) return false; }
        else if (key == "dataBase64") {
            r.skipWs();
            if (r.peek() == '"') {
                if (!r.readBase64String(&img.data)) return false;
            } else {
                if (!r.skipValue(1)) return false;
            }
        } else if (key == "filePath") { if (!r.readOptionalString({}, &img.filePath)) return false; }
        else if (key == "caption") { if (!r.readOptionalString({}, &img.caption)) return false; }
        else if (key == "widthPercent") {
            int wp = 0;
            if (!r.readInt(0, &wp)) return false;
            img.widthPercent = (wp <= 0) ? 0 : std::clamp(wp, 10, 100);
        } else if (key == "alignment") {
            QString align;
            if (!r.readOptionalString(QStringLiteral("center"), &align)) return false;
            img.alignment = (align == QStringLiteral("left") || align == QStringLiteral("right"))
                                ? align
                                : QStringLiteral("center");
        } else {
            if (!r.skipValue(1)) return false;
        }
        r.skipWs();
        const int sep = r.next();
        if (sep == '}') break;
        if (sep != ',') return r.setError(QStringLiteral("Expected ',' or '}'"));
    }
    if (!img.embedded) {
        img.data.clear();
    }
    if (out) *out = std::move(img);
    return true;
}

bool readExportOptionsStream(JsonStreamReader &r, NotebookExportOptions *out)
{
    r.skipWs();
    if (r.peek() != '{') {
        return r.skipValue(0);
    }
    r.advance();
    NotebookExportOptions opts;
    r.skipWs();
    if (r.peek() == '}') {
        r.advance();
        if (out) *out = opts;
        return true;
    }
    QByteArray key;
    for (;;) {
        if (!r.readStringUtf8(key) || !r.expectChar(':')) return false;
        if (key == "math2dAsLatex") { if (!r.readBool(true, &opts.math2dAsLatex)) return false; }
        else if (key == "pdfCellFrames") { if (!r.readBool(false, &opts.pdfCellFrames)) return false; }
        else if (key == "texNumberedHeadings") { if (!r.readBool(true, &opts.texNumberedHeadings)) return false; }
        else { if (!r.skipValue(1)) return false; }
        r.skipWs();
        const int sep = r.next();
        if (sep == '}') break;
        if (sep != ',') return r.setError(QStringLiteral("Expected ',' or '}'"));
    }
    if (out) *out = opts;
    return true;
}

bool readSlidersStream(JsonStreamReader &r, SliderSettings *out)
{
    r.skipWs();
    if (r.peek() != '[') {
        return r.skipValue(0);
    }
    r.advance();
    r.skipWs();
    if (r.peek() == ']') {
        r.advance();
        return true;
    }
    QByteArray key;
    for (;;) {
        r.skipWs();
        if (r.peek() == '{') {
            r.advance();
            QString name;
            double minimum = qQNaN();
            double maximum = qQNaN();
            double step = 0.0;
            double value = qQNaN();
            int speed = 10;
            r.skipWs();
            if (r.peek() != '}') {
                for (;;) {
                    if (!r.readStringUtf8(key) || !r.expectChar(':')) return false;
                    if (key == "name") { if (!r.readOptionalString({}, &name)) return false; }
                    else if (key == "minimum") { if (!r.readDouble(qQNaN(), &minimum)) return false; }
                    else if (key == "maximum") { if (!r.readDouble(qQNaN(), &maximum)) return false; }
                    else if (key == "step") { if (!r.readDouble(0.0, &step)) return false; }
                    else if (key == "value") { if (!r.readDouble(qQNaN(), &value)) return false; }
                    else if (key == "speed") { if (!r.readInt(10, &speed)) return false; }
                    else { if (!r.skipValue(2)) return false; }
                    r.skipWs();
                    const int sep = r.next();
                    if (sep == '}') break;
                    if (sep != ',') return r.setError(QStringLiteral("Expected ',' or '}'"));
                }
            } else {
                r.advance();
            }
            if (out) {
                out->configure({name, minimum, maximum, step, value, speed});
            }
        } else {
            if (!r.skipValue(1)) return false;
        }
        r.skipWs();
        const int sep = r.next();
        if (sep == ']') return true;
        if (sep != ',') return r.setError(QStringLiteral("Expected ',' or ']'"));
    }
}

bool readCellsArrayStream(JsonStreamReader &r, QVector<NotebookCell> *out)
{
    r.skipWs();
    if (r.peek() != '[') {
        return false;
    }
    r.advance();
    if (out) out->clear();
    r.skipWs();
    if (r.peek() == ']') {
        r.advance();
        return true;
    }
    QByteArray key;
    for (;;) {
        r.skipWs();
        if (r.peek() == '{') {
            r.advance();
            NotebookCell c;
            c.outputViewMode = QStringLiteral("math2d");
            c.boundAutoUpdate = true;
            PlotSpec capturedPlotConfig;
            bool hasCapturedPlotConfig = false;
            PlotSpec plotSpec;
            bool hasPlotSpec = false;
            QStringList plotCustomFields;
            ImageSpec imageSpec;
            bool hasImageSpec = false;
            int executionCount = 0;
            QString outputLatex;
            QString outputLinear;
            QString output2D;
            QString errorMessage;
            QString luaOutput;
            bool luaHasValue = false;
            bool plotCollapsed = false;
            QString boundMathCellId;
            bool boundAutoUpdate = true;
            QString boundPlotScript;

            r.skipWs();
            if (r.peek() != '}') {
                for (;;) {
                    if (!r.readStringUtf8(key) || !r.expectChar(':')) return false;
                    if (key == "id") { if (!r.readOptionalString({}, &c.id)) return false; }
                    else if (key == "type") {
                        QString t;
                        if (!r.readOptionalString({}, &t)) return false;
                        c.type = typeFromJsonString(t);
                    }
                    else if (key == "title") { if (!r.readOptionalString({}, &c.title)) return false; }
                    else if (key == "input") { if (!r.readOptionalString({}, &c.input)) return false; }
                    else if (key == "outdated") { if (!r.readBool(false, &c.outdated)) return false; }
                    else if (key == "collapsed") { if (!r.readBool(false, &c.collapsed)) return false; }
                    else if (key == "executionCount") { if (!r.readInt(0, &executionCount)) return false; }
                    else if (key == "outputLatex") { if (!r.readOptionalString({}, &outputLatex)) return false; }
                    else if (key == "outputLinear") { if (!r.readOptionalString({}, &outputLinear)) return false; }
                    else if (key == "output2D") { if (!r.readOptionalString({}, &output2D)) return false; }
                    else if (key == "errorMessage") { if (!r.readOptionalString({}, &errorMessage)) return false; }
                    else if (key == "outputViewMode") { if (!r.readOptionalString(QStringLiteral("math2d"), &c.outputViewMode)) return false; }
                    else if (key == "capturedPlotScript") { if (!r.readOptionalString({}, &c.capturedPlotScript)) return false; }
                    else if (key == "capturedPlotConfig") {
                        r.skipWs();
                        if (r.peek() == '{') {
                            if (!readPlotSpecStream(r, &capturedPlotConfig)) return false;
                            hasCapturedPlotConfig = true;
                        } else if (!r.skipValue(1)) return false;
                    }
                    else if (key == "plot") {
                        r.skipWs();
                        if (r.peek() == '{') {
                            if (!readPlotSpecStream(r, &plotSpec)) return false;
                            hasPlotSpec = true;
                        } else if (!r.skipValue(1)) return false;
                    }
                    else if (key == "plotCollapsed") { if (!r.readBool(false, &plotCollapsed)) return false; }
                    else if (key == "plotCustomFields") {
                        r.skipWs();
                        if (r.peek() == '[') {
                            if (!readStringListStream(r, &plotCustomFields)) return false;
                        } else if (!r.skipValue(1)) return false;
                    }
                    else if (key == "boundMathCellId") { if (!r.readOptionalString({}, &boundMathCellId)) return false; }
                    else if (key == "boundAutoUpdate") { if (!r.readBool(true, &boundAutoUpdate)) return false; }
                    else if (key == "boundPlotScript") { if (!r.readOptionalString({}, &boundPlotScript)) return false; }
                    else if (key == "image") {
                        r.skipWs();
                        if (r.peek() == '{') {
                            if (!readImageSpecStream(r, &imageSpec)) return false;
                            hasImageSpec = true;
                        } else if (!r.skipValue(1)) return false;
                    }
                    else if (key == "luaOutput") { if (!r.readOptionalString({}, &luaOutput)) return false; }
                    else if (key == "luaHasValue") { if (!r.readBool(false, &luaHasValue)) return false; }
                    else { if (!r.skipValue(1)) return false; }

                    r.skipWs();
                    const int sep = r.next();
                    if (sep == '}') break;
                    if (sep != ',') return r.setError(QStringLiteral("Expected ',' or '}'"));
                }
            } else {
                r.advance();
            }

            if (c.id.isEmpty()) {
                c.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            }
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
        } else {
            if (!r.skipValue(1)) return false;
        }
        r.skipWs();
        const int sep = r.next();
        if (sep == ']') return true;
        if (sep != ',') return r.setError(QStringLiteral("Expected ',' or ']'"));
    }
}

bool readNotebookStream(JsonStreamReader &r, SerializedNotebook *out, QString *errorOut)
{
    auto failParse = [&]() {
        if (errorOut) {
            *errorOut = i18n("Could not read notebook file: %1", r.errorString());
        }
        return false;
    };

    r.skipWs();
    if (r.peek() < 0) {
        r.setError(QStringLiteral("Unexpected end of JSON"));
        return failParse();
    }
    if (r.peek() != '{') {
        if (!r.skipValue(0)) return failParse();
        if (!r.ensureEof()) return failParse();
        if (errorOut) {
            *errorOut = QStringLiteral("Invalid notebook file: root JSON value must be an object.");
        }
        return false;
    }
    r.advance();

    QString title = i18n("Untitled Notebook");
    QString latexPreamble;
    SliderSettings sliders;
    sliders.autoRecalculate = true;
    NotebookExportOptions exportOptions;
    QString requestedActiveId;
    bool hasPagesKey = false;
    bool pagesIsArray = false;
    bool pagesValid = true;
    QVector<SerializedPage> pages;
    bool hasCellsKey = false;
    bool cellsIsArray = false;
    QVector<NotebookCell> legacyCells;

    r.skipWs();
    if (r.peek() != '}') {
        QByteArray key;
        for (;;) {
            if (!r.readStringUtf8(key) || !r.expectChar(':')) return failParse();
            if (key == "title") { if (!r.readOptionalString(i18n("Untitled Notebook"), &title)) return failParse(); }
            else if (key == "latexPreamble") { if (!r.readOptionalString({}, &latexPreamble)) return failParse(); }
            else if (key == "sliderAutoRecalculate") { if (!r.readBool(true, &sliders.autoRecalculate)) return failParse(); }
            else if (key == "sliders") { if (!readSlidersStream(r, &sliders)) return failParse(); }
            else if (key == "exportOptions") { if (!readExportOptionsStream(r, &exportOptions)) return failParse(); }
            else if (key == "activePageId") { if (!r.readOptionalString({}, &requestedActiveId)) return failParse(); }
            else if (key == "pages") {
                hasPagesKey = true;
                r.skipWs();
                if (r.peek() != '[') {
                    pagesIsArray = false;
                    if (!r.skipValue(1)) return failParse();
                } else {
                    pagesIsArray = true;
                    r.advance();
                    QSet<QString> seenIds;
                    r.skipWs();
                    if (r.peek() != ']') {
                        QByteArray pkey;
                        for (;;) {
                            r.skipWs();
                            if (r.peek() == '{') {
                                r.advance();
                                SerializedPage page;
                                bool pageHasCellsArray = false;
                                r.skipWs();
                                if (r.peek() != '}') {
                                    for (;;) {
                                        if (!r.readStringUtf8(pkey) || !r.expectChar(':')) return failParse();
                                        if (pkey == "id") { if (!r.readOptionalString({}, &page.id)) return failParse(); page.id = page.id.trimmed(); }
                                        else if (pkey == "title") { if (!r.readOptionalString({}, &page.title)) return failParse(); page.title = page.title.trimmed(); }
                                        else if (pkey == "cells") {
                                            r.skipWs();
                                            if (r.peek() == '[') {
                                                pageHasCellsArray = true;
                                                if (!readCellsArrayStream(r, &page.cells)) return failParse();
                                            } else {
                                                if (!r.skipValue(2)) return failParse();
                                            }
                                        } else {
                                            if (!r.skipValue(2)) return failParse();
                                        }
                                        r.skipWs();
                                        const int psep = r.next();
                                        if (psep == '}') break;
                                        if (psep != ',') {
                                            r.setError(QStringLiteral("Expected ',' or '}'"));
                                            return failParse();
                                        }
                                    }
                                } else {
                                    r.advance();
                                }
                                if (!pageHasCellsArray) {
                                    pagesValid = false;
                                }
                                if (page.id.isEmpty() || seenIds.contains(page.id)) {
                                    page.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
                                }
                                seenIds.insert(page.id);
                                if (page.title.isEmpty()) {
                                    page.title = i18n("Page %1", pages.size() + 1);
                                }
                                pages.append(std::move(page));
                            } else {
                                if (!r.skipValue(1)) return failParse();
                            }
                            r.skipWs();
                            const int sep = r.next();
                            if (sep == ']') break;
                            if (sep != ',') {
                                r.setError(QStringLiteral("Expected ',' or ']'"));
                                return failParse();
                            }
                        }
                    } else {
                        r.advance();
                    }
                }
            } else if (key == "cells") {
                hasCellsKey = true;
                r.skipWs();
                if (r.peek() != '[') {
                    cellsIsArray = false;
                    if (!r.skipValue(1)) return failParse();
                } else {
                    cellsIsArray = true;
                    if (!readCellsArrayStream(r, &legacyCells)) return failParse();
                }
            } else {
                if (!r.skipValue(1)) return failParse();
            }

            r.skipWs();
            const int sep = r.next();
            if (sep == '}') break;
            if (sep != ',') {
                r.setError(QStringLiteral("Expected ',' or '}'"));
                return failParse();
            }
        }
    } else {
        r.advance();
    }

    if (!r.ensureEof()) return failParse();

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
        if (out->pages.isEmpty()) {
            SerializedPage page;
            page.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            page.title = i18n("Page 1");
            out->pages.append(std::move(page));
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
        SerializedPage page;
        page.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        page.title = i18n("Page 1");
        page.cells = std::move(legacyCells);
        out->activePageId = page.id;
        out->pages.append(std::move(page));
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
    if (!notebook.activePageId.isEmpty()) {
        before.insert(QStringLiteral("activePageId"), notebook.activePageId);
    }
    if (notebook.exportOptions != NotebookExportOptions{}) {
        before.insert(QStringLiteral("exportOptions"), exportOptionsToJson(notebook.exportOptions));
    }
    before.insert(QStringLiteral("format"), QStringLiteral("dk.insanitysmp.smaxplus.notebook"));
    if (!notebook.latexPreamble.isEmpty()) {
        before.insert(QStringLiteral("latexPreamble"), notebook.latexPreamble);
    }
    QJsonObject after;
    if (!notebook.sliders.items.isEmpty()) {
        QJsonArray items;
        for (const auto &slider : notebook.sliders.items) {
            items.append(QJsonObject::fromVariantMap(slider.toMap()));
        }
        after.insert(QStringLiteral("sliders"), items);
    }
    if (!notebook.sliders.autoRecalculate) {
        after.insert(QStringLiteral("sliderAutoRecalculate"), false);
    }
    after.insert(QStringLiteral("title"), notebook.title);
    after.insert(QStringLiteral("version"), 2);

    QByteArray buffer = "{\n";
    if (!preview.isEmpty()) {
        buffer += "    \"recovery\": " + preview + ",\n";
    }
    auto flush = [&] {
        if (!writeBytes(file, buffer, hash)) {
            return false;
        }
        buffer.resize(0);
        return true;
    };

    const QByteArray beforeJson = QJsonDocument(before).toJson(QJsonDocument::Indented);
    if (beforeJson.size() < 4 || beforeJson.at(0) != '{') {
        if (internalError) *internalError = internalFailure;
        return false;
    }
    QByteArray beforeBody = beforeJson.mid(2, beforeJson.size() - 4);
    if (beforeBody.endsWith('\n')) {
        beforeBody.chop(1);
    }
    buffer += beforeBody;
    buffer += ",\n";
    buffer += "    \"pages\": ";

    if (notebook.pages.isEmpty()) {
        buffer += "[]";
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
                    const auto &c = page.cells.at(i);
                    const bool isLast = (i + 1 == page.cells.size());
                    if (!appendCellJson(file, buffer, c, hash, isLast)) {
                        return false;
                    }
                    if (buffer.size() >= 64 * 1024 && !flush()) {
                        return false;
                    }
                }
                buffer += "            ],\n";
            }
            buffer += "            \"id\": " + jsonString(page.id) + ",\n";
            buffer += "            \"title\": " + jsonString(page.title) + "\n";
            buffer += "        }";
            if (pageIndex + 1 < notebook.pages.size()) {
                buffer += ',';
            }
            buffer += '\n';
        }
        buffer += "    ],\n";
    }
    if (notebook.pages.isEmpty()) {
        buffer += ",\n";
    }

    const QByteArray afterJson = QJsonDocument(after).toJson(QJsonDocument::Indented);
    if (afterJson.size() < 2 || afterJson.at(0) != '{') {
        if (internalError) *internalError = internalFailure;
        return false;
    }
    buffer += QByteArrayView(afterJson).sliced(2);
    return flush();
}

} // namespace

QVector<NotebookCell> SerializedNotebook::allCells() const
{
    QVector<NotebookCell> result;
    qsizetype total = 0;
    for (const SerializedPage &page : pages) {
        total += page.cells.size();
    }
    result.reserve(total);
    for (const SerializedPage &page : pages) {
        for (const NotebookCell &cell : page.cells) {
            result.append(cell);
        }
    }
    return result;
}

QByteArray NotebookSerializer::toJson(const SerializedNotebook &notebook)
{
    QBuffer buffer;
    buffer.open(QIODevice::WriteOnly);
    QString internalError;
    if (!writeNotebook(buffer, notebook, &internalError)) {
        return {};
    }
    return buffer.data();
}

QByteArray NotebookSerializer::toJson(const QString &title,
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
    return toJson(notebook);
}

bool NotebookSerializer::fromJson(const QByteArray &data, SerializedNotebook *out, QString *errorOut)
{
    if (!out) {
        return false;
    }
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
        if (errorOut) {
            *errorOut = QStringLiteral("Could not open %1 for writing: %2").arg(filePath, file.errorString());
        }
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
        if (errorOut) {
            *errorOut = QStringLiteral("Failed saving notebook to %1: %2").arg(filePath, file.errorString());
        }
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
    SerializedNotebook notebook;
    notebook.title = title;
    notebook.latexPreamble = latexPreamble;
    notebook.exportOptions = exportOptions;
    notebook.sliders = sliders;
    notebook.activePageId = QStringLiteral("page-1");
    notebook.pages.append(SerializedPage{QStringLiteral("page-1"), i18n("Page 1"), cells});
    return saveToFile(filePath, notebook, errorOut, fileHash);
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
    if (!out) {
        return false;
    }
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        if (errorOut) {
            *errorOut = QStringLiteral("Could not open %1: %2").arg(filePath, file.errorString());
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
    if (fileHash) {
        *fileHash = hash.result();
    }
    return true;
}
