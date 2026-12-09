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
};

class NotebookSerializer
{
public:
    static QByteArray toJson(const QString &title,
                             const QVector<NotebookCell> &cells,
                             const QString &latexPreamble = QString(),
                             const NotebookExportOptions &exportOptions = {});
    static bool fromJson(const QByteArray &data, SerializedNotebook *out, QString *errorOut = nullptr);

    static bool saveToFile(const QString &filePath,
                           const QString &title,
                           const QVector<NotebookCell> &cells,
                           QString *errorOut = nullptr,
                           const QString &latexPreamble = QString(),
                           const NotebookExportOptions &exportOptions = {});

    static bool loadFromFile(const QString &filePath,
                             SerializedNotebook *out,
                             QString *errorOut = nullptr);
};
