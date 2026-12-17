#include "app/AppSettings.h"
#include "app/CellModel.h"
#include "app/LuaCellFileStore.h"
#include "app/NotebookDocument.h"
#include "app/StartupLog.h"
#include "app/ToolInstaller.h"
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
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QIcon>
#include <QMutex>
#include <QMutexLocker>
#include <QPalette>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QStandardPaths>
#include <QStyleFactory>
#include <QTimer>
#include <QUrl>

#include <cstdio>
#include <cstdlib>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {

QString s_logFilePath;
QMutex s_logMutex;

QString logFileHint()
{
    if (s_logFilePath.isEmpty()) {
        return {};
    }
    return QStringLiteral(" See the log for details: %1").arg(s_logFilePath);
}

void smaxplusMessageHandler(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    Q_UNUSED(context);
    const QByteArray line = StartupLog::formatLine(
        type, message, QDateTime::currentDateTimeUtc(), QCoreApplication::applicationPid());

    {
        QMutexLocker locker(&s_logMutex);
        if (!s_logFilePath.isEmpty()) {
            QFile file(s_logFilePath);
            if (file.open(QIODevice::WriteOnly | QIODevice::Append)) {
                file.write(line);
            }
        }
#ifdef Q_OS_WIN
        // A GUI-subsystem process may have no console and no valid stderr
        // handle when launched by double-click; avoid writing to an invalid
        // CRT stream in that case.
        const HANDLE stderrHandle = GetStdHandle(STD_ERROR_HANDLE);
        if (stderrHandle != nullptr && stderrHandle != INVALID_HANDLE_VALUE) {
            const DWORD fileType = GetFileType(stderrHandle);
            if (fileType == FILE_TYPE_CHAR) {
                const QString wideLine = QString::fromUtf8(line);
                DWORD written = 0;
                if (!WriteConsoleW(stderrHandle,
                                   reinterpret_cast<LPCWCH>(wideLine.utf16()),
                                   static_cast<DWORD>(wideLine.size()),
                                   &written,
                                   nullptr)) {
                    WriteFile(stderrHandle, line.constData(), static_cast<DWORD>(line.size()), &written, nullptr);
                }
            } else if (fileType != FILE_TYPE_UNKNOWN) {
                DWORD written = 0;
                WriteFile(stderrHandle, line.constData(), static_cast<DWORD>(line.size()), &written, nullptr);
            }
        }
        const QString debugLine = message + QLatin1Char('\n');
        OutputDebugStringW(reinterpret_cast<LPCWSTR>(debugLine.utf16()));
#else
        std::fwrite(line.constData(), 1, static_cast<size_t>(line.size()), stderr);
        std::fflush(stderr);
#endif
    }

    if (type == QtFatalMsg) {
        std::abort();
    }
}

} // namespace

int main(int argc, char *argv[])
{
    // Detect --mcp early so the stdio bridge runs on a lightweight QCoreApplication
    // without initializing Qt GUI or KDE Breeze.
    bool mcpMode = false;
    bool informationalOnly = false;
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
        } else if (arg == QStringLiteral("--help") || arg == QStringLiteral("-h")
                   || arg == QStringLiteral("-?") || arg == QStringLiteral("--help-all")
                   || arg == QStringLiteral("--version")
                   || arg == QStringLiteral("-v") || arg == QStringLiteral("--author")
                   || arg == QStringLiteral("--license")) {
            informationalOnly = true;
        }
    }
    if (mcpMode) {
        QCoreApplication app(argc, argv);
        const int timeoutMs = mcpNoLaunch ? 0 : McpBridge::DefaultLaunchTimeoutMs;
        return McpBridge::run(mcpSocketOverride, QCoreApplication::applicationFilePath(), timeoutMs);
    }

    QCoreApplication::setApplicationName(QStringLiteral("smaxplus"));
    QCoreApplication::setApplicationVersion(QStringLiteral(SMAXPLUS_VERSION));
    QCoreApplication::setOrganizationDomain(QByteArrayLiteral("insanitysmp.dk"));
    if (!informationalOnly) {
        // Install logging before GUI/KDE initialization so platform-plugin
        // and early startup failures are captured in the log.
        s_logFilePath = StartupLog::initialize();
        qInstallMessageHandler(smaxplusMessageHandler);
        if (s_logFilePath.isEmpty()) {
            qInfo().noquote() << QStringLiteral("SMaxPlus %1 starting; log file unavailable")
                                     .arg(QStringLiteral(SMAXPLUS_VERSION));
        } else {
            qInfo().noquote() << QStringLiteral("SMaxPlus %1 starting; log file: %2")
                                     .arg(QStringLiteral(SMAXPLUS_VERSION), s_logFilePath);
        }
    }

    KIconTheme::initTheme();

    QApplication app(argc, argv);
    KLocalizedString::setApplicationDomain(QByteArrayLiteral("smaxplus"));
    const QPalette initialSystemPalette = QApplication::palette();

    KAboutData aboutData(
        QStringLiteral("smaxplus"),
        i18nc("@title", "SMaxPlus"),
        QStringLiteral(SMAXPLUS_VERSION),
        i18n("Mathematical notebook powered by Maxima and Gnuplot"),
        KAboutLicense::GPL_V3,
        i18n("© 2026 The Insanity SMP"),
        QString(),
        QStringLiteral("https://insanitysmp.dk"),
        QStringLiteral("https://github.com/Psykoterapiforeningen/SMaxPlus/issues"));
    aboutData.setOrganizationDomain(QByteArrayLiteral("insanitysmp.dk"));
    aboutData.setDesktopFileName(QStringLiteral("dk.insanitysmp.smaxplus"));
    aboutData.addComponent(
        QStringLiteral("Lua"),
        i18n("Embedded Lua 5.4 scripting engine for Lua notebook cells"),
        QStringLiteral("5.4.9"),
        QStringLiteral("https://www.lua.org/"),
        KAboutLicense::MIT);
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
    ToolInstaller toolInstaller(settings);
    MaximaReference maximaRef;
    maximaRef.setMaximaExecutable(settings.resolvedMaximaPath());
    QObject::connect(&settings, &AppSettings::toolStatusChanged, &maximaRef, [&]() {
        maximaRef.setMaximaExecutable(settings.resolvedMaximaPath());
    });
    QTimer::singleShot(0, &maximaRef, &MaximaReference::refreshSymbolIndex);

    WorkspaceManager workspace(&settings);
    const QString dataPath = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (!dataPath.isEmpty()) workspace.startRecovery(QDir(dataPath).filePath(QStringLiteral("recovery")));
    McpServer mcpServer(&workspace, &settings, &maximaRef);

    // Crash recovery for the Lua cell file workspace: a directory whose owner
    // lock can be acquired belongs to a session that is gone. Scoped to a
    // temporary store and run before any notebook opens its own directory.
    LuaCellFileStore::sweepStale(settings.resolvedLuaCellFilesDirectory());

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
    qmlRegisterUncreatableType<PageModel>("dk.insanitysmp.smaxplus", 1, 0, "PageModel", QStringLiteral("Owned by NotebookDocument"));
    qmlRegisterUncreatableType<OutlineModel>("dk.insanitysmp.smaxplus", 1, 0, "OutlineModel", QStringLiteral("Owned by NotebookDocument"));
    qmlRegisterUncreatableType<NotebookDocument>("dk.insanitysmp.smaxplus", 1, 0, "NotebookDocument", QStringLiteral("Owned by WorkspaceManager"));

    QQmlApplicationEngine engine;
    const QString bundledQmlDir = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("qml"));
    if (QDir(bundledQmlDir).exists()) {
        engine.addImportPath(bundledQmlDir);
    }

    const QStringList importPaths = engine.importPathList();
    const bool breezeAvailable = AppSettings::hasQmlModule(QStringLiteral("org.kde.desktop"), importPaths);
    settings.setBreezeStyleAvailable(breezeAvailable);

    // Prefer user-selected UI style (Breeze via org.kde.desktop, or Fusion),
    // falling back to Qt's built-in Fusion style if org.kde.desktop is not installed.
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE")) {
        const QString style = AppSettings::resolveQuickControlsStyle(importPaths, settings.uiStyle());
        QQuickStyle::setStyle(style);
        if (style != QStringLiteral("Fusion")) {
            QQuickStyle::setFallbackStyle(QStringLiteral("Fusion"));
        }
        if (settings.uiStyle() == QStringLiteral("breeze") && style != QStringLiteral("org.kde.desktop")) {
            qWarning().noquote()
                << QStringLiteral("QML style 'org.kde.desktop' was not found; falling back to '%1'.").arg(style);
        }
        settings.setActiveUiStyle(style == QStringLiteral("org.kde.desktop")
                                      ? QStringLiteral("breeze")
                                      : QStringLiteral("fusion"));
    } else {
        const QString envStyle = qEnvironmentVariable("QT_QUICK_CONTROLS_STYLE").trimmed();
        settings.setActiveUiStyle(envStyle.compare(QStringLiteral("Fusion"), Qt::CaseInsensitive) == 0
                                      ? QStringLiteral("fusion")
                                      : QStringLiteral("breeze"));
    }

    if (settings.activeUiStyle() == QStringLiteral("fusion")) {
        QApplication::setStyle(QStringLiteral("Fusion"));
    } else if (QStyleFactory::keys().contains(QStringLiteral("Breeze"), Qt::CaseInsensitive)) {
        QApplication::setStyle(QStringLiteral("Breeze"));
    }

    AppSettings::applyColorScheme(settings.colorScheme(), initialSystemPalette);
    QObject::connect(&settings, &AppSettings::colorSchemeChanged, &app, [&settings, initialSystemPalette]() {
        AppSettings::applyColorScheme(settings.colorScheme(), initialSystemPalette);
    });

    KLocalization::setupLocalizedContext(&engine);
    engine.rootContext()->setContextProperty(QStringLiteral("AppSettings"), &settings);
    engine.rootContext()->setContextProperty(QStringLiteral("ToolInstaller"), &toolInstaller);
    engine.rootContext()->setContextProperty(QStringLiteral("Workspace"), &workspace);
    engine.rootContext()->setContextProperty(QStringLiteral("MaximaRef"), &maximaRef);
    engine.rootContext()->setContextProperty(QStringLiteral("McpServer"), &mcpServer);
    engine.rootContext()->setContextProperty(QStringLiteral("AboutData"), QVariant::fromValue(aboutData));

    QObject::connect(
        &engine,
        &QQmlApplicationEngine::objectCreationFailed,
        &app,
        []() {
            qCritical().noquote()
                << QStringLiteral("Failed to create the main window.%1").arg(logFileHint());
            QCoreApplication::exit(-1);
        },
        Qt::QueuedConnection);

    engine.loadFromModule(QStringLiteral("dk.insanitysmp.smaxplus"), QStringLiteral("Main"));
    if (engine.rootObjects().isEmpty()) {
        qCritical().noquote()
            << QStringLiteral("SMaxPlus could not start: the main window failed to load.%1")
                   .arg(logFileHint());
        return EXIT_FAILURE;
    }

    return app.exec();
}
