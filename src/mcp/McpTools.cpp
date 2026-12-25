#include "McpTools.h"

#include "app/AppSettings.h"
#include "app/CellModel.h"
#include "app/NotebookDocument.h"
#include "app/WorkspaceManager.h"
#include "engine/MaximaReference.h"

#include <KLocalizedString>

#include <QBuffer>
#include <QFileInfo>
#include <QImage>
#include <QJsonDocument>
#include <QPainter>
#include <QSvgRenderer>
#include <QTimer>
#include <QUuid>

#include <algorithm>
#include <memory>

namespace {

QJsonObject schemaProp(const QString &type, const QString &description)
{
    return QJsonObject{
        {QStringLiteral("type"), type},
        {QStringLiteral("description"), description},
    };
}

QJsonObject schemaEnum(const QStringList &values, const QString &description)
{
    QJsonArray arr;
    for (const QString &v : values) {
        arr.append(v);
    }
    return QJsonObject{
        {QStringLiteral("type"), QStringLiteral("string")},
        {QStringLiteral("enum"), arr},
        {QStringLiteral("description"), description},
    };
}

QJsonObject makeObjectSchema(const QJsonObject &properties, const QStringList &required = {})
{
    QJsonObject schema{
        {QStringLiteral("type"), QStringLiteral("object")},
        {QStringLiteral("properties"), properties},
        {QStringLiteral("additionalProperties"), false},
    };
    if (!required.isEmpty()) {
        QJsonArray req;
        for (const QString &r : required) {
            req.append(r);
        }
        schema.insert(QStringLiteral("required"), req);
    }
    return schema;
}

QJsonObject notebookIdProp()
{
    return schemaProp(QStringLiteral("string"),
                      QStringLiteral("Target notebook ID. Omit to use the currently active tab."));
}

QJsonObject cellIdProp()
{
    return schemaProp(QStringLiteral("string"),
                      QStringLiteral("Stable cell ID (from list_cells or get_notebook)."));
}

QJsonObject pageIdProp()
{
    return schemaProp(QStringLiteral("string"),
                      QStringLiteral("Stable page ID (from list_pages or get_notebook)."));
}

QJsonObject timeoutProp()
{
    return QJsonObject{
        {QStringLiteral("type"), QStringLiteral("integer")},
        {QStringLiteral("description"), QStringLiteral("Maximum time to wait in milliseconds (default 30000).")},
        {QStringLiteral("minimum"), 100},
        {QStringLiteral("maximum"), McpTools::MaxTimeoutMs},
    };
}

QJsonObject plotSpecSchema()
{
    QJsonObject props{
        {QStringLiteral("mode"), schemaEnum({QStringLiteral("plot2d"), QStringLiteral("plot3d"),
                                             QStringLiteral("parametric"), QStringLiteral("polar"),
                                             QStringLiteral("script")},
                                            QStringLiteral("Plot mode."))},
        {QStringLiteral("expressions"), schemaProp(QStringLiteral("string"), QStringLiteral("Comma-separated expressions to plot."))},
        {QStringLiteral("title"), schemaProp(QStringLiteral("string"), QStringLiteral("Plot title."))},
        {QStringLiteral("xLabel"), schemaProp(QStringLiteral("string"), QStringLiteral("X-axis label."))},
        {QStringLiteral("yLabel"), schemaProp(QStringLiteral("string"), QStringLiteral("Y-axis label."))},
        {QStringLiteral("zLabel"), schemaProp(QStringLiteral("string"), QStringLiteral("Z-axis label (3D plots)."))},
        {QStringLiteral("xMin"), schemaProp(QStringLiteral("number"), QStringLiteral("Minimum X bound."))},
        {QStringLiteral("xMax"), schemaProp(QStringLiteral("number"), QStringLiteral("Maximum X bound."))},
        {QStringLiteral("yMin"), schemaProp(QStringLiteral("number"), QStringLiteral("Minimum Y bound (used when autoY is false)."))},
        {QStringLiteral("yMax"), schemaProp(QStringLiteral("number"), QStringLiteral("Maximum Y bound (used when autoY is false)."))},
        {QStringLiteral("tMin"), schemaProp(QStringLiteral("number"), QStringLiteral("Parameter start (parametric/polar)."))},
        {QStringLiteral("tMax"), schemaProp(QStringLiteral("number"), QStringLiteral("Parameter end (parametric/polar)."))},
        {QStringLiteral("xMinExpr"), schemaProp(QStringLiteral("string"), QStringLiteral("Expression or ${...} Maxima placeholder for minimum X bound."))},
        {QStringLiteral("xMaxExpr"), schemaProp(QStringLiteral("string"), QStringLiteral("Expression or ${...} Maxima placeholder for maximum X bound."))},
        {QStringLiteral("yMinExpr"), schemaProp(QStringLiteral("string"), QStringLiteral("Expression or ${...} Maxima placeholder for minimum Y bound."))},
        {QStringLiteral("yMaxExpr"), schemaProp(QStringLiteral("string"), QStringLiteral("Expression or ${...} Maxima placeholder for maximum Y bound."))},
        {QStringLiteral("tMinExpr"), schemaProp(QStringLiteral("string"), QStringLiteral("Expression or ${...} Maxima placeholder for parameter start."))},
        {QStringLiteral("tMaxExpr"), schemaProp(QStringLiteral("string"), QStringLiteral("Expression or ${...} Maxima placeholder for parameter end."))},
        {QStringLiteral("autoX"), schemaProp(QStringLiteral("boolean"), QStringLiteral("Auto-scale X axis."))},
        {QStringLiteral("autoY"), schemaProp(QStringLiteral("boolean"), QStringLiteral("Auto-scale Y axis."))},
        {QStringLiteral("showGrid"), schemaProp(QStringLiteral("boolean"), QStringLiteral("Show background grid."))},
        {QStringLiteral("showLegend"), schemaProp(QStringLiteral("boolean"), QStringLiteral("Show plot legend."))},
        {QStringLiteral("samples"), schemaProp(QStringLiteral("integer"), QStringLiteral("Sampling resolution (30-20000)."))},
        {QStringLiteral("viewRotX"), schemaProp(QStringLiteral("number"), QStringLiteral("3D X rotation angle in degrees."))},
        {QStringLiteral("viewRotZ"), schemaProp(QStringLiteral("number"), QStringLiteral("3D Z rotation angle in degrees."))},
        {QStringLiteral("width"), schemaProp(QStringLiteral("integer"), QStringLiteral("Per-plot width in pixels (0 = use app default)."))},
        {QStringLiteral("height"), schemaProp(QStringLiteral("integer"), QStringLiteral("Per-plot height in pixels (0 = use app default)."))},
        {QStringLiteral("style"), schemaEnum({QStringLiteral("auto"), QStringLiteral("breeze"), QStringLiteral("breeze_light"),
                                              QStringLiteral("breeze_dark"), QStringLiteral("gnuplot")},
                                             QStringLiteral("Editor plot visual style."))},
        {QStringLiteral("exportStyle"), schemaEnum({QStringLiteral("auto"), QStringLiteral("gnuplot"), QStringLiteral("breeze"),
                                                    QStringLiteral("breeze_light"), QStringLiteral("breeze_dark")},
                                                   QStringLiteral("Export plot visual style."))},
        {QStringLiteral("rawScript"), schemaProp(QStringLiteral("string"), QStringLiteral("Raw Gnuplot script (used when mode is 'script')."))},
    };
    return makeObjectSchema(props);
}

QJsonObject imageSpecSchema()
{
    QJsonObject props{
        {QStringLiteral("filePath"), schemaProp(QStringLiteral("string"), QStringLiteral("Absolute local image file path (PNG, JPEG, SVG, WebP, GIF, or BMP) to load."))},
        {QStringLiteral("embed"), schemaProp(QStringLiteral("boolean"), QStringLiteral("Embed image bytes inside the notebook (true, default) or link to the external file (false)."))},
        {QStringLiteral("caption"), schemaProp(QStringLiteral("string"), QStringLiteral("Optional caption shown below the image and in exports."))},
        {QStringLiteral("widthPercent"), QJsonObject{
            {QStringLiteral("type"), QStringLiteral("integer")},
            {QStringLiteral("description"), QStringLiteral("Display width as percentage of card/page width (0 = auto/fit, or 10-100).")},
            {QStringLiteral("minimum"), 0},
            {QStringLiteral("maximum"), 100},
        }},
        {QStringLiteral("alignment"), schemaEnum({QStringLiteral("left"), QStringLiteral("center"), QStringLiteral("right")},
                                                 QStringLiteral("Horizontal alignment of the image (left, center, or right)."))},
    };
    return makeObjectSchema(props);
}

bool validateAbsolutePath(const QString &path, QString *error)
{
    if (path.trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("Path must not be empty.");
        return false;
    }
    if (!QFileInfo(path).isAbsolute()) {
        if (error) *error = QStringLiteral("Path must be absolute: %1").arg(path);
        return false;
    }
    return true;
}

bool validateCellFields(const QJsonValue &value, const QJsonObject &schema, QString &error)
{
    if (!value.isObject()) {
        error = i18n("Cell fields must be provided as an object.");
        return false;
    }
    const QJsonObject properties = schema.value(QStringLiteral("properties")).toObject();
    const QJsonObject fields = value.toObject();
    for (auto it = fields.begin(); it != fields.end(); ++it) {
        const QJsonObject property = properties.value(it.key()).toObject();
        const QString type = property.value(QStringLiteral("type")).toString();
        const QJsonArray options = property.value(QStringLiteral("enum")).toArray();
        const QJsonValue field = it.value();
        const bool matchesType = (type == QStringLiteral("string") && field.isString())
                                 || (type == QStringLiteral("boolean") && field.isBool())
                                 || (type == QStringLiteral("number") && field.isDouble())
                                 || (type == QStringLiteral("integer") && field.isDouble()
                                     && field.toInt() == field.toDouble());
        if (!matchesType || (!options.isEmpty() && !options.contains(field))) {
            error = i18n("Invalid cell field: %1", it.key());
            return false;
        }
    }
    return true;
}

bool validateImageFields(const QJsonValue &value, QString &error)
{
    static const QJsonObject schema = imageSpecSchema();
    if (!validateCellFields(value, schema, error)) {
        return false;
    }
    const QJsonObject fields = value.toObject();
    const int width = fields.value(QStringLiteral("widthPercent")).toInt();
    if (width != 0 && (width < 10 || width > 100)) {
        error = i18n("Invalid widthPercent: %1 (expected 0 for auto, or 10..100).", width);
        return false;
    }
    return !fields.contains(QStringLiteral("filePath"))
           || validateAbsolutePath(fields.value(QStringLiteral("filePath")).toString(), &error);
}

bool isValidOutputView(const QString &mode)
{
    return mode == QStringLiteral("math2d")
        || mode == QStringLiteral("unicode2d")
        || mode == QStringLiteral("linear")
        || mode == QStringLiteral("latex")
        || mode == QStringLiteral("maxima");
}

bool validateSettingValue(const QString &key, const QJsonValue &value, QString *error)
{
    auto requireInt = [&](const QString &k) {
        if (!value.isDouble() || value.toInt() != value.toDouble()) {
            if (error) *error = QStringLiteral("Setting '%1' must be an integer.").arg(k);
            return false;
        }
        return true;
    };
    auto requireBool = [&](const QString &k) {
        if (!value.isBool()) {
            if (error) *error = QStringLiteral("Setting '%1' must be a boolean.").arg(k);
            return false;
        }
        return true;
    };
    auto requireEnum = [&](const QString &k, const QStringList &allowed) {
        if (!value.isString()) {
            if (error) *error = QStringLiteral("Setting '%1' must be a string.").arg(k);
            return false;
        }
        const QString s = value.toString();
        if (!allowed.contains(s)) {
            if (error) *error = QStringLiteral("Invalid %1: %2").arg(k, s);
            return false;
        }
        return true;
    };

    if (key == QStringLiteral("numeric_precision")
        || key == QStringLiteral("editor_font_size")
        || key == QStringLiteral("plot_width")
        || key == QStringLiteral("plot_height")
        || key == QStringLiteral("completion_min_prefix_length")) {
        return requireInt(key);
    }
    if (key == QStringLiteral("prefer_float_output")
        || key == QStringLiteral("sync_plot_theme_with_breeze")
        || key == QStringLiteral("plot_config_auto_update")
        || key == QStringLiteral("format_maxima_symbols")
        || key == QStringLiteral("inline_completion_enabled")
        || key == QStringLiteral("parameter_hints_enabled")
        || key == QStringLiteral("use_pdflatex")) {
        return requireBool(key);
    }
    if (key == QStringLiteral("default_plot_style")
        || key == QStringLiteral("default_export_plot_style")) {
        return requireEnum(key, {
            QStringLiteral("breeze"),
            QStringLiteral("breeze_light"),
            QStringLiteral("breeze_dark"),
            QStringLiteral("gnuplot"),
        });
    }
    if (key == QStringLiteral("default_output_view")) {
        return requireEnum(key, {
            QStringLiteral("math2d"),
            QStringLiteral("unicode2d"),
            QStringLiteral("linear"),
            QStringLiteral("latex"),
            QStringLiteral("maxima"),
        });
    }
    if (key == QStringLiteral("completion_insert_mode")) {
        return requireEnum(key, {
            QStringLiteral("name"),
            QStringLiteral("parens"),
            QStringLiteral("params"),
        });
    }
    if (error) *error = QStringLiteral("Unknown or unsupported setting: %1").arg(key);
    return false;
}

QString cellTypeString(CellType type)
{
    switch (type) {
    case CellType::Math:
        return QStringLiteral("math");
    case CellType::Plot:
        return QStringLiteral("plot");
    case CellType::Markdown:
        return QStringLiteral("markdown");
    case CellType::Latex:
        return QStringLiteral("latex");
    case CellType::Image:
        return QStringLiteral("image");
    case CellType::Lua:
        return QStringLiteral("lua");
    }
    return QStringLiteral("math");
}

QJsonArray symbolsToJsonArray(const QVariantList &list)
{
    QJsonArray arr;
    for (const QVariant &entry : list) {
        const QVariantMap map = entry.toMap();
        arr.append(QJsonObject{
            {QStringLiteral("name"), map.value(QStringLiteral("name")).toString()},
            {QStringLiteral("value"), map.value(QStringLiteral("value")).toString()},
            {QStringLiteral("origin"), map.value(QStringLiteral("origin")).toString()},
            {QStringLiteral("owner_cell_id"), map.value(QStringLiteral("ownerCellId")).toString()},
            {QStringLiteral("is_function"), map.value(QStringLiteral("isFunction")).toBool()},
        });
    }
    return arr;
}

} // namespace

McpTools::McpTools(WorkspaceManager *workspace,
                   AppSettings *settings,
                   MaximaReference *reference,
                   QObject *parent)
    : QObject(parent)
    , m_workspace(workspace)
    , m_settings(settings)
    , m_reference(reference)
{
    registerTools();
    if (m_settings) {
        connect(m_settings, &AppSettings::mcpSettingsChanged, this, &McpTools::toolsChanged);
    }
}

McpTools::~McpTools() = default;

void McpTools::addTool(Tool tool)
{
    m_tools.append(std::move(tool));
}

const McpTools::Tool *McpTools::findTool(const QString &name) const
{
    for (const Tool &t : m_tools) {
        if (t.name == name) {
            if (t.available && !t.available()) {
                return nullptr;
            }
            return &t;
        }
    }
    return nullptr;
}

QJsonArray McpTools::listTools() const
{
    QJsonArray arr;
    for (const Tool &t : m_tools) {
        if (t.available && !t.available()) {
            continue;
        }
        QJsonObject obj{
            {QStringLiteral("name"), t.name},
            {QStringLiteral("description"), t.description},
            {QStringLiteral("inputSchema"), t.inputSchema},
        };
        if (!t.title.isEmpty()) {
            QJsonObject annotations{
                {QStringLiteral("title"), t.title},
                {QStringLiteral("readOnlyHint"), t.readOnly},
                {QStringLiteral("destructiveHint"), t.destructive},
            };
            obj.insert(QStringLiteral("annotations"), annotations);
        }
        arr.append(obj);
    }
    return arr;
}

bool McpTools::hasTool(const QString &name) const
{
    return findTool(name) != nullptr;
}

QStringList McpTools::toolNames() const
{
    QStringList names;
    for (const Tool &t : m_tools) {
        if (t.available && !t.available()) {
            continue;
        }
        names.append(t.name);
    }
    return names;
}

void McpTools::callTool(const QString &name, const QJsonObject &arguments, const Done &done)
{
    const Tool *t = findTool(name);
    if (!t) {
        done(errorResult(QStringLiteral("Unknown or unavailable tool: %1").arg(name)));
        return;
    }
    t->handler(arguments, done);
}

QJsonObject McpTools::jsonResult(const QJsonObject &payload)
{
    const QString text = QString::fromUtf8(QJsonDocument(payload).toJson(QJsonDocument::Compact));
    QJsonArray content;
    content.append(QJsonObject{
        {QStringLiteral("type"), QStringLiteral("text")},
        {QStringLiteral("text"), text},
    });
    return QJsonObject{
        {QStringLiteral("content"), content},
        {QStringLiteral("structuredContent"), payload},
        {QStringLiteral("isError"), false},
    };
}

QJsonObject McpTools::errorResult(const QString &message)
{
    QJsonArray content;
    content.append(QJsonObject{
        {QStringLiteral("type"), QStringLiteral("text")},
        {QStringLiteral("text"), message},
    });
    return QJsonObject{
        {QStringLiteral("content"), content},
        {QStringLiteral("isError"), true},
    };
}

int McpTools::timeoutFrom(const QJsonObject &args)
{
    if (!args.contains(QStringLiteral("timeout_ms"))) {
        return DefaultTimeoutMs;
    }
    const int val = args.value(QStringLiteral("timeout_ms")).toInt(DefaultTimeoutMs);
    return std::clamp(val, 100, MaxTimeoutMs);
}

NotebookDocument *McpTools::resolveDocument(const QJsonObject &args, QString *error) const
{
    if (!m_workspace) {
        if (error) *error = QStringLiteral("Workspace is not available.");
        return nullptr;
    }
    const QString id = args.value(QStringLiteral("notebook_id")).toString();
    if (!id.isEmpty()) {
        NotebookDocument *doc = m_workspace->documentById(id);
        if (!doc && error) {
            *error = QStringLiteral("Notebook not found: %1").arg(id);
        }
        return doc;
    }
    NotebookDocument *doc = m_workspace->currentDocument();
    if (!doc && error) {
        *error = QStringLiteral("No active notebook.");
    }
    return doc;
}

int McpTools::resolveCellRow(NotebookDocument *doc, const QJsonObject &args, QString *error) const
{
    if (!doc) {
        if (error) *error = QStringLiteral("No notebook selected.");
        return -1;
    }
    const QString cellId = args.value(QStringLiteral("cell_id")).toString();
    if (cellId.isEmpty()) {
        if (error) *error = QStringLiteral("Missing required argument: cell_id.");
        return -1;
    }
    // Resolve the cell across every page and make its page active so the
    // existing active-page tools operate on the right CellModel.
    const CellLocation loc = doc->findCellById(cellId);
    if (!loc) {
        if (error) {
            *error = QStringLiteral("Cell not found: %1").arg(cellId);
        }
        return -1;
    }
    if (loc.pageId != doc->activePageId()) {
        doc->setActivePageById(loc.pageId);
    }
    return loc.row;
}

namespace {
QJsonObject pageSummaryJson(NotebookDocument *doc, int pageIndex)
{
    const NotebookPage *page = doc->pageAt(pageIndex);
    if (!page) {
        return {};
    }
    return QJsonObject{
        {QStringLiteral("page_id"), page->id},
        {QStringLiteral("index"), pageIndex},
        {QStringLiteral("title"), page->title},
        {QStringLiteral("cell_count"), page->cells ? page->cells->rowCount() : 0},
        {QStringLiteral("active"), pageIndex == doc->activePageIndex()},
    };
}
} // namespace

QJsonObject McpTools::notebookSummary(NotebookDocument *doc) const
{
    const int idx = m_workspace ? m_workspace->indexOfDocument(doc) : -1;
    const bool active = m_workspace && m_workspace->currentDocument() == doc;
    QJsonArray pages;
    for (int pageIndex = 0; pageIndex < doc->pageCount(); ++pageIndex) {
        pages.append(pageSummaryJson(doc, pageIndex));
    }
    return QJsonObject{
        {QStringLiteral("notebook_id"), doc->id()},
        {QStringLiteral("index"), idx},
        {QStringLiteral("active"), active},
        {QStringLiteral("title"), doc->title()},
        {QStringLiteral("latex_preamble"), doc->latexPreamble()},
        {QStringLiteral("export_math2d_as_latex"), doc->exportMath2dAsLatex()},
        {QStringLiteral("export_pdf_cell_frames"), doc->exportPdfCellFrames()},
        {QStringLiteral("export_tex_numbered_headings"), doc->exportTexNumberedHeadings()},
        {QStringLiteral("file_path"), doc->filePath()},
        {QStringLiteral("dirty"), doc->isDirty()},
        {QStringLiteral("cell_count"), doc->totalCellCount()},
        {QStringLiteral("page_count"), doc->pageCount()},
        {QStringLiteral("active_page_id"), doc->activePageId()},
        {QStringLiteral("pages"), pages},
        {QStringLiteral("maxima_running"), doc->maximaRunning()},
        {QStringLiteral("maxima_busy"), doc->maximaBusy()},
        {QStringLiteral("lua_running"), doc->luaRunning()},
        {QStringLiteral("lua_busy"), doc->luaBusy()},
        {QStringLiteral("session_status"), doc->sessionStatus()},
        {QStringLiteral("can_undo"), doc->canUndo()},
        {QStringLiteral("can_redo"), doc->canRedo()},
        {QStringLiteral("undo_text"), doc->undoText()},
        {QStringLiteral("redo_text"), doc->redoText()},
    };
}

QJsonObject McpTools::plotSpecToJson(const NotebookCell &cell)
{
    const PlotSpec &p = cell.plot;
    return QJsonObject{
        {QStringLiteral("mode"), p.mode},
        {QStringLiteral("expressions"), p.expressions},
        {QStringLiteral("title"), p.title},
        {QStringLiteral("xLabel"), p.xLabel},
        {QStringLiteral("yLabel"), p.yLabel},
        {QStringLiteral("zLabel"), p.zLabel},
        {QStringLiteral("xMin"), p.xMin},
        {QStringLiteral("xMax"), p.xMax},
        {QStringLiteral("yMin"), p.yMin},
        {QStringLiteral("yMax"), p.yMax},
        {QStringLiteral("tMin"), p.tMin},
        {QStringLiteral("tMax"), p.tMax},
        {QStringLiteral("xMinExpr"), p.xMinExpr},
        {QStringLiteral("xMaxExpr"), p.xMaxExpr},
        {QStringLiteral("yMinExpr"), p.yMinExpr},
        {QStringLiteral("yMaxExpr"), p.yMaxExpr},
        {QStringLiteral("tMinExpr"), p.tMinExpr},
        {QStringLiteral("tMaxExpr"), p.tMaxExpr},
        {QStringLiteral("autoX"), p.autoX},
        {QStringLiteral("autoY"), p.autoY},
        {QStringLiteral("showGrid"), p.showGrid},
        {QStringLiteral("showLegend"), p.showLegend},
        {QStringLiteral("samples"), p.samples},
        {QStringLiteral("viewRotX"), p.viewRotX},
        {QStringLiteral("viewRotZ"), p.viewRotZ},
        {QStringLiteral("width"), p.width},
        {QStringLiteral("height"), p.height},
        {QStringLiteral("style"), p.style},
        {QStringLiteral("exportStyle"), p.exportStyle},
        {QStringLiteral("rawScript"), p.rawScript},
    };
}

QJsonObject McpTools::cellToJson(NotebookDocument *doc, int row, bool includeOutputs) const
{
    return cellToJson(doc, doc->activePageIndex(), row, includeOutputs);
}

QJsonObject McpTools::cellToJson(NotebookDocument *doc, int pageIndex, int row, bool includeOutputs) const
{
    const CellModel *model = doc->cellModelForPage(pageIndex);
    const NotebookCell *c = model ? model->cellAt(row) : nullptr;
    if (!c) {
        return {};
    }
    QJsonObject obj{
        {QStringLiteral("cell_id"), c->id},
        {QStringLiteral("row"), row},
        {QStringLiteral("type"), cellTypeString(c->type)},
        {QStringLiteral("title"), c->title},
    };
    if (const NotebookPage *page = doc->pageAt(pageIndex)) {
        obj.insert(QStringLiteral("page_id"), page->id);
    }
    if (c->type == CellType::Math) {
        obj.insert(QStringLiteral("input"), c->input);
        obj.insert(QStringLiteral("output_view"), c->outputViewMode);
        obj.insert(QStringLiteral("execution_count"), c->executionCount);
        obj.insert(QStringLiteral("busy"), c->busy);
        obj.insert(QStringLiteral("symbols"), symbolsToJsonArray(doc->symbolsForCell(c->id)));
        if (includeOutputs) {
            obj.insert(QStringLiteral("output_linear"), c->outputLinear);
            obj.insert(QStringLiteral("output_latex"), c->outputLatex);
            obj.insert(QStringLiteral("output_2d"), c->output2D);
            obj.insert(QStringLiteral("error"), c->errorMessage);
            obj.insert(QStringLiteral("has_captured_plot"), !c->capturedPlotScript.isEmpty());
            if (!c->capturedPlotError.isEmpty()) {
                obj.insert(QStringLiteral("captured_plot_error"), c->capturedPlotError);
            }
        }
    } else if (c->type == CellType::Plot) {
        obj.insert(QStringLiteral("plot"), plotSpecToJson(*c));
        obj.insert(QStringLiteral("busy"), c->plotBusy);
        if (includeOutputs) {
            obj.insert(QStringLiteral("has_rendered_plot"), !c->plotSvgPath.isEmpty());
            obj.insert(QStringLiteral("error"), c->plotError);
            obj.insert(QStringLiteral("revision"), c->plotRevision);
        }
    } else if (c->type == CellType::Lua) {
        obj.insert(QStringLiteral("input"), c->input);
        obj.insert(QStringLiteral("execution_count"), c->executionCount);
        obj.insert(QStringLiteral("busy"), c->busy);
        obj.insert(QStringLiteral("symbols"), symbolsToJsonArray(doc->symbolsForCell(c->id)));
        if (includeOutputs) {
            obj.insert(QStringLiteral("output"), c->luaOutput);
            obj.insert(QStringLiteral("has_value"), c->luaHasValue);
            obj.insert(QStringLiteral("error"), c->errorMessage);
        }
    } else if (c->type == CellType::Markdown) {
        obj.insert(QStringLiteral("input"), c->input);
        obj.insert(QStringLiteral("editing"), c->editing);
    } else if (c->type == CellType::Latex) {
        obj.insert(QStringLiteral("input"), c->input);
        obj.insert(QStringLiteral("editing"), c->editing);
        obj.insert(QStringLiteral("busy"), c->latexBusy);
        if (includeOutputs) {
            obj.insert(QStringLiteral("has_rendered_latex"), !c->latexSvgPath.isEmpty());
            obj.insert(QStringLiteral("fallback_native"), c->latexFallback);
            obj.insert(QStringLiteral("error"), c->latexError);
            obj.insert(QStringLiteral("revision"), c->latexRevision);
        }
    } else if (c->type == CellType::Image) {
        const bool hasContent = c->image.embedded ? !c->image.data.isEmpty() : !c->image.filePath.trimmed().isEmpty();
        QJsonObject imgObj{
            {QStringLiteral("embedded"), c->image.embedded},
            {QStringLiteral("mimeType"), c->image.mimeType},
            {QStringLiteral("filePath"), c->image.filePath},
            {QStringLiteral("caption"), c->image.caption},
            {QStringLiteral("widthPercent"), c->image.widthPercent},
            {QStringLiteral("alignment"), c->image.alignment},
            {QStringLiteral("hasContent"), hasContent},
            {QStringLiteral("byteSize"), static_cast<qint64>(c->image.data.size())},
            {QStringLiteral("naturalWidth"), c->imageNaturalWidth},
            {QStringLiteral("naturalHeight"), c->imageNaturalHeight},
        };
        if (includeOutputs) {
            imgObj.insert(QStringLiteral("error"), c->imageError);
            imgObj.insert(QStringLiteral("revision"), c->imageRevision);
        }
        obj.insert(QStringLiteral("image"), imgObj);
    }
    return obj;
}

bool McpTools::applyImageFields(NotebookDocument *doc, int row, const QJsonObject &image, QString *error) const
{
    const NotebookCell *cell = doc->cellModel()->cellAt(row);
    if (!cell || cell->type != CellType::Image) {
        if (error) *error = QStringLiteral("Target cell is not an image cell.");
        return false;
    }
    if (image.contains(QStringLiteral("filePath"))) {
        const QString path = image.value(QStringLiteral("filePath")).toString();
        const bool embed = image.contains(QStringLiteral("embed"))
                               ? image.value(QStringLiteral("embed")).toBool(true)
                               : cell->image.embedded;
        if (!doc->setImageFromFile(row, path, embed)) {
            if (error) *error = doc->lastError().isEmpty() ? QStringLiteral("Failed to load image file.") : doc->lastError();
            return false;
        }
    } else if (image.contains(QStringLiteral("embed"))) {
        const bool wantEmbed = image.value(QStringLiteral("embed")).toBool(true);
        if (wantEmbed && !cell->image.embedded) {
            if (!doc->convertImageToEmbedded(row)) {
                if (error) *error = doc->lastError().isEmpty() ? QStringLiteral("Failed to embed linked image.") : doc->lastError();
                return false;
            }
        } else if (!wantEmbed && cell->image.embedded) {
            if (!doc->convertImageToLinked(row)) {
                if (error) *error = doc->lastError().isEmpty() ? QStringLiteral("Failed to link embedded image.") : doc->lastError();
                return false;
            }
        }
    }

    if (image.contains(QStringLiteral("caption"))) {
        doc->setImageCaption(row, image.value(QStringLiteral("caption")).toString());
    }
    if (image.contains(QStringLiteral("widthPercent"))) {
        doc->setImageWidthPercent(row, image.value(QStringLiteral("widthPercent")).toInt(0));
    }
    if (image.contains(QStringLiteral("alignment"))) {
        doc->setImageAlignment(row, image.value(QStringLiteral("alignment")).toString());
    }
    return true;
}

void McpTools::applyPlotFields(NotebookDocument *doc, int row, const QJsonObject &plot) const
{
    CellModel *model = doc->cellModel();
    for (auto it = plot.begin(); it != plot.end(); ++it) {
        model->updatePlotField(row, it.key(), it.value().toVariant());
    }
}

QJsonObject McpTools::settingsToJson() const
{
    if (!m_settings) {
        return {};
    }
    return QJsonObject{
        {QStringLiteral("maxima_path"), m_settings->maximaPath()},
        {QStringLiteral("gnuplot_path"), m_settings->gnuplotPath()},
        {QStringLiteral("pdflatex_path"), m_settings->pdflatexPath()},
        {QStringLiteral("dvisvgm_path"), m_settings->dvisvgmPath()},
        {QStringLiteral("resolved_maxima_path"), m_settings->resolvedMaximaPath()},
        {QStringLiteral("resolved_gnuplot_path"), m_settings->resolvedGnuplotPath()},
        {QStringLiteral("resolved_pdflatex_path"), m_settings->resolvedPdflatexPath()},
        {QStringLiteral("resolved_dvisvgm_path"), m_settings->resolvedDvisvgmPath()},
        {QStringLiteral("maxima_available"), m_settings->maximaAvailable()},
        {QStringLiteral("gnuplot_available"), m_settings->gnuplotAvailable()},
        {QStringLiteral("pdflatex_available"), m_settings->pdflatexAvailable()},
        {QStringLiteral("dvisvgm_available"), m_settings->dvisvgmAvailable()},
        {QStringLiteral("latex_available"), m_settings->latexAvailable()},
        {QStringLiteral("use_pdflatex"), m_settings->usePdflatex()},
        {QStringLiteral("latex_pdflatex_active"), m_settings->latexPdflatexActive()},
        {QStringLiteral("numeric_precision"), m_settings->numericPrecision()},
        {QStringLiteral("prefer_float_output"), m_settings->preferFloatOutput()},
        {QStringLiteral("editor_font_size"), m_settings->editorFontSize()},
        {QStringLiteral("plot_width"), m_settings->plotWidth()},
        {QStringLiteral("plot_height"), m_settings->plotHeight()},
        {QStringLiteral("sync_plot_theme_with_breeze"), m_settings->syncPlotThemeWithBreeze()},
        {QStringLiteral("default_plot_style"), m_settings->defaultPlotStyle()},
        {QStringLiteral("default_export_plot_style"), m_settings->defaultExportPlotStyle()},
        {QStringLiteral("plot_config_auto_update"), m_settings->plotConfigAutoUpdate()},
        {QStringLiteral("default_output_view"), m_settings->defaultOutputView()},
        {QStringLiteral("format_maxima_symbols"), m_settings->formatMaximaSymbols()},
        {QStringLiteral("inline_completion_enabled"), m_settings->inlineCompletionEnabled()},
        {QStringLiteral("parameter_hints_enabled"), m_settings->parameterHintsEnabled()},
        {QStringLiteral("completion_min_prefix_length"), m_settings->completionMinPrefixLength()},
        {QStringLiteral("completion_insert_mode"), m_settings->completionInsertMode()},
        {QStringLiteral("mcp_enabled"), m_settings->mcpEnabled()},
        {QStringLiteral("mcp_allow_settings_changes"), m_settings->mcpAllowSettingsChanges()},
    };
}

QByteArray McpTools::renderSvgToPng(const QString &svgPath)
{
    if (svgPath.isEmpty() || !QFileInfo::exists(svgPath)) {
        return {};
    }
    QSvgRenderer renderer(svgPath);
    if (!renderer.isValid()) {
        return {};
    }
    QSize size = renderer.defaultSize();
    if (!size.isValid() || size.isEmpty()) {
        size = QSize(760, 440);
    }
    // Cap dimensions to avoid oversized base64 payloads.
    if (size.width() > 1600 || size.height() > 1200) {
        size.scale(1600, 1200, Qt::KeepAspectRatio);
    }
    QImage img(size, QImage::Format_ARGB32);
    img.fill(Qt::transparent);
    QPainter painter(&img);
    renderer.render(&painter);
    painter.end();

    QByteArray pngBytes;
    QBuffer buf(&pngBytes);
    if (!buf.open(QIODevice::WriteOnly)) {
        return {};
    }
    if (!img.save(&buf, "PNG")) {
        return {};
    }
    return pngBytes;
}

QJsonObject McpTools::plotResult(NotebookDocument *doc, const QString &cellId, bool timedOut) const
{
    if (!doc) {
        return errorResult(QStringLiteral("Notebook was closed while rendering plot."));
    }
    const CellLocation loc = doc->findCellById(cellId);
    if (!loc || !loc.cell) {
        return errorResult(QStringLiteral("Cell was deleted while rendering plot."));
    }
    const NotebookCell *c = loc.cell;
    QJsonObject meta = cellToJson(doc, loc.pageIndex, loc.row, true);
    meta.insert(QStringLiteral("notebook_id"), doc->id());
    meta.insert(QStringLiteral("timed_out"), timedOut);
    if (timedOut) {
        meta.insert(QStringLiteral("still_running"), true);
    }

    const QString svgPath = (c->type == CellType::Plot) ? c->plotSvgPath : c->capturedPlotSvgPath;
    const QString plotErr = (c->type == CellType::Plot) ? c->plotError : c->capturedPlotError;
    const QByteArray png = (!timedOut && plotErr.isEmpty()) ? renderSvgToPng(svgPath) : QByteArray();

    QJsonArray content;
    content.append(QJsonObject{
        {QStringLiteral("type"), QStringLiteral("text")},
        {QStringLiteral("text"), QString::fromUtf8(QJsonDocument(meta).toJson(QJsonDocument::Compact))},
    });
    if (!png.isEmpty()) {
        content.append(QJsonObject{
            {QStringLiteral("type"), QStringLiteral("image")},
            {QStringLiteral("data"), QString::fromLatin1(png.toBase64())},
            {QStringLiteral("mimeType"), QStringLiteral("image/png")},
        });
    }

    return QJsonObject{
        {QStringLiteral("content"), content},
        {QStringLiteral("isError"), !timedOut && !plotErr.isEmpty()},
    };
}

void McpTools::waitForPlot(NotebookDocument *doc,
                           const QString &cellId,
                           int timeoutMs,
                           const std::function<void()> &trigger,
                           const Done &done)
{
    struct WaitState {
        bool finished = false;
        QMetaObject::Connection plotConn;
        QMetaObject::Connection destroyConn;
        QMetaObject::Connection removedConn;
        QTimer *timer = nullptr;
    };
    auto state = std::make_shared<WaitState>();
    QPointer<NotebookDocument> safeDoc(doc);

    auto finish = [this, state, safeDoc, cellId, done](bool timedOut, bool removed = false) {
        if (state->finished) return;
        state->finished = true;
        QObject::disconnect(state->plotConn);
        QObject::disconnect(state->destroyConn);
        QObject::disconnect(state->removedConn);
        if (state->timer) {
            state->timer->stop();
            state->timer->deleteLater();
            state->timer = nullptr;
        }
        if (removed) {
            done(errorResult(QStringLiteral("Cell was deleted while rendering plot.")));
            return;
        }
        done(plotResult(safeDoc.data(), cellId, timedOut));
    };

    state->plotConn = connect(doc, &NotebookDocument::plotUpdated, this,
                              [cellId, finish](const QString &updatedId) {
                                  if (updatedId == cellId) {
                                      finish(false);
                                  }
                              });
    state->removedConn = connect(doc, &NotebookDocument::cellRemoved, this,
                                 [cellId, finish](const QString &removedId) {
                                     if (removedId == cellId) {
                                         finish(false, true);
                                     }
                                 });
    state->destroyConn = connect(doc, &QObject::destroyed, this, [finish]() {
        finish(false);
    });
    state->timer = new QTimer(this);
    state->timer->setSingleShot(true);
    connect(state->timer, &QTimer::timeout, this, [finish]() {
        finish(true);
    });
    state->timer->start(timeoutMs);

    trigger();
}

void McpTools::registerTools()
{
    registerWorkspaceTools();
    registerCellTools();
    registerPageTools();
    registerEvaluationTools();
    registerPlotTools();
    registerSessionTools();
    registerExportTools();
    registerReferenceTools();
    registerSettingsTools();
}

void McpTools::registerWorkspaceTools()
{
    addTool({
        QStringLiteral("list_notebooks"),
        QStringLiteral("List Open Notebooks"),
        QStringLiteral("List all open notebook tabs in SMaxPlus, including their IDs, indices, titles, file paths, dirty flags, and Maxima session status."),
        makeObjectSchema({}),
        true,
        false,
        nullptr,
        [this](const QJsonObject &, const Done &done) {
            if (!m_workspace) {
                done(errorResult(QStringLiteral("Workspace is not available.")));
                return;
            }
            QJsonArray arr;
            for (NotebookDocument *doc : m_workspace->documents()) {
                arr.append(notebookSummary(doc));
            }
            NotebookDocument *active = m_workspace->currentDocument();
            done(jsonResult(QJsonObject{
                {QStringLiteral("notebooks"), arr},
                {QStringLiteral("active_notebook_id"), active ? active->id() : QString()},
            }));
        },
    });

    addTool({
        QStringLiteral("get_notebook"),
        QStringLiteral("Get Notebook Details"),
        QStringLiteral("Return metadata, pages, and cells (with inputs, outputs, and plot specifications) for a notebook. "
                       "The top-level cells array is the active page unless page_id is given."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
            {QStringLiteral("page_id"), pageIdProp()},
        }),
        true,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            int pageIndex = doc->activePageIndex();
            if (args.contains(QStringLiteral("page_id"))) {
                const QString requestedPageId = args.value(QStringLiteral("page_id")).toString();
                pageIndex = doc->pageIndexOfId(requestedPageId);
                if (pageIndex < 0) {
                    done(errorResult(QStringLiteral("Page not found: %1").arg(requestedPageId)));
                    return;
                }
            }
            QJsonObject out = notebookSummary(doc);
            QJsonArray pagesArr;
            for (int p = 0; p < doc->pageCount(); ++p) {
                QJsonObject pageObj = pageSummaryJson(doc, p);
                QJsonArray pageCells;
                const CellModel *model = doc->cellModelForPage(p);
                for (int i = 0; model && i < model->rowCount(); ++i) {
                    pageCells.append(cellToJson(doc, p, i, true));
                }
                pageObj.insert(QStringLiteral("cells"), pageCells);
                pagesArr.append(pageObj);
            }
            out.insert(QStringLiteral("pages"), pagesArr);
            out.insert(QStringLiteral("symbols"), symbolsToJsonArray(doc->sharedSymbols()));
            QJsonArray cells;
            const CellModel *model = doc->cellModelForPage(pageIndex);
            for (int i = 0; model && i < model->rowCount(); ++i) {
                cells.append(cellToJson(doc, pageIndex, i, true));
            }
            out.insert(QStringLiteral("cells"), cells);
            if (const NotebookPage *page = doc->pageAt(pageIndex)) {
                out.insert(QStringLiteral("page_id"), page->id);
            }
            done(jsonResult(out));
        },
    });

    addTool({
        QStringLiteral("new_notebook"),
        QStringLiteral("Create New Notebook"),
        QStringLiteral("Create a new notebook tab and make it active."),
        makeObjectSchema({
            {QStringLiteral("title"), schemaProp(QStringLiteral("string"), QStringLiteral("Optional title for the new notebook."))},
        }),
        false,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            if (!m_workspace) {
                done(errorResult(QStringLiteral("Workspace is not available.")));
                return;
            }
            NotebookDocument *doc = m_workspace->createNotebook();
            const QString title = args.value(QStringLiteral("title")).toString().trimmed();
            if (!title.isEmpty()) {
                doc->loadTitle(title);
            }
            QJsonObject out = notebookSummary(doc);
            QJsonArray cells;
            for (int i = 0; i < doc->cellModel()->rowCount(); ++i) {
                cells.append(cellToJson(doc, i, true));
            }
            out.insert(QStringLiteral("cells"), cells);
            done(jsonResult(out));
        },
    });

    addTool({
        QStringLiteral("open_notebook"),
        QStringLiteral("Open Notebook File"),
        QStringLiteral("Open an existing .smax notebook file from an absolute path into a new tab."),
        makeObjectSchema({
            {QStringLiteral("path"), schemaProp(QStringLiteral("string"), QStringLiteral("Absolute path to the .smax file."))},
        }, {QStringLiteral("path")}),
        false,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            if (!m_workspace) {
                done(errorResult(QStringLiteral("Workspace is not available.")));
                return;
            }
            const QString path = args.value(QStringLiteral("path")).toString();
            QString err;
            if (!validateAbsolutePath(path, &err)) {
                done(errorResult(err));
                return;
            }
            NotebookDocument *doc = m_workspace->openNotebookFile(path, &err);
            if (!doc) {
                done(errorResult(err.isEmpty() ? QStringLiteral("Failed to open notebook.") : err));
                return;
            }
            QJsonObject out = notebookSummary(doc);
            QJsonArray cells;
            for (int i = 0; i < doc->cellModel()->rowCount(); ++i) {
                cells.append(cellToJson(doc, i, true));
            }
            out.insert(QStringLiteral("cells"), cells);
            done(jsonResult(out));
        },
    });

    addTool({
        QStringLiteral("save_notebook"),
        QStringLiteral("Save Notebook"),
        QStringLiteral("Save a notebook to its existing file path. Fails if the notebook has not been saved before (use save_notebook_as)."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
        }),
        false,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            if (!m_workspace->saveNotebook(doc, QString(), &err)) {
                done(errorResult(err));
                return;
            }
            done(jsonResult(notebookSummary(doc)));
        },
    });

    addTool({
        QStringLiteral("save_notebook_as"),
        QStringLiteral("Save Notebook As"),
        QStringLiteral("Save a notebook to an absolute .smax file path. Refuses to overwrite an existing file unless overwrite is true."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
            {QStringLiteral("path"), schemaProp(QStringLiteral("string"), QStringLiteral("Absolute destination file path (.smax is appended if missing)."))},
            {QStringLiteral("overwrite"), schemaProp(QStringLiteral("boolean"), QStringLiteral("Must be true to overwrite an existing file."))},
        }, {QStringLiteral("path")}),
        false,
        true,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            const QString rawPath = args.value(QStringLiteral("path")).toString();
            if (!validateAbsolutePath(rawPath, &err)) {
                done(errorResult(err));
                return;
            }
            const QString path = WorkspaceManager::pathWithExtension(rawPath, QStringLiteral("smax"));
            const bool overwrite = args.value(QStringLiteral("overwrite")).toBool(false);
            if (QFileInfo::exists(path) && !overwrite) {
                done(errorResult(QStringLiteral("File already exists: %1. Pass overwrite: true to replace it.").arg(path)));
                return;
            }
            if (!m_workspace->saveNotebook(doc, path, &err)) {
                done(errorResult(err));
                return;
            }
            done(jsonResult(notebookSummary(doc)));
        },
    });

    addTool({
        QStringLiteral("close_notebook"),
        QStringLiteral("Close Notebook"),
        QStringLiteral("Close a notebook tab. Refuses to close a notebook with unsaved changes unless discard_changes is true."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
            {QStringLiteral("discard_changes"), schemaProp(QStringLiteral("boolean"), QStringLiteral("Must be true to close a notebook with unsaved changes."))},
        }),
        false,
        true,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            const bool discard = args.value(QStringLiteral("discard_changes")).toBool(false);
            if (doc->isDirty() && !discard) {
                done(errorResult(QStringLiteral("Notebook '%1' has unsaved changes. Save it first or pass discard_changes: true.").arg(doc->title())));
                return;
            }
            const QString closedId = doc->id();
            m_workspace->closeDocument(doc);
            NotebookDocument *active = m_workspace->currentDocument();
            done(jsonResult(QJsonObject{
                {QStringLiteral("closed_notebook_id"), closedId},
                {QStringLiteral("active_notebook_id"), active ? active->id() : QString()},
            }));
        },
    });

    addTool({
        QStringLiteral("set_active_notebook"),
        QStringLiteral("Switch Active Notebook"),
        QStringLiteral("Switch the active tab in SMaxPlus to the given notebook."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), schemaProp(QStringLiteral("string"), QStringLiteral("ID of the notebook tab to activate."))},
        }, {QStringLiteral("notebook_id")}),
        false,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            if (args.value(QStringLiteral("notebook_id")).toString().trimmed().isEmpty()) {
                done(errorResult(i18n("Missing required argument: notebook_id.")));
                return;
            }
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            const int idx = m_workspace->indexOfDocument(doc);
            m_workspace->setCurrentIndex(idx);
            done(jsonResult(notebookSummary(doc)));
        },
    });

    addTool({
        QStringLiteral("update_notebook_config"),
        QStringLiteral("Update Notebook Configuration"),
        QStringLiteral("Update per-notebook settings such as the notebook title, custom LaTeX preamble, or report export options."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
            {QStringLiteral("title"), schemaProp(QStringLiteral("string"), QStringLiteral("New notebook title."))},
            {QStringLiteral("latex_preamble"), schemaProp(QStringLiteral("string"), QStringLiteral("Custom LaTeX preamble lines (\\usepackage, \\newcommand, etc.) included when compiling LaTeX cells and exporting .tex."))},
            {QStringLiteral("export_math2d_as_latex"), schemaProp(QStringLiteral("boolean"), QStringLiteral("Export 2D Math cells as proper LaTeX instead of a graphic."))},
            {QStringLiteral("export_pdf_cell_frames"), schemaProp(QStringLiteral("boolean"), QStringLiteral("Include notebook-style cell frames and badges in PDF export."))},
            {QStringLiteral("export_tex_numbered_headings"), schemaProp(QStringLiteral("boolean"), QStringLiteral("Use numbered section headings (\\section) instead of unnumbered (\\section*) when converting Markdown notes to TeX."))},
        }),
        false,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            if (args.contains(QStringLiteral("title"))) {
                doc->setTitle(args.value(QStringLiteral("title")).toString());
            }
            if (args.contains(QStringLiteral("latex_preamble"))) {
                doc->setLatexPreamble(args.value(QStringLiteral("latex_preamble")).toString());
            }
            if (args.contains(QStringLiteral("export_math2d_as_latex"))) {
                doc->setExportMath2dAsLatex(args.value(QStringLiteral("export_math2d_as_latex")).toBool());
            }
            if (args.contains(QStringLiteral("export_pdf_cell_frames"))) {
                doc->setExportPdfCellFrames(args.value(QStringLiteral("export_pdf_cell_frames")).toBool());
            }
            if (args.contains(QStringLiteral("export_tex_numbered_headings"))) {
                doc->setExportTexNumberedHeadings(args.value(QStringLiteral("export_tex_numbered_headings")).toBool());
            }
            done(jsonResult(notebookSummary(doc)));
        },
    });
}

void McpTools::registerCellTools()
{
    addTool({
        QStringLiteral("list_cells"),
        QStringLiteral("List Cells"),
        QStringLiteral("List cells in a notebook page in order, with their IDs, rows, types, inputs, and optionally outputs. "
                       "Defaults to the active page; pass page_id for another page."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
            {QStringLiteral("page_id"), pageIdProp()},
            {QStringLiteral("include_outputs"), schemaProp(QStringLiteral("boolean"), QStringLiteral("Include cell outputs (default true)."))},
        }),
        true,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            int pageIndex = doc->activePageIndex();
            if (args.contains(QStringLiteral("page_id"))) {
                const QString requestedPageId = args.value(QStringLiteral("page_id")).toString();
                pageIndex = doc->pageIndexOfId(requestedPageId);
                if (pageIndex < 0) {
                    done(errorResult(QStringLiteral("Page not found: %1").arg(requestedPageId)));
                    return;
                }
            }
            const bool includeOutputs = args.value(QStringLiteral("include_outputs")).toBool(true);
            QJsonArray cells;
            const CellModel *model = doc->cellModelForPage(pageIndex);
            for (int i = 0; model && i < model->rowCount(); ++i) {
                cells.append(cellToJson(doc, pageIndex, i, includeOutputs));
            }
            QJsonObject out{
                {QStringLiteral("notebook_id"), doc->id()},
                {QStringLiteral("page_count"), doc->pageCount()},
                {QStringLiteral("cells"), cells},
                {QStringLiteral("cell_count"), model ? model->rowCount() : 0},
            };
            if (const NotebookPage *page = doc->pageAt(pageIndex)) {
                out.insert(QStringLiteral("page_id"), page->id);
            }
            done(jsonResult(out));
        },
    });

    addTool({
        QStringLiteral("get_cell"),
        QStringLiteral("Get Cell"),
        QStringLiteral("Read a single cell's input, output, plot configuration, and status by cell_id."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
            {QStringLiteral("cell_id"), cellIdProp()},
        }, {QStringLiteral("cell_id")}),
        true,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            const QString cellId = args.value(QStringLiteral("cell_id")).toString();
            const CellLocation loc = doc->findCellById(cellId);
            if (!loc) {
                done(errorResult(QStringLiteral("Cell not found: %1").arg(cellId)));
                return;
            }
            QJsonObject out = cellToJson(doc, loc.pageIndex, loc.row, true);
            out.insert(QStringLiteral("notebook_id"), doc->id());
            done(jsonResult(out));
        },
    });

    addTool({
        QStringLiteral("add_cell"),
        QStringLiteral("Add Cell"),
        QStringLiteral("Insert a new math, plot, markdown, latex, lua, or image cell into a notebook."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
            {QStringLiteral("page_id"), pageIdProp()},
            {QStringLiteral("type"), schemaEnum({QStringLiteral("math"), QStringLiteral("plot"), QStringLiteral("markdown"), QStringLiteral("latex"), QStringLiteral("lua"), QStringLiteral("image")},
                                                QStringLiteral("Cell type to add."))},
            {QStringLiteral("input"), schemaProp(QStringLiteral("string"), QStringLiteral("Initial input text (for math, markdown, latex, or lua cells)."))},
            {QStringLiteral("title"), schemaProp(QStringLiteral("string"), QStringLiteral("Optional cell title shown in the header and outline."))},
            {QStringLiteral("position"), schemaProp(QStringLiteral("integer"), QStringLiteral("0-based insertion index. Omit to append at the end."))},
            {QStringLiteral("after_cell_id"), schemaProp(QStringLiteral("string"), QStringLiteral("Insert immediately after this cell ID (alternative to position)."))},
            {QStringLiteral("plot"), plotSpecSchema()},
            {QStringLiteral("image"), imageSpecSchema()},
            {QStringLiteral("output_view"), schemaEnum({QStringLiteral("math2d"), QStringLiteral("unicode2d"),
                                                        QStringLiteral("linear"), QStringLiteral("latex"),
                                                        QStringLiteral("maxima")},
                                                       QStringLiteral("Output display mode for math cells."))},
        }, {QStringLiteral("type")}),
        false,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            const QString typeStr = args.value(QStringLiteral("type")).toString();
            if (typeStr != QStringLiteral("math")
                && typeStr != QStringLiteral("plot")
                && typeStr != QStringLiteral("markdown")
                && typeStr != QStringLiteral("latex")
                && typeStr != QStringLiteral("lua")
                && typeStr != QStringLiteral("image")) {
                done(errorResult(QStringLiteral("Invalid cell type: %1 (expected math, plot, markdown, latex, lua, or image).").arg(typeStr)));
                return;
            }
            if (args.contains(QStringLiteral("output_view"))) {
                const QString ov = args.value(QStringLiteral("output_view")).toString();
                if (!isValidOutputView(ov)) {
                    done(errorResult(QStringLiteral("Invalid output_view: %1").arg(ov)));
                    return;
                }
            }

            int targetPageIndex = doc->activePageIndex();
            if (args.contains(QStringLiteral("page_id"))) {
                const QString requestedPageId = args.value(QStringLiteral("page_id")).toString();
                targetPageIndex = doc->pageIndexOfId(requestedPageId);
                if (targetPageIndex < 0) {
                    done(errorResult(QStringLiteral("Page not found: %1").arg(requestedPageId)));
                    return;
                }
            }
            CellModel *targetModel = doc->cellModelForPage(targetPageIndex);
            if (!targetModel) {
                done(errorResult(QStringLiteral("Page is not available.")));
                return;
            }

            const QJsonValue input = args.value(QStringLiteral("input"));
            if (!input.isUndefined() && !input.isString()) {
                done(errorResult(i18n("input must be a string.")));
                return;
            }

            const QJsonValue title = args.value(QStringLiteral("title"));
            if (!title.isUndefined() && !title.isString()) {
                done(errorResult(i18n("title must be a string.")));
                return;
            }

            int insertRow = -1;
            const QString afterId = args.value(QStringLiteral("after_cell_id")).toString();
            if (!afterId.isEmpty()) {
                const int afterRow = targetModel->indexOfId(afterId);
                if (afterRow < 0) {
                    done(errorResult(QStringLiteral("after_cell_id not found: %1").arg(afterId)));
                    return;
                }
                insertRow = afterRow + 1;
            } else if (args.contains(QStringLiteral("position"))) {
                const int pos = args.value(QStringLiteral("position")).toInt(-1);
                if (pos < 0 || pos > targetModel->rowCount()) {
                    done(errorResult(QStringLiteral("position out of range: %1").arg(pos)));
                    return;
                }
                insertRow = pos;
            }

            const QJsonValue plot = args.value(QStringLiteral("plot"));
            static const QJsonObject plotSchema = plotSpecSchema();
            if (typeStr == QStringLiteral("plot") && !plot.isUndefined() && !validateCellFields(plot, plotSchema, err)) {
                done(errorResult(err));
                return;
            }
            ImageSpec imageSpec;
            const QJsonValue image = args.value(QStringLiteral("image"));
            if (typeStr == QStringLiteral("image") && !image.isUndefined()) {
                if (!validateImageFields(image, err)) {
                    done(errorResult(err));
                    return;
                }
                const QJsonObject fields = image.toObject();
                const bool embed = fields.value(QStringLiteral("embed")).toBool(true);
                if (fields.contains(QStringLiteral("filePath"))) {
                    if (!doc->loadImageSpecFromFile(fields.value(QStringLiteral("filePath")).toString(), embed, imageSpec, err)) {
                        done(errorResult(err));
                        return;
                    }
                } else if (!embed) {
                    done(errorResult(i18n("A filePath is required for a linked image.")));
                    return;
                }
                imageSpec.caption = fields.value(QStringLiteral("caption")).toString();
                imageSpec.widthPercent = fields.value(QStringLiteral("widthPercent")).toInt();
                imageSpec.alignment = fields.value(QStringLiteral("alignment")).toString(imageSpec.alignment);
            }

            const QString previousPageId = doc->activePageId();
            if (targetPageIndex != doc->activePageIndex()) {
                doc->setActivePageById(doc->pageAt(targetPageIndex)->id);
            }

            QString newId;
            if (typeStr == QStringLiteral("math")) {
                newId = doc->addMathCell(insertRow);
            } else if (typeStr == QStringLiteral("plot")) {
                newId = doc->addPlotCell(insertRow);
            } else if (typeStr == QStringLiteral("latex")) {
                newId = doc->addLatexCell(insertRow);
            } else if (typeStr == QStringLiteral("lua")) {
                newId = doc->addLuaCell(insertRow);
            } else if (typeStr == QStringLiteral("image")) {
                newId = doc->addImageCell(insertRow, std::move(imageSpec));
            } else {
                newId = doc->addMarkdownCell(insertRow);
            }

            const int row = targetModel->indexOfId(newId);
            if (!input.isUndefined() && typeStr != QStringLiteral("plot") && typeStr != QStringLiteral("image")) {
                targetModel->updateInput(row, input.toString());
                if (typeStr == QStringLiteral("markdown")) {
                    targetModel->setEditing(row, false);
                } else if (typeStr == QStringLiteral("latex")) {
                    doc->renderLatexCell(row, true);
                }
            }
            if (args.contains(QStringLiteral("output_view")) && typeStr == QStringLiteral("math")) {
                targetModel->updateOutputViewMode(row, args.value(QStringLiteral("output_view")).toString());
            }
            if (!title.isUndefined()) {
                doc->cellModel()->updateTitle(row, title.toString());
            }
            if (typeStr == QStringLiteral("plot")) {
                applyPlotFields(doc, row, plot.toObject());
            }
            if (doc->activePageId() != previousPageId) {
                doc->setActivePageById(previousPageId);
            }

            QJsonObject out = cellToJson(doc, targetPageIndex, row, true);
            out.insert(QStringLiteral("notebook_id"), doc->id());
            done(jsonResult(out));
        },
    });

    addTool({
        QStringLiteral("update_cell"),
        QStringLiteral("Update Cell"),
        QStringLiteral("Update a cell's input text, title, plot or image fields, output view mode, or markdown/latex editing state."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
            {QStringLiteral("cell_id"), cellIdProp()},
            {QStringLiteral("input"), schemaProp(QStringLiteral("string"), QStringLiteral("New input text (math, lua, markdown, or latex cells)."))},
            {QStringLiteral("title"), schemaProp(QStringLiteral("string"), QStringLiteral("New cell title (pass an empty string to clear and fall back to the expression/summary)."))},
            {QStringLiteral("plot"), plotSpecSchema()},
            {QStringLiteral("image"), imageSpecSchema()},
            {QStringLiteral("output_view"), schemaEnum({QStringLiteral("math2d"), QStringLiteral("unicode2d"),
                                                        QStringLiteral("linear"), QStringLiteral("latex"),
                                                        QStringLiteral("maxima")},
                                                       QStringLiteral("Output display mode for math cells."))},
            {QStringLiteral("editing"), schemaProp(QStringLiteral("boolean"), QStringLiteral("Editing mode flag (markdown or latex cells)."))},
        }, {QStringLiteral("cell_id")}),
        false,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            const QString cellId = args.value(QStringLiteral("cell_id")).toString();
            const CellLocation loc = doc->findCellById(cellId);
            if (!loc) {
                done(errorResult(QStringLiteral("Cell not found: %1").arg(cellId)));
                return;
            }
            const QString previousPageId = doc->activePageId();
            const int row = loc.row;
            const CellType type = loc.cell->type;
            const QJsonValue outputView = args.value(QStringLiteral("output_view"));
            if (!outputView.isUndefined() && !isValidOutputView(outputView.toString())) {
                done(errorResult(QStringLiteral("Invalid output_view: %1").arg(outputView.toString())));
                return;
            }
            const QJsonValue input = args.value(QStringLiteral("input"));
            if (!input.isUndefined()) {
                if (type == CellType::Plot || type == CellType::Image) {
                    done(errorResult(type == CellType::Plot
                                         ? QStringLiteral("Plot cells use the 'plot' object rather than 'input'.")
                                         : QStringLiteral("Image cells use the 'image' object rather than 'input'.")));
                    return;
                }
                if (!input.isString()) {
                    done(errorResult(i18n("input must be a string.")));
                    return;
                }
            }

            const QJsonValue editing = args.value(QStringLiteral("editing"));
            if (!editing.isUndefined() && !editing.isBool()) {
                done(errorResult(i18n("editing must be a boolean.")));
                return;
            }

            const QJsonValue title = args.value(QStringLiteral("title"));
            if (!title.isUndefined() && !title.isString()) {
                done(errorResult(i18n("title must be a string.")));
                return;
            }

            const QJsonValue plot = args.value(QStringLiteral("plot"));
            static const QJsonObject plotSchema = plotSpecSchema();
            if (!plot.isUndefined()) {
                if (type != CellType::Plot) {
                    done(errorResult(QStringLiteral("Only plot cells accept 'plot' fields.")));
                    return;
                }
                if (!validateCellFields(plot, plotSchema, err)) {
                    done(errorResult(err));
                    return;
                }
            }

            const QJsonValue image = args.value(QStringLiteral("image"));
            if (!image.isUndefined() && type != CellType::Image) {
                done(errorResult(QStringLiteral("Only image cells accept 'image' fields.")));
                return;
            }
            if (!image.isUndefined() && !validateImageFields(image, err)) {
                done(errorResult(err));
                return;
            }

            if (loc.pageId != previousPageId) {
                doc->setActivePageById(loc.pageId);
            }
            if (!image.isUndefined() && !applyImageFields(doc, row, image.toObject(), &err)) {
                if (doc->activePageId() != previousPageId) {
                    doc->setActivePageById(previousPageId);
                }
                done(errorResult(err));
                return;
            }
            if (!outputView.isUndefined()) {
                doc->cellModel()->updateOutputViewMode(row, outputView.toString());
            }
            if (!input.isUndefined()) {
                doc->cellModel()->updateInput(row, input.toString());
            }
            if (!title.isUndefined()) {
                doc->cellModel()->updateTitle(row, title.toString());
            }
            if (!editing.isUndefined() && (type == CellType::Markdown || type == CellType::Latex)) {
                doc->cellModel()->setEditing(row, editing.toBool());
            }
            if (!plot.isUndefined()) {
                applyPlotFields(doc, row, plot.toObject());
            }

            if (doc->activePageId() != previousPageId) {
                doc->setActivePageById(previousPageId);
            }
            QJsonObject out = cellToJson(doc, loc.pageIndex, row, true);
            out.insert(QStringLiteral("notebook_id"), doc->id());
            done(jsonResult(out));
        },
    });

    addTool({
        QStringLiteral("delete_cell"),
        QStringLiteral("Delete Cell"),
        QStringLiteral("Remove a cell from a notebook by cell_id."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
            {QStringLiteral("cell_id"), cellIdProp()},
        }, {QStringLiteral("cell_id")}),
        false,
        true,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            const int row = resolveCellRow(doc, args, &err);
            if (row < 0) {
                done(errorResult(err));
                return;
            }
            const QString cellId = doc->cellModel()->cellAt(row)->id;
            doc->removeCell(row);
            done(jsonResult(QJsonObject{
                {QStringLiteral("notebook_id"), doc->id()},
                {QStringLiteral("deleted_cell_id"), cellId},
                {QStringLiteral("cell_count"), doc->totalCellCount()},
            }));
        },
    });

    addTool({
        QStringLiteral("move_cell"),
        QStringLiteral("Move Cell"),
        QStringLiteral("Move a cell to a new 0-based row position within its notebook."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
            {QStringLiteral("cell_id"), cellIdProp()},
            {QStringLiteral("position"), schemaProp(QStringLiteral("integer"), QStringLiteral("Target 0-based row index."))},
        }, {QStringLiteral("cell_id"), QStringLiteral("position")}),
        false,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            const int fromRow = resolveCellRow(doc, args, &err);
            if (fromRow < 0) {
                done(errorResult(err));
                return;
            }
            const int toRow = args.value(QStringLiteral("position")).toInt(-1);
            if (toRow < 0 || toRow >= doc->cellModel()->rowCount()) {
                done(errorResult(QStringLiteral("Target position out of range: %1").arg(toRow)));
                return;
            }
            const QString cellId = doc->cellModel()->cellAt(fromRow)->id;
            doc->moveCell(fromRow, toRow);
            const int newRow = doc->cellModel()->indexOfId(cellId);
            QJsonObject out = cellToJson(doc, newRow, false);
            out.insert(QStringLiteral("notebook_id"), doc->id());
            done(jsonResult(out));
        },
    });

    addTool({
        QStringLiteral("undo"),
        QStringLiteral("Undo Notebook Edit"),
        QStringLiteral("Undo the most recent edit in a notebook."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
        }),
        false,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            if (!doc->canUndo()) {
                done(errorResult(QStringLiteral("Nothing to undo.")));
                return;
            }
            const QString undone = doc->undoText();
            doc->undo();
            QJsonObject out = notebookSummary(doc);
            out.insert(QStringLiteral("undone_action"), undone);
            done(jsonResult(out));
        },
    });

    addTool({
        QStringLiteral("redo"),
        QStringLiteral("Redo Notebook Edit"),
        QStringLiteral("Redo the most recently undone edit in a notebook."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
        }),
        false,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            if (!doc->canRedo()) {
                done(errorResult(QStringLiteral("Nothing to redo.")));
                return;
            }
            const QString redone = doc->redoText();
            doc->redo();
            QJsonObject out = notebookSummary(doc);
            out.insert(QStringLiteral("redone_action"), redone);
            done(jsonResult(out));
        },
    });
}

void McpTools::registerPageTools()
{
    addTool({
        QStringLiteral("list_pages"),
        QStringLiteral("List Notebook Pages"),
        QStringLiteral("List all pages in a notebook in order, including IDs, titles, cell counts, and which page is active."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
        }),
        true,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            QJsonArray pages;
            for (int pageIndex = 0; pageIndex < doc->pageCount(); ++pageIndex) {
                pages.append(pageSummaryJson(doc, pageIndex));
            }
            done(jsonResult(QJsonObject{
                {QStringLiteral("notebook_id"), doc->id()},
                {QStringLiteral("active_page_id"), doc->activePageId()},
                {QStringLiteral("pages"), pages},
            }));
        },
    });

    addTool({
        QStringLiteral("add_page"),
        QStringLiteral("Add Notebook Page"),
        QStringLiteral("Append or insert a new page, optionally with an initial empty Math cell, and optionally switch to it."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
            {QStringLiteral("title"), schemaProp(QStringLiteral("string"), QStringLiteral("Optional page title (defaults to the next unused 'Page N')."))},
            {QStringLiteral("index"), schemaProp(QStringLiteral("integer"), QStringLiteral("0-based insertion index. Omit to append."))},
            {QStringLiteral("with_math_cell"), schemaProp(QStringLiteral("boolean"), QStringLiteral("Add an initial empty Math cell (default true)."))},
            {QStringLiteral("switch_to"), schemaProp(QStringLiteral("boolean"), QStringLiteral("Make the new page active (default true)."))},
        }),
        false,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            const QString title = args.value(QStringLiteral("title")).toString();
            const int index = args.contains(QStringLiteral("index"))
                                  ? args.value(QStringLiteral("index")).toInt(-1)
                                  : -1;
            const bool withMathCell = args.value(QStringLiteral("with_math_cell")).toBool(true);
            const bool switchTo = args.value(QStringLiteral("switch_to")).toBool(true);
            const QString pageId = doc->addPage(title, index, withMathCell, switchTo);
            const int pageIndex = doc->pageIndexOfId(pageId);
            if (pageIndex < 0) {
                done(errorResult(QStringLiteral("Failed to add page.")));
                return;
            }
            QJsonObject out = pageSummaryJson(doc, pageIndex);
            out.insert(QStringLiteral("notebook_id"), doc->id());
            done(jsonResult(out));
        },
    });

    addTool({
        QStringLiteral("rename_page"),
        QStringLiteral("Rename Notebook Page"),
        QStringLiteral("Rename a page. Titles must not be empty."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
            {QStringLiteral("page_id"), pageIdProp()},
            {QStringLiteral("title"), schemaProp(QStringLiteral("string"), QStringLiteral("New page title."))},
        }, {QStringLiteral("page_id"), QStringLiteral("title")}),
        false,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            const QString pageId = args.value(QStringLiteral("page_id")).toString();
            const QString title = args.value(QStringLiteral("title")).toString().trimmed();
            if (title.isEmpty()) {
                done(errorResult(QStringLiteral("Page title must not be empty.")));
                return;
            }
            if (!doc->renamePageById(pageId, title)) {
                done(errorResult(QStringLiteral("Page not found: %1").arg(pageId)));
                return;
            }
            QJsonObject out = pageSummaryJson(doc, doc->pageIndexOfId(pageId));
            out.insert(QStringLiteral("notebook_id"), doc->id());
            done(jsonResult(out));
        },
    });

    addTool({
        QStringLiteral("delete_page"),
        QStringLiteral("Delete Notebook Page"),
        QStringLiteral("Delete a page. The final remaining page cannot be deleted."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
            {QStringLiteral("page_id"), pageIdProp()},
        }, {QStringLiteral("page_id")}),
        false,
        true,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            if (doc->pageCount() <= 1) {
                done(errorResult(QStringLiteral("The final remaining page cannot be deleted.")));
                return;
            }
            const QString pageId = args.value(QStringLiteral("page_id")).toString();
            if (!doc->removePageById(pageId)) {
                done(errorResult(QStringLiteral("Page not found: %1").arg(pageId)));
                return;
            }
            done(jsonResult(QJsonObject{
                {QStringLiteral("notebook_id"), doc->id()},
                {QStringLiteral("deleted_page_id"), pageId},
                {QStringLiteral("page_count"), doc->pageCount()},
                {QStringLiteral("active_page_id"), doc->activePageId()},
            }));
        },
    });

    addTool({
        QStringLiteral("move_page"),
        QStringLiteral("Move Notebook Page"),
        QStringLiteral("Move a page to a new 0-based position in the page order."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
            {QStringLiteral("page_id"), pageIdProp()},
            {QStringLiteral("target_index"), schemaProp(QStringLiteral("integer"), QStringLiteral("Target 0-based page index."))},
        }, {QStringLiteral("page_id"), QStringLiteral("target_index")}),
        false,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            const QString pageId = args.value(QStringLiteral("page_id")).toString();
            const int fromIndex = doc->pageIndexOfId(pageId);
            if (fromIndex < 0) {
                done(errorResult(QStringLiteral("Page not found: %1").arg(pageId)));
                return;
            }
            const int targetIndex = args.value(QStringLiteral("target_index")).toInt(-1);
            if (targetIndex < 0 || targetIndex >= doc->pageCount()) {
                done(errorResult(QStringLiteral("Target page index out of range: %1").arg(targetIndex)));
                return;
            }
            if (fromIndex != targetIndex && !doc->movePage(fromIndex, targetIndex)) {
                done(errorResult(QStringLiteral("Could not move page.")));
                return;
            }
            QJsonObject out = pageSummaryJson(doc, doc->pageIndexOfId(pageId));
            out.insert(QStringLiteral("notebook_id"), doc->id());
            done(jsonResult(out));
        },
    });

    addTool({
        QStringLiteral("select_page"),
        QStringLiteral("Select Notebook Page"),
        QStringLiteral("Make a page the active page in a notebook."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
            {QStringLiteral("page_id"), pageIdProp()},
        }, {QStringLiteral("page_id")}),
        false,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            const QString pageId = args.value(QStringLiteral("page_id")).toString();
            if (!doc->setActivePageById(pageId)) {
                done(errorResult(QStringLiteral("Page not found: %1").arg(pageId)));
                return;
            }
            QJsonObject out = pageSummaryJson(doc, doc->activePageIndex());
            out.insert(QStringLiteral("notebook_id"), doc->id());
            out.insert(QStringLiteral("active_page_id"), doc->activePageId());
            done(jsonResult(out));
        },
    });

    addTool({
        QStringLiteral("move_cell_to_page"),
        QStringLiteral("Move Cell to Page"),
        QStringLiteral("Move a cell to another page, optionally at a specific row index."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
            {QStringLiteral("cell_id"), cellIdProp()},
            {QStringLiteral("target_page_id"), pageIdProp()},
            {QStringLiteral("target_index"), schemaProp(QStringLiteral("integer"), QStringLiteral("0-based target row. Omit to append."))},
        }, {QStringLiteral("cell_id"), QStringLiteral("target_page_id")}),
        false,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            const QString cellId = args.value(QStringLiteral("cell_id")).toString();
            const QString targetPageId = args.value(QStringLiteral("target_page_id")).toString();
            const int targetIndex = args.value(QStringLiteral("target_index")).toInt(-1);
            const CellLocation source = doc->findCellById(cellId);
            if (!source) {
                done(errorResult(QStringLiteral("Cell not found: %1").arg(cellId)));
                return;
            }
            const int targetPageIndex = doc->pageIndexOfId(targetPageId);
            if (targetPageIndex < 0) {
                done(errorResult(QStringLiteral("Page not found: %1").arg(targetPageId)));
                return;
            }
            if (source.pageIndex == targetPageIndex && targetIndex >= 0) {
                const CellModel *targetModel = doc->cellModelForPage(targetPageIndex);
                if (!targetModel || targetIndex >= targetModel->rowCount()) {
                    done(errorResult(QStringLiteral("Target row out of range: %1").arg(targetIndex)));
                    return;
                }
            }
            if (!doc->moveCellToPage(cellId, targetPageId, targetIndex)) {
                done(errorResult(QStringLiteral("Could not move cell: %1").arg(cellId)));
                return;
            }
            const CellLocation loc = doc->findCellById(cellId);
            if (!loc) {
                done(errorResult(QStringLiteral("Cell was not found after moving.")));
                return;
            }
            done(jsonResult(QJsonObject{
                {QStringLiteral("notebook_id"), doc->id()},
                {QStringLiteral("cell_id"), cellId},
                {QStringLiteral("page_id"), loc.pageId},
                {QStringLiteral("row"), loc.row},
            }));
        },
    });
}

void McpTools::registerEvaluationTools()
{
    addTool({
        QStringLiteral("evaluate_cell"),
        QStringLiteral("Evaluate Cell"),
        i18n("Evaluate a Math or Lua cell, render a Plot or LaTeX cell, finish editing a Markdown cell, "
             "or refresh an Image cell. On timeout, returns the cell's still-running state."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
            {QStringLiteral("cell_id"), cellIdProp()},
            {QStringLiteral("timeout_ms"), timeoutProp()},
        }, {QStringLiteral("cell_id")}),
        false,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            const int row = resolveCellRow(doc, args, &err);
            if (row < 0) {
                done(errorResult(err));
                return;
            }
            const NotebookCell *cell = doc->cellModel()->cellAt(row);
            const QString cellId = cell->id;
            const int timeoutMs = timeoutFrom(args);

            if (cell->type == CellType::Plot) {
                waitForPlot(doc, cellId, timeoutMs, [doc, cellId]() { doc->renderPlotCellById(cellId); }, done);
                return;
            }
            if (cell->type == CellType::Markdown || cell->type == CellType::Image) {
                doc->evaluateCell(row);
                QJsonObject out = cellToJson(doc, row, true);
                out.insert(QStringLiteral("notebook_id"), doc->id());
                out.insert(QStringLiteral("timed_out"), false);
                done(jsonResult(out));
                return;
            }
            if (cell->type == CellType::Latex) {
                struct LatexWait {
                    bool finished = false;
                    QMetaObject::Connection latexConn;
                    QMetaObject::Connection destroyConn;
                    QMetaObject::Connection removedConn;
                    QTimer *timer = nullptr;
                };
                auto state = std::make_shared<LatexWait>();
                QPointer<NotebookDocument> safeDoc(doc);

                auto finish = [this, state, safeDoc, cellId, done](bool timedOut, bool removed = false) {
                    if (state->finished) return;
                    state->finished = true;
                    QObject::disconnect(state->latexConn);
                    QObject::disconnect(state->destroyConn);
                    QObject::disconnect(state->removedConn);
                    if (state->timer) {
                        state->timer->stop();
                        state->timer->deleteLater();
                        state->timer = nullptr;
                    }
                    if (!safeDoc) {
                        done(errorResult(QStringLiteral("Notebook was closed during LaTeX rendering.")));
                        return;
                    }
                    if (removed) {
                        done(errorResult(QStringLiteral("Cell was deleted during LaTeX rendering.")));
                        return;
                    }
                    const CellLocation curLoc = safeDoc->findCellById(cellId);
                    if (!curLoc) {
                        done(errorResult(QStringLiteral("Cell was deleted during LaTeX rendering.")));
                        return;
                    }
                    QJsonObject out = cellToJson(safeDoc.data(), curLoc.pageIndex, curLoc.row, true);
                    out.insert(QStringLiteral("notebook_id"), safeDoc->id());
                    out.insert(QStringLiteral("timed_out"), timedOut);
                    done(jsonResult(out));
                };

                state->latexConn = connect(doc, &NotebookDocument::latexUpdated, this,
                                           [cellId, finish](const QString &finishedId, bool) {
                                               if (finishedId == cellId) {
                                                   finish(false);
                                               }
                                           });
                state->removedConn = connect(doc, &NotebookDocument::cellRemoved, this,
                                             [cellId, finish](const QString &removedId) {
                                                 if (removedId == cellId) {
                                                     finish(false, true);
                                                 }
                                             });
                state->destroyConn = connect(doc, &QObject::destroyed, this, [finish]() {
                    finish(false);
                });
                state->timer = new QTimer(this);
                state->timer->setSingleShot(true);
                connect(state->timer, &QTimer::timeout, this, [finish]() {
                    finish(true);
                });
                state->timer->start(timeoutMs);

                doc->renderLatexCell(row, true);
                return;
            }
            if (cell->type != CellType::Math && cell->type != CellType::Lua) {
                done(errorResult(QStringLiteral("Unsupported cell type for evaluation.")));
                return;
            }

            const QString requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
            struct EvalWait {
                bool finished = false;
                QMetaObject::Connection evalConn;
                QMetaObject::Connection destroyConn;
                QMetaObject::Connection removedConn;
                QTimer *timer = nullptr;
            };
            auto state = std::make_shared<EvalWait>();
            QPointer<NotebookDocument> safeDoc(doc);

            auto finish = [this, state, safeDoc, cellId, done](bool timedOut, bool removed = false) {
                if (state->finished) return;
                state->finished = true;
                QObject::disconnect(state->evalConn);
                QObject::disconnect(state->destroyConn);
                QObject::disconnect(state->removedConn);
                if (state->timer) {
                    state->timer->stop();
                    state->timer->deleteLater();
                    state->timer = nullptr;
                }
                if (!safeDoc) {
                    done(errorResult(QStringLiteral("Notebook was closed during evaluation.")));
                    return;
                }
                if (removed) {
                    done(errorResult(QStringLiteral("Cell was deleted during evaluation.")));
                    return;
                }
                const CellLocation curLoc = safeDoc->findCellById(cellId);
                if (!curLoc) {
                    done(errorResult(QStringLiteral("Cell was deleted during evaluation.")));
                    return;
                }
                QJsonObject out = cellToJson(safeDoc.data(), curLoc.pageIndex, curLoc.row, true);
                out.insert(QStringLiteral("notebook_id"), safeDoc->id());
                out.insert(QStringLiteral("timed_out"), timedOut);
                if (timedOut) {
                    out.insert(QStringLiteral("still_running"), true);
                }
                done(jsonResult(out));
            };

            state->evalConn = connect(doc, &NotebookDocument::cellEvaluationFinished, this,
                                      [cellId, requestId, finish](const QString &finishedId, const QString &completedRequestId, bool) {
                                          if (finishedId == cellId && completedRequestId == requestId) {
                                              finish(false);
                                          }
                                      });
            state->removedConn = connect(doc, &NotebookDocument::cellRemoved, this,
                                         [cellId, finish](const QString &removedId) {
                                             if (removedId == cellId) {
                                                 finish(false, true);
                                             }
                                         });
            state->destroyConn = connect(doc, &QObject::destroyed, this, [finish]() {
                finish(false);
            });
            state->timer = new QTimer(this);
            state->timer->setSingleShot(true);
            connect(state->timer, &QTimer::timeout, this, [finish]() {
                finish(true);
            });
            state->timer->start(timeoutMs);

            doc->evaluateCellForRequest(row, requestId);
        },
    });

    addTool({
        QStringLiteral("evaluate_all"),
        QStringLiteral("Evaluate All Cells"),
        i18n("Evaluate nonempty Math and Lua cells in notebook order, render Plot and LaTeX cells, and finish editing Markdown cells. "
             "Waits for the evaluations and renders to complete. Pass page_id to evaluate only one page."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
            {QStringLiteral("page_id"), pageIdProp()},
            {QStringLiteral("timeout_ms"), timeoutProp()},
        }),
        false,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            QString targetPageId;
            int initialTargetPage = -1;
            if (args.contains(QStringLiteral("page_id"))) {
                targetPageId = args.value(QStringLiteral("page_id")).toString();
                initialTargetPage = doc->pageIndexOfId(targetPageId);
                if (initialTargetPage < 0) {
                    done(errorResult(QStringLiteral("Page not found: %1").arg(targetPageId)));
                    return;
                }
            }
            const int timeoutMs = timeoutFrom(args);

            struct AllWait {
                bool finished = false;
                bool targetPageRemoving = false;
                QSet<QString> pendingMath;
                QSet<QString> pendingPlot;
                QSet<QString> pendingLatex;
                QSet<QString> removedCellIds;
                QMetaObject::Connection evalConn;
                QMetaObject::Connection plotConn;
                QMetaObject::Connection latexConn;
                QMetaObject::Connection destroyConn;
                QMetaObject::Connection removedConn;
                QTimer *timer = nullptr;
            };
            auto state = std::make_shared<AllWait>();

            auto collectPendingForPage = [state](NotebookDocument *document, int pageIndex) {
                const CellModel *model = document->cellModelForPage(pageIndex);
                if (!model) {
                    return;
                }
                for (int i = 0; i < model->rowCount(); ++i) {
                    const NotebookCell *c = model->cellAt(i);
                    if (!c) continue;
                    if (c->type == CellType::Math || c->type == CellType::Lua) {
                        if (!c->input.trimmed().isEmpty()) {
                            state->pendingMath.insert(c->id);
                        }
                    } else if (c->type == CellType::Plot) {
                        state->pendingPlot.insert(c->id);
                    } else if (c->type == CellType::Latex) {
                        state->pendingLatex.insert(c->id);
                    }
                }
            };
            if (initialTargetPage >= 0) {
                collectPendingForPage(doc, initialTargetPage);
            } else {
                for (int p = 0; p < doc->pageCount(); ++p) {
                    collectPendingForPage(doc, p);
                }
            }

            auto collectCells = [this, state](NotebookDocument *document, const QString &pageId) {
                QJsonArray cells;
                if (!pageId.isEmpty()) {
                    const int pageIndex = document->pageIndexOfId(pageId);
                    if (pageIndex < 0) {
                        return cells;
                    }
                    const CellModel *model = document->cellModelForPage(pageIndex);
                    for (int i = 0; model && i < model->rowCount(); ++i) {
                        const NotebookCell *c = model->cellAt(i);
                        if (c && state->removedCellIds.contains(c->id)) {
                            continue;
                        }
                        cells.append(cellToJson(document, pageIndex, i, true));
                    }
                    return cells;
                }
                for (int p = 0; p < document->pageCount(); ++p) {
                    const CellModel *model = document->cellModelForPage(p);
                    for (int i = 0; model && i < model->rowCount(); ++i) {
                        const NotebookCell *c = model->cellAt(i);
                        if (c && state->removedCellIds.contains(c->id)) {
                            continue;
                        }
                        cells.append(cellToJson(document, p, i, true));
                    }
                }
                return cells;
            };

            if (state->pendingMath.isEmpty() && state->pendingPlot.isEmpty() && state->pendingLatex.isEmpty()) {
                if (initialTargetPage >= 0) {
                    doc->evaluatePage(initialTargetPage);
                } else {
                    doc->evaluateAll();
                }
                QJsonObject out{
                    {QStringLiteral("notebook_id"), doc->id()},
                    {QStringLiteral("timed_out"), false},
                    {QStringLiteral("cells"), collectCells(doc, targetPageId)},
                };
                if (!targetPageId.isEmpty()) {
                    out.insert(QStringLiteral("page_id"), targetPageId);
                }
                done(jsonResult(out));
                return;
            }

            QPointer<NotebookDocument> safeDoc(doc);
            auto finish = [this, state, safeDoc, done, targetPageId, collectCells](bool timedOut) {
                if (state->finished) return;
                state->finished = true;
                QObject::disconnect(state->evalConn);
                QObject::disconnect(state->plotConn);
                QObject::disconnect(state->latexConn);
                QObject::disconnect(state->destroyConn);
                QObject::disconnect(state->removedConn);
                if (state->timer) {
                    state->timer->stop();
                    state->timer->deleteLater();
                    state->timer = nullptr;
                }
                if (!safeDoc) {
                    done(errorResult(QStringLiteral("Notebook was closed during evaluate_all.")));
                    return;
                }
                if (state->targetPageRemoving
                    || (!targetPageId.isEmpty() && safeDoc->pageIndexOfId(targetPageId) < 0)) {
                    done(errorResult(QStringLiteral("Page was removed during evaluate_all.")));
                    return;
                }
                QJsonObject out{
                    {QStringLiteral("notebook_id"), safeDoc->id()},
                    {QStringLiteral("timed_out"), timedOut},
                    {QStringLiteral("cells"), collectCells(safeDoc.data(), targetPageId)},
                };
                if (!targetPageId.isEmpty()) {
                    out.insert(QStringLiteral("page_id"), targetPageId);
                }
                if (timedOut) {
                    out.insert(QStringLiteral("still_running"), true);
                }
                done(jsonResult(out));
            };

            const auto finishWhenReady = [state, finish]() {
                if (state->pendingMath.isEmpty() && state->pendingPlot.isEmpty() && state->pendingLatex.isEmpty()) {
                    finish(false);
                }
            };
            const QString requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
            state->evalConn = connect(doc, &NotebookDocument::cellEvaluationFinished, this,
                                      [state, requestId, finishWhenReady](const QString &cellId, const QString &completedRequestId, bool) {
                                          if (completedRequestId == requestId) {
                                              state->pendingMath.remove(cellId);
                                              finishWhenReady();
                                          }
                                      });
            state->plotConn = connect(doc, &NotebookDocument::plotUpdated, this,
                                      [state, finishWhenReady](const QString &cellId) {
                                          state->pendingPlot.remove(cellId);
                                          finishWhenReady();
                                      });
            state->latexConn = connect(doc, &NotebookDocument::latexUpdated, this,
                                       [state, finishWhenReady](const QString &cellId, bool) {
                                           state->pendingLatex.remove(cellId);
                                           finishWhenReady();
                                       });
            state->removedConn = connect(doc, &NotebookDocument::cellRemoved, this,
                                         [this, state, finishWhenReady, safeDoc, targetPageId](const QString &cellId) {
                                             state->removedCellIds.insert(cellId);
                                             // Page removal emits cellRemoved before the page is
                                             // erased, so a cell that is still present means the
                                             // whole page is going away.
                                             bool stillPresent = false;
                                             if (safeDoc) {
                                                 if (!targetPageId.isEmpty()) {
                                                     const int pageIndex = safeDoc->pageIndexOfId(targetPageId);
                                                     const CellModel *model = pageIndex >= 0
                                                         ? safeDoc->cellModelForPage(pageIndex) : nullptr;
                                                     for (int i = 0; model && i < model->rowCount(); ++i) {
                                                         const NotebookCell *cell = model->cellAt(i);
                                                         if (cell && cell->id == cellId) {
                                                             state->targetPageRemoving = true;
                                                             stillPresent = true;
                                                             break;
                                                         }
                                                     }
                                                 } else if (safeDoc->findCellById(cellId)) {
                                                     stillPresent = true;
                                                 }
                                             }
                                             state->pendingMath.remove(cellId);
                                             state->pendingPlot.remove(cellId);
                                             state->pendingLatex.remove(cellId);
                                             if (stillPresent) {
                                                 // Defer completion until removePageDirect finishes
                                                 // erasing the page so collectCells sees final state.
                                                 QTimer::singleShot(0, this, [finishWhenReady]() {
                                                     finishWhenReady();
                                                 });
                                             } else {
                                                 finishWhenReady();
                                             }
                                         });
            state->destroyConn = connect(doc, &QObject::destroyed, this, [finish]() {
                finish(false);
            });
            state->timer = new QTimer(this);
            state->timer->setSingleShot(true);
            connect(state->timer, &QTimer::timeout, this, [finish]() {
                finish(true);
            });
            state->timer->start(timeoutMs);

            if (initialTargetPage >= 0) {
                doc->evaluatePageForRequest(initialTargetPage, requestId);
            } else {
                doc->evaluateAllForRequest(requestId);
            }
        },
    });

    addTool({
        QStringLiteral("evaluate_expression"),
        QStringLiteral("Evaluate Ad-Hoc Maxima Expression"),
        QStringLiteral("Evaluate Maxima code directly in the target notebook's live Maxima session without creating a cell. Note: this shares the notebook's session state (variables, functions, and %i/%o counters may change)."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
            {QStringLiteral("code"), schemaProp(QStringLiteral("string"), QStringLiteral("Maxima expression or statement(s) to evaluate."))},
            {QStringLiteral("timeout_ms"), timeoutProp()},
        }, {QStringLiteral("code")}),
        false,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            const QString code = args.value(QStringLiteral("code")).toString();
            const int timeoutMs = timeoutFrom(args);
            const QString reqId = QStringLiteral("mcp-%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces));

            struct ExprWait {
                bool finished = false;
                QMetaObject::Connection conn;
                QMetaObject::Connection destroyConn;
                QTimer *timer = nullptr;
            };
            auto state = std::make_shared<ExprWait>();
            QPointer<NotebookDocument> safeDoc(doc);

            auto cleanup = [state]() {
                QObject::disconnect(state->conn);
                QObject::disconnect(state->destroyConn);
                if (state->timer) {
                    state->timer->stop();
                    state->timer->deleteLater();
                    state->timer = nullptr;
                }
            };

            state->conn = connect(doc, &NotebookDocument::expressionEvaluated, this,
                                  [state, safeDoc, reqId, cleanup, done](const MaximaEvalResult &res) {
                                      if (state->finished || res.cellId != reqId) return;
                                      state->finished = true;
                                      cleanup();
                                      QJsonObject out{
                                          {QStringLiteral("notebook_id"), safeDoc ? safeDoc->id() : QString()},
                                          {QStringLiteral("success"), res.success},
                                          {QStringLiteral("execution_count"), res.executionCount},
                                          {QStringLiteral("output_linear"), res.linear},
                                          {QStringLiteral("output_latex"), res.latex},
                                          {QStringLiteral("output_2d"), res.pretty2D},
                                          {QStringLiteral("error"), res.errorMessage},
                                          {QStringLiteral("timed_out"), false},
                                      };
                                      if (!res.capturedPlotScript.isEmpty()) {
                                          out.insert(QStringLiteral("captured_plot_script"), res.capturedPlotScript);
                                      }
                                      done(jsonResult(out));
                                  });
            state->destroyConn = connect(doc, &QObject::destroyed, this, [state, cleanup, done]() {
                if (state->finished) return;
                state->finished = true;
                cleanup();
                done(errorResult(QStringLiteral("Notebook was closed during expression evaluation.")));
            });
            state->timer = new QTimer(this);
            state->timer->setSingleShot(true);
            connect(state->timer, &QTimer::timeout, this, [state, safeDoc, cleanup, done]() {
                if (state->finished) return;
                state->finished = true;
                cleanup();
                done(jsonResult(QJsonObject{
                    {QStringLiteral("notebook_id"), safeDoc ? safeDoc->id() : QString()},
                    {QStringLiteral("timed_out"), true},
                    {QStringLiteral("still_running"), true},
                }));
            });
            state->timer->start(timeoutMs);

            doc->evaluateExpression(reqId, code);
        },
    });

    addTool({
        QStringLiteral("interrupt_maxima"),
        QStringLiteral("Interrupt Maxima"),
        QStringLiteral("Interrupt the currently running Maxima evaluation in a notebook (restarts the Maxima process cleanly)."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
        }),
        false,
        true,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            doc->interruptMaxima();
            done(jsonResult(QJsonObject{
                {QStringLiteral("notebook_id"), doc->id()},
                {QStringLiteral("maxima_running"), doc->maximaRunning()},
                {QStringLiteral("maxima_busy"), doc->maximaBusy()},
                {QStringLiteral("session_status"), doc->sessionStatus()},
            }));
        },
    });

    addTool({
        QStringLiteral("restart_maxima"),
        QStringLiteral("Restart Maxima Session"),
        QStringLiteral("Restart the notebook's Maxima session, clearing all in-memory variables, functions, and assumptions."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
        }),
        false,
        true,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            doc->restartMaxima();
            done(jsonResult(QJsonObject{
                {QStringLiteral("notebook_id"), doc->id()},
                {QStringLiteral("maxima_running"), doc->maximaRunning()},
                {QStringLiteral("maxima_busy"), doc->maximaBusy()},
                {QStringLiteral("session_status"), doc->sessionStatus()},
            }));
        },
    });

    addTool({
        QStringLiteral("clear_outputs"),
        QStringLiteral("Clear All Outputs"),
        QStringLiteral("Clear all evaluation and plot outputs in a notebook without deleting cell inputs."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
        }),
        false,
        true,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            doc->clearOutputs();
            done(jsonResult(QJsonObject{
                {QStringLiteral("notebook_id"), doc->id()},
                {QStringLiteral("cleared"), true},
            }));
        },
    });
}

void McpTools::registerPlotTools()
{
    addTool({
        QStringLiteral("render_plot"),
        QStringLiteral("Render Plot"),
        QStringLiteral("Render a Plot cell (or a Math cell with a captured Maxima plot2d/plot3d) and return the rendered PNG image along with metadata."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
            {QStringLiteral("cell_id"), cellIdProp()},
            {QStringLiteral("timeout_ms"), timeoutProp()},
        }, {QStringLiteral("cell_id")}),
        false,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            const int row = resolveCellRow(doc, args, &err);
            if (row < 0) {
                done(errorResult(err));
                return;
            }
            const NotebookCell *cell = doc->cellModel()->cellAt(row);
            if (cell->type != CellType::Plot && cell->capturedPlotScript.isEmpty()) {
                done(errorResult(QStringLiteral("Cell %1 is not a Plot cell and has no captured Maxima plot.").arg(cell->id)));
                return;
            }
            const QString cellId = cell->id;
            waitForPlot(doc, cellId, timeoutFrom(args), [doc, cellId]() { doc->renderPlotCellById(cellId); }, done);
        },
    });

    addTool({
        QStringLiteral("zoom_plot"),
        QStringLiteral("Zoom Plot"),
        QStringLiteral("Zoom a Plot cell by a scale factor (< 1 zooms in, > 1 zooms out), re-render it, and return the updated PNG image."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
            {QStringLiteral("cell_id"), cellIdProp()},
            {QStringLiteral("factor"), schemaProp(QStringLiteral("number"), QStringLiteral("Positive zoom factor (e.g. 0.5 zooms in 2x, 2.0 zooms out 2x)."))},
            {QStringLiteral("timeout_ms"), timeoutProp()},
        }, {QStringLiteral("cell_id"), QStringLiteral("factor")}),
        false,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            const int row = resolveCellRow(doc, args, &err);
            if (row < 0) {
                done(errorResult(err));
                return;
            }
            const NotebookCell *cell = doc->cellModel()->cellAt(row);
            if (cell->type != CellType::Plot) {
                done(errorResult(QStringLiteral("zoom_plot only applies to dedicated Plot cells.")));
                return;
            }
            const double factor = args.value(QStringLiteral("factor")).toDouble(0.0);
            if (factor <= 0.0) {
                done(errorResult(QStringLiteral("factor must be positive.")));
                return;
            }
            const QString cellId = cell->id;
            waitForPlot(doc, cellId, timeoutFrom(args), [doc, row, factor]() { doc->zoomPlotCell(row, factor); }, done);
        },
    });

    addTool({
        QStringLiteral("pan_plot"),
        QStringLiteral("Pan Plot"),
        QStringLiteral("Pan a Plot cell by fractions of its current X and Y spans, re-render it, and return the updated PNG image."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
            {QStringLiteral("cell_id"), cellIdProp()},
            {QStringLiteral("dx_fraction"), schemaProp(QStringLiteral("number"), QStringLiteral("Horizontal shift as a fraction of the X span."))},
            {QStringLiteral("dy_fraction"), schemaProp(QStringLiteral("number"), QStringLiteral("Vertical shift as a fraction of the Y span (when autoY is false)."))},
            {QStringLiteral("timeout_ms"), timeoutProp()},
        }, {QStringLiteral("cell_id")}),
        false,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            const int row = resolveCellRow(doc, args, &err);
            if (row < 0) {
                done(errorResult(err));
                return;
            }
            const NotebookCell *cell = doc->cellModel()->cellAt(row);
            if (cell->type != CellType::Plot) {
                done(errorResult(QStringLiteral("pan_plot only applies to dedicated Plot cells.")));
                return;
            }
            const double dx = args.value(QStringLiteral("dx_fraction")).toDouble(0.0);
            const double dy = args.value(QStringLiteral("dy_fraction")).toDouble(0.0);
            const QString cellId = cell->id;
            waitForPlot(doc, cellId, timeoutFrom(args), [doc, row, dx, dy]() { doc->panPlotCell(row, dx, dy); }, done);
        },
    });

    addTool({
        QStringLiteral("rotate_plot"),
        QStringLiteral("Rotate 3D Plot"),
        QStringLiteral("Rotate a 3D Plot cell by delta X and Z angles in degrees, re-render it, and return the updated PNG image."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
            {QStringLiteral("cell_id"), cellIdProp()},
            {QStringLiteral("d_rot_x"), schemaProp(QStringLiteral("number"), QStringLiteral("Delta rotation around X axis in degrees."))},
            {QStringLiteral("d_rot_z"), schemaProp(QStringLiteral("number"), QStringLiteral("Delta rotation around Z axis in degrees."))},
            {QStringLiteral("timeout_ms"), timeoutProp()},
        }, {QStringLiteral("cell_id")}),
        false,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            const int row = resolveCellRow(doc, args, &err);
            if (row < 0) {
                done(errorResult(err));
                return;
            }
            const NotebookCell *cell = doc->cellModel()->cellAt(row);
            if (cell->type != CellType::Plot) {
                done(errorResult(QStringLiteral("rotate_plot only applies to dedicated Plot cells.")));
                return;
            }
            const double dRotX = args.value(QStringLiteral("d_rot_x")).toDouble(0.0);
            const double dRotZ = args.value(QStringLiteral("d_rot_z")).toDouble(0.0);
            const QString cellId = cell->id;
            waitForPlot(doc, cellId, timeoutFrom(args), [doc, row, dRotX, dRotZ]() { doc->rotatePlot3D(row, dRotX, dRotZ); }, done);
        },
    });

    addTool({
        QStringLiteral("reset_plot_view"),
        QStringLiteral("Reset Plot View"),
        QStringLiteral("Reset a Plot cell's axis bounds and 3D rotation to defaults, re-render it, and return the updated PNG image."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
            {QStringLiteral("cell_id"), cellIdProp()},
            {QStringLiteral("timeout_ms"), timeoutProp()},
        }, {QStringLiteral("cell_id")}),
        false,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            const int row = resolveCellRow(doc, args, &err);
            if (row < 0) {
                done(errorResult(err));
                return;
            }
            const NotebookCell *cell = doc->cellModel()->cellAt(row);
            if (cell->type != CellType::Plot) {
                done(errorResult(QStringLiteral("reset_plot_view only applies to dedicated Plot cells.")));
                return;
            }
            const QString cellId = cell->id;
            waitForPlot(doc, cellId, timeoutFrom(args), [doc, row]() { doc->resetPlotView(row); }, done);
        },
    });
}

void McpTools::registerSessionTools()
{
    addTool({
        QStringLiteral("get_session_state"),
        QStringLiteral("Get Maxima Session State"),
        QStringLiteral("Return the Maxima session status, running/busy flags, and last error for a notebook."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
        }),
        true,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            done(jsonResult(QJsonObject{
                {QStringLiteral("notebook_id"), doc->id()},
                {QStringLiteral("maxima_running"), doc->maximaRunning()},
                {QStringLiteral("maxima_busy"), doc->maximaBusy()},
                {QStringLiteral("lua_running"), doc->luaRunning()},
                {QStringLiteral("lua_busy"), doc->luaBusy()},
                {QStringLiteral("session_status"), doc->sessionStatus()},
                {QStringLiteral("last_error"), doc->lastError()},
            }));
        },
    });

    addTool({
        QStringLiteral("get_symbols"),
        QStringLiteral("Get Session Symbols"),
        QStringLiteral("Return user-defined Maxima variables, functions, discovered session symbols, and shared Maxima/Lua symbols for a notebook."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
        }),
        true,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            done(jsonResult(QJsonObject{
                {QStringLiteral("notebook_id"), doc->id()},
                {QStringLiteral("variables"), QJsonArray::fromVariantList(doc->variables())},
                {QStringLiteral("functions"), QJsonArray::fromVariantList(doc->functions())},
                {QStringLiteral("session_symbols"), QJsonArray::fromStringList(doc->sessionSymbols())},
                {QStringLiteral("shared_symbols"), symbolsToJsonArray(doc->sharedSymbols())},
            }));
        },
    });
}

void McpTools::registerExportTools()
{
    addTool({
        QStringLiteral("export_notebook"),
        QStringLiteral("Export Notebook"),
        QStringLiteral("Export a notebook to PDF, LaTeX (.tex), Markdown (.md), or Maxima script (.mac). "
                       "Exports all pages by default; pass current_page_only or page_id to export one page. "
                       "Refuses to overwrite an existing file unless overwrite is true."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
            {QStringLiteral("page_id"), pageIdProp()},
            {QStringLiteral("current_page_only"), schemaProp(QStringLiteral("boolean"), QStringLiteral("Export only the active page (default false)."))},
            {QStringLiteral("path"), schemaProp(QStringLiteral("string"), QStringLiteral("Absolute destination file path (extension is appended if missing)."))},
            {QStringLiteral("format"), schemaEnum(WorkspaceManager::notebookExportFormats(),
                                                  QStringLiteral("Export format: pdf, tex, md, or mac."))},
            {QStringLiteral("overwrite"), schemaProp(QStringLiteral("boolean"), QStringLiteral("Must be true to overwrite an existing file."))},
        }, {QStringLiteral("path"), QStringLiteral("format")}),
        false,
        true,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            const QString rawPath = args.value(QStringLiteral("path")).toString();
            if (!validateAbsolutePath(rawPath, &err)) {
                done(errorResult(err));
                return;
            }
            const QString format = args.value(QStringLiteral("format")).toString().toLower();
            if (!WorkspaceManager::notebookExportFormats().contains(format)) {
                done(errorResult(QStringLiteral("Unsupported format: %1 (expected pdf, tex, md, or mac).").arg(format)));
                return;
            }
            const QString finalPath = WorkspaceManager::pathWithExtension(rawPath, format);
            const bool overwrite = args.value(QStringLiteral("overwrite")).toBool(false);
            if (QFileInfo::exists(finalPath) && !overwrite) {
                done(errorResult(QStringLiteral("File already exists: %1. Pass overwrite: true to replace it.").arg(finalPath)));
                return;
            }
            const QString notebookId = doc->id();
            const QString previousPageId = doc->activePageId();
            bool currentPageOnly = args.value(QStringLiteral("current_page_only")).toBool(false);
            if (args.contains(QStringLiteral("page_id"))) {
                const QString requestedPageId = args.value(QStringLiteral("page_id")).toString();
                if (!doc->setActivePageById(requestedPageId)) {
                    done(errorResult(QStringLiteral("Page not found: %1").arg(requestedPageId)));
                    return;
                }
                currentPageOnly = true;
            }
            const QString exportedPageId = currentPageOnly ? doc->activePageId() : QString();
            m_workspace->exportNotebookAsync(doc, finalPath, format,
                [done, notebookId, finalPath, format, exportedPageId](const QString &error) {
                    if (!error.isEmpty()) {
                        done(errorResult(error));
                        return;
                    }
                    QJsonObject out{
                        {QStringLiteral("notebook_id"), notebookId},
                        {QStringLiteral("path"), finalPath},
                        {QStringLiteral("format"), format},
                    };
                    if (!exportedPageId.isEmpty()) {
                        out.insert(QStringLiteral("page_id"), exportedPageId);
                    }
                    done(jsonResult(out));
                }, currentPageOnly);
            if (doc->activePageId() != previousPageId) {
                doc->setActivePageById(previousPageId);
            }
        },
    });

    addTool({
        QStringLiteral("export_plot"),
        QStringLiteral("Export Plot Image"),
        QStringLiteral("Export a Plot cell (or captured Maxima plot) to an SVG or PNG file. Refuses to overwrite an existing file unless overwrite is true."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
            {QStringLiteral("cell_id"), cellIdProp()},
            {QStringLiteral("path"), schemaProp(QStringLiteral("string"), QStringLiteral("Absolute destination file path (extension is appended if missing)."))},
            {QStringLiteral("format"), schemaEnum({QStringLiteral("svg"), QStringLiteral("png")},
                                                  QStringLiteral("Image format: svg or png."))},
            {QStringLiteral("overwrite"), schemaProp(QStringLiteral("boolean"), QStringLiteral("Must be true to overwrite an existing file."))},
        }, {QStringLiteral("cell_id"), QStringLiteral("path"), QStringLiteral("format")}),
        false,
        true,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            QString err;
            NotebookDocument *doc = resolveDocument(args, &err);
            if (!doc) {
                done(errorResult(err));
                return;
            }
            const int row = resolveCellRow(doc, args, &err);
            if (row < 0) {
                done(errorResult(err));
                return;
            }
            const QString rawPath = args.value(QStringLiteral("path")).toString();
            if (!validateAbsolutePath(rawPath, &err)) {
                done(errorResult(err));
                return;
            }
            const QString format = args.value(QStringLiteral("format")).toString().toLower();
            if (format != QStringLiteral("svg") && format != QStringLiteral("png")) {
                done(errorResult(QStringLiteral("Unsupported plot format: %1 (expected svg or png).").arg(format)));
                return;
            }
            const QString finalPath = WorkspaceManager::pathWithExtension(rawPath, format);
            const bool overwrite = args.value(QStringLiteral("overwrite")).toBool(false);
            if (QFileInfo::exists(finalPath) && !overwrite) {
                done(errorResult(QStringLiteral("File already exists: %1. Pass overwrite: true to replace it.").arg(finalPath)));
                return;
            }
            const QString notebookId = doc->id();
            const QString cellId = doc->cellModel()->cellAt(row)->id;
            m_workspace->exportPlotAsync(doc, row, finalPath, format,
                [done, notebookId, cellId, finalPath, format](const QString &error) {
                    if (!error.isEmpty()) {
                        done(errorResult(error));
                        return;
                    }
                    done(jsonResult(QJsonObject{
                        {QStringLiteral("notebook_id"), notebookId},
                        {QStringLiteral("cell_id"), cellId},
                        {QStringLiteral("path"), finalPath},
                        {QStringLiteral("format"), format},
                    }));
                });
        },
    });
}

void McpTools::registerReferenceTools()
{
    addTool({
        QStringLiteral("lookup_reference"),
        QStringLiteral("Lookup Maxima Reference"),
        QStringLiteral("Search SMaxPlus's built-in Maxima symbol reference and current notebook symbols, or look up an exact symbol entry."),
        makeObjectSchema({
            {QStringLiteral("notebook_id"), notebookIdProp()},
            {QStringLiteral("query"), schemaProp(QStringLiteral("string"), QStringLiteral("Symbol name or search query."))},
            {QStringLiteral("exact"), schemaProp(QStringLiteral("boolean"), QStringLiteral("If true, look up an exact entry by name (default false)."))},
            {QStringLiteral("category"), schemaProp(QStringLiteral("string"), QStringLiteral("Optional category filter (e.g. Calculus, Algebra, Matrices)."))},
            {QStringLiteral("max_results"), schemaProp(QStringLiteral("integer"), QStringLiteral("Maximum search results (default 30)."))},
        }, {QStringLiteral("query")}),
        true,
        false,
        nullptr,
        [this](const QJsonObject &args, const Done &done) {
            if (!m_reference) {
                done(errorResult(QStringLiteral("Maxima reference catalog is not available.")));
                return;
            }
            const QString query = args.value(QStringLiteral("query")).toString().trimmed();
            const bool exact = args.value(QStringLiteral("exact")).toBool(false);
            const QString category = args.value(QStringLiteral("category")).toString();
            const int maxResults = std::clamp(args.value(QStringLiteral("max_results")).toInt(30), 1, 200);

            QVariantList vars;
            QVariantList funcs;
            QStringList syms;
            if (NotebookDocument *doc = resolveDocument(args, nullptr)) {
                vars = doc->variables();
                funcs = doc->functions();
                syms = doc->sessionSymbols();
            }

            if (exact) {
                const QVariantMap entry = m_reference->lookupEntry(query, vars, funcs);
                done(jsonResult(QJsonObject{
                    {QStringLiteral("query"), query},
                    {QStringLiteral("exact"), true},
                    {QStringLiteral("found"), !entry.isEmpty()},
                    {QStringLiteral("entry"), QJsonObject::fromVariantMap(entry)},
                }));
                return;
            }

            const QVariantList matches = m_reference->searchReference(query, category, vars, funcs, syms, maxResults);
            done(jsonResult(QJsonObject{
                {QStringLiteral("query"), query},
                {QStringLiteral("exact"), false},
                {QStringLiteral("results"), QJsonArray::fromVariantList(matches)},
            }));
        },
    });
}

void McpTools::registerSettingsTools()
{
    addTool({
        QStringLiteral("get_settings"),
        QStringLiteral("Get Application Settings"),
        QStringLiteral("Read SMaxPlus application settings (precision, float output, font size, plot dimensions, Breeze sync, completion options, tool availability)."),
        makeObjectSchema({}),
        true,
        false,
        nullptr,
        [this](const QJsonObject &, const Done &done) {
            if (!m_settings) {
                done(errorResult(QStringLiteral("Settings are not available.")));
                return;
            }
            done(jsonResult(settingsToJson()));
        },
    });

    addTool({
        QStringLiteral("update_settings"),
        QStringLiteral("Update Application Settings"),
        QStringLiteral("Update SMaxPlus preference settings. Only available when 'Allow MCP to change settings' is enabled. Executable paths (Maxima/Gnuplot) and MCP toggles cannot be modified via MCP."),
        makeObjectSchema({
            {QStringLiteral("numeric_precision"), schemaProp(QStringLiteral("integer"), QStringLiteral("Floating-point precision (4-64)."))},
            {QStringLiteral("prefer_float_output"), schemaProp(QStringLiteral("boolean"), QStringLiteral("Prefer floating-point approximations (numer: true)."))},
            {QStringLiteral("editor_font_size"), schemaProp(QStringLiteral("integer"), QStringLiteral("Editor font size in points (8-28)."))},
            {QStringLiteral("plot_width"), schemaProp(QStringLiteral("integer"), i18n("Default plot width in pixels (320–2400)."))},
            {QStringLiteral("plot_height"), schemaProp(QStringLiteral("integer"), i18n("Default plot height in pixels (200–1600)."))},
            {QStringLiteral("sync_plot_theme_with_breeze"), schemaProp(QStringLiteral("boolean"), QStringLiteral("Sync Gnuplot colors with KDE Breeze theme."))},
            {QStringLiteral("default_plot_style"), schemaEnum({QStringLiteral("breeze"), QStringLiteral("breeze_light"),
                                                               QStringLiteral("breeze_dark"), QStringLiteral("gnuplot")},
                                                              QStringLiteral("Default editor plot visual style."))},
            {QStringLiteral("default_export_plot_style"), schemaEnum({QStringLiteral("gnuplot"), QStringLiteral("breeze"),
                                                                      QStringLiteral("breeze_light"), QStringLiteral("breeze_dark")},
                                                                     QStringLiteral("Default export plot visual style."))},
            {QStringLiteral("plot_config_auto_update"), schemaProp(QStringLiteral("boolean"), QStringLiteral("Automatically re-render plots when plot settings change."))},
            {QStringLiteral("default_output_view"), schemaEnum({QStringLiteral("math2d"), QStringLiteral("unicode2d"),
                                                                QStringLiteral("linear"), QStringLiteral("latex"),
                                                                QStringLiteral("maxima")},
                                                               QStringLiteral("Default math output display mode."))},
            {QStringLiteral("format_maxima_symbols"), schemaProp(QStringLiteral("boolean"), QStringLiteral("Format Maxima symbols (such as %pi -> π) in 2D text output and Gnuplot labels."))},
            {QStringLiteral("inline_completion_enabled"), schemaProp(QStringLiteral("boolean"), QStringLiteral("Enable inline ghost-text completions."))},
            {QStringLiteral("parameter_hints_enabled"), schemaProp(QStringLiteral("boolean"), QStringLiteral("Enable function signature calltips."))},
            {QStringLiteral("completion_min_prefix_length"), schemaProp(QStringLiteral("integer"), QStringLiteral("Minimum prefix length for completion (1-4)."))},
            {QStringLiteral("completion_insert_mode"), schemaEnum({QStringLiteral("name"), QStringLiteral("parens"), QStringLiteral("params")},
                                                                  QStringLiteral("How function completions are inserted."))},
            {QStringLiteral("use_pdflatex"), schemaProp(QStringLiteral("boolean"), QStringLiteral("Use pdflatex + dvisvgm to render LaTeX cells when installed (disable to always use the built-in math renderer)."))},
        }),
        false,
        false,
        [this]() { return m_settings && m_settings->mcpAllowSettingsChanges(); },
        [this](const QJsonObject &args, const Done &done) {
            if (!m_settings || !m_settings->mcpAllowSettingsChanges()) {
                done(errorResult(QStringLiteral("Changing settings via MCP is disabled in SMaxPlus Settings.")));
                return;
            }
            static const QStringList forbidden = {
                QStringLiteral("maxima_path"), QStringLiteral("gnuplot_path"),
                QStringLiteral("pdflatex_path"), QStringLiteral("dvisvgm_path"),
                QStringLiteral("maximaPath"), QStringLiteral("gnuplotPath"),
                QStringLiteral("pdflatexPath"), QStringLiteral("dvisvgmPath"),
                QStringLiteral("mcp_enabled"), QStringLiteral("mcp_allow_settings_changes"),
            };
            for (const QString &key : forbidden) {
                if (args.contains(key)) {
                    done(errorResult(QStringLiteral("Setting '%1' is read-only to MCP.").arg(key)));
                    return;
                }
            }
            for (auto it = args.begin(); it != args.end(); ++it) {
                QString validationErr;
                if (!validateSettingValue(it.key(), it.value(), &validationErr)) {
                    done(errorResult(validationErr));
                    return;
                }
            }

            if (args.contains(QStringLiteral("numeric_precision"))) {
                m_settings->setNumericPrecision(args.value(QStringLiteral("numeric_precision")).toInt());
            }
            if (args.contains(QStringLiteral("prefer_float_output"))) {
                m_settings->setPreferFloatOutput(args.value(QStringLiteral("prefer_float_output")).toBool());
            }
            if (args.contains(QStringLiteral("editor_font_size"))) {
                m_settings->setEditorFontSize(args.value(QStringLiteral("editor_font_size")).toInt());
            }
            if (args.contains(QStringLiteral("plot_width"))) {
                m_settings->setPlotWidth(args.value(QStringLiteral("plot_width")).toInt());
            }
            if (args.contains(QStringLiteral("plot_height"))) {
                m_settings->setPlotHeight(args.value(QStringLiteral("plot_height")).toInt());
            }
            if (args.contains(QStringLiteral("sync_plot_theme_with_breeze"))) {
                m_settings->setSyncPlotThemeWithBreeze(args.value(QStringLiteral("sync_plot_theme_with_breeze")).toBool());
            }
            if (args.contains(QStringLiteral("default_plot_style"))) {
                m_settings->setDefaultPlotStyle(args.value(QStringLiteral("default_plot_style")).toString());
            }
            if (args.contains(QStringLiteral("default_export_plot_style"))) {
                m_settings->setDefaultExportPlotStyle(args.value(QStringLiteral("default_export_plot_style")).toString());
            }
            if (args.contains(QStringLiteral("plot_config_auto_update"))) {
                m_settings->setPlotConfigAutoUpdate(args.value(QStringLiteral("plot_config_auto_update")).toBool());
            }
            if (args.contains(QStringLiteral("default_output_view"))) {
                m_settings->setDefaultOutputView(args.value(QStringLiteral("default_output_view")).toString());
            }
            if (args.contains(QStringLiteral("format_maxima_symbols"))) {
                m_settings->setFormatMaximaSymbols(args.value(QStringLiteral("format_maxima_symbols")).toBool());
            }
            if (args.contains(QStringLiteral("inline_completion_enabled"))) {
                m_settings->setInlineCompletionEnabled(args.value(QStringLiteral("inline_completion_enabled")).toBool());
            }
            if (args.contains(QStringLiteral("parameter_hints_enabled"))) {
                m_settings->setParameterHintsEnabled(args.value(QStringLiteral("parameter_hints_enabled")).toBool());
            }
            if (args.contains(QStringLiteral("completion_min_prefix_length"))) {
                m_settings->setCompletionMinPrefixLength(args.value(QStringLiteral("completion_min_prefix_length")).toInt());
            }
            if (args.contains(QStringLiteral("completion_insert_mode"))) {
                m_settings->setCompletionInsertMode(args.value(QStringLiteral("completion_insert_mode")).toString());
            }
            if (args.contains(QStringLiteral("use_pdflatex"))) {
                m_settings->setUsePdflatex(args.value(QStringLiteral("use_pdflatex")).toBool());
            }

            done(jsonResult(settingsToJson()));
        },
    });
}
