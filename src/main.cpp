#include "app/AppSettings.h"
#include "app/CellModel.h"
#include "app/NotebookDocument.h"
#include "app/WorkspaceManager.h"
#include "engine/MaximaReference.h"
#include "math/MathFormulaItem.h"
#include "mcp/McpBridge.h"
#include "mcp/McpServer.h"

#include <KAboutData>
#include <KIconTheme>
#include <KLocalizedQmlContext>
#include <KLocalizedString>

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QStyleFactory>
#include <QTimer>
#include <QUrl>

int main(int argc, char *argv[])
{
    // Detect --mcp early so the stdio bridge runs on a lightweight QCoreApplication
    // without initializing Qt GUI or KDE Breeze.
    bool mcpMode = false;
    QString mcpSocketOverride;
    bool mcpNoLaunch = false;
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        if (arg == QStringLiteral("--mcp")) {
            mcpMode = true;
        } else if (arg == QStringLiteral("--mcp-socket") && i + 1 < argc) {
            mcpSocketOverride = QString::fromLocal8Bit(argv[++i]);
        } else if (arg == QStringLiteral("--mcp-no-launch")) {
            mcpNoLaunch = true;
        }
    }
    if (mcpMode) {
        QCoreApplication app(argc, argv);
        const int timeoutMs = mcpNoLaunch ? 0 : McpBridge::DefaultLaunchTimeoutMs;
        return McpBridge::run(mcpSocketOverride, QCoreApplication::applicationFilePath(), timeoutMs);
    }

    KIconTheme::initTheme();

    QApplication app(argc, argv);
    KLocalizedString::setApplicationDomain(QByteArrayLiteral("smaxplus"));

    if (QStyleFactory::keys().contains(QStringLiteral("Breeze"), Qt::CaseInsensitive)) {
        QApplication::setStyle(QStringLiteral("Breeze"));
    }

    KAboutData aboutData(
        QStringLiteral("smaxplus"),
        i18nc("@title", "SMaxPlus"),
        QStringLiteral("1.0.0"),
        i18n("Mathematical notebook powered by Maxima and Gnuplot"),
        KAboutLicense::GPL_V3,
        i18n("© 2026 The Insanity SMP"),
        QString(),
        QStringLiteral("https://insanitysmp.dk"),
        QStringLiteral("https://github.com/Psykoterapiforeningen/SMaxPlus/issues"));
    aboutData.setOrganizationDomain(QByteArrayLiteral("insanitysmp.dk"));
    aboutData.setDesktopFileName(QStringLiteral("dk.insanitysmp.smaxplus"));
    KAboutData::setApplicationData(aboutData);

    QGuiApplication::setWindowIcon(QIcon::fromTheme(
        QStringLiteral("dk.insanitysmp.smaxplus"),
        QIcon(QStringLiteral(":/qt/qml/dk/insanitysmp/smaxplus/icons/dk.insanitysmp.smaxplus.svg"))));

    QCommandLineParser parser;
    aboutData.setupCommandLine(&parser);
    parser.addOption(QCommandLineOption(
        QStringLiteral("mcp"),
        i18n("Run as a Model Context Protocol (MCP) stdio bridge to a running SMaxPlus window")));
    parser.addPositionalArgument(QStringLiteral("files"), i18n("Notebook files (.smax) to open"), QStringLiteral("[files...]"));
    parser.process(app);
    aboutData.processCommandLine(&parser);

    AppSettings settings;
    MaximaReference maximaRef;
    maximaRef.setMaximaExecutable(settings.resolvedMaximaPath());
    QObject::connect(&settings, &AppSettings::toolStatusChanged, &maximaRef, [&]() {
        maximaRef.setMaximaExecutable(settings.resolvedMaximaPath());
    });
    QTimer::singleShot(0, &maximaRef, &MaximaReference::refreshSymbolIndex);

    WorkspaceManager workspace(&settings);
    McpServer mcpServer(&workspace, &settings, &maximaRef);

    const QStringList args = parser.positionalArguments();
    bool openedAny = false;
    for (const QString &arg : args) {
        if (workspace.openNotebookUrl(QUrl::fromLocalFile(arg))) {
            openedAny = true;
        }
    }
    if (!openedAny) {
        workspace.createWelcomeNotebook();
    }

    qmlRegisterType<MathFormulaItem>("dk.insanitysmp.smaxplus", 1, 0, "MathFormulaItem");
    qmlRegisterUncreatableType<CellModel>("dk.insanitysmp.smaxplus", 1, 0, "CellModel", QStringLiteral("Owned by NotebookDocument"));
    qmlRegisterUncreatableType<NotebookDocument>("dk.insanitysmp.smaxplus", 1, 0, "NotebookDocument", QStringLiteral("Owned by WorkspaceManager"));

    QQmlApplicationEngine engine;
    const QString bundledQmlDir = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("qml"));
    if (QDir(bundledQmlDir).exists()) {
        engine.addImportPath(bundledQmlDir);
    }

    // Prefer KDE Breeze style in Kirigami (org.kde.desktop via KF6QQC2DesktopStyle),
    // falling back to Qt's built-in Fusion style if org.kde.desktop is not installed.
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE")) {
        const QString style = AppSettings::resolveQuickControlsStyle(engine.importPathList());
        QQuickStyle::setStyle(style);
        if (style != QStringLiteral("Fusion")) {
            QQuickStyle::setFallbackStyle(QStringLiteral("Fusion"));
        }
        if (style != QStringLiteral("org.kde.desktop")) {
            qWarning().noquote()
                << QStringLiteral("QML style 'org.kde.desktop' was not found; falling back to '%1'.").arg(style);
        }
    }

    KLocalization::setupLocalizedContext(&engine);
    engine.rootContext()->setContextProperty(QStringLiteral("AppSettings"), &settings);
    engine.rootContext()->setContextProperty(QStringLiteral("Workspace"), &workspace);
    engine.rootContext()->setContextProperty(QStringLiteral("MaximaRef"), &maximaRef);
    engine.rootContext()->setContextProperty(QStringLiteral("McpServer"), &mcpServer);
    engine.rootContext()->setContextProperty(QStringLiteral("AboutData"), QVariant::fromValue(aboutData));

    QObject::connect(
        &engine,
        &QQmlApplicationEngine::objectCreationFailed,
        &app,
        []() { QCoreApplication::exit(-1); },
        Qt::QueuedConnection);

    engine.loadFromModule(QStringLiteral("dk.insanitysmp.smaxplus"), QStringLiteral("Main"));

    return app.exec();
}
