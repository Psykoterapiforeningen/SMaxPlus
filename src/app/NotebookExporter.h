#pragma once

#include "CellModel.h"

#include <QString>
#include <QVector>

class NotebookExporter
{
public:
    static QString toMarkdown(const QString &title, const QVector<NotebookCell> &cells);
    static QString toLatex(const QString &title,
                           const QVector<NotebookCell> &cells,
                           const QString &latexPreamble = QString());
    static QString toMaximaScript(const QString &title, const QVector<NotebookCell> &cells);

    static bool exportMarkdown(const QString &filePath,
                               const QString &title,
                               const QVector<NotebookCell> &cells,
                               QString *errorOut = nullptr);

    static bool exportLatex(const QString &filePath,
                            const QString &title,
                            const QVector<NotebookCell> &cells,
                            QString *errorOut = nullptr,
                            const QString &latexPreamble = QString());

    static bool exportMaximaScript(const QString &filePath,
                                   const QString &title,
                                   const QVector<NotebookCell> &cells,
                                   QString *errorOut = nullptr);

    static bool exportPdf(const QString &filePath,
                          const QString &title,
                          const QVector<NotebookCell> &cells,
                          QString *errorOut = nullptr);
};
