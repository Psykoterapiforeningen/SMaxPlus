#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <functional>

// Installs one helper tool below the SMaxPlus data directory when the system
// package manager has no package for it.
//
// Only two of them have a portable download: luacheck ships a single
// executable, and lua-language-server ships an archive with its runtime next to
// the executable. Maxima and Gnuplot stay manual, because they are installers
// rather than portable files.
//
// Every asset is pinned by version, byte count and SHA-256, so a different build
// of the same version is still recognizable. A missing or mismatched digest is a
// hard failure: nothing is written, extracted, or executed in that case.
//
// Downloads and extraction happen in a staging sibling directory and only replace
// an existing installation after verification and unpacking succeed.
//
// Nothing here decides whether a download is wanted. The caller asks the user
// first and passes the progress callback on.
class ToolPackageInstaller
{
public:
    struct Package {
        QString key; // "luacheck", "lua-language-server"
        QString version; // "1.2.0"
        QString url;
        QByteArray sha256; // lowercase hex, pinned
        qint64 bytes = 0; // pinned size, shown before a download
        bool archive = false; // true when the payload has to be unpacked
        QString executable; // executable path relative to the install directory
    };

    struct Platform {
        QString os; // "linux", "windows", "macos"
        QString architecture; // "x86_64", "arm64", "x86"
    };

    // How much of a download has arrived.
    using Progress = std::function<void(qint64 received, qint64 total)>;
    // Fetches a URL. Tests inject one that returns a local fixture.
    using Fetcher = std::function<QByteArray(const QUrl &url, const Progress &progress, QString *error)>;
    // Returns true when the user asked to stop the operation.
    using Cancel = std::function<bool()>;

    struct Result {
        bool installed = false;
        // Why it stopped, or the warning to show after a successful install.
        QString message;
    };

    static Platform currentPlatform();
    // The pinned package for a tool key on a platform, or an empty package when
    // no asset for it exists.
    static Package packageFor(const QString &key, const Platform &platform = currentPlatform());
    // Keys that have a package on at least one platform.
    static QStringList keys();

    // <AppLocalDataLocation>/tools, the dedicated folder inside the share
    // directory that a manual install goes into.
    static QString managedRoot();
    static QString installDirectory(const QString &key, const QString &root);
    static QString executablePath(const Package &package, const QString &root);

    static QByteArray sha256Hex(const QByteArray &data);
    // An empty expected digest never matches: verification must not fail open.
    static bool digestMatches(const QByteArray &data, const QByteArray &expectedSha256);

    // False when a member name is absolute, climbs out of the destination, or
    // uses Windows aliases such as trailing dots/spaces or alternate streams.
    static bool entriesStayInside(const QStringList &entries);

    // Validates the verbose ("tar -tvf") listing: only regular files and
    // directories are accepted, and total uncompressed size and entry count are
    // bounded. Returns false for links, special files, oversized totals, or an
    // unparseable listing.
    static bool parseVerboseListing(const QByteArray &listing, qint64 *totalBytes = nullptr,
                                    int *entryCount = nullptr, QString *error = nullptr);

    // Unpacks a .tar.gz or a .zip through the platform tar. Empty on success.
    static bool extractArchive(const QString &archive, const QString &destination, QString *error,
                               const Cancel &cancel = {});

    // Anything larger is refused before it is unpacked.
    static constexpr qint64 maximumDownload = 64 * 1024 * 1024;
    // Caps for the unpacked archive, to stop decompression bombs.
    static constexpr qint64 maximumArchiveBytes = 256 * 1024 * 1024;
    static constexpr int maximumArchiveEntries = 10000;

    // An empty fetcher means the real network.
    explicit ToolPackageInstaller(Fetcher fetcher = {});

    Result install(const Package &package, const QString &root, const Progress &progress = {},
                   const Cancel &cancel = {}) const;

private:
    Fetcher m_fetcher;
};
