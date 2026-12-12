#include <QtTest>

#include "app/AppSettings.h"
#include "app/CellModel.h"
#include "app/NotebookDocument.h"

#include <KLocalizedQmlContext>

#include <QEventLoop>
#include <QKeyEvent>
#include <QPointF>
#include <QQuickWindow>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QStandardPaths>

#include <memory>

class TestPlotToolbar : public QObject
{
    Q_OBJECT

private:
    QQuickItem *createToolbar(QQmlEngine &engine) const
    {
        const QString importUrl = QUrl::fromLocalFile(QStringLiteral(SMAXPLUS_QML_DIR)).toString();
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

    void rangeFieldShiftEnterRendersPlot()
    {
        qInfo() << "range: setup";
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
        KLocalization::setupLocalizedContext(&engine);
        engine.rootContext()->setContextProperty(QStringLiteral("AppSettings"), &settings);
        engine.rootContext()->setContextProperty(QStringLiteral("testDoc"), &doc);
        engine.rootContext()->setContextProperty(QStringLiteral("testCellRow"), row);
        engine.rootContext()->setContextProperty(QStringLiteral("testCellId"), cell->id);

        const QString importUrl = QUrl::fromLocalFile(QStringLiteral(SMAXPLUS_QML_DIR)).toString();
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

        // Shift+Return in X min field commits and renders plot
        qInfo() << "range: xMin";
        xMinField->forceActiveFocus();
        QTRY_VERIFY(xMinField->hasActiveFocus());
        xMinField->setProperty("text", QStringLiteral("-5"));
        QKeyEvent xMinPress(QEvent::KeyPress, Qt::Key_Return, Qt::ShiftModifier);
        QCoreApplication::sendEvent(xMinField, &xMinPress);
        QKeyEvent xMinRelease(QEvent::KeyRelease, Qt::Key_Return, Qt::ShiftModifier);
        QCoreApplication::sendEvent(xMinField, &xMinRelease);
        QTRY_COMPARE(doc.cellModel()->cellAt(row)->plot.xMin, -5.0);
        QCOMPARE(xMinField->property("text").toString(), QStringLiteral("-5.00"));
        QVERIFY(doc.cellModel()->cellAt(row)->plotGeneratedScript.contains(QStringLiteral("set xrange [-5:")));

        // Shift+Enter (keypad) in X max field commits and renders plot
        qInfo() << "range: xMax";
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
        qInfo() << "range: yMin";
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
        qInfo() << "range: yMax";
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
};

QTEST_MAIN(TestPlotToolbar)
#include "tst_plottoolbar.moc"