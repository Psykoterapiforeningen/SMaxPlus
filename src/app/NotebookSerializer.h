#pragma once

#include "CellModel.h"

#include <QByteArray>
#include <QString>
#include <QVector>

struct SerializedNotebook {
    QString title;
    QString latexPreamble;
    NotebookExportOptions exportOptions;
    QVector<NotebookCell> cells;
    NotebookPages pages;
};

class NotebookSerializer
{
public:
    static QByteArray toJson(const QString &title,
                             const QVector<NotebookCell> &cells,
                             const QString &latexPreamble = QString(),
                             const NotebookExportOptions &exportOptions = {},
                             const NotebookPages &pages = {});
    static bool fromJson(const QByteArray &data, SerializedNotebook *out, QString *errorOut = nullptr);

    // With a non-empty fileHash, check the original immediately before commit.
    // On success return the SHA-256 of the bytes actually written in fileHash.
    static bool saveToFile(const QString &filePath,
                           const QString &title,
                           const QVector<NotebookCell> &cells,
                           QString *errorOut = nullptr,
                           const QString &latexPreamble = QString(),
                           const NotebookExportOptions &exportOptions = {},
                           QByteArray *fileHash = nullptr,
                           const NotebookPages &pages = {});

    static bool saveRecovery(const QString &path, const SerializedNotebook &notebook,
                             const QString &source, QString *errorOut);
    static QVariantMap recoveryPreview(const QString &path);

    static bool loadFromFile(const QString &filePath,
                             SerializedNotebook *out,
                             QString *errorOut = nullptr,
                             QByteArray *fileHash = nullptr);
};
