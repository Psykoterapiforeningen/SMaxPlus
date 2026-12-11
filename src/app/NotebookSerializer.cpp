#include "NotebookSerializer.h"

#include <KLocalizedString>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QUuid>
#include <algorithm>

namespace {

QString typeToJsonString(CellType t)
{
    switch (t) {
    case CellType::Math: return QStringLiteral("math");
    case CellType::Plot: return QStringLiteral("plot");
    case CellType::Markdown: return QStringLiteral("markdown");
    case CellType::Latex: return QStringLiteral("latex");
    case CellType::Image: return QStringLiteral("image");
    }
    return QStringLiteral("math");
}

CellType typeFromJsonString(const QString &s)
{
    if (s == QStringLiteral("plot")) return CellType::Plot;
    if (s == QStringLiteral("markdown")) return CellType::Markdown;
    if (s == QStringLiteral("latex")) return CellType::Latex;
    if (s == QStringLiteral("image")) return CellType::Image;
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

QJsonObject imageSpecToJson(const ImageSpec &img)
{
    QJsonObject o;
    o.insert(QStringLiteral("embedded"), img.embedded);
    if (!img.mimeType.isEmpty()) {
        o.insert(QStringLiteral("mimeType"), img.mimeType);
    }
    if (img.embedded && !img.data.isEmpty()) {
        o.insert(QStringLiteral("dataBase64"), QString::fromLatin1(img.data.toBase64()));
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

} // namespace

QByteArray NotebookSerializer::toJson(const QString &title,
                                      const QVector<NotebookCell> &cells,
                                      const QString &latexPreamble,
                                      const NotebookExportOptions &exportOptions)
{
    QJsonObject root;
    root.insert(QStringLiteral("format"), QStringLiteral("dk.insanitysmp.smaxplus.notebook"));
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("title"), title);
    if (!latexPreamble.isEmpty()) {
        root.insert(QStringLiteral("latexPreamble"), latexPreamble);
    }
    if (exportOptions != NotebookExportOptions{}) {
        QJsonObject expObj;
        expObj.insert(QStringLiteral("math2dAsLatex"), exportOptions.math2dAsLatex);
        expObj.insert(QStringLiteral("pdfCellFrames"), exportOptions.pdfCellFrames);
        expObj.insert(QStringLiteral("texNumberedHeadings"), exportOptions.texNumberedHeadings);
        root.insert(QStringLiteral("exportOptions"), expObj);
    }

    QJsonArray arr;
    for (const NotebookCell &c : cells) {
        QJsonObject obj;
        obj.insert(QStringLiteral("id"), c.id);
        obj.insert(QStringLiteral("type"), typeToJsonString(c.type));
        obj.insert(QStringLiteral("input"), c.input);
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
            obj.insert(QStringLiteral("image"), imageSpecToJson(c.image));
        }
        arr.append(obj);
    }
    root.insert(QStringLiteral("cells"), arr);

    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

bool NotebookSerializer::fromJson(const QByteArray &data, SerializedNotebook *out, QString *errorOut)
{
    if (!out) {
        return false;
    }
    QJsonParseError parseErr;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &parseErr);
    if (parseErr.error != QJsonParseError::NoError) {
        if (errorOut) {
            *errorOut = i18n("Could not read notebook file: %1", parseErr.errorString());
        }
        return false;
    }
    if (!doc.isObject()) {
        if (errorOut) {
            *errorOut = QStringLiteral("Invalid notebook file: root JSON value must be an object.");
        }
        return false;
    }

    const QJsonObject root = doc.object();
    const QJsonValue cellsVal = root.value(QStringLiteral("cells"));
    if (!cellsVal.isArray()) {
        if (errorOut) {
            *errorOut = QStringLiteral("Invalid notebook file: missing \"cells\" array.");
        }
        return false;
    }

    out->title = root.value(QStringLiteral("title")).toString(i18n("Untitled Notebook"));
    out->latexPreamble = root.value(QStringLiteral("latexPreamble")).toString();
    out->exportOptions = NotebookExportOptions{};
    if (root.contains(QStringLiteral("exportOptions")) && root.value(QStringLiteral("exportOptions")).isObject()) {
        const QJsonObject expObj = root.value(QStringLiteral("exportOptions")).toObject();
        out->exportOptions.math2dAsLatex = expObj.value(QStringLiteral("math2dAsLatex")).toBool(true);
        out->exportOptions.pdfCellFrames = expObj.value(QStringLiteral("pdfCellFrames")).toBool(false);
        out->exportOptions.texNumberedHeadings = expObj.value(QStringLiteral("texNumberedHeadings")).toBool(true);
    }
    out->cells.clear();

    const QJsonArray arr = cellsVal.toArray();
    for (const QJsonValue &val : arr) {
        if (!val.isObject()) {
            continue;
        }
        const QJsonObject obj = val.toObject();
        NotebookCell c;
        c.id = obj.value(QStringLiteral("id")).toString();
        if (c.id.isEmpty()) {
            c.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        }
        c.type = typeFromJsonString(obj.value(QStringLiteral("type")).toString());
        c.input = obj.value(QStringLiteral("input")).toString();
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
        }
        out->cells.append(std::move(c));
    }
    return true;
}

bool NotebookSerializer::saveToFile(const QString &filePath,
                                    const QString &title,
                                    const QVector<NotebookCell> &cells,
                                    QString *errorOut,
                                    const QString &latexPreamble,
                                    const NotebookExportOptions &exportOptions)
{
    QSaveFile file(filePath);
    if (!file.open(QIODevice::WriteOnly)) {
        if (errorOut) {
            *errorOut = QStringLiteral("Could not open %1 for writing: %2").arg(filePath, file.errorString());
        }
        return false;
    }
    const QByteArray payload = toJson(title, cells, latexPreamble, exportOptions);
    if (file.write(payload) != payload.size()) {
        file.cancelWriting();
        if (errorOut) {
            *errorOut = QStringLiteral("Failed writing notebook to %1: %2").arg(filePath, file.errorString());
        }
        return false;
    }
    if (!file.commit()) {
        if (errorOut) {
            *errorOut = QStringLiteral("Failed saving notebook to %1: %2").arg(filePath, file.errorString());
        }
        return false;
    }
    return true;
}

bool NotebookSerializer::loadFromFile(const QString &filePath,
                                      SerializedNotebook *out,
                                      QString *errorOut)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        if (errorOut) {
            *errorOut = QStringLiteral("Could not open %1: %2").arg(filePath, file.errorString());
        }
        return false;
    }
    return fromJson(file.readAll(), out, errorOut);
}
