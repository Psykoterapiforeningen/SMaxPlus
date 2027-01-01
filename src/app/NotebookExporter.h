#pragma once

#include "CellModel.h"

#include <QHash>
#include <QImage>
#include <QString>
#include <QVector>

struct ExportAssetRef {
    QString path;            // Relative path for TeX \includegraphics, or absolute file path for PDF <img>
    qreal logicalWidth = 0.0; // Logical width (pt for TeX, px for PDF); 0 = use default layout sizing
    qreal logicalHeight = 0.0;
};

struct NotebookExportAssets {
    QHash<int, ExportAssetRef> mathGraphics;
    QHash<int, ExportAssetRef> latexGraphics;
    QHash<int, ExportAssetRef> plotGraphics;
    QHash<int, ExportAssetRef> capturedPlotGraphics;
    QHash<int, ExportAssetRef> imageGraphics;
};

struct ExportPage {
    QString title;
    QVector<NotebookCell> cells;
};

class NotebookExporter
{
public:
    static bool isCapturedPlotArtifactOutput(const NotebookCell &cell);
    static int countUnevaluatedMathCells(const QVector<NotebookCell> &cells);
    static int countUnevaluatedMathCells(const QVector<ExportPage> &pages);
    static int countUnevaluatedLuaCells(const QVector<NotebookCell> &cells);
    static int countUnevaluatedLuaCells(const QVector<ExportPage> &pages);
    static QString latexAssetDirName(const QString &filePath);
    static QString escapeLatexUrl(const QString &url);
    static QString markdownToLatex(const QString &markdown, bool numberedHeadings = true);
    static QImage rasterizeSvgBounded(const QByteArray &svgBytes, const QSizeF &targetSize, qreal scale = 1.0);
    static bool isOnGuiThread();

    static QString toMarkdown(const QString &title,
                              const QVector<NotebookCell> &cells,
                              const NotebookExportOptions &options = {},
                              const NotebookExportAssets &assets = {});
    static QString toLatex(const QString &title,
                           const QVector<NotebookCell> &cells,
                           const QString &latexPreamble = QString(),
                           const NotebookExportOptions &options = {},
                           const NotebookExportAssets &assets = {});
    static QString toMaximaScript(const QString &title, const QVector<NotebookCell> &cells);
    // Threading contract: buildPdfHtml() uses QTextDocument and exportPdf() uses
    // QPdfWriter, QTextDocument, QPainter::drawText, and QFontDatabase. Both
    // must be called on the GUI thread.
    static QString buildPdfHtml(const QString &title,
                                const QVector<NotebookCell> &cells,
                                const NotebookExportOptions &options = {},
                                const NotebookExportAssets &assets = {});

    static bool exportMarkdown(const QString &filePath,
                               const QString &title,
                               const QVector<NotebookCell> &cells,
                               QString *errorOut = nullptr,
                               const NotebookExportOptions &options = {},
                               const NotebookExportAssets *preRenderedAssets = nullptr);

    static bool exportLatex(const QString &filePath,
                            const QString &title,
                            const QVector<NotebookCell> &cells,
                            QString *errorOut = nullptr,
                            const QString &latexPreamble = QString(),
                            const NotebookExportOptions &options = {},
                            const NotebookExportAssets *preRenderedAssets = nullptr);

    static bool exportMaximaScript(const QString &filePath,
                                   const QString &title,
                                   const QVector<NotebookCell> &cells,
                                   QString *errorOut = nullptr);

    // GUI-thread only (uses QPdfWriter, QTextDocument, QPainter::drawText, QFontDatabase).
    static bool exportPdf(const QString &filePath,
                          const QString &title,
                          const QVector<NotebookCell> &cells,
                          QString *errorOut = nullptr,
                          const NotebookExportOptions &options = {},
                          const NotebookExportAssets *preRenderedAssets = nullptr);

    // Page-aware overloads. A single page exports exactly like the flat overloads.
    static QString toMarkdown(const QString &title,
                              const QVector<ExportPage> &pages,
                              const NotebookExportOptions &options = {},
                              const NotebookExportAssets &assets = {});
    static QString toLatex(const QString &title,
                           const QVector<ExportPage> &pages,
                           const QString &latexPreamble = QString(),
                           const NotebookExportOptions &options = {},
                           const NotebookExportAssets &assets = {});
    static QString toMaximaScript(const QString &title, const QVector<ExportPage> &pages);
    // GUI-thread only (uses QTextDocument).
    static QString buildPdfHtml(const QString &title,
                                const QVector<ExportPage> &pages,
                                const NotebookExportOptions &options = {},
                                const NotebookExportAssets &assets = {});
    static bool exportMarkdown(const QString &filePath,
                               const QString &title,
                               const QVector<ExportPage> &pages,
                               QString *errorOut = nullptr,
                               const NotebookExportOptions &options = {},
                               const NotebookExportAssets *preRenderedAssets = nullptr);
    static bool exportLatex(const QString &filePath,
                            const QString &title,
                            const QVector<ExportPage> &pages,
                            QString *errorOut = nullptr,
                            const QString &latexPreamble = QString(),
                            const NotebookExportOptions &options = {},
                            const NotebookExportAssets *preRenderedAssets = nullptr);
    static bool exportMaximaScript(const QString &filePath,
                                   const QString &title,
                                   const QVector<ExportPage> &pages,
                                   QString *errorOut = nullptr);
    // GUI-thread only (uses QPdfWriter, QTextDocument, QPainter::drawText, QFontDatabase).
    static bool exportPdf(const QString &filePath,
                          const QString &title,
                          const QVector<ExportPage> &pages,
                          QString *errorOut = nullptr,
                          const NotebookExportOptions &options = {},
                          const NotebookExportAssets *preRenderedAssets = nullptr);
};
