#include <QtTest>

#include "app/AppSettings.h"
#include "app/CellModel.h"
#include "app/NotebookDocument.h"
#include "app/WorkspaceManager.h"
#include "engine/MaximaReference.h"
#include "math/MathFormulaItem.h"

#include <KLocalizedQmlContext>
#include <KLocalizedString>

#include <QEventLoop>
#include <QKeyEvent>
#include <QPointF>
#include <QQuickWindow>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlProperty>
#include <QQuickItem>
#include <QStandardPaths>

#include <memory>

class TestPlotToolbar : public QObject
{
    Q_OBJECT

private:
    QQuickItem *createToolbar(QQmlEngine &engine) const
    {
        const QString importUrl = QStringLiteral(SMAXPLUS_QML_URL);
        const QString qml = QStringLiteral(R"(
            import QtQuick
            import "%1"

            Item {
                id: root
                objectName: "testRoot"
                width: 600
                height: 300
                property bool showExtra: false

                PlotToolbar {
                    id: toolbar
                    objectName: "toolbar"
                    width: root.width

                    leadingContent: Component {
                        Flow {
                            objectName: "leadingGroup"
                            spacing: 8
                            Rectangle { objectName: "leadingOne"; width: 30; height: toolbar.controlHeight; implicitWidth: 30; implicitHeight: 20 }
                            Rectangle { objectName: "leadingTwo"; width: 30; height: toolbar.controlHeight; implicitWidth: 30; implicitHeight: 20 }
                            Rectangle { objectName: "leadingThree"; width: 30; height: toolbar.controlHeight; implicitWidth: 30; implicitHeight: 26 }
                            Rectangle { objectName: "leadingExtra"; visible: root.showExtra; width: 30; height: toolbar.controlHeight; implicitWidth: 30; implicitHeight: 40 }
                        }
                    }

                    trailingContent: Component {
                        Flow {
                            objectName: "trailingGroup"
                            spacing: 8
                            Rectangle { objectName: "trailingOne"; width: 60; height: toolbar.controlHeight; implicitWidth: 60; implicitHeight: 20 }
                            Rectangle { objectName: "trailingTwo"; width: 60; height: toolbar.controlHeight; implicitWidth: 60; implicitHeight: 32 }
                            Rectangle { objectName: "trailingThree"; width: 60; height: toolbar.controlHeight; implicitWidth: 60; implicitHeight: 20 }
                        }
                    }
                }
            }
        )").arg(importUrl);

        QQmlComponent component(&engine);
        component.setData(qml.toUtf8(), QUrl(QStringLiteral("inmemory:/PlotToolbarTest.qml")));
        if (component.isLoading()) {
            QEventLoop loop;
            QObject::connect(&component, &QQmlComponent::statusChanged, &loop, [&loop](QQmlComponent::Status status) {
                if (status != QQmlComponent::Loading) {
                    loop.quit();
                }
            });
            if (component.isLoading()) {
                loop.exec();
            }
        }
        if (component.isError()) {
            qWarning().noquote() << component.errors();
            return nullptr;
        }

        return qobject_cast<QQuickItem *>(component.create());
    }

    static bool childrenShareY(QQuickItem *group)
    {
        const auto children = group->childItems();
        qreal firstY = -1;
        for (QQuickItem *child : children) {
            if (!child->isVisible()) {
                continue;
            }
            if (firstY < 0) {
                firstY = child->y();
            } else if (!qFuzzyCompare(child->y() + 1, firstY + 1)) {
                return false;
            }
        }
        return true;
    }

    static bool childrenHaveHeight(QQuickItem *group, qreal height)
    {
        for (QQuickItem *child : group->childItems()) {
            if (child->isVisible() && !qFuzzyCompare(child->height() + 1, height + 1)) {
                return false;
            }
        }
        return true;
    }

    static bool childrenHaveSpacing(QQuickItem *group, qreal spacing)
    {
        QQuickItem *previous = nullptr;
        for (QQuickItem *child : group->childItems()) {
            if (!child->isVisible()) {
                continue;
            }
            if (previous && qFuzzyCompare(child->y() + 1, previous->y() + 1)
                && !qFuzzyCompare(child->x() - previous->x() - previous->width() + 1, spacing + 1)) {
                return false;
            }
            previous = child;
        }
        return true;
    }

    static qreal itemYInRoot(QQuickItem *item, QQuickItem *root)
    {
        return item->mapToItem(root, QPointF()).y();
    }

private Q_SLOTS:
    void responsiveLayout()
    {
        QQmlEngine engine;
        QQuickWindow window;
        std::unique_ptr<QQuickItem> root(createToolbar(engine));
        QVERIFY(root);
        window.resize(600, 300);
        root->setParentItem(window.contentItem());
        window.show();
        QCoreApplication::processEvents();

        auto *toolbar = root->findChild<QQuickItem *>(QStringLiteral("toolbar"));
        auto *leading = root->findChild<QQuickItem *>(QStringLiteral("leadingGroup"));
        auto *trailing = root->findChild<QQuickItem *>(QStringLiteral("trailingGroup"));
        auto *leadingThree = root->findChild<QQuickItem *>(QStringLiteral("leadingThree"));
        auto *trailingOne = root->findChild<QQuickItem *>(QStringLiteral("trailingOne"));
        QVERIFY(toolbar);
        QVERIFY(leading);
        QVERIFY(trailing);
        QVERIFY(leadingThree);
        QVERIFY(trailingOne);

        QTRY_VERIFY(childrenShareY(leading));
        QTRY_VERIFY(childrenShareY(trailing));
        QTRY_COMPARE(toolbar->property("controlHeight").toReal(), 32.0);
        QVERIFY(childrenHaveHeight(leading, 32));
        QVERIFY(childrenHaveHeight(trailing, 32));
        QVERIFY(childrenHaveSpacing(leading, 8));
        QVERIFY(childrenHaveSpacing(trailing, 8));
        QTRY_VERIFY(toolbar->implicitHeight() > 0);
        QVERIFY(trailingOne->mapToItem(root.get(), QPointF()).x()
                > leadingThree->mapToItem(root.get(), QPointF()).x());
        const qreal singleRowHeight = toolbar->implicitHeight();

        root->setWidth(300);
        QTRY_VERIFY(itemYInRoot(trailing, root.get()) > itemYInRoot(leading, root.get()));
        QTRY_VERIFY(toolbar->implicitHeight() > singleRowHeight);
        QVERIFY(childrenShareY(leading));
        QVERIFY(childrenShareY(trailing));

        root->setWidth(150);
        QTRY_VERIFY(!childrenShareY(trailing));

        root->setWidth(600);
        QTRY_VERIFY(childrenShareY(trailing));
        QTRY_COMPARE(itemYInRoot(trailing, root.get()), itemYInRoot(leading, root.get()));

        root->setWidth(330);
        QCoreApplication::processEvents();
        QTRY_COMPARE(itemYInRoot(trailing, root.get()), itemYInRoot(leading, root.get()));
        root->setProperty("showExtra", true);
        QTRY_VERIFY(itemYInRoot(trailing, root.get()) > itemYInRoot(leading, root.get()));
        QTRY_COMPARE(toolbar->property("controlHeight").toReal(), 40.0);
        QVERIFY(childrenHaveHeight(leading, 40));
        QVERIFY(childrenHaveHeight(trailing, 40));
        root->setProperty("showExtra", false);
        QTRY_COMPARE(itemYInRoot(trailing, root.get()), itemYInRoot(leading, root.get()));
        QTRY_COMPARE(toolbar->property("controlHeight").toReal(), 32.0);
    }

    void mathOutputTracksVisibility()
    {
        QStandardPaths::setTestModeEnabled(true);
        qmlRegisterType<MathFormulaItem>("dk.insanitysmp.smaxplus", 1, 0, "MathFormulaItem");
        qmlRegisterUncreatableType<CellModel>("dk.insanitysmp.smaxplus", 1, 0, "CellModel", QStringLiteral("Owned by NotebookDocument"));
        qmlRegisterUncreatableType<NotebookDocument>("dk.insanitysmp.smaxplus", 1, 0, "NotebookDocument", QStringLiteral("Owned by test"));
        AppSettings settings;
        NotebookDocument doc(&settings);
        MaximaReference ref;
        QQmlEngine engine;
        KLocalizedString::setApplicationDomain(QByteArrayLiteral("smaxplus"));
        KLocalization::setupLocalizedContext(&engine)->setTranslationDomain(QStringLiteral("smaxplus"));
        engine.rootContext()->setContextProperty(QStringLiteral("AppSettings"), &settings);
        engine.rootContext()->setContextProperty(QStringLiteral("MaximaRef"), &ref);
        QQmlComponent component(&engine, QUrl(QStringLiteral(SMAXPLUS_QML_URL "/MathCellCard.qml")));
        QTRY_VERIFY(!component.isLoading());
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));

        const auto id = doc.cellModel()->addCell(CellType::Math);
        const int row = doc.cellModel()->indexOfId(id);
        const auto values = doc.cellModel()->getCellMap(row);
        QVariantMap props;
        for (const auto *name : {"cellId", "cellInput", "executionCount", "cellBusy", "errorMessage",
                                 "capturedPlotScript", "capturedPlotSvgPath", "capturedPlotError", "capturedPlotRevision",
                                 "linkedPlotCellId", "plotWidth", "plotHeight", "plotStyle", "plotCollapsed",
                                 "cellCollapsed", "cellSummary", "cellTitle"}) {
            props.insert(QString::fromLatin1(name), values.value(QString::fromLatin1(name)));
        }
        props.insert(QStringLiteral("document"), QVariant::fromValue(&doc));
        props.insert(QStringLiteral("cellRow"), row);
        props.insert(QStringLiteral("outputViewMode"), QStringLiteral("linear"));
        props.insert(QStringLiteral("outputLatex"), QStringLiteral("x^{2}"));
        props.insert(QStringLiteral("outputLinear"), QStringLiteral("x^2"));
        props.insert(QStringLiteral("output2D"), QStringLiteral("x²"));
        props.insert(QStringLiteral("width"), 800);
        std::unique_ptr<QObject> card(component.createWithInitialProperties(props));
        QVERIFY2(card, qPrintable(component.errorString()));
        auto *formula = card->findChild<MathFormulaItem *>();
        QVERIFY(formula);
        auto hasPreview = [&](const QString &text) {
            for (auto *item : card->findChildren<QQuickItem *>()) {
                if (item->property("readOnly").toBool() && item->property("text").toString() == text) return true;
            }
            return false;
        };

        QVERIFY(formula->latex().isEmpty());
        QVERIFY(hasPreview(QStringLiteral("x^2")));
        QVERIFY(!hasPreview(QStringLiteral("x²")));
        card->setProperty("outputViewMode", QStringLiteral("math2d"));
        QCOMPARE(formula->latex(), QStringLiteral("x^{2}"));
        QVERIFY(!hasPreview(QStringLiteral("x^2")));
        card->setProperty("cellCollapsed", true);
        QVERIFY(formula->latex().isEmpty());
        card->setProperty("outputLatex", QStringLiteral("x^{3}"));
        card->setProperty("cellCollapsed", false);
        QCOMPARE(formula->latex(), QStringLiteral("x^{3}"));
        card->setProperty("outputViewMode", QStringLiteral("unicode2d"));
        QVERIFY(formula->latex().isEmpty());
        QVERIFY(hasPreview(QStringLiteral("x²")));
    }

    void rangeFieldShiftEnterRendersPlot()
    {
        QStandardPaths::setTestModeEnabled(true);

        qmlRegisterUncreatableType<CellModel>("dk.insanitysmp.smaxplus", 1, 0, "CellModel", QStringLiteral("Owned by NotebookDocument"));
        qmlRegisterUncreatableType<NotebookDocument>("dk.insanitysmp.smaxplus", 1, 0, "NotebookDocument", QStringLiteral("Owned by test"));

        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString cellId = doc.cellModel()->addCell(CellType::Plot);
        const int row = doc.cellModel()->indexOfId(cellId);
        doc.cellModel()->updatePlotField(row, QStringLiteral("autoY"), false);
        const NotebookCell *cell = doc.cellModel()->cellAt(row);
        QVERIFY(cell);

        QQmlEngine engine;
        KLocalizedString::setApplicationDomain(QByteArrayLiteral("smaxplus"));
        KLocalization::setupLocalizedContext(&engine)->setTranslationDomain(QStringLiteral("smaxplus"));
        engine.rootContext()->setContextProperty(QStringLiteral("AppSettings"), &settings);
        engine.rootContext()->setContextProperty(QStringLiteral("testDoc"), &doc);
        engine.rootContext()->setContextProperty(QStringLiteral("testCellRow"), row);
        engine.rootContext()->setContextProperty(QStringLiteral("testCellId"), cell->id);

        const QString importUrl = QStringLiteral(SMAXPLUS_QML_URL);
        const QString qml = QStringLiteral(R"QML(
            import QtQuick
            import "%1"

            Item {
                width: 800
                height: 600

                PlotCellCard {
                    id: card
                    objectName: "plotCard"
                    width: parent.width
                    document: testDoc
                    cellRow: testCellRow
                    cellId: testCellId
                    plotMode: "plot2d"
                    plotExpressions: "sin(x)"
                    plotTitle: ""
                    plotXLabel: "x"
                    plotYLabel: "y"
                    plotZLabel: "z"
                    plotXMin: -10
                    plotXMax: 10
                    plotYMin: -10
                    plotYMax: 10
                    plotTMin: 0
                    plotTMax: 6.28
                    plotXMinExpr: ""
                    plotXMaxExpr: ""
                    plotYMinExpr: ""
                    plotYMaxExpr: ""
                    plotTMinExpr: ""
                    plotTMaxExpr: ""
                    plotAutoX: false
                    plotAutoY: false
                    plotShowGrid: true
                    plotShowLegend: true
                    plotSamples: 200
                    plotViewRotX: 60
                    plotViewRotZ: 30
                    plotWidth: 0
                    plotHeight: 0
                    plotStyle: "auto"
                    plotRawScript: ""
                    plotSvgPath: ""
                    plotGeneratedScript: ""
                    plotError: ""
                    plotBusy: false
                    plotRevision: 0
                    plotCollapsed: false
                    cellCollapsed: false
                    cellSummary: ""
                    cellTitle: ""
                    boundMathCellId: ""
                    boundAutoUpdate: false
                    boundPlotScript: ""
                }
            }
        )QML").arg(importUrl);

        QQmlComponent component(&engine);
        component.setData(qml.toUtf8(), QUrl(QStringLiteral("inmemory:/PlotCellCardRangeTest.qml")));
        if (component.isLoading()) {
            QEventLoop loop;
            QObject::connect(&component, &QQmlComponent::statusChanged, &loop, [&loop](QQmlComponent::Status status) {
                if (status != QQmlComponent::Loading) {
                    loop.quit();
                }
            });
            if (component.isLoading()) {
                loop.exec();
            }
        }
        if (component.isError()) {
            qWarning().noquote() << component.errors();
        }
        QVERIFY(!component.isError());

        std::unique_ptr<QQuickItem> root(qobject_cast<QQuickItem *>(component.create()));
        QVERIFY(root);

        QQuickWindow window;
        window.resize(800, 600);
        root->setParentItem(window.contentItem());
        window.show();
        window.requestActivate();
        QCoreApplication::processEvents();

        auto *xMinField = root->findChild<QQuickItem *>(QStringLiteral("xOrTMinField"));
        auto *xMaxField = root->findChild<QQuickItem *>(QStringLiteral("xOrTMaxField"));
        auto *yMinField = root->findChild<QQuickItem *>(QStringLiteral("yMinField"));
        auto *yMaxField = root->findChild<QQuickItem *>(QStringLiteral("yMaxField"));
        QVERIFY(xMinField);
        QVERIFY(xMaxField);
        QVERIFY(yMinField);
        QVERIFY(yMaxField);

        // A numeric prefix must not truncate an expression when the shortcut commits it.
        xMinField->forceActiveFocus();
        QTRY_VERIFY(xMinField->hasActiveFocus());
        xMinField->setProperty("text", QStringLiteral("-2*pi"));
        QTest::keyClick(&window, Qt::Key_Return, Qt::ShiftModifier);
        QTRY_COMPARE(doc.cellModel()->cellAt(row)->plot.xMinExpr, QStringLiteral("-2*pi"));
        QCOMPARE(xMinField->property("text").toString(), QStringLiteral("-2*pi"));
        QVERIFY(doc.cellModel()->cellAt(row)->plotGeneratedScript.contains(QStringLiteral("set xrange [-2*pi:")));

        // Shift+Return in X min field commits and renders plot
        xMinField->forceActiveFocus();
        QTRY_VERIFY(xMinField->hasActiveFocus());
        xMinField->setProperty("text", QStringLiteral("-5"));
        QKeyEvent xMinPress(QEvent::KeyPress, Qt::Key_Return, Qt::ShiftModifier);
        QCoreApplication::sendEvent(xMinField, &xMinPress);
        QKeyEvent xMinRelease(QEvent::KeyRelease, Qt::Key_Return, Qt::ShiftModifier);
        QCoreApplication::sendEvent(xMinField, &xMinRelease);
        QTRY_COMPARE(doc.cellModel()->cellAt(row)->plot.xMin, -5.0);
        QVERIFY(doc.cellModel()->cellAt(row)->plot.xMinExpr.isEmpty());
        QCOMPARE(xMinField->property("text").toString(), QStringLiteral("-5.00"));
        QVERIFY(doc.cellModel()->cellAt(row)->plotGeneratedScript.contains(QStringLiteral("set xrange [-5:")));

        // Shift+Enter (keypad) in X max field commits and renders plot
        xMaxField->forceActiveFocus();
        QTRY_VERIFY(xMaxField->hasActiveFocus());
        xMaxField->setProperty("text", QStringLiteral("12"));
        QKeyEvent xMaxPress(QEvent::KeyPress, Qt::Key_Enter, Qt::ShiftModifier);
        QCoreApplication::sendEvent(xMaxField, &xMaxPress);
        QKeyEvent xMaxRelease(QEvent::KeyRelease, Qt::Key_Enter, Qt::ShiftModifier);
        QCoreApplication::sendEvent(xMaxField, &xMaxRelease);
        QTRY_COMPARE(doc.cellModel()->cellAt(row)->plot.xMax, 12.0);
        QCOMPARE(xMaxField->property("text").toString(), QStringLiteral("12.00"));
        QVERIFY(doc.cellModel()->cellAt(row)->plotGeneratedScript.contains(QStringLiteral("set xrange [-5:12]")));

        // Shift+Return in Y min field commits and renders plot
        yMinField->forceActiveFocus();
        QTRY_VERIFY(yMinField->hasActiveFocus());
        yMinField->setProperty("text", QStringLiteral("-3"));
        QKeyEvent yMinPress(QEvent::KeyPress, Qt::Key_Return, Qt::ShiftModifier);
        QCoreApplication::sendEvent(yMinField, &yMinPress);
        QKeyEvent yMinRelease(QEvent::KeyRelease, Qt::Key_Return, Qt::ShiftModifier);
        QCoreApplication::sendEvent(yMinField, &yMinRelease);
        QTRY_COMPARE(doc.cellModel()->cellAt(row)->plot.yMin, -3.0);
        QCOMPARE(yMinField->property("text").toString(), QStringLiteral("-3.00"));
        QVERIFY(doc.cellModel()->cellAt(row)->plotGeneratedScript.contains(QStringLiteral("set yrange [-3:")));

        // Shift+Enter (keypad) in Y max field commits and renders plot
        yMaxField->forceActiveFocus();
        QTRY_VERIFY(yMaxField->hasActiveFocus());
        yMaxField->setProperty("text", QStringLiteral("7"));
        QKeyEvent yMaxPress(QEvent::KeyPress, Qt::Key_Enter, Qt::ShiftModifier);
        QCoreApplication::sendEvent(yMaxField, &yMaxPress);
        QKeyEvent yMaxRelease(QEvent::KeyRelease, Qt::Key_Enter, Qt::ShiftModifier);
        QCoreApplication::sendEvent(yMaxField, &yMaxRelease);
        QTRY_COMPARE(doc.cellModel()->cellAt(row)->plot.yMax, 7.0);
        QCOMPARE(yMaxField->property("text").toString(), QStringLiteral("7.00"));
        QVERIFY(doc.cellModel()->cellAt(row)->plotGeneratedScript.contains(QStringLiteral("set yrange [-3:7]")));
    }

    void plot3DViewButtonsInCellAndInspector()
    {
        QStandardPaths::setTestModeEnabled(true);

        qmlRegisterUncreatableType<CellModel>("dk.insanitysmp.smaxplus", 1, 0, "CellModel", QStringLiteral("Owned by NotebookDocument"));
        qmlRegisterUncreatableType<NotebookDocument>("dk.insanitysmp.smaxplus", 1, 0, "NotebookDocument", QStringLiteral("Owned by WorkspaceManager"));

        AppSettings settings;
        WorkspaceManager workspace(&settings);
        NotebookDocument *doc = workspace.createNotebook();
        QVERIFY(doc);
        const QString cellId = doc->cellModel()->addCell(CellType::Plot);
        const int row = doc->cellModel()->indexOfId(cellId);
        QVERIFY(row >= 0);
        doc->cellModel()->updatePlotField(row, QStringLiteral("mode"), QStringLiteral("plot3d"));
        workspace.setInspectorCellId(cellId);

        QQmlEngine engine;
        KLocalizedString::setApplicationDomain(QByteArrayLiteral("smaxplus"));
        KLocalization::setupLocalizedContext(&engine)->setTranslationDomain(QStringLiteral("smaxplus"));
        engine.rootContext()->setContextProperty(QStringLiteral("AppSettings"), &settings);
        engine.rootContext()->setContextProperty(QStringLiteral("Workspace"), &workspace);
        engine.rootContext()->setContextProperty(QStringLiteral("testDoc"), doc);
        engine.rootContext()->setContextProperty(QStringLiteral("testCellRow"), row);
        engine.rootContext()->setContextProperty(QStringLiteral("testCellId"), cellId);

        const QString importUrl = QStringLiteral(SMAXPLUS_QML_URL);
        const QString qml = QStringLiteral(R"QML(
            import QtQuick
            import "%1"

            Item {
                width: 1320
                height: 800
                property string cardMode: "plot3d"

                PlotCellCard {
                    id: card
                    objectName: "plotCard"
                    width: 800
                    document: testDoc
                    cellRow: testCellRow
                    cellId: testCellId
                    plotMode: parent.cardMode
                    plotExpressions: "sin(x)*cos(y)"
                    plotTitle: ""
                    plotXLabel: "x"
                    plotYLabel: "y"
                    plotZLabel: "z"
                    plotXMin: -10
                    plotXMax: 10
                    plotYMin: -10
                    plotYMax: 10
                    plotTMin: 0
                    plotTMax: 6.28
                    plotXMinExpr: ""
                    plotXMaxExpr: ""
                    plotYMinExpr: ""
                    plotYMaxExpr: ""
                    plotTMinExpr: ""
                    plotTMaxExpr: ""
                    plotAutoX: false
                    plotAutoY: false
                    plotShowGrid: true
                    plotShowLegend: true
                    plotSamples: 200
                    plotViewRotX: 60
                    plotViewRotZ: 30
                    plotWidth: 0
                    plotHeight: 0
                    plotStyle: "auto"
                    plotRawScript: ""
                    plotSvgPath: ""
                    plotGeneratedScript: ""
                    plotError: ""
                    plotBusy: false
                    plotRevision: 0
                    plotCollapsed: false
                    cellCollapsed: false
                    cellSummary: ""
                    cellTitle: ""
                    boundMathCellId: ""
                    boundAutoUpdate: false
                    boundPlotScript: ""
                }

                InspectorView {
                    id: inspector
                    objectName: "inspector"
                    x: 800
                    width: 480
                    height: 800
                    document: testDoc
                    cellId: testCellId
                }
            }
        )QML").arg(importUrl);

        QQmlComponent component(&engine);
        component.setData(qml.toUtf8(), QUrl(QStringLiteral("inmemory:/Plot3DButtonsTest.qml")));
        if (component.isLoading()) {
            QEventLoop loop;
            QObject::connect(&component, &QQmlComponent::statusChanged, &loop, [&loop](QQmlComponent::Status status) {
                if (status != QQmlComponent::Loading) {
                    loop.quit();
                }
            });
            if (component.isLoading()) {
                loop.exec();
            }
        }
        if (component.isError()) {
            qWarning().noquote() << component.errors();
        }
        QVERIFY(!component.isError());

        QQuickWindow window;
        window.resize(1320, 800);

        std::unique_ptr<QQuickItem> root(qobject_cast<QQuickItem *>(component.create()));
        QVERIFY(root);

        root->setParentItem(window.contentItem());
        window.show();
        QCoreApplication::processEvents();

        auto checkButtons = [&](const QString &prefix, QQuickItem *container) {
            auto *panRight = container->findChild<QQuickItem *>(prefix + QStringLiteral("PanRightButton"));
            auto *rotLeft = container->findChild<QQuickItem *>(prefix + QStringLiteral("RotateLeftButton"));
            auto *rotRight = container->findChild<QQuickItem *>(prefix + QStringLiteral("RotateRightButton"));
            auto *rotUp = container->findChild<QQuickItem *>(prefix + QStringLiteral("RotateUpButton"));
            auto *rotDown = container->findChild<QQuickItem *>(prefix + QStringLiteral("RotateDownButton"));
            auto *resetView = container->findChild<QQuickItem *>(prefix + QStringLiteral("ResetViewButton"));
            QVERIFY(panRight);
            QVERIFY(rotLeft);
            QVERIFY(rotRight);
            QVERIFY(rotUp);
            QVERIFY(rotDown);
            QVERIFY(resetView);

            QTRY_VERIFY(rotLeft->isVisible());
            QTRY_VERIFY(rotRight->isVisible());
            QTRY_VERIFY(rotUp->isVisible());
            QTRY_VERIFY(rotDown->isVisible());

            QCOMPARE(QQmlProperty::read(rotLeft, QStringLiteral("icon.name")).toString(), QStringLiteral("object-rotate-left"));
            QCOMPARE(QQmlProperty::read(rotRight, QStringLiteral("icon.name")).toString(), QStringLiteral("object-rotate-right"));
            QCOMPARE(QQmlProperty::read(rotUp, QStringLiteral("icon.name")).toString(), QStringLiteral("go-up"));
            QCOMPARE(QQmlProperty::read(rotDown, QStringLiteral("icon.name")).toString(), QStringLiteral("go-down"));
            QCOMPARE(rotLeft->property("text").toString(), QString());
            QCOMPARE(rotRight->property("text").toString(), QString());
            QCOMPARE(rotUp->property("text").toString(), QString());
            QCOMPARE(rotDown->property("text").toString(), QString());

            // Placed inline next to Pan right and before Reset view
            const qreal yRef = itemYInRoot(panRight, container);
            QTRY_COMPARE(itemYInRoot(rotLeft, container), yRef);
            QTRY_COMPARE(itemYInRoot(rotRight, container), yRef);
            QTRY_COMPARE(itemYInRoot(rotUp, container), yRef);
            QTRY_COMPARE(itemYInRoot(rotDown, container), yRef);
            QTRY_COMPARE(itemYInRoot(resetView, container), yRef);

            const auto xInContainer = [container](QQuickItem *item) {
                return item->mapToItem(container, QPointF()).x();
            };
            QVERIFY(xInContainer(panRight) < xInContainer(rotLeft));
            QVERIFY(xInContainer(rotLeft) < xInContainer(rotRight));
            QVERIFY(xInContainer(rotRight) < xInContainer(rotUp));
            QVERIFY(xInContainer(rotUp) < xInContainer(rotDown));
            QVERIFY(xInContainer(rotDown) < xInContainer(resetView));

            const double initialX = doc->cellModel()->cellAt(row)->plot.viewRotX;
            const double initialZ = doc->cellModel()->cellAt(row)->plot.viewRotZ;

            QVERIFY(QMetaObject::invokeMethod(rotLeft, "click"));
            QCOMPARE(doc->cellModel()->cellAt(row)->plot.viewRotZ, std::fmod(initialZ - 15.0 + 360.0, 360.0));
            QVERIFY(QMetaObject::invokeMethod(rotRight, "click"));
            QCOMPARE(doc->cellModel()->cellAt(row)->plot.viewRotZ, initialZ);

            QVERIFY(QMetaObject::invokeMethod(rotUp, "click"));
            QCOMPARE(doc->cellModel()->cellAt(row)->plot.viewRotX, initialX - 10.0);
            QVERIFY(QMetaObject::invokeMethod(rotDown, "click"));
            QCOMPARE(doc->cellModel()->cellAt(row)->plot.viewRotX, initialX);
        };

        auto *plotCard = root->findChild<QQuickItem *>(QStringLiteral("plotCard"));
        auto *inspector = root->findChild<QQuickItem *>(QStringLiteral("inspector"));
        QVERIFY(plotCard);
        QVERIFY(inspector);

        // Inspector uses a single Flow container for zoom/pan/3D rotate/reset
        auto *inspectorNavFlow = inspector->findChild<QQuickItem *>(QStringLiteral("inspectorPlotNavFlow"));
        auto *inspectorRotLeft = inspector->findChild<QQuickItem *>(QStringLiteral("inspectorRotateLeftButton"));
        auto *inspectorPanRight = inspector->findChild<QQuickItem *>(QStringLiteral("inspectorPanRightButton"));
        auto *inspectorResetView = inspector->findChild<QQuickItem *>(QStringLiteral("inspectorResetViewButton"));
        QVERIFY(inspectorNavFlow);
        QVERIFY(inspectorRotLeft);
        QVERIFY(inspectorPanRight);
        QVERIFY(inspectorResetView);
        QCOMPARE(inspectorRotLeft->parentItem(), inspectorNavFlow);
        QCOMPARE(inspectorPanRight->parentItem(), inspectorNavFlow);
        QCOMPARE(inspectorResetView->parentItem(), inspectorNavFlow);

        checkButtons(QStringLiteral("cell"), plotCard);
        checkButtons(QStringLiteral("inspector"), inspector);

        // Narrow Inspector wraps buttons within the Flow instead of clipping
        auto *zoomInBtn = inspector->findChild<QQuickItem *>(QStringLiteral("inspectorZoomInButton"));
        QVERIFY(zoomInBtn);
        const qreal wideFlowHeight = inspectorNavFlow->height();
        const qreal narrowWidth = qMax<qreal>(80.0, zoomInBtn->width() * 4.0);
        inspector->setWidth(narrowWidth);
        QTRY_VERIFY(inspectorNavFlow->height() > wideFlowHeight);

        // Hidden for 2D plots in both cell and inspector
        root->setProperty("cardMode", QStringLiteral("plot2d"));
        doc->cellModel()->updatePlotField(row, QStringLiteral("mode"), QStringLiteral("plot2d"));
        QTRY_VERIFY(!plotCard->findChild<QQuickItem *>(QStringLiteral("cellRotateLeftButton"))->isVisible());
        QVERIFY(!plotCard->findChild<QQuickItem *>(QStringLiteral("cellRotateRightButton"))->isVisible());
        QVERIFY(!plotCard->findChild<QQuickItem *>(QStringLiteral("cellRotateUpButton"))->isVisible());
        QVERIFY(!plotCard->findChild<QQuickItem *>(QStringLiteral("cellRotateDownButton"))->isVisible());
        QTRY_VERIFY(!inspector->findChild<QQuickItem *>(QStringLiteral("inspectorRotateLeftButton"))->isVisible());
        QVERIFY(!inspector->findChild<QQuickItem *>(QStringLiteral("inspectorRotateRightButton"))->isVisible());
        QVERIFY(!inspector->findChild<QQuickItem *>(QStringLiteral("inspectorRotateUpButton"))->isVisible());
        QVERIFY(!inspector->findChild<QQuickItem *>(QStringLiteral("inspectorRotateDownButton"))->isVisible());
    }
};

QTEST_MAIN(TestPlotToolbar)
#include "tst_plottoolbar.moc"