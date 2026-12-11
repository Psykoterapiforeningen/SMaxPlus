#include <QtTest>

#include <QEventLoop>
#include <QPointF>
#include <QQuickWindow>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>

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
};

QTEST_MAIN(TestPlotToolbar)
#include "tst_plottoolbar.moc"