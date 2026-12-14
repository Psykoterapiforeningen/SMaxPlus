#pragma once

#include "app/AppSettings.h"
#include "app/ToolInstaller.h"
#include "app/CellModel.h"
#include "app/NotebookDocument.h"
#include "app/WorkspaceManager.h"
#include "engine/MaximaReference.h"
#include "math/MathFormulaItem.h"
#include "mcp/McpServer.h"

#include <KAboutData>
#include <KLocalizedQmlContext>
#include <KLocalizedString>

#include <QCoreApplication>
#include <QEventLoop>
#include <QKeyEvent>
#include <QQuickItem>
#include <QQuickWindow>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlProperty>
#include <QStandardPaths>
#include <QUrl>
#include <QVariantMap>

#include <memory>

namespace QmlTestHelper
{
inline void registerTypes()
{
    static bool registered = false;
    if (registered) {
        return;
    }
    registered = true;
    KLocalizedString::setApplicationDomain(QByteArrayLiteral("smaxplus"));
    qmlRegisterType<MathFormulaItem>("dk.insanitysmp.smaxplus", 1, 0, "MathFormulaItem");
    qmlRegisterUncreatableType<CellModel>("dk.insanitysmp.smaxplus", 1, 0, "CellModel",
                                          QStringLiteral("Owned by NotebookDocument"));
    qmlRegisterUncreatableType<PageModel>("dk.insanitysmp.smaxplus", 1, 0, "PageModel",
                                          QStringLiteral("Owned by NotebookDocument"));
    qmlRegisterUncreatableType<OutlineModel>("dk.insanitysmp.smaxplus", 1, 0, "OutlineModel",
                                             QStringLiteral("Owned by NotebookDocument"));
    qmlRegisterUncreatableType<NotebookDocument>("dk.insanitysmp.smaxplus", 1, 0, "NotebookDocument",
                                                 QStringLiteral("Owned by WorkspaceManager"));
}

inline void setupContext(QQmlEngine &engine,
                         AppSettings *settings,
                         WorkspaceManager *workspace = nullptr,
                         MaximaReference *ref = nullptr,
                         McpServer *mcp = nullptr,
                         const KAboutData *about = nullptr)
{
    registerTypes();
    KLocalizedString::setApplicationDomain(QByteArrayLiteral("smaxplus"));
    KLocalization::setupLocalizedContext(&engine)->setTranslationDomain(QStringLiteral("smaxplus"));
    if (settings) {
        engine.rootContext()->setContextProperty(QStringLiteral("AppSettings"), settings);
        engine.rootContext()->setContextProperty(QStringLiteral("ToolInstaller"),
                                                  new ToolInstaller(*settings, ToolInstaller::Backend{}, &engine));
    }
    if (workspace) {
        engine.rootContext()->setContextProperty(QStringLiteral("Workspace"), workspace);
    }
    if (ref) {
        engine.rootContext()->setContextProperty(QStringLiteral("MaximaRef"), ref);
    }
    if (mcp) {
        engine.rootContext()->setContextProperty(QStringLiteral("McpServer"), mcp);
    }
    if (about) {
        engine.rootContext()->setContextProperty(QStringLiteral("AboutData"), QVariant::fromValue(*about));
    }
}

inline bool waitComponentReady(QQmlComponent &component)
{
    if (component.isLoading()) {
        QEventLoop loop;
        QObject::connect(&component, &QQmlComponent::statusChanged, &loop,
                         [&loop](QQmlComponent::Status status) {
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
        return false;
    }
    return component.isReady();
}

inline std::unique_ptr<QObject> createFromQml(QQmlEngine &engine,
                                              const QString &qmlSource,
                                              const QUrl &url = QUrl(QStringLiteral("inmemory:/Test.qml")))
{
    QQmlComponent component(&engine);
    component.setData(qmlSource.toUtf8(), url);
    if (!waitComponentReady(component)) {
        return nullptr;
    }
    return std::unique_ptr<QObject>(component.create());
}

inline std::unique_ptr<QObject> createFromFile(QQmlEngine &engine,
                                               const QString &fileName,
                                               const QVariantMap &initialProps = {})
{
    QQmlComponent component(&engine, QUrl(QStringLiteral(SMAXPLUS_QML_URL "/") + fileName));
    if (!waitComponentReady(component)) {
        return nullptr;
    }
    if (initialProps.isEmpty()) {
        return std::unique_ptr<QObject>(component.create());
    }
    return std::unique_ptr<QObject>(component.createWithInitialProperties(initialProps));
}

inline void collectVisualItems(QQuickItem *item, QList<QQuickItem *> &out)
{
    if (!item) {
        return;
    }
    out.append(item);
    const auto children = item->childItems();
    for (QQuickItem *child : children) {
        collectVisualItems(child, out);
    }
}

inline QQuickItem *findItemByText(QObject *root, const QString &text, bool visibleOnly = false)
{
    if (!root) {
        return nullptr;
    }
    QList<QQuickItem *> items;
    if (auto *rootItem = qobject_cast<QQuickItem *>(root)) {
        collectVisualItems(rootItem, items);
    }
    for (QQuickItem *item : root->findChildren<QQuickItem *>()) {
        if (!items.contains(item)) {
            items.append(item);
        }
    }
    for (QQuickItem *item : items) {
        if (visibleOnly && !item->isVisible()) {
            continue;
        }
        if (item->property("text").toString() == text) {
            return item;
        }
    }
    return nullptr;
}

inline QQuickItem *findItemByAccessibleName(QObject *root, const QString &name)
{
    if (!root) {
        return nullptr;
    }
    QList<QQuickItem *> items;
    if (auto *rootItem = qobject_cast<QQuickItem *>(root)) {
        collectVisualItems(rootItem, items);
    }
    for (QQuickItem *item : root->findChildren<QQuickItem *>()) {
        if (!items.contains(item)) {
            items.append(item);
        }
    }
    for (QQuickItem *item : items) {
        QQmlProperty prop(item, QStringLiteral("Accessible.name"), QQmlEngine::contextForObject(item));
        if (prop.read().toString() == name) {
            return item;
        }
    }
    return nullptr;
}

inline QQuickItem *findItemByObjectName(QObject *root, const QString &objectName)
{
    if (!root) {
        return nullptr;
    }
    for (QQuickItem *item : root->findChildren<QQuickItem *>()) {
        if (item->objectName() == objectName) {
            return item;
        }
    }
    return nullptr;
}

inline void sendKey(QQuickItem *item,
                    Qt::Key key,
                    Qt::KeyboardModifiers mods = Qt::NoModifier,
                    const QString &text = {})
{
    if (!item) {
        return;
    }
    QKeyEvent press(QEvent::KeyPress, key, mods, text);
    QCoreApplication::sendEvent(item, &press);
    QKeyEvent release(QEvent::KeyRelease, key, mods, text);
    QCoreApplication::sendEvent(item, &release);
}

struct WindowHost {
    std::unique_ptr<QQuickWindow> window;
    std::unique_ptr<QObject> root;

    WindowHost() = default;
    WindowHost(WindowHost &&) noexcept = default;
    WindowHost &operator=(WindowHost &&) noexcept = default;
    ~WindowHost()
    {
        // Destroy the QML root item while the window and QQmlEngine are still alive,
        // then close and destroy the window.
        root.reset();
        if (window) {
            window->close();
            window.reset();
        }
    }
    QQuickItem *rootItem() const { return qobject_cast<QQuickItem *>(root.get()); }
    explicit operator bool() const { return window && root; }
};

inline WindowHost hostInWindow(std::unique_ptr<QObject> object, int width = 800, int height = 600)
{
    WindowHost host;
    auto *item = qobject_cast<QQuickItem *>(object.get());
    if (!item) {
        return host;
    }
    host.window = std::make_unique<QQuickWindow>();
    host.window->resize(width, height);
    item->setParentItem(host.window->contentItem());
    item->setWidth(width);
    item->setHeight(height);
    host.root = std::move(object);
    host.window->show();
    host.window->requestActivate();
    QCoreApplication::processEvents();
    return host;
}
} // namespace QmlTestHelper
