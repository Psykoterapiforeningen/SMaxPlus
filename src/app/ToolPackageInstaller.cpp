#include "ToolPackageInstaller.h"

#include <KLocalizedString>

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QTimer>
#include <QUuid>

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

constexpr int kStartTimeoutMs = 5000;
constexpr int kKillTimeoutMs = 1000;
constexpr int kNetworkTimeoutMs = 30000;
constexpr int kArchiveTimeoutMs = 120000;

QString languageServerUrl(const Asset &asset)
{
    return QStringLiteral("https://github.com/LuaLS/lua-language-server/releases/download/%1/lua-language-server-%1-%2")
        .arg(QString::fromLatin1(asset.version), QString::fromLatin1(asset.file));
}

// A blocking GET that keeps the event loop running, so the window still paints
// while the download arrives.
QByteArray networkFetcher(const QUrl &url, const ToolPackageInstaller::Progress &progress,
                          QString *error, const ToolPackageInstaller::Cancel &cancel)
{
    QNetworkAccessManager manager;
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(kNetworkTimeoutMs);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("SMaxPlus/" SMAXPLUS_VERSION).toUtf8());
    QNetworkReply *reply = manager.get(request);

    QEventLoop loop;
    bool tooLarge = false;
    bool canceled = false;
    bool finished = false;
    QTimer cancelTimer;
    cancelTimer.setInterval(50);
    QObject::connect(&cancelTimer, &QTimer::timeout, &loop, [&]() {
        if (!finished && cancel && cancel()) {
            canceled = true;
            reply->abort();
        }
    });
    QObject::connect(reply, &QNetworkReply::finished, &loop, [&]() {
        finished = true;
        loop.quit();
    });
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
    cancelTimer.start();
    if (cancel && cancel()) {
        canceled = true;
        reply->abort();
    }
    if (!finished) {
        loop.exec();
    }
    cancelTimer.stop();

    const QNetworkReply::NetworkError replyError = reply->error();
    const QString replyErrorString = reply->errorString();
    const QByteArray data = reply->readAll();
    reply->deleteLater();

    if (canceled) {
        if (error) {
            *error = i18n("The download was canceled.");
        }
        return {};
    }
    if (tooLarge) {
        if (error) {
            *error = i18n("The download from %1 is unexpectedly large and was stopped.", url.host());
        }
        return {};
    }
    if (!finished) {
        if (error) {
            *error = i18n("The download was interrupted.");
        }
        return {};
    }
    if (replyError != QNetworkReply::NoError) {
        if (error) {
            if (replyError == QNetworkReply::OperationCanceledError) {
                *error = i18n("The download timed out or was interrupted.");
            } else {
                *error = replyErrorString;
            }
        }
        return {};
    }
    return data;
}

QString tarProgram()
{
#ifdef Q_OS_WIN
    // Prefer the bsdtar shipped with Windows: it handles both tar.gz and zip
    // archives and Windows paths. MSYS2/Git GNU tar cannot read zip files.
    for (const char *variable : {"SystemRoot", "WINDIR"}) {
        const QString root = qEnvironmentVariable(variable);
        if (root.isEmpty()) {
            continue;
        }
        const QString candidate = QDir(root).filePath(QStringLiteral("System32/tar.exe"));
        if (QFileInfo(candidate).isFile()) {
            return candidate;
        }
    }
#endif
    const QString fromPath = QStandardPaths::findExecutable(QStringLiteral("tar"));
    if (!fromPath.isEmpty()) {
        return fromPath;
    }
    // Windows has carried tar since Windows 10, but not on PATH everywhere.
    for (const QString &candidate : {QStringLiteral("/usr/bin/tar"), QStringLiteral("/bin/tar"),
                                     QStringLiteral("C:/Windows/System32/tar.exe")}) {
        if (QFileInfo(candidate).isFile()) {
            return candidate;
        }
    }
    return {};
}

QProcessEnvironment canonicalLocaleEnvironment()
{
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
    environment.insert(QStringLiteral("LANG"), QStringLiteral("C"));
    return environment;
}

bool waitForProcess(QProcess &process, int timeoutMs, const ToolPackageInstaller::Cancel &cancel,
                    QString *error, const QString &cancelMessage, const QString &timeoutMessage)
{
    QElapsedTimer timer;
    timer.start();
    while (process.state() != QProcess::NotRunning) {
        if (cancel && cancel()) {
            process.kill();
            process.waitForFinished(kKillTimeoutMs);
            if (error) {
                *error = cancelMessage;
            }
            return false;
        }
        const int remaining = timeoutMs - static_cast<int>(timer.elapsed());
        if (remaining <= 0) {
            process.kill();
            process.waitForFinished(kKillTimeoutMs);
            if (error) {
                *error = timeoutMessage;
            }
            return false;
        }
        process.waitForFinished(qMin(remaining, 100));
    }
    return true;
}

QString resolvedPathForContainment(const QString &path)
{
    if (path.isEmpty()) {
        return {};
    }
    const QFileInfo info(path);
    QString resolved = info.canonicalFilePath();
    if (resolved.isEmpty()) {
        QString absolute = QDir::cleanPath(info.absoluteFilePath());
        QStringList suffix;
        QString candidate = absolute;
        while (!candidate.isEmpty() && !QFileInfo::exists(candidate)) {
            const QFileInfo candidateInfo(candidate);
            const QString name = candidateInfo.fileName();
            if (name.isEmpty()) {
                break;
            }
            suffix.prepend(name);
            const QString parent = candidateInfo.absolutePath();
            if (parent == candidate) {
                break;
            }
            candidate = parent;
        }
        const QFileInfo baseInfo(candidate);
        const QString baseCanonical = baseInfo.canonicalFilePath();
        resolved = baseCanonical.isEmpty() ? candidate : baseCanonical;
        for (const QString &part : suffix) {
            resolved = QDir(resolved).filePath(part);
        }
        resolved = QDir::cleanPath(resolved);
    }
#ifdef Q_OS_WIN
    resolved = resolved.toLower();
#endif
    return resolved;
}

bool pathStaysInside(const QString &root, const QString &path)
{
    const QString rootClean = resolvedPathForContainment(root);
    const QString pathClean = resolvedPathForContainment(path);
    if (rootClean.isEmpty() || pathClean.isEmpty()) {
        return false;
    }
    const QString prefix = rootClean.endsWith(QLatin1Char('/')) ? rootClean : rootClean + QLatin1Char('/');
#ifdef Q_OS_WIN
    return pathClean.startsWith(prefix, Qt::CaseInsensitive);
#else
    return pathClean.startsWith(prefix, Qt::CaseSensitive);
#endif
}

bool parseVerboseDate(const QStringList &tokens, int index)
{
    if (index < 0 || index >= tokens.size()) {
        return false;
    }
    static const QRegularExpression isoDate(QStringLiteral("^\\d{4}-\\d{2}-\\d{2}$"));
    static const QRegularExpression timeToken(QStringLiteral("^\\d{1,2}:\\d{2}(?::\\d{2})?(?:\\.\\d+)?$"));
    static const QRegularExpression yearToken(QStringLiteral("^\\d{4}$"));
    static const QRegularExpression digit(QStringLiteral("\\d"));
    static const QRegularExpression cjkMonthToken(QStringLiteral("^(?:[1-9]|1[0-2])[\u6708\uC6D4]$"));

    const QString &first = tokens.at(index);
    if (isoDate.match(first).hasMatch()) {
        return index + 1 < tokens.size() && timeToken.match(tokens.at(index + 1)).hasMatch();
    }
    // Traditional month-day-time/year, with the month name in the user's
    // locale (Windows tar.exe ignores LC_ALL for month names), including CJK
    // numeric month tokens such as "1月" or "1월".
    if (index + 2 >= tokens.size()) {
        return false;
    }
    if (first.isEmpty() || (first.contains(digit) && !cjkMonthToken.match(first).hasMatch())) {
        return false;
    }
    bool dayOk = false;
    const int day = tokens.at(index + 1).toInt(&dayOk);
    if (!dayOk || day < 1 || day > 31) {
        return false;
    }
    const QString &third = tokens.at(index + 2);
    return timeToken.match(third).hasMatch() || yearToken.match(third).hasMatch();
}

bool isDecimalToken(const QString &token)
{
    if (token.isEmpty()) {
        return false;
    }
    for (const QChar ch : token) {
        if (!ch.isDigit()) {
            return false;
        }
    }
    return true;
}

bool isSafePackageKey(const QString &key)
{
    if (key.isEmpty() || key == QLatin1String(".") || key == QLatin1String("..")) {
        return false;
    }
    if (key.endsWith(QLatin1Char('.')) || key.endsWith(QLatin1Char(' '))) {
        return false;
    }
    static const QRegularExpression safeKey(QStringLiteral("^[A-Za-z0-9._-]+$"));
    return safeKey.match(key).hasMatch();
}

} // namespace

ToolPackageInstaller::Platform ToolPackageInstaller::currentPlatform()
{
    Platform platform;
#if defined(Q_OS_WIN)
    platform.os = QStringLiteral("windows");
#elif defined(Q_OS_MACOS)
    platform.os = QStringLiteral("macos");
#elif defined(Q_OS_LINUX)
    platform.os = QStringLiteral("linux");
#endif
    const QString architecture = QSysInfo::currentCpuArchitecture().toLower();
    if (architecture == QLatin1String("arm64") || architecture == QLatin1String("aarch64")) {
        platform.architecture = QStringLiteral("arm64");
    } else if (architecture == QLatin1String("i386") || architecture == QLatin1String("i686")
               || architecture == QLatin1String("x86")) {
        platform.architecture = QStringLiteral("x86");
    } else if (architecture == QLatin1String("x86_64") || architecture == QLatin1String("amd64")
               || architecture == QLatin1String("x64")) {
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
    if (platform.os.isEmpty() || platform.architecture.isEmpty()) {
        return package;
    }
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
    if (root.isEmpty() || !isSafePackageKey(key)) {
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
        return false;
    }
    return sha256Hex(data) == expected;
}

bool ToolPackageInstaller::entriesStayInside(const QStringList &entries)
{
    for (const QString &raw : entries) {
        if (raw.isEmpty()) {
            continue;
        }
        if (raw.contains(QChar('\0')) || raw.contains(QLatin1Char('\r'))
            || raw.contains(QLatin1Char('\n'))) {
            return false;
        }
        // Backslashes are either a Windows separator in a non-portable archive
        // or a GNU tar escape sequence; neither is accepted in a member path.
        if (raw.contains(QLatin1Char('\\'))) {
            return false;
        }
        QString name = raw;
        while (name.startsWith(QStringLiteral("./"))) {
            name.remove(0, 2);
        }
        if (name == QLatin1String(".")) {
            continue;
        }
        if (name.startsWith(QLatin1Char('/')) || name.contains(QLatin1Char(':'))) {
            return false;
        }
        const QStringList parts = name.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        for (const QString &part : parts) {
            if (part == QLatin1String(".")) {
                continue;
            }
            if (part == QLatin1String("..")) {
                return false;
            }
            // Windows strips trailing dots and spaces, which would let two
            // different archive names collide with a sensitive file.
            if (part.endsWith(QLatin1Char('.')) || part.endsWith(QLatin1Char(' '))) {
                return false;
            }
            if (part.isEmpty()) {
                return false;
            }
        }
    }
    return true;
}

bool ToolPackageInstaller::parseVerboseListing(const QByteArray &listing, qint64 *totalBytes,
                                              int *entryCount, QString *error)
{
    qint64 total = 0;
    int count = 0;
    const QStringList lines = QString::fromLocal8Bit(listing).split(QLatin1Char('\n'));
    static const QRegularExpression whitespace(QStringLiteral("\\s+"));

    auto fail = [error](const QString &message) {
        if (error) {
            *error = message;
        }
        return false;
    };

    for (QString line : lines) {
        if (line.endsWith(QLatin1Char('\r'))) {
            line.chop(1);
        }
        if (line.trimmed().isEmpty()) {
            continue;
        }
        const QChar type = line.at(0);
        if (type != QLatin1Char('-') && type != QLatin1Char('d')) {
            return fail(i18n("The download contains a link or special file and was not unpacked."));
        }
        const QStringList tokens = line.split(whitespace, Qt::SkipEmptyParts);
        if (tokens.size() < 5) {
            return fail(i18n("The download could not be read as an archive."));
        }

        // Known verbose layouts:
        //   GNU:  <perm> <owner/group> <size> <date> <time> <name...>
        //   BSD:  <perm> <nlink> <owner> <group> <size> <date> <name...>
        // Parsing at fixed offsets avoids mistaking a month-like owner or group
        // name for the date, and accepts localized month names.
        auto sizeAt = [&](int sizeIndex, int dateIndex, qint64 *size) {
            if (sizeIndex < 0 || dateIndex < 0 || sizeIndex >= tokens.size()
                || dateIndex >= tokens.size()) {
                return false;
            }
            bool ok = false;
            const qint64 parsed = tokens.at(sizeIndex).toLongLong(&ok);
            if (!ok || parsed < 0 || !parseVerboseDate(tokens, dateIndex)) {
                return false;
            }
            *size = parsed;
            return true;
        };

        qint64 size = -1;
        bool parsed = false;
        if (tokens.size() > 1 && isDecimalToken(tokens.at(1)) && sizeAt(4, 5, &size)) {
            parsed = true;
        } else if (sizeAt(2, 3, &size)) {
            parsed = true;
        }
        if (!parsed) {
            return fail(i18n("The download could not be read as an archive."));
        }
        if (++count > maximumArchiveEntries) {
            return fail(i18n("The archive contains too many files and was not unpacked."));
        }
        if (size > maximumArchiveBytes - total) {
            return fail(i18n("The archive would unpack to an unexpectedly large size and was not unpacked."));
        }
        total += size;
    }

    if (totalBytes) {
        *totalBytes = total;
    }
    if (entryCount) {
        *entryCount = count;
    }
    if (error) {
        error->clear();
    }
    return true;
}

bool ToolPackageInstaller::extractArchive(const QString &archive, const QString &destination,
                                          QString *error, const Cancel &cancel)
{
    if (error) {
        error->clear();
    }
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
    const QProcessEnvironment environment = canonicalLocaleEnvironment();

    // Inspect the verbose listing first: it carries the entry types, sizes, and
    // link targets that a plain name listing hides.
    QProcess verboseListing;
    verboseListing.setStandardInputFile(QProcess::nullDevice());
    verboseListing.setProcessEnvironment(environment);
    verboseListing.start(tar, {QStringLiteral("-tvf"), archive});
    if (!verboseListing.waitForStarted(kStartTimeoutMs)
        || !waitForProcess(verboseListing, kArchiveTimeoutMs, cancel, error,
                           i18n("The download was canceled."),
                           i18n("The archive could not be read in time."))
        || verboseListing.exitStatus() != QProcess::NormalExit || verboseListing.exitCode() != 0) {
        if (error && error->isEmpty()) {
            *error = i18n("The download could not be read as an archive.");
        }
        return false;
    }
    const QByteArray verboseOutput = verboseListing.readAllStandardOutput();
    qint64 totalBytes = 0;
    int verboseCount = 0;
    QString parseError;
    if (!parseVerboseListing(verboseOutput, &totalBytes, &verboseCount, &parseError)) {
        if (error) {
            *error = parseError;
        }
        return false;
    }

    // Separate plain name listing: entriesStayInside() checks absolute paths,
    // parent hops, drive letters, and Windows aliases.
    QProcess namesListing;
    namesListing.setStandardInputFile(QProcess::nullDevice());
    namesListing.setProcessEnvironment(environment);
    namesListing.start(tar, {QStringLiteral("-tf"), archive});
    if (!namesListing.waitForStarted(kStartTimeoutMs)
        || !waitForProcess(namesListing, kArchiveTimeoutMs, cancel, error,
                           i18n("The download was canceled."),
                           i18n("The archive could not be read in time."))
        || namesListing.exitStatus() != QProcess::NormalExit || namesListing.exitCode() != 0) {
        if (error && error->isEmpty()) {
            *error = i18n("The download could not be read as an archive.");
        }
        return false;
    }
    QStringList entries =
        QString::fromLocal8Bit(namesListing.readAllStandardOutput()).split(QLatin1Char('\n'));
    for (QString &entry : entries) {
        if (entry.endsWith(QLatin1Char('\r'))) {
            entry.chop(1);
        }
    }
    if (!entries.isEmpty() && entries.last().isEmpty()) {
        entries.removeLast();
    }
    if (entries.size() != verboseCount || !entriesStayInside(entries)) {
        if (error) {
            *error = i18n("The download contains paths outside its own folder and was not unpacked.");
        }
        return false;
    }

    QProcess process;
    process.setStandardInputFile(QProcess::nullDevice());
    process.setProcessEnvironment(environment);
    process.start(tar, {QStringLiteral("-xf"), archive, QStringLiteral("-C"), destination});
    if (!process.waitForStarted(kStartTimeoutMs)
        || !waitForProcess(process, kArchiveTimeoutMs, cancel, error,
                           i18n("The download was canceled."),
                           i18n("The archive could not be unpacked in time."))
        || process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        if (error && error->isEmpty()) {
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
                                                           const Progress &progress,
                                                           const Cancel &cancel) const
{
    Result result;
    if (package.url.isEmpty() || package.key.isEmpty()) {
        result.message = i18n("There is no download for this system.");
        return result;
    }
    if (!isSafePackageKey(package.key)) {
        result.message = i18n("The download names an unsafe package key.");
        return result;
    }
    if (root.isEmpty()) {
        result.message = i18n("The download folder is not available.");
        return result;
    }
    if (package.executable.isEmpty() || !entriesStayInside({package.executable})) {
        result.message = i18n("The download names an unsafe executable path.");
        return result;
    }
    if (package.sha256.trimmed().isEmpty()) {
        result.message = i18n("The download has no pinned checksum and was not installed.");
        return result;
    }
    if (!QDir().mkpath(root)) {
        result.message = i18n("Could not create the folder %1.", root);
        return result;
    }

    QString error;
    QByteArray payload;
    if (m_fetcher) {
        payload = m_fetcher(QUrl(package.url), progress, &error);
    } else {
        payload = networkFetcher(QUrl(package.url), progress, &error, cancel);
    }
    if (cancel && cancel()) {
        result.message = i18n("The download was canceled.");
        return result;
    }
    if (payload.isEmpty()) {
        result.message = error.isEmpty() ? i18n("The download was empty.") : error;
        return result;
    }
    if (payload.size() > maximumDownload) {
        result.message = i18n("The download is unexpectedly large and was not installed.");
        return result;
    }
    if (!digestMatches(payload, package.sha256)) {
        result.message = i18n("The downloaded file does not match the expected checksum and was not installed.");
        return result;
    }

    QTemporaryDir staging(QDir(root).filePath(QStringLiteral(".staging-XXXXXX")));
    if (!staging.isValid()) {
        result.message = i18n("Could not create a staging folder in %1.", root);
        return result;
    }
    const QString stageRoot = staging.path();
    const QString stageDirectory = installDirectory(package.key, stageRoot);
    if (stageDirectory.isEmpty() || !QDir().mkpath(stageDirectory)) {
        result.message = i18n("Could not create the folder %1.", stageDirectory);
        return result;
    }

    if (package.archive) {
        QTemporaryFile archive(QDir(stageRoot).filePath(QStringLiteral("download-XXXXXX")));
        if (!archive.open()) {
            result.message = i18n("Could not write the download to disk.");
            return result;
        }
        if (archive.write(payload) != payload.size() || !archive.flush()) {
            result.message = i18n("Could not write the download to disk.");
            return result;
        }
        // Windows refuses to let tar open a file that is still held by Qt.
        archive.close();
        if (!extractArchive(archive.fileName(), stageDirectory, &error, cancel)) {
            result.message = error;
            return result;
        }
    } else {
        const QString target = executablePath(package, stageRoot);
        if (!QDir().mkpath(QFileInfo(target).absolutePath())) {
            result.message = i18n("Could not create the folder %1.", QFileInfo(target).absolutePath());
            return result;
        }
        QSaveFile file(target);
        if (!file.open(QIODevice::WriteOnly) || file.write(payload) != payload.size()) {
            result.message = i18n("Could not write %1.", target);
            return result;
        }
        if (!file.commit()) {
            result.message = i18n("Could not write %1.", target);
            return result;
        }
#ifndef Q_OS_WIN
        QFile permissionFile(target);
        if (!permissionFile.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                           | QFileDevice::ExeOwner)) {
            result.message = i18n("Could not make %1 executable.", target);
            return result;
        }
#endif
    }

    const QString stagedExecutable = executablePath(package, stageRoot);
    const QFileInfo stagedInfo(stagedExecutable);
    if (stagedExecutable.isEmpty() || !pathStaysInside(stageDirectory, stagedExecutable)
        || !stagedInfo.isFile() || stagedInfo.isSymLink()) {
        result.message = i18n("The download did not contain %1.", package.executable);
        return result;
    }

    // Swap the verified staging folder into place only after everything above
    // succeeded, so a failed download never destroys a working installation.
    const QString finalDirectory = installDirectory(package.key, root);
    const QString backup = QDir(root).filePath(
        QStringLiteral(".%1-old-%2").arg(package.key, QUuid::createUuid().toString(QUuid::WithoutBraces)));
    const bool existed = QFileInfo::exists(finalDirectory);
    if (existed && !QDir().rename(finalDirectory, backup)) {
        result.message = i18n("Could not replace the existing %1 folder.", package.key);
        return result;
    }
    if (!QDir().rename(stageDirectory, finalDirectory)) {
        if (existed) {
            QDir().rename(backup, finalDirectory);
        }
        result.message = i18n("Could not place the installed %1 folder.", package.key);
        return result;
    }
    if (existed) {
        QDir(backup).removeRecursively();
    }
    result.installed = true;
    result.message.clear();
    return result;
}
