#include "app/AppSettings.h"
#include "app/CellModel.h"
#include "app/NotebookDocument.h"
#include "math/MathFormulaItem.h"

#include <KLocalizedQmlContext>

#include <QtTest>

#include <QCoreApplication>
#include <QEventLoop>
#include <QPointF>
#include <QQuickWindow>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QKeyEvent>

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

    // Instantiates the real PlotCellCard bound to a NotebookDocument exposed as the
    // "testDocument" context property (with "testCellId" and "AppSettings" also set).
    QQuickItem *createPlotCardHarness(QQmlEngine &engine) const
    {
        const QString importUrl = QUrl::fromLocalFile(QStringLiteral(SMAXPLUS_QML_DIR)).toString();
        const QString qml = QStringLiteral(R"QML(
            import QtQuick
            import "%1"

            Item {
                id: root
                objectName: "testRoot"
                width: 900
                height: 700

                PlotCellCard {
                    objectName: "plotCard"
                    anchors.fill: parent
                    document: testDocument
                    cellRow: 0
                    cellId: testCellId
                    plotMode: "plot2d"
                    plotExpressions: "sin(x), cos(x)"
                    plotTitle: ""
                    plotXLabel: "x"
                    plotYLabel: "y"
                    plotZLabel: "z"
                    plotXMin: -10
                    plotXMax: 10
                    plotYMin: -2
                    plotYMax: 2
                    plotTMin: 0
                    plotTMax: 6.28318530718
                    plotAutoX: false
                    plotAutoY: false
                    plotShowGrid: true
                    plotShowLegend: true
                    plotSamples: 1000
                    plotViewRotX: 60
                    plotViewRotZ: 30
                    plotWidth: 640
                    plotHeight: 480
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
                    stableCardWidth: 900
                }
            }
        )QML").arg(importUrl);

        QQmlComponent component(&engine);
        component.setData(qml.toUtf8(), QUrl(QStringLiteral("inmemory:/PlotCellCardHarness.qml")));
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
    void initTestCase()
    {
        // Keep AppSettings/KConfig writes out of the user's config directory.
        QStandardPaths::setTestModeEnabled(true);
        // Register the app's QML types the same way main.cpp does, so that
        // PlotCellCard.qml's "import dk.insanitysmp.smaxplus 1.0" resolves.
        qmlRegisterType<MathFormulaItem>("dk.insanitysmp.smaxplus", 1, 0, "MathFormulaItem");
        qmlRegisterUncreatableType<CellModel>("dk.insanitysmp.smaxplus", 1, 0, "CellModel",
                                              QStringLiteral("Owned by NotebookDocument"));
        qmlRegisterUncreatableType<NotebookDocument>("dk.insanitysmp.smaxplus", 1, 0, "NotebookDocument",
                                                     QStringLiteral("Owned by WorkspaceManager"));
    }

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

    // Issue #116: Shift+Enter/Return in a plot range selector must commit the
    // edited value back into the document and re-render the plot, instead of
    // only committing on focus-out.
    void shiftEnterInRangeFieldCommitsAndRenders()
    {
        QStandardPaths::setTestModeEnabled(true);
        AppSettings settings;
        NotebookDocument doc(&settings);

        const QString cellId = doc.addPlotCell();
        QVERIFY(!cellId.isEmpty());
        QCOMPARE(doc.cellModel()->rowCount(), 1);
        const int row = 0;
        // Emit an explicit yrange in the generated script so the Y assertions are meaningful.
        doc.cellModel()->updatePlotField(row, QStringLiteral("autoY"), false);

        QQmlEngine engine;
        KLocalization::setupLocalizedContext(&engine);
        engine.rootContext()->setContextProperty(QStringLiteral("testDocument"), &doc);
        engine.rootContext()->setContextProperty(QStringLiteral("testCellId"), cellId);
        engine.rootContext()->setContextProperty(QStringLiteral("AppSettings"), &settings);

        std::unique_ptr<QQuickItem> root(createPlotCardHarness(engine));
        QVERIFY(root);
        QQuickWindow window;
        window.resize(900, 700);
        root->setParentItem(window.contentItem());
        window.show();
        QCoreApplication::processEvents();

        QSignalSpy plotUpdatedSpy(&doc, &NotebookDocument::plotUpdated);
        QVERIFY(plotUpdatedSpy.isValid());

        auto *xMaxField = root->findChild<QQuickItem *>(QStringLiteral("xOrTMaxField"));
        auto *yMinField = root->findChild<QQuickItem *>(QStringLiteral("yMinField"));
        QVERIFY(xMaxField);
        QVERIFY(yMinField);

        const auto modelValue = [&doc, row](int role) {
            return doc.cellModel()->data(doc.cellModel()->index(row, 0), role).toDouble();
        };
        const auto generatedScript = [&doc, row]() {
            return doc.cellModel()->data(doc.cellModel()->index(row, 0),
                                         CellModel::PlotGeneratedScriptRole).toString();
        };

        // X-max field: set a new value, then Shift+Return.
        xMaxField->forceActiveFocus();
        QCoreApplication::processEvents();
        QVERIFY(xMaxField->hasActiveFocus());
        xMaxField->setProperty("text", QStringLiteral("-4"));
        QKeyEvent xReturnPress(QEvent::KeyPress, Qt::Key_Return, Qt::ShiftModifier);
        QCoreApplication::sendEvent(xMaxField, &xReturnPress);
        QKeyEvent xReturnRelease(QEvent::KeyRelease, Qt::Key_Return, Qt::ShiftModifier);
        QCoreApplication::sendEvent(xMaxField, &xReturnRelease);
        QCoreApplication::processEvents();
        QTRY_VERIFY(plotUpdatedSpy.count() == 1);
        QCOMPARE(modelValue(CellModel::PlotXMaxRole), -4.0);
        QVERIFY2(generatedScript().contains(QStringLiteral("set xrange [-10:-4]")),
                 qPrintable(generatedScript()));
        QCOMPARE(xMaxField->property("text").toString(), QStringLiteral("-4.00"));

        // Y-min field: set the value directly, then Shift+Enter (numeric keypad Enter).
        yMinField->forceActiveFocus();
        QCoreApplication::processEvents();
        QVERIFY(yMinField->hasActiveFocus());
        yMinField->setProperty("text", QStringLiteral("-7"));
        QKeyEvent yEnterPress(QEvent::KeyPress, Qt::Key_Enter, Qt::ShiftModifier);
        QCoreApplication::sendEvent(yMinField, &yEnterPress);
        QKeyEvent yEnterRelease(QEvent::KeyRelease, Qt::Key_Enter, Qt::ShiftModifier);
        QCoreApplication::sendEvent(yMinField, &yEnterRelease);
        QCoreApplication::processEvents();
        QTRY_VERIFY(plotUpdatedSpy.count() == 2);
        QCOMPARE(modelValue(CellModel::PlotYMinRole), -7.0);
        QVERIFY2(generatedScript().contains(QStringLiteral("set yrange [-7:2]")),
                 qPrintable(generatedScript()));
        QCOMPARE(yMinField->property("text").toString(), QStringLiteral("-7.00"));
    }
};

QTEST_MAIN(TestPlotToolbar)
#include "tst_plottoolbar.moc"