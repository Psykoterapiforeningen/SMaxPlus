#include "ToolPackageInstaller.h"

#include <KLocalizedString>

#include <QCryptographicHash>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTemporaryFile>

namespace {

// Every pinned asset lives here so a version bump is one edit per platform.
struct Asset {
    const char *os;
    const char *architecture;
    const char *version;
    const char *file;
    qint64 bytes;
    const char *sha256;
    bool archive;
    const char *executable;
};

constexpr Asset kLuacheckAssets[] = {
    // Upstream publishes no macOS asset, and the Linux executable is x86-64 only.
    {"linux", "x86_64", "1.2.0", "luacheck", 835048,
     "d68da17fca0697d9e2fb04201f3884abd259fa558b3a449bccaed47f1390defc", false, "bin/luacheck"},
    {"windows", "x86_64", "1.2.0", "luacheck.exe", 820238,
     "0f1c69c4d09f1ebb4d8df14c215e4553e2e639bd4cb7bf3c639b0daa6198317b", false, "bin/luacheck.exe"},
};

constexpr const char *kLuacheckBase = "https://github.com/lunarmodules/luacheck/releases/download/v";
constexpr const char *kLuacheckTag = "1.2.0";

constexpr Asset kLanguageServerAssets[] = {
    {"linux", "x86_64", "3.19.4", "linux-x64.tar.gz", 3721552,
     "a43117ea088ff99c5b312e57c2d491d5fe4d31c9014550778d95aee1e356a558", true, "bin/lua-language-server"},
    {"linux", "arm64", "3.19.4", "linux-arm64.tar.gz", 2632765,
     "daf2d6378fb77f33276918503e2bef365c68f5b53961e0a6a66ae22657340e6d", true, "bin/lua-language-server"},
    {"macos", "x86_64", "3.19.4", "darwin-x64.tar.gz", 2340857,
     "3072a274b6b912a3b5c683d908f54d25be24b09df89a2f4eef39376766087bd4", true, "bin/lua-language-server"},
    {"macos", "arm64", "3.19.4", "darwin-arm64.tar.gz", 3314074,
     "989887857042ee424e0685f2c75cf0081e4e939a56ffcbac4b4a393988066993", true, "bin/lua-language-server"},
    {"windows", "x86_64", "3.19.4", "win32-x64.zip", 4504607,
     "2e4c5e5bf7c0efc88af194c16e5defe2bda684ed9c26bdcdfeb8408ca889e95c", true,
     "bin/lua-language-server.exe"},
    {"windows", "x86", "3.19.4", "win32-ia32.zip", 4270318,
     "76ecbd8e1799c41d11cd58f84a79c6c4f75bdc4c332fba7dbbab7a4152ff8408", true,
     "bin/lua-language-server.exe"},
};

QString languageServerUrl(const Asset &asset)
{
    return QStringLiteral("https://github.com/LuaLS/lua-language-server/releases/download/%1/lua-language-server-%1-%2")
        .arg(QString::fromLatin1(asset.version), QString::fromLatin1(asset.file));
}

// A blocking GET that keeps the event loop running, so the window still paints
// while the download arrives.
QByteArray networkFetcher(const QUrl &url, const ToolPackageInstaller::Progress &progress, QString *error)
{
    QNetworkAccessManager manager;
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("SMaxPlus/" SMAXPLUS_VERSION).toUtf8());
    QNetworkReply *reply = manager.get(request);

    QEventLoop loop;
    bool tooLarge = false;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(reply, &QNetworkReply::downloadProgress, &loop, [&](qint64 received, qint64 total) {
        if (received > ToolPackageInstaller::maximumDownload) {
            tooLarge = true;
            reply->abort();
            return;
        }
        if (progress) {
            progress(received, total);
        }
    });
    loop.exec();
    reply->deleteLater();

    if (tooLarge) {
        if (error) {
            *error = i18n("The download from %1 is unexpectedly large and was stopped.", url.host());
        }
        return {};
    }
    if (reply->error() != QNetworkReply::NoError) {
        if (error) {
            *error = reply->errorString();
        }
        return {};
    }
    return reply->readAll();
}

QString tarProgram()
{
    const QString fromPath = QStandardPaths::findExecutable(QStringLiteral("tar"));
    if (!fromPath.isEmpty()) {
        return fromPath;
    }
    // Windows has carried tar since Windows 10, but not on PATH everywhere.
    for (const QString &candidate : {QStringLiteral("/usr/bin/tar"), QStringLiteral("/bin/tar")}) {
        if (QFileInfo(candidate).isFile()) {
            return candidate;
        }
    }
    return {};
}

} // namespace

ToolPackageInstaller::Platform ToolPackageInstaller::currentPlatform()
{
    Platform platform;
#if defined(Q_OS_WIN)
    platform.os = QStringLiteral("windows");
#elif defined(Q_OS_MACOS)
    platform.os = QStringLiteral("macos");
#else
    platform.os = QStringLiteral("linux");
#endif
    const QString architecture = QSysInfo::currentCpuArchitecture();
    if (architecture == QLatin1String("arm64") || architecture == QLatin1String("aarch64")) {
        platform.architecture = QStringLiteral("arm64");
    } else if (architecture == QLatin1String("i386") || architecture == QLatin1String("i686")
               || architecture == QLatin1String("x86")) {
        platform.architecture = QStringLiteral("x86");
    } else {
        platform.architecture = QStringLiteral("x86_64");
    }
    return platform;
}

QStringList ToolPackageInstaller::keys()
{
    return {QStringLiteral("luacheck"), QStringLiteral("lua-language-server")};
}

ToolPackageInstaller::Package ToolPackageInstaller::packageFor(const QString &key, const Platform &platform)
{
    Package package;
    const Asset *assets = nullptr;
    size_t count = 0;
    if (key == QLatin1String("luacheck")) {
        assets = kLuacheckAssets;
        count = std::size(kLuacheckAssets);
    } else if (key == QLatin1String("lua-language-server")) {
        assets = kLanguageServerAssets;
        count = std::size(kLanguageServerAssets);
    } else {
        return package;
    }

    for (size_t i = 0; i < count; ++i) {
        const Asset &asset = assets[i];
        if (platform.os != QLatin1String(asset.os) || platform.architecture != QLatin1String(asset.architecture)) {
            continue;
        }
        package.key = key;
        package.version = QString::fromLatin1(asset.version);
        package.bytes = asset.bytes;
        package.sha256 = QByteArray(asset.sha256);
        package.archive = asset.archive;
        package.executable = QString::fromLatin1(asset.executable);
        package.url = key == QLatin1String("luacheck")
            ? QStringLiteral("%1%2/%3").arg(QString::fromLatin1(kLuacheckBase), QString::fromLatin1(kLuacheckTag),
                                           QString::fromLatin1(asset.file))
            : languageServerUrl(asset);
        return package;
    }
    return package;
}

QString ToolPackageInstaller::managedRoot()
{
    const QString data = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (data.isEmpty()) {
        return {};
    }
    return QDir(data).filePath(QStringLiteral("tools"));
}

QString ToolPackageInstaller::installDirectory(const QString &key, const QString &root)
{
    if (root.isEmpty() || key.isEmpty()) {
        return {};
    }
    return QDir(root).filePath(key);
}

QString ToolPackageInstaller::executablePath(const Package &package, const QString &root)
{
    const QString directory = installDirectory(package.key, root);
    if (directory.isEmpty() || package.executable.isEmpty()) {
        return {};
    }
    return QDir(directory).filePath(package.executable);
}

QByteArray ToolPackageInstaller::sha256Hex(const QByteArray &data)
{
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex();
}

bool ToolPackageInstaller::digestMatches(const QByteArray &data, const QByteArray &expectedSha256)
{
    const QByteArray expected = expectedSha256.trimmed().toLower();
    if (expected.isEmpty()) {
        return true;
    }
    return sha256Hex(data) == expected;
}

bool ToolPackageInstaller::entriesStayInside(const QStringList &entries)
{
    for (const QString &raw : entries) {
        QString name = raw.trimmed();
        if (name.isEmpty()) {
            continue;
        }
        name.replace(QLatin1Char('\\'), QLatin1Char('/'));
        if (name.startsWith(QLatin1Char('/'))) {
            return false;
        }
        // "C:/..." is absolute too.
        if (name.size() > 1 && name.at(1) == QLatin1Char(':')) {
            return false;
        }
        if (name.split(QLatin1Char('/')).contains(QStringLiteral(".."))) {
            return false;
        }
    }
    return true;
}

bool ToolPackageInstaller::extractArchive(const QString &archive, const QString &destination, QString *error)
{
    const QString tar = tarProgram();
    if (tar.isEmpty()) {
        if (error) {
            *error = i18n("No tar program was found to unpack the download.");
        }
        return false;
    }
    if (!QDir().mkpath(destination)) {
        if (error) {
            *error = i18n("Could not create %1.", destination);
        }
        return false;
    }
    // List first: an archive that names a parent hop or an absolute path is refused
    // before anything is written.
    QProcess listing;
    listing.setStandardInputFile(QProcess::nullDevice());
    listing.start(tar, {QStringLiteral("-tf"), archive});
    if (!listing.waitForStarted() || !listing.waitForFinished(120000) || listing.exitStatus() != QProcess::NormalExit
        || listing.exitCode() != 0) {
        if (error) {
            *error = i18n("The download could not be read as an archive.");
        }
        return false;
    }
    const QStringList entries =
        QString::fromLocal8Bit(listing.readAllStandardOutput()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    if (!entriesStayInside(entries)) {
        if (error) {
            *error = i18n("The download contains paths outside its own folder and was not unpacked.");
        }
        return false;
    }

    QProcess process;
    process.setStandardInputFile(QProcess::nullDevice());
    process.start(tar, {QStringLiteral("-xf"), archive, QStringLiteral("-C"), destination});
    if (!process.waitForStarted() || !process.waitForFinished(120000) || process.exitStatus() != QProcess::NormalExit
        || process.exitCode() != 0) {
        if (error) {
            *error = i18n("The download could not be unpacked.");
        }
        return false;
    }
    return true;
}

ToolPackageInstaller::ToolPackageInstaller(Fetcher fetcher)
    : m_fetcher(std::move(fetcher))
{
}

ToolPackageInstaller::Result ToolPackageInstaller::install(const Package &package, const QString &root,
                                                           const Progress &progress) const
{
    Result result;
    if (package.url.isEmpty() || package.key.isEmpty()) {
        result.message = i18n("There is no download for this system.");
        return result;
    }
    const QString directory = installDirectory(package.key, root);
    if (directory.isEmpty() || !QDir().mkpath(directory)) {
        result.message = i18n("Could not create the folder %1.", directory);
        return result;
    }
    // A second install must not keep files from the first one.
    QDir(directory).removeRecursively();
    if (!QDir().mkpath(directory)) {
        result.message = i18n("Could not create the folder %1.", directory);
        return result;
    }

    QString error;
    const Fetcher &fetch = m_fetcher ? m_fetcher : Fetcher(&networkFetcher);
    const QByteArray payload = fetch(QUrl(package.url), progress, &error);
    if (payload.isEmpty()) {
        result.message = error.isEmpty() ? i18n("The download was empty.") : error;
        return result;
    }
    if (payload.size() > maximumDownload) {
        result.message = i18n("The download is unexpectedly large and was not installed.");
        return result;
    }

    QString warning;
    if (!digestMatches(payload, package.sha256)) {
        warning = i18n("The downloaded file does not match the expected checksum. It was installed anyway.");
    }

    if (package.archive) {
        QTemporaryFile archive(QDir(root).filePath(QStringLiteral("download-XXXXXX")));
        if (!archive.open()) {
            result.message = i18n("Could not write the download to disk.");
            return result;
        }
        archive.write(payload);
        archive.flush();
        if (!extractArchive(archive.fileName(), directory, &error)) {
            result.message = error;
            return result;
        }
    } else {
        const QString target = executablePath(package, root);
        if (!QDir().mkpath(QFileInfo(target).absolutePath())) {
            result.message = i18n("Could not create the folder %1.", QFileInfo(target).absolutePath());
            return result;
        }
        QFile file(target);
        if (!file.open(QIODevice::WriteOnly) || file.write(payload) != payload.size()) {
            result.message = i18n("Could not write %1.", target);
            return result;
        }
        file.close();
        file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner
                            | QFileDevice::ReadGroup | QFileDevice::ExeGroup | QFileDevice::ReadOther
                            | QFileDevice::ExeOther);
    }

    const QString executable = executablePath(package, root);
    if (!QFileInfo(executable).isFile()) {
        result.message = i18n("The download did not contain %1.", package.executable);
        return result;
    }
    result.installed = true;
    result.message = warning;
    return result;
}
