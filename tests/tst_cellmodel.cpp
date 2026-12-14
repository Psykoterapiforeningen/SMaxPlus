#include "app/CellModel.h"

#include <QSignalSpy>
#include <QStandardPaths>
#include <QtTest>

class TestCellModel : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
    }

    void testCreateDefaultCellsForAllTypes()
    {
        const auto math = CellModel::createDefaultCell(CellType::Math, QStringLiteral("linear"));
        QVERIFY(!math.id.isEmpty());
        QCOMPARE(static_cast<int>(math.type), static_cast<int>(CellType::Math));
        QCOMPARE(math.outputViewMode, QStringLiteral("linear"));

        const auto plot = CellModel::createDefaultCell(CellType::Plot, QStringLiteral("linear"));
        QVERIFY(!plot.id.isEmpty());
        QCOMPARE(static_cast<int>(plot.type), static_cast<int>(CellType::Plot));
        QCOMPARE(plot.plot.mode, QStringLiteral("plot2d"));
        QCOMPARE(plot.plot.samples, 1000);
        QVERIFY(plot.plot.autoY);
        QCOMPARE(plot.plot.style, QStringLiteral("auto"));
        QCOMPARE(plot.plot.exportStyle, QStringLiteral("auto"));

        const auto markdown = CellModel::createDefaultCell(CellType::Markdown, QStringLiteral("linear"));
        QVERIFY(!markdown.id.isEmpty());
        QCOMPARE(static_cast<int>(markdown.type), static_cast<int>(CellType::Markdown));
        QVERIFY(markdown.editing);

        const auto latex = CellModel::createDefaultCell(CellType::Latex, QStringLiteral("linear"));
        QVERIFY(!latex.id.isEmpty());
        QCOMPARE(static_cast<int>(latex.type), static_cast<int>(CellType::Latex));

        const auto image = CellModel::createDefaultCell(CellType::Image, QStringLiteral("linear"));
        QVERIFY(!image.id.isEmpty());
        QCOMPARE(static_cast<int>(image.type), static_cast<int>(CellType::Image));
        QVERIFY(image.image.embedded);
        QCOMPARE(image.image.alignment, QStringLiteral("center"));
        QCOMPARE(image.image.widthPercent, 0);

        QVERIFY(math.id != plot.id);
        QVERIFY(plot.id != markdown.id);
    }

    void testRolesAndDataAndSetData()
    {
        CellModel model;
        const auto roles = model.roleNames();
        QVERIFY(roles.contains(CellModel::IdRole));
        QVERIFY(roles.contains(CellModel::SummaryRole));
        QVERIFY(roles.contains(CellModel::ImageHasContentRole));
        QVERIFY(roles.contains(CellModel::LinkedPlotCellIdRole));
        QVERIFY(roles.contains(CellModel::TitleRole));
        QCOMPARE(roles.value(CellModel::TitleRole), QByteArrayLiteral("cellTitle"));

        QCOMPARE(model.rowCount(QModelIndex()), 0);
        QVERIFY(!model.data(QModelIndex()).isValid());
        QVERIFY(!model.data(model.index(99)).isValid());

        const QString mathId = model.addCell(CellType::Math);
        const QString plotId = model.addCell(CellType::Plot);
        const QString mdId = model.addCell(CellType::Markdown);
        const QString latexId = model.addCell(CellType::Latex);
        const QString imageId = model.addCell(CellType::Image);
        QCOMPARE(model.rowCount(), 5);
        QCOMPARE(model.rowCount(model.index(0)), 0);

        const int mathRow = model.indexOfId(mathId);
        const int plotRow = model.indexOfId(plotId);
        const int mdRow = model.indexOfId(mdId);
        const int latexRow = model.indexOfId(latexId);
        const int imageRow = model.indexOfId(imageId);
        QCOMPARE(model.data(model.index(mathRow), CellModel::TypeNameRole).toString(), QStringLiteral("math"));
        QCOMPARE(model.data(model.index(plotRow), CellModel::TypeNameRole).toString(), QStringLiteral("plot"));
        QCOMPARE(model.data(model.index(mdRow), CellModel::TypeNameRole).toString(), QStringLiteral("markdown"));
        QCOMPARE(model.data(model.index(latexRow), CellModel::TypeNameRole).toString(), QStringLiteral("latex"));
        QCOMPARE(model.data(model.index(imageRow), CellModel::TypeNameRole).toString(), QStringLiteral("image"));

        // Embedded image with no bytes has no content; a linked image with a path does.
        QCOMPARE(model.data(model.index(imageRow), CellModel::ImageHasContentRole).toBool(), false);
        model.mutableCellAt(imageRow)->image.filePath = QStringLiteral("/tmp/pic.png");
        model.mutableCellAt(imageRow)->image.embedded = false;
        QCOMPARE(model.data(model.index(imageRow), CellModel::ImageHasContentRole).toBool(), true);

        // Linked plot for math, empty for non-math
        model.mutableCellAt(plotRow)->boundMathCellId = mathId;
        model.notifyCellChanged(mathRow, {CellModel::IdRole});
        QCOMPARE(model.data(model.index(mathRow), CellModel::LinkedPlotCellIdRole).toString(), plotId);
        QCOMPARE(model.data(model.index(mdRow), CellModel::LinkedPlotCellIdRole).toString(), QString());

        // setData supported roles
        QSignalSpy dataSpy(&model, &QAbstractItemModel::dataChanged);
        QSignalSpy nonUndoableSpy(&model, &CellModel::nonUndoableStateChanged);
        QVERIFY(model.setData(model.index(mathRow), QStringLiteral("x^2"), CellModel::InputRole));
        QCOMPARE(model.cellAt(mathRow)->input, QStringLiteral("x^2"));
        QVERIFY(model.setData(model.index(mathRow), QStringLiteral("linear"), CellModel::OutputViewModeRole));
        QVERIFY(model.setData(model.index(mathRow), true, CellModel::EditingRole));
        QVERIFY(model.setData(model.index(mathRow), true, CellModel::CollapsedRole));
        QVERIFY(dataSpy.count() >= 4);
        QVERIFY(nonUndoableSpy.count() >= 2);

        // Cell title is exposed through TitleRole and settable through the model.
        QVERIFY(model.setData(model.index(mathRow), QStringLiteral("My Title"), CellModel::TitleRole));
        QCOMPARE(model.cellAt(mathRow)->title, QStringLiteral("My Title"));
        QCOMPARE(model.data(model.index(mathRow), CellModel::TitleRole).toString(), QStringLiteral("My Title"));
        QVERIFY(!model.setData(model.index(mathRow), QStringLiteral("My Title"), CellModel::TitleRole));

        // Idempotent / unsupported roles
        QVERIFY(!model.setData(model.index(mathRow), QStringLiteral("linear"), CellModel::OutputViewModeRole));
        QVERIFY(!model.setData(model.index(99), QStringLiteral("x"), CellModel::InputRole));
        QVERIFY(!model.setData(model.index(mathRow), QStringLiteral("x"), CellModel::PlotTitleRole));
    }

    void testLuaDiagnosticsRole()
    {
        CellModel model;
        QCOMPARE(model.roleNames().value(CellModel::LuaDiagnosticsRole),
                 QByteArrayLiteral("luaDiagnostics"));

        const int luaRow = model.indexOfId(model.addCell(CellType::Lua));
        QVERIFY(model.data(model.index(luaRow), CellModel::LuaDiagnosticsRole).toList().isEmpty());

        model.mutableCellAt(luaRow)->luaDiagnostics = {
            LuaDiagnostic{.line = 3, .column = 7, .message = QStringLiteral("unexpected symbol near '='")},
        };
        model.notifyCellChanged(luaRow, {CellModel::LuaDiagnosticsRole});

        const QVariantList diagnostics =
            model.data(model.index(luaRow), CellModel::LuaDiagnosticsRole).toList();
        QCOMPARE(diagnostics.size(), 1);
        const QVariantMap diagnostic = diagnostics.first().toMap();
        QCOMPARE(diagnostic.value(QStringLiteral("line")).toInt(), 3);
        // A syntax diagnostic has no column; the key is still present so QML never
        // has to guess which producer wrote the entry.
        QCOMPARE(diagnostic.value(QStringLiteral("column")).toInt(), 7);
        QCOMPARE(diagnostic.value(QStringLiteral("message")).toString(),
                 QStringLiteral("unexpected symbol near '='"));

        // Diagnostics are derived state: editing the input invalidates them
        // rather than leaving a stale error under the new text.
        model.applyInputDirect(luaRow, QStringLiteral("local = 1"));
        QVERIFY(model.data(model.index(luaRow), CellModel::LuaDiagnosticsRole).toList().isEmpty());
    }

    void testLuaCellTypeRolesAndSummary()
    {
        QCOMPARE(static_cast<int>(CellType::Math), 0);
        QCOMPARE(static_cast<int>(CellType::Plot), 1);
        QCOMPARE(static_cast<int>(CellType::Markdown), 2);
        QCOMPARE(static_cast<int>(CellType::Latex), 3);
        QCOMPARE(static_cast<int>(CellType::Image), 4);
        QCOMPARE(static_cast<int>(CellType::Lua), 5);

        CellModel model;
        const auto roles = model.roleNames();
        QCOMPARE(roles.value(CellModel::LuaOutputRole), QByteArrayLiteral("luaOutput"));
        QCOMPARE(roles.value(CellModel::LuaHasValueRole), QByteArrayLiteral("luaHasValue"));

        const NotebookCell defaultLua = CellModel::createDefaultCell(CellType::Lua);
        QVERIFY(!defaultLua.id.isEmpty());
        QCOMPARE(defaultLua.type, CellType::Lua);
        QVERIFY(defaultLua.input.isEmpty());
        QCOMPARE(defaultLua.executionCount, 0);
        QVERIFY(!defaultLua.luaHasValue);
        QVERIFY(defaultLua.luaOutput.isEmpty());

        const int luaRow = model.indexOfId(model.addCell(CellType::Lua));
        QCOMPARE(model.data(model.index(luaRow), CellModel::TypeNameRole).toString(), QStringLiteral("lua"));
        QCOMPARE(model.data(model.index(luaRow), CellModel::SummaryRole).toString(),
                 QStringLiteral("Empty Lua Cell"));

        model.mutableCellAt(luaRow)->luaOutput = QStringLiteral("hello\nworld");
        model.mutableCellAt(luaRow)->luaHasValue = true;
        model.notifyCellChanged(luaRow, {CellModel::LuaOutputRole, CellModel::LuaHasValueRole});
        QCOMPARE(model.data(model.index(luaRow), CellModel::LuaOutputRole).toString(),
                 QStringLiteral("hello\nworld"));
        QCOMPARE(model.data(model.index(luaRow), CellModel::LuaHasValueRole).toBool(), true);
        QCOMPARE(model.getCellMap(luaRow).value(QStringLiteral("luaOutput")).toString(),
                 QStringLiteral("hello\nworld"));

        model.applyInputDirect(luaRow, QStringLiteral("first line\nsecond line"));
        QCOMPARE(model.data(model.index(luaRow), CellModel::SummaryRole).toString(),
                 QStringLiteral("first line"));
        model.applyTitleDirect(luaRow, QStringLiteral("Script"));
        QCOMPARE(model.data(model.index(luaRow), CellModel::SummaryRole).toString(),
                 QStringLiteral("Script"));
        model.applyTitleDirect(luaRow, QString());
        const QString longInput(80, QLatin1Char('x'));
        model.applyInputDirect(luaRow, longInput);
        QCOMPARE(model.data(model.index(luaRow), CellModel::SummaryRole).toString(),
                 longInput.left(42));

        QSignalSpy spy(&model, &QAbstractItemModel::dataChanged);
        model.notifyOutputsChanged(luaRow, luaRow);
        QCOMPARE(spy.count(), 1);
        const QList<int> changedRoles = spy.first().at(2).value<QList<int>>();
        QVERIFY(changedRoles.contains(CellModel::LuaOutputRole));
        QVERIFY(changedRoles.contains(CellModel::LuaHasValueRole));
    }

    void testInsertRemoveMoveAndIndexIntegrity()
    {
        CellModel model;
        QSignalSpy countSpy(&model, &CellModel::countChanged);
        QSignalSpy modifiedSpy(&model, &CellModel::cellsModified);

        const QString first = model.addCell(CellType::Math);
        QCOMPARE(model.rowCount(), 1);
        const QString atStart = model.addCell(CellType::Markdown, 0);
        QCOMPARE(model.cellAt(0)->id, atStart);
        QCOMPARE(model.cellAt(1)->id, first);
        const QString atEnd = model.addCell(CellType::Latex, 99);
        QCOMPARE(model.cellAt(model.rowCount() - 1)->id, atEnd);
        QVERIFY(countSpy.count() >= 3);
        QVERIFY(modifiedSpy.count() >= 3);

        // insertCell preserves custom id and generates one when empty
        NotebookCell custom;
        custom.type = CellType::Math;
        custom.id = QStringLiteral("custom-id");
        model.insertCell(custom, 1);
        QCOMPARE(model.indexOfId(QStringLiteral("custom-id")), 1);

        NotebookCell generated;
        generated.type = CellType::Math;
        const QString generatedId = model.insertCell(generated);
        QVERIFY(!generatedId.isEmpty());
        QCOMPARE(model.indexOfId(generatedId), model.rowCount() - 1);

        // remove validation
        QVERIFY(!model.removeCell(-1));
        QVERIFY(!model.removeCell(999));
        QCOMPARE(model.indexOfId(QStringLiteral("custom-id")), 1);
        QVERIFY(model.removeCell(1));
        QCOMPARE(model.indexOfId(QStringLiteral("custom-id")), -1);
        QCOMPARE(model.rowOfId(QStringLiteral("custom-id")), -1);

        // move validation and behavior
        QVERIFY(!model.moveCell(0, 0));
        QVERIFY(!model.moveCell(-1, 0));
        QVERIFY(!model.moveCell(0, 999));
        const QString row0 = model.cellAt(0)->id;
        const QString row1 = model.cellAt(1)->id;
        const QString row2 = model.cellAt(2)->id;
        QVERIFY(model.moveCell(0, 2));
        QCOMPARE(model.cellAt(0)->id, row1);
        QCOMPARE(model.cellAt(1)->id, row2);
        QCOMPARE(model.cellAt(2)->id, row0);
        QCOMPARE(model.rowOfId(row0), 2);
        QVERIFY(model.moveCell(2, 0));
        QCOMPARE(model.cellAt(0)->id, row0);

        // Bound plot lookup survives moves and removal of the plot
        CellModel bound;
        const QString mathId = bound.addCell(CellType::Math);
        NotebookCell plot;
        plot.type = CellType::Plot;
        plot.boundMathCellId = mathId;
        const QString plotId = bound.insertCell(plot);
        QCOMPARE(bound.findBoundPlotRow(mathId), bound.indexOfId(plotId));
        bound.moveCell(bound.indexOfId(plotId), 0);
        QCOMPARE(bound.findBoundPlotRow(mathId), bound.indexOfId(plotId));
        QCOMPARE(bound.data(bound.index(bound.indexOfId(mathId)), CellModel::LinkedPlotCellIdRole).toString(), plotId);
        QVERIFY(bound.removeCell(bound.indexOfId(plotId)));
        QCOMPARE(bound.findBoundPlotRow(mathId), -1);
        QCOMPARE(bound.data(bound.index(bound.indexOfId(mathId)), CellModel::LinkedPlotCellIdRole).toString(), QString());
    }

    void testFindInspectableRow()
    {
        CellModel model;
        QCOMPARE(model.findInspectableRow(-1), -1);

        model.addCell(CellType::Markdown);
        model.addCell(CellType::Math);
        QCOMPARE(model.findInspectableRow(0), -1);

        // Plot cell is inspectable at its exact row
        const QString plotId = model.addCell(CellType::Plot);
        const int plotRow = model.indexOfId(plotId);
        QCOMPARE(model.findInspectableRow(plotRow), plotRow);
        // Preferred plain Math row falls back to the first inspectable cell
        QCOMPARE(model.findInspectableRow(1), plotRow);
        QCOMPARE(model.findInspectableRow(99), plotRow);

        // Math cell with captured plot is inspectable
        const QString mathPlotId = model.addCell(CellType::Math);
        const int mathPlotRow = model.indexOfId(mathPlotId);
        model.mutableCellAt(mathPlotRow)->capturedPlotScript = QStringLiteral("plot sin(x)");
        QCOMPARE(model.findInspectableRow(mathPlotRow), mathPlotRow);

        // Image cell is inspectable
        const QString imageId = model.addCell(CellType::Image);
        const int imageRow = model.indexOfId(imageId);
        QCOMPARE(model.findInspectableRow(imageRow), imageRow);

        // Removing the plot makes the captured math cell the first fallback
        model.removeCell(plotRow);
        QCOMPARE(model.findInspectableRow(-1), model.indexOfId(mathPlotId));
    }

    void testApplyPlotFieldToCellAllFieldsAndValidation()
    {
        NotebookCell cell;
        cell.type = CellType::Plot;

        struct Case {
            QString field;
            QVariant value;
            int role;
        };
        const QVector<Case> cases = {
            {QStringLiteral("mode"), QStringLiteral("plot3d"), CellModel::PlotModeRole},
            {QStringLiteral("expressions"), QStringLiteral("x^2"), CellModel::PlotExpressionsRole},
            {QStringLiteral("title"), QStringLiteral("Title"), CellModel::PlotTitleRole},
            {QStringLiteral("xLabel"), QStringLiteral("xx"), CellModel::PlotXLabelRole},
            {QStringLiteral("yLabel"), QStringLiteral("yy"), CellModel::PlotYLabelRole},
            {QStringLiteral("zLabel"), QStringLiteral("zz"), CellModel::PlotZLabelRole},
            {QStringLiteral("xMin"), -3.0, CellModel::PlotXMinRole},
            {QStringLiteral("xMax"), 4.0, CellModel::PlotXMaxRole},
            {QStringLiteral("yMin"), -2.5, CellModel::PlotYMinRole},
            {QStringLiteral("yMax"), 2.5, CellModel::PlotYMaxRole},
            {QStringLiteral("tMin"), 0.5, CellModel::PlotTMinRole},
            {QStringLiteral("tMax"), 3.5, CellModel::PlotTMaxRole},
            {QStringLiteral("autoX"), true, CellModel::PlotAutoXRole},
            {QStringLiteral("autoY"), false, CellModel::PlotAutoYRole},
            {QStringLiteral("showGrid"), false, CellModel::PlotShowGridRole},
            {QStringLiteral("showLegend"), false, CellModel::PlotShowLegendRole},
            {QStringLiteral("samples"), 500, CellModel::PlotSamplesRole},
            {QStringLiteral("viewRotX"), 42.0, CellModel::PlotViewRotXRole},
            {QStringLiteral("viewRotZ"), 90.0, CellModel::PlotViewRotZRole},
            {QStringLiteral("width"), 640, CellModel::PlotWidthRole},
            {QStringLiteral("height"), 480, CellModel::PlotHeightRole},
            {QStringLiteral("style"), QStringLiteral("gnuplot"), CellModel::PlotStyleRole},
            {QStringLiteral("exportStyle"), QStringLiteral("breeze_dark"), CellModel::PlotExportStyleRole},
            {QStringLiteral("rawScript"), QStringLiteral("plot sin(x)"), CellModel::PlotRawScriptRole},
            {QStringLiteral("collapsed"), true, CellModel::PlotCollapsedRole},
            {QStringLiteral("boundAutoUpdate"), false, CellModel::BoundAutoUpdateRole},
        };
        for (const Case &c : cases) {
            QVector<int> roles;
            QVERIFY2(CellModel::applyPlotFieldToCell(cell, c.field, c.value, &roles), qPrintable(c.field));
            QVERIFY2(roles.contains(c.role), qPrintable(c.field));
        }
        QCOMPARE(cell.plot.samples, 500);
        QCOMPARE(cell.plot.viewRotX, 42.0);
        QCOMPARE(cell.plot.width, 640);
        QCOMPARE(cell.plot.height, 480);
        QCOMPARE(cell.plot.style, QStringLiteral("gnuplot"));
        QCOMPARE(cell.plot.exportStyle, QStringLiteral("breeze_dark"));
        QVERIFY(cell.plotCollapsed);

        // Clamping
        QVector<int> roles;
        QVERIFY(CellModel::applyPlotFieldToCell(cell, QStringLiteral("samples"), 1, &roles));
        QCOMPARE(cell.plot.samples, 30);
        QVERIFY(CellModel::applyPlotFieldToCell(cell, QStringLiteral("samples"), 999999, &roles));
        QCOMPARE(cell.plot.samples, 20000);
        QVERIFY(CellModel::applyPlotFieldToCell(cell, QStringLiteral("viewRotX"), -50.0, &roles));
        QCOMPARE(cell.plot.viewRotX, 0.0);
        QVERIFY(CellModel::applyPlotFieldToCell(cell, QStringLiteral("viewRotX"), 500.0, &roles));
        QCOMPARE(cell.plot.viewRotX, 180.0);
        QVERIFY(CellModel::applyPlotFieldToCell(cell, QStringLiteral("width"), 1, &roles));
        QCOMPARE(cell.plot.width, 200);
        QVERIFY(CellModel::applyPlotFieldToCell(cell, QStringLiteral("width"), 0, &roles));
        QCOMPARE(cell.plot.width, 0);
        QVERIFY(CellModel::applyPlotFieldToCell(cell, QStringLiteral("height"), 1, &roles));
        QCOMPARE(cell.plot.height, 160);
        QVERIFY(CellModel::applyPlotFieldToCell(cell, QStringLiteral("height"), 0, &roles));
        QCOMPARE(cell.plot.height, 0);

        // Unknown field rejected
        QVERIFY(!CellModel::applyPlotFieldToCell(cell, QStringLiteral("bogus"), 1, &roles));
        QVERIFY(roles.isEmpty());

        // Re-applying same value returns false (no redundant mutation)
        QCOMPARE(cell.plot.mode, QStringLiteral("plot3d"));
        QVERIFY(!CellModel::applyPlotFieldToCell(cell, QStringLiteral("mode"), QStringLiteral("plot3d"), &roles));
        // Invalid style values are ignored
        const QString style = cell.plot.style;
        QVERIFY(!CellModel::applyPlotFieldToCell(cell, QStringLiteral("style"), QStringLiteral("bogus"), &roles));
        QCOMPARE(cell.plot.style, style);
    }

    void testSummaryGenerationAllCellTypes()
    {
        CellModel model;
        const int mathRow = model.indexOfId(model.addCell(CellType::Math));
        QCOMPARE(model.data(model.index(mathRow), CellModel::SummaryRole).toString(), QStringLiteral("Empty Math Cell"));
        model.applyInputDirect(mathRow, QStringLiteral("first line\nsecond line"));
        QCOMPARE(model.data(model.index(mathRow), CellModel::SummaryRole).toString(), QStringLiteral("first line"));

        const int plotRow = model.indexOfId(model.addCell(CellType::Plot));
        QCOMPARE(model.data(model.index(plotRow), CellModel::SummaryRole).toString(), QStringLiteral("Trigonometric Waves"));
        model.applyPlotFieldDirect(plotRow, QStringLiteral("title"), QString());
        QCOMPARE(model.data(model.index(plotRow), CellModel::SummaryRole).toString(), QStringLiteral("sin(x), cos(x)"));
        model.applyPlotFieldDirect(plotRow, QStringLiteral("expressions"), QString());
        QCOMPARE(model.data(model.index(plotRow), CellModel::SummaryRole).toString(), QStringLiteral("Plot Cell"));

        const int mdRow = model.indexOfId(model.addCell(CellType::Markdown));
        model.applyInputDirect(mdRow, QStringLiteral("# Heading\ntext"));
        QCOMPARE(model.data(model.index(mdRow), CellModel::SummaryRole).toString(), QStringLiteral("Heading"));
        model.applyInputDirect(mdRow, QStringLiteral("just body"));
        QCOMPARE(model.data(model.index(mdRow), CellModel::SummaryRole).toString(), QStringLiteral("just body"));
        model.applyInputDirect(mdRow, QString());
        QCOMPARE(model.data(model.index(mdRow), CellModel::SummaryRole).toString(), QStringLiteral("Markdown Note"));

        const int latexRow = model.indexOfId(model.addCell(CellType::Latex));
        model.applyInputDirect(latexRow, QStringLiteral("x^2"));
        QCOMPARE(model.data(model.index(latexRow), CellModel::SummaryRole).toString(), QStringLiteral("x^2"));
        model.applyInputDirect(latexRow, QString());
        QCOMPARE(model.data(model.index(latexRow), CellModel::SummaryRole).toString(), QStringLiteral("LaTeX Cell"));

        const int imageRow = model.indexOfId(model.addCell(CellType::Image));
        QCOMPARE(model.data(model.index(imageRow), CellModel::SummaryRole).toString(), QStringLiteral("Image Cell"));
        model.restoreImageMetadata(imageRow, QStringLiteral("My caption"), 50, QStringLiteral("left"));
        QCOMPARE(model.data(model.index(imageRow), CellModel::SummaryRole).toString(), QStringLiteral("My caption"));
        model.restoreImageMetadata(imageRow, QString(), 0, QStringLiteral("center"));
        model.mutableCellAt(imageRow)->image.filePath = QStringLiteral("/tmp/photo.png");
        model.notifyCellChanged(imageRow, {CellModel::SummaryRole});
        QCOMPARE(model.data(model.index(imageRow), CellModel::SummaryRole).toString(), QStringLiteral("photo.png"));
    }

    void testCellTitleSummaryAndFallback()
    {
        CellModel model;
        const int mathRow = model.indexOfId(model.addCell(CellType::Math));
        const int plotRow = model.indexOfId(model.addCell(CellType::Plot));
        const int mdRow = model.indexOfId(model.addCell(CellType::Markdown));
        const int latexRow = model.indexOfId(model.addCell(CellType::Latex));
        const int imageRow = model.indexOfId(model.addCell(CellType::Image));

        // Titles start empty and are exposed through TitleRole.
        for (const int row : {mathRow, plotRow, mdRow, latexRow, imageRow}) {
            QVERIFY(model.cellAt(row)->title.isEmpty());
            QCOMPARE(model.data(model.index(row), CellModel::TitleRole).toString(), QString());
        }

        model.applyInputDirect(mathRow, QStringLiteral("integrate(x^2, x)"));
        model.applyInputDirect(mdRow, QStringLiteral("# Heading\ntext"));
        model.applyInputDirect(latexRow, QStringLiteral("x^2"));
        model.restoreImageMetadata(imageRow, QStringLiteral("My caption"), 50, QStringLiteral("left"));

        // A custom title overrides the type-specific summary for every cell type.
        const QVector<QPair<int, QString>> titled = {
            {mathRow, QStringLiteral("Integral")},
            {plotRow, QStringLiteral("Wave")},
            {mdRow, QStringLiteral("Notes")},
            {latexRow, QStringLiteral("Formula")},
            {imageRow, QStringLiteral("Picture")},
        };
        for (const auto &[row, title] : titled) {
            model.applyTitleDirect(row, title);
            QCOMPARE(model.data(model.index(row), CellModel::SummaryRole).toString(), title);
        }

        // Whitespace-only and empty titles fall back to the type-specific summary.
        const QVector<QPair<int, QString>> fallbacks = {
            {mathRow, QStringLiteral("integrate(x^2, x)")},
            {plotRow, QStringLiteral("Trigonometric Waves")},
            {mdRow, QStringLiteral("Heading")},
            {latexRow, QStringLiteral("x^2")},
            {imageRow, QStringLiteral("My caption")},
        };
        for (const auto &[row, fallback] : fallbacks) {
            model.applyTitleDirect(row, QStringLiteral("   \n\t "));
            QCOMPARE(model.data(model.index(row), CellModel::SummaryRole).toString(), fallback);
            model.applyTitleDirect(row, QString());
            QCOMPARE(model.data(model.index(row), CellModel::SummaryRole).toString(), fallback);
        }

        // Multiline titles collapse to their first line, long titles truncate to 42 chars.
        model.applyTitleDirect(mathRow, QStringLiteral("First line\nSecond line"));
        QCOMPARE(model.data(model.index(mathRow), CellModel::SummaryRole).toString(), QStringLiteral("First line"));
        const QString longTitle(60, QLatin1Char('a'));
        model.applyTitleDirect(mathRow, longTitle);
        QCOMPARE(model.data(model.index(mathRow), CellModel::SummaryRole).toString(), longTitle.left(42));

        // A plot cell's notebook title is independent of its Gnuplot canvas title.
        model.applyTitleDirect(plotRow, QStringLiteral("Notebook title"));
        QCOMPARE(model.cellAt(plotRow)->plot.title, QStringLiteral("Trigonometric Waves"));
        model.applyPlotFieldDirect(plotRow, QStringLiteral("title"), QStringLiteral("Canvas title"));
        QCOMPARE(model.data(model.index(plotRow), CellModel::SummaryRole).toString(), QStringLiteral("Notebook title"));
        model.applyTitleDirect(plotRow, QString());
        QCOMPARE(model.data(model.index(plotRow), CellModel::SummaryRole).toString(), QStringLiteral("Canvas title"));

        // applyTitleDirect emits TitleRole + SummaryRole and cellsModified.
        QSignalSpy dataSpy(&model, &QAbstractItemModel::dataChanged);
        QSignalSpy modifiedSpy(&model, &CellModel::cellsModified);
        model.applyTitleDirect(mathRow, QStringLiteral("Changed"));
        QCOMPARE(dataSpy.count(), 1);
        const QList<int> roles = dataSpy.first().at(2).value<QList<int>>();
        QVERIFY(roles.contains(CellModel::TitleRole));
        QVERIFY(roles.contains(CellModel::SummaryRole));
        QCOMPARE(modifiedSpy.count(), 1);

        // Applying the same title is a no-op.
        model.applyTitleDirect(mathRow, QStringLiteral("Changed"));
        QCOMPARE(dataSpy.count(), 1);
        QCOMPARE(modifiedSpy.count(), 1);

        // getCellMap exposes the title.
        QCOMPARE(model.getCellMap(mathRow).value(QStringLiteral("cellTitle")).toString(), QStringLiteral("Changed"));
    }

    void testGetCellMapAndRestoreHelpers()
    {
        CellModel model;
        QVERIFY(model.getCellMap(-1).isEmpty());
        QVERIFY(model.getCellMap(99).isEmpty());
        model.addCell(CellType::Plot);
        const auto map = model.getCellMap(0);
        QVERIFY(!map.isEmpty());
        for (const auto &name : model.roleNames()) {
            QVERIFY(map.contains(QString::fromUtf8(name)));
        }

        PlotSpec spec;
        spec.mode = QStringLiteral("polar");
        spec.expressions = QStringLiteral("cos(3*t)");
        model.restorePlotState(0, spec, {QStringLiteral("mode")}, false);
        QCOMPARE(model.cellAt(0)->plot.mode, QStringLiteral("polar"));
        QCOMPARE(model.cellAt(0)->plotCustomFields, QStringList{QStringLiteral("mode")});
        QVERIFY(!model.cellAt(0)->boundAutoUpdate);

        ImageSpec image;
        image.embedded = false;
        image.filePath = QStringLiteral("/tmp/linked.png");
        model.restoreImageState(0, image);
        QCOMPARE(model.cellAt(0)->image.filePath, QStringLiteral("/tmp/linked.png"));
        model.restoreImageMetadata(0, QStringLiteral("Cap"), 25, QStringLiteral("right"));
        QCOMPARE(model.cellAt(0)->image.caption, QStringLiteral("Cap"));
        QCOMPARE(model.cellAt(0)->image.widthPercent, 25);
        QCOMPARE(model.cellAt(0)->image.alignment, QStringLiteral("right"));

        QSignalSpy dataSpy(&model, &QAbstractItemModel::dataChanged);
        model.notifyOutputsChanged(0, 0);
        model.notifyPlotMetadataChanged(0);
        QVERIFY(dataSpy.count() >= 2);

        QVector<NotebookCell> cells(2);
        cells[0].type = CellType::Math;
        cells[1].type = CellType::Plot;
        model.setCells(cells);
        QCOMPARE(model.rowCount(), 2);
        QVERIFY(!model.cellAt(0)->id.isEmpty());
        QCOMPARE(model.indexOfId(model.cellAt(1)->id), 1);
    }

    void testUndoHandlerDelegation()
    {
        CellModel model;
        model.addCell(CellType::Math);
        model.addCell(CellType::Plot);

        int inputCalls = 0;
        int plotCalls = 0;
        int titleCalls = 0;
        model.setUndoHandlers(
            [&](int row, const QString &oldText, const QString &newText) {
                ++inputCalls;
                model.applyInputDirect(row, newText);
                Q_UNUSED(oldText);
            },
            [&](int row, const QString &field, const QVariant &value) {
                ++plotCalls;
                model.applyPlotFieldDirect(row, field, value);
            },
            [&](int row, const QString &oldTitle, const QString &newTitle) {
                ++titleCalls;
                model.applyTitleDirect(row, newTitle);
                Q_UNUSED(oldTitle);
            });

        model.updateInput(0, QStringLiteral("1+1"));
        QCOMPARE(inputCalls, 1);
        QCOMPARE(model.cellAt(0)->input, QStringLiteral("1+1"));

        model.updatePlotField(1, QStringLiteral("title"), QStringLiteral("T"));
        QCOMPARE(plotCalls, 1);
        QCOMPARE(model.cellAt(1)->plot.title, QStringLiteral("T"));

        model.updateTitle(1, QStringLiteral("Title"));
        QCOMPARE(titleCalls, 1);
        QCOMPARE(model.cellAt(1)->title, QStringLiteral("Title"));

        // Direct helpers do not invoke handlers
        model.applyInputDirect(0, QStringLiteral("2+2"));
        QCOMPARE(inputCalls, 1);
        model.applyPlotFieldDirect(1, QStringLiteral("title"), QStringLiteral("U"));
        QCOMPARE(plotCalls, 1);
        QCOMPARE(model.cellAt(1)->plot.title, QStringLiteral("U"));
        model.applyTitleDirect(1, QStringLiteral("Direct"));
        QCOMPARE(titleCalls, 1);
        QCOMPARE(model.cellAt(1)->title, QStringLiteral("Direct"));

        // "collapsed" is a non-undoable field and bypasses the plot handler
        QSignalSpy nonUndoable(&model, &CellModel::nonUndoableStateChanged);
        model.updatePlotField(1, QStringLiteral("collapsed"), true);
        QCOMPARE(plotCalls, 1);

        model.setUndoHandlers({}, {});
        model.updateInput(0, QStringLiteral("3+3"));
        QCOMPARE(model.cellAt(0)->input, QStringLiteral("3+3"));
        model.updateTitle(0, QStringLiteral("After reset"));
        QCOMPARE(model.cellAt(0)->title, QStringLiteral("After reset"));
        model.updateOutputViewMode(0, QStringLiteral("latex"));
        model.setEditing(0, true);
        model.setCollapsed(0, true);
        QVERIFY(nonUndoable.count() >= 2);
    }
};

QTEST_MAIN(TestCellModel)
#include "tst_cellmodel.moc"
