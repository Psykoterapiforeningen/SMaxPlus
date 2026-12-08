#include "NotebookSerializer.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUuid>

namespace {

QString typeToJsonString(CellType t)
{
    switch (t) {
    case CellType::Math: return QStringLiteral("math");
    case CellType::Plot: return QStringLiteral("plot");
    case CellType::Markdown: return QStringLiteral("markdown");
    }
    return QStringLiteral("math");
}

CellType typeFromJsonString(const QString &s)
{
    if (s == QStringLiteral("plot")) return CellType::Plot;
    if (s == QStringLiteral("markdown")) return CellType::Markdown;
    return CellType::Math;
}

} // namespace

QByteArray NotebookSerializer::toJson(const QString &title, const QVector<NotebookCell> &cells)
{
    QJsonObject root;
    root.insert(QStringLiteral("format"), QStringLiteral("dk.insanitysmp.smaxplus.notebook"));
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("title"), title);

    QJsonArray arr;
    for (const NotebookCell &c : cells) {
        QJsonObject obj;
        obj.insert(QStringLiteral("id"), c.id);
        obj.insert(QStringLiteral("type"), typeToJsonString(c.type));
        obj.insert(QStringLiteral("input"), c.input);

        if (c.type == CellType::Math) {
            obj.insert(QStringLiteral("executionCount"), c.executionCount);
            obj.insert(QStringLiteral("outputLatex"), c.outputLatex);
            obj.insert(QStringLiteral("outputLinear"), c.outputLinear);
            obj.insert(QStringLiteral("output2D"), c.output2D);
            obj.insert(QStringLiteral("errorMessage"), c.errorMessage);
            obj.insert(QStringLiteral("outputViewMode"), c.outputViewMode);
            if (!c.capturedPlotScript.isEmpty()) {
                obj.insert(QStringLiteral("capturedPlotScript"), c.capturedPlotScript);
            }
        } else if (c.type == CellType::Plot) {
            QJsonObject p;
            p.insert(QStringLiteral("mode"), c.plot.mode);
            p.insert(QStringLiteral("expressions"), c.plot.expressions);
            p.insert(QStringLiteral("title"), c.plot.title);
            p.insert(QStringLiteral("xLabel"), c.plot.xLabel);
            p.insert(QStringLiteral("yLabel"), c.plot.yLabel);
            p.insert(QStringLiteral("zLabel"), c.plot.zLabel);
            p.insert(QStringLiteral("xMin"), c.plot.xMin);
            p.insert(QStringLiteral("xMax"), c.plot.xMax);
            p.insert(QStringLiteral("yMin"), c.plot.yMin);
            p.insert(QStringLiteral("yMax"), c.plot.yMax);
            p.insert(QStringLiteral("tMin"), c.plot.tMin);
            p.insert(QStringLiteral("tMax"), c.plot.tMax);
            p.insert(QStringLiteral("autoY"), c.plot.autoY);
            p.insert(QStringLiteral("showGrid"), c.plot.showGrid);
            p.insert(QStringLiteral("showLegend"), c.plot.showLegend);
            p.insert(QStringLiteral("samples"), c.plot.samples);
            p.insert(QStringLiteral("viewRotX"), c.plot.viewRotX);
            p.insert(QStringLiteral("viewRotZ"), c.plot.viewRotZ);
            p.insert(QStringLiteral("rawScript"), c.plot.rawScript);
            obj.insert(QStringLiteral("plot"), p);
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
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
        if (errorOut) {
            *errorOut = QStringLiteral("Invalid notebook JSON: %1").arg(parseErr.errorString());
        }
        return false;
    }

    const QJsonObject root = doc.object();
    out->title = root.value(QStringLiteral("title")).toString(QStringLiteral("Untitled Notebook"));
    out->cells.clear();

    const QJsonArray arr = root.value(QStringLiteral("cells")).toArray();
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

        if (c.type == CellType::Math) {
            c.executionCount = obj.value(QStringLiteral("executionCount")).toInt(0);
            c.outputLatex = obj.value(QStringLiteral("outputLatex")).toString();
            c.outputLinear = obj.value(QStringLiteral("outputLinear")).toString();
            c.output2D = obj.value(QStringLiteral("output2D")).toString();
            c.errorMessage = obj.value(QStringLiteral("errorMessage")).toString();
            c.outputViewMode = obj.value(QStringLiteral("outputViewMode")).toString(QStringLiteral("math2d"));
            c.capturedPlotScript = obj.value(QStringLiteral("capturedPlotScript")).toString();
        } else if (c.type == CellType::Plot) {
            const QJsonObject p = obj.value(QStringLiteral("plot")).toObject();
            c.plot.mode = p.value(QStringLiteral("mode")).toString(QStringLiteral("plot2d"));
            c.plot.expressions = p.value(QStringLiteral("expressions")).toString();
            c.plot.title = p.value(QStringLiteral("title")).toString();
            c.plot.xLabel = p.value(QStringLiteral("xLabel")).toString(QStringLiteral("x"));
            c.plot.yLabel = p.value(QStringLiteral("yLabel")).toString(QStringLiteral("y"));
            c.plot.zLabel = p.value(QStringLiteral("zLabel")).toString(QStringLiteral("z"));
            c.plot.xMin = p.value(QStringLiteral("xMin")).toDouble(-10.0);
            c.plot.xMax = p.value(QStringLiteral("xMax")).toDouble(10.0);
            c.plot.yMin = p.value(QStringLiteral("yMin")).toDouble(-2.0);
            c.plot.yMax = p.value(QStringLiteral("yMax")).toDouble(2.0);
            c.plot.tMin = p.value(QStringLiteral("tMin")).toDouble(0.0);
            c.plot.tMax = p.value(QStringLiteral("tMax")).toDouble(6.28318530718);
            c.plot.autoY = p.value(QStringLiteral("autoY")).toBool(true);
            c.plot.showGrid = p.value(QStringLiteral("showGrid")).toBool(true);
            c.plot.showLegend = p.value(QStringLiteral("showLegend")).toBool(true);
            c.plot.samples = p.value(QStringLiteral("samples")).toInt(400);
            c.plot.viewRotX = p.value(QStringLiteral("viewRotX")).toDouble(60.0);
            c.plot.viewRotZ = p.value(QStringLiteral("viewRotZ")).toDouble(30.0);
            c.plot.rawScript = p.value(QStringLiteral("rawScript")).toString();
        } else if (c.type == CellType::Markdown) {
            c.editing = false;
        }
        out->cells.append(std::move(c));
    }
    return true;
}

bool NotebookSerializer::saveToFile(const QString &filePath,
                                    const QString &title,
                                    const QVector<NotebookCell> &cells,
                                    QString *errorOut)
{
    QFile file(filePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (errorOut) {
            *errorOut = QStringLiteral("Could not open %1 for writing: %2").arg(filePath, file.errorString());
        }
        return false;
    }
    const QByteArray payload = toJson(title, cells);
    if (file.write(payload) != payload.size()) {
        if (errorOut) {
            *errorOut = QStringLiteral("Failed writing notebook to %1.").arg(filePath);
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
