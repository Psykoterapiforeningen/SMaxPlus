#include "app/AppSettings.h"
#include "app/CellModel.h"
#include "app/NotebookDocument.h"

#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

class TestNotebookDocument : public QObject
{
    Q_OBJECT

private:
    static QString writeTempPng(const QTemporaryDir &dir, const QString &name = QStringLiteral("img.png"))
    {
        QImage image(2, 2, QImage::Format_ARGB32);
        image.fill(Qt::red);
        const QString path = dir.filePath(name);
        if (!image.save(path, "PNG")) {
            return {};
        }
        return path;
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
    }

    void init()
    {
        AppSettings settings;
        settings.resetToDefaults();
    }

    void testPlotViewTransformations()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString plotId = doc.addPlotCell();
        const int row = doc.cellModel()->indexOfId(plotId);
        QVERIFY(row >= 0);

        const PlotSpec initial = doc.cellModel()->cellAt(row)->plot;
        doc.zoomPlotCell(row, 0.5);
        const PlotSpec zoomed = doc.cellModel()->cellAt(row)->plot;
        QVERIFY(zoomed.xMax - zoomed.xMin < initial.xMax - initial.xMin);
        QVERIFY(!zoomed.autoX);
        QCOMPARE((zoomed.xMin + zoomed.xMax) / 2.0, (initial.xMin + initial.xMax) / 2.0);
        doc.undo();
        QCOMPARE(doc.cellModel()->cellAt(row)->plot.xMin, initial.xMin);
        QCOMPARE(doc.cellModel()->cellAt(row)->plot.xMax, initial.xMax);

        doc.zoomPlotCell(row, 2.0);
        const PlotSpec wide = doc.cellModel()->cellAt(row)->plot;
        QVERIFY(wide.xMax - wide.xMin > initial.xMax - initial.xMin);
        doc.undo();

        const QString beforeNoop = doc.cellModel()->cellAt(row)->plot.expressions;
        doc.zoomPlotCell(row, 0.0);
        doc.zoomPlotCell(row, -1.0);
        QCOMPARE(doc.cellModel()->cellAt(row)->plot.expressions, beforeNoop);

        // Pan shifts the range by the requested fraction of the span.
        doc.cellModel()->updatePlotField(row, QStringLiteral("autoY"), false);
        const PlotSpec panBase = doc.cellModel()->cellAt(row)->plot;
        doc.panPlotCell(row, 0.25, -0.1);
        const PlotSpec panned = doc.cellModel()->cellAt(row)->plot;
        QCOMPARE(panned.xMin, panBase.xMin + 0.25 * (panBase.xMax - panBase.xMin));
        QCOMPARE(panned.xMax, panBase.xMax + 0.25 * (panBase.xMax - panBase.xMin));
        QCOMPARE(panned.yMin, panBase.yMin - 0.1 * (panBase.yMax - panBase.yMin));
        QCOMPARE(panned.yMax, panBase.yMax - 0.1 * (panBase.yMax - panBase.yMin));
        doc.undo();

        // Parametric mode still zooms/pans the X range (t range is preserved).
        doc.cellModel()->updatePlotField(row, QStringLiteral("mode"), QStringLiteral("parametric"));
        const PlotSpec parametric = doc.cellModel()->cellAt(row)->plot;
        doc.zoomPlotCell(row, 0.5);
        QVERIFY(doc.cellModel()->cellAt(row)->plot.xMax - doc.cellModel()->cellAt(row)->plot.xMin
                < parametric.xMax - parametric.xMin);
        QCOMPARE(doc.cellModel()->cellAt(row)->plot.tMin, parametric.tMin);
        QCOMPARE(doc.cellModel()->cellAt(row)->plot.tMax, parametric.tMax);
        doc.undo();

        // 3D rotation clamps X and wraps Z.
        doc.cellModel()->updatePlotField(row, QStringLiteral("mode"), QStringLiteral("plot3d"));
        doc.cellModel()->updatePlotField(row, QStringLiteral("viewRotX"), 170.0);
        doc.cellModel()->updatePlotField(row, QStringLiteral("viewRotZ"), 10.0);
        doc.rotatePlot3D(row, 30.0, 20.0);
        QCOMPARE(doc.cellModel()->cellAt(row)->plot.viewRotX, 175.0);
        QCOMPARE(doc.cellModel()->cellAt(row)->plot.viewRotZ, 30.0);
        doc.undo();
        doc.rotatePlot3D(row, -200.0, -40.0);
        QCOMPARE(doc.cellModel()->cellAt(row)->plot.viewRotX, 5.0);
        QCOMPARE(doc.cellModel()->cellAt(row)->plot.viewRotZ, 330.0);
        doc.undo();

        // Reset restores defaults and is undoable.
        doc.cellModel()->updatePlotField(row, QStringLiteral("xMin"), -3.0);
        doc.cellModel()->updatePlotField(row, QStringLiteral("viewRotX"), 120.0);
        doc.resetPlotView(row);
        QCOMPARE(doc.cellModel()->cellAt(row)->plot.xMin, -10.0);
        QCOMPARE(doc.cellModel()->cellAt(row)->plot.viewRotX, 60.0);
        doc.undo();
        QCOMPARE(doc.cellModel()->cellAt(row)->plot.xMin, -3.0);

        // Out-of-bounds / non-plot rows are safe no-ops.
        doc.zoomPlotCell(-1, 0.5);
        doc.zoomPlotCell(99, 0.5);
        doc.panPlotCell(-1, 0.1, 0.1);
        doc.resetPlotView(99);
        doc.rotatePlot3D(99, 1.0, 1.0);
        const QString mdId = doc.addMarkdownCell();
        const int mdRow = doc.cellModel()->indexOfId(mdId);
        doc.zoomPlotCell(mdRow, 0.5);
        doc.panPlotCell(mdRow, 0.5, 0.5);
        doc.resetPlotView(mdRow);
        doc.rotatePlot3D(mdRow, 1.0, 1.0);
    }

    void testImageStaticHelpers()
    {
        QCOMPARE(NotebookDocument::detectImageMimeType(QString(), QByteArray("\x89PNG\r\n\x1a\n", 8)),
                 QStringLiteral("image/png"));
        QCOMPARE(NotebookDocument::detectImageMimeType(QString(), QByteArray("\xFF\xD8\xFF", 3)),
                 QStringLiteral("image/jpeg"));
        QCOMPARE(NotebookDocument::detectImageMimeType(QString(), QByteArray("GIF89a")),
                 QStringLiteral("image/gif"));
        QCOMPARE(NotebookDocument::detectImageMimeType(QString(), QByteArray("RIFFxxxxWEBP")),
                 QStringLiteral("image/webp"));
        QCOMPARE(NotebookDocument::detectImageMimeType(QString(), QByteArray("BM")),
                 QStringLiteral("image/bmp"));
        QCOMPARE(NotebookDocument::detectImageMimeType(QString(), QByteArray("<svg xmlns=\"http://www.w3.org/2000/svg\"/>")),
                 QStringLiteral("image/svg+xml"));
        QCOMPARE(NotebookDocument::detectImageMimeType(QString(), QByteArray("<?xml version=\"1.0\"?><svg></svg>")),
                 QStringLiteral("image/svg+xml"));

        QCOMPARE(NotebookDocument::detectImageMimeType(QStringLiteral("a.png")), QStringLiteral("image/png"));
        QCOMPARE(NotebookDocument::detectImageMimeType(QStringLiteral("a.jpg")), QStringLiteral("image/jpeg"));
        QCOMPARE(NotebookDocument::detectImageMimeType(QStringLiteral("a.jpeg")), QStringLiteral("image/jpeg"));
        QCOMPARE(NotebookDocument::detectImageMimeType(QStringLiteral("a.svg")), QStringLiteral("image/svg+xml"));
        QCOMPARE(NotebookDocument::detectImageMimeType(QStringLiteral("a.webp")), QStringLiteral("image/webp"));
        QCOMPARE(NotebookDocument::detectImageMimeType(QStringLiteral("a.gif")), QStringLiteral("image/gif"));
        QCOMPARE(NotebookDocument::detectImageMimeType(QStringLiteral("a.bmp")), QStringLiteral("image/bmp"));
        QVERIFY(NotebookDocument::detectImageMimeType(QStringLiteral("a.xyz"), QByteArray("nonsense")).isEmpty());

        for (const auto &mime : {QStringLiteral("image/png"), QStringLiteral("image/jpeg"),
                                 QStringLiteral("image/svg+xml"), QStringLiteral("image/webp"),
                                 QStringLiteral("image/gif"), QStringLiteral("image/bmp")}) {
            QVERIFY(NotebookDocument::isSupportedImageMimeType(mime));
        }
        QVERIFY(!NotebookDocument::isSupportedImageMimeType(QStringLiteral("application/pdf")));
        QVERIFY(!NotebookDocument::isSupportedImageMimeType(QStringLiteral("text/plain")));
        QVERIFY(!NotebookDocument::isSupportedImageMimeType(QString()));

        QCOMPARE(NotebookDocument::extensionForMimeType(QStringLiteral("image/png")), QStringLiteral("png"));
        QCOMPARE(NotebookDocument::extensionForMimeType(QStringLiteral("image/jpeg")), QStringLiteral("jpg"));
        QCOMPARE(NotebookDocument::extensionForMimeType(QStringLiteral("image/svg+xml")), QStringLiteral("svg"));
        QCOMPARE(NotebookDocument::extensionForMimeType(QStringLiteral("image/webp")), QStringLiteral("webp"));
        QCOMPARE(NotebookDocument::extensionForMimeType(QStringLiteral("image/gif")), QStringLiteral("gif"));
        QCOMPARE(NotebookDocument::extensionForMimeType(QStringLiteral("image/bmp")), QStringLiteral("bmp"));
        QCOMPARE(NotebookDocument::extensionForMimeType(QStringLiteral("application/pdf")), QStringLiteral("png"));

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString notebookPath = dir.filePath(QStringLiteral("book.smax"));
        QCOMPARE(NotebookDocument::resolveImagePath(QStringLiteral("images/a.png"), notebookPath),
                 QDir::cleanPath(dir.filePath(QStringLiteral("images/a.png"))));
        QTemporaryDir externalDir;
        QVERIFY(externalDir.isValid());
        const QString absImgPath = QDir::cleanPath(externalDir.filePath(QStringLiteral("a.png")));
        QCOMPARE(NotebookDocument::resolveImagePath(absImgPath, notebookPath), absImgPath);
        QCOMPARE(NotebookDocument::resolveImagePath(QStringLiteral("a.png"), QString()),
                 QDir::cleanPath(QFileInfo(QStringLiteral("a.png")).absoluteFilePath()));
        QCOMPARE(NotebookDocument::makeStoredImagePath(dir.filePath(QStringLiteral("images/a.png")), notebookPath),
                 QStringLiteral("images/a.png"));
        QCOMPARE(NotebookDocument::makeStoredImagePath(absImgPath, QString()), absImgPath);
    }

    void testImageCellErrorsClipboardAndRefresh()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString id = doc.addImageCell();
        const int row = doc.cellModel()->indexOfId(id);

        QVERIFY(!doc.setImageFromFile(row, QStringLiteral("/nonexistent/img.png"), true));
        QVERIFY(!doc.lastError().isEmpty());

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString textPath = dir.filePath(QStringLiteral("not-image.txt"));
        {
            QFile f(textPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("this is not an image");
        }
        QVERIFY(!doc.setImageFromFile(row, textPath, true));
        QVERIFY(!doc.setImageFromUrl(row, QUrl(QStringLiteral("https://example.com/a.png")), true));
        QVERIFY(!doc.exportImageCell(row, dir.filePath(QStringLiteral("out.png"))));

        const QString pngPath = writeTempPng(dir);
        QVERIFY(!pngPath.isEmpty());
        QVERIFY(doc.setImageFromFile(row, pngPath, true));
        QTRY_COMPARE(doc.cellModel()->cellAt(row)->imageNaturalWidth, 2);
        QTRY_COMPARE(doc.cellModel()->cellAt(row)->imageNaturalHeight, 2);
        QVERIFY(doc.copyImageCellToClipboard(row));
        QVERIFY(QGuiApplication::clipboard()->mimeData()->hasImage());

        const QString secondId = doc.addImageCell();
        const int secondRow = doc.cellModel()->indexOfId(secondId);
        QVERIFY(doc.pasteImageFromClipboard(secondRow));
        QTRY_COMPARE(doc.cellModel()->cellAt(secondRow)->imageNaturalWidth, 2);
        QTRY_COMPARE(doc.cellModel()->cellAt(secondRow)->imageNaturalHeight, 2);
        QCOMPARE(doc.cellModel()->cellAt(secondRow)->image.mimeType, QStringLiteral("image/png"));

        // Linked cells refresh without marking the document dirty.
        QVERIFY(doc.setImageFromFile(row, pngPath, false));
        doc.setDirty(false);
        doc.refreshAllImageCells();
        QVERIFY(!doc.isDirty());
        QCOMPARE(doc.cellModel()->cellAt(row)->imageError, QString());
        QVERIFY(doc.cellModel()->cellAt(row)->imagePreviewPath.endsWith(QStringLiteral("img.png")));
    }

    void testLatexDocumentOperations()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        QCOMPARE(doc.latexFallbackText(QStringLiteral("$$x^2$$")), QStringLiteral("x^2"));
        QCOMPARE(doc.latexFallbackText(QStringLiteral("\\[a+b\\]")), QStringLiteral("a+b"));

        const QString id = doc.addLatexCell();
        const int row = doc.cellModel()->indexOfId(id);
        QSignalSpy allowedSpy(&doc, &NotebookDocument::externalLatexAllowedChanged);
        doc.requireLatexTrust();
        QVERIFY(!doc.externalLatexAllowed());
        QCOMPARE(allowedSpy.count(), 1);
        doc.trustExternalLatex();
        QVERIFY(doc.externalLatexAllowed());
        QCOMPARE(allowedSpy.count(), 2);

        settings.setUsePdflatex(false);
        QSignalSpy latexSpy(&doc, &NotebookDocument::latexUpdated);
        doc.renderAllLatexCells();
        QVERIFY(doc.cellModel()->cellAt(row)->latexFallback);
        QVERIFY(latexSpy.count() >= 1);

        QSignalSpy errorSpy(&doc, &NotebookDocument::lastErrorChanged);
        doc.clearLastError();
        QCOMPARE(doc.lastError(), QString());
        // Trigger a public error path on an empty image cell.
        const QString imageId = doc.addImageCell();
        const int imageRow = doc.cellModel()->indexOfId(imageId);
        QTemporaryDir imageDir;
        QVERIFY(imageDir.isValid());
        QVERIFY(!doc.exportImageCell(imageRow, imageDir.filePath(QStringLiteral("x.png"))));
        QVERIFY(errorSpy.count() >= 1);
        doc.clearLastError();
        QCOMPARE(doc.lastError(), QString());
    }

    void testHelpQueryAndCellTypeDispatch()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);

        const QString mathId = doc.addMathCell();
        const int mathRow = doc.cellModel()->indexOfId(mathId);
        doc.cellModel()->updateInput(mathRow, QStringLiteral("? integrate"));
        QSignalSpy helpSpy(&doc, &NotebookDocument::helpLookupRequested);
        QSignalSpy finishedSpy(&doc, &NotebookDocument::cellEvaluationFinished);
        doc.evaluateCell(mathRow);
        QCOMPARE(helpSpy.count(), 1);
        QCOMPARE(helpSpy.first().at(0).toString(), QStringLiteral("integrate"));
        QCOMPARE(helpSpy.first().at(1).toBool(), true);
        QCOMPARE(finishedSpy.count(), 1);
        QCOMPARE(finishedSpy.first().at(0).toString(), mathId);
        QVERIFY(!finishedSpy.first().at(1).toString().isEmpty());
        QCOMPARE(finishedSpy.first().at(2).toBool(), true);

        doc.cellModel()->updateInput(mathRow, QStringLiteral("?? plot"));
        doc.evaluateCell(mathRow);
        QCOMPARE(helpSpy.count(), 2);
        QCOMPARE(helpSpy.at(1).at(0).toString(), QStringLiteral("plot"));
        QCOMPARE(helpSpy.at(1).at(1).toBool(), false);

        // Empty math cell clears error/busy without hanging.
        doc.cellModel()->updateInput(mathRow, QString());
        doc.evaluateCell(mathRow);
        QTRY_VERIFY(!doc.cellModel()->cellAt(mathRow)->busy);

        const QString mdId = doc.addMarkdownCell();
        const int mdRow = doc.cellModel()->indexOfId(mdId);
        QVERIFY(doc.cellModel()->cellAt(mdRow)->editing);
        doc.evaluateCell(mdRow);
        QVERIFY(!doc.cellModel()->cellAt(mdRow)->editing);

        doc.evaluateCell(-1);
        doc.evaluateCell(99);
    }

    void testHelpersAndUndoStackControl()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        QVERIFY(NotebookDocument::isExpressionRequestId(QStringLiteral("mcp-123")));
        QVERIFY(!NotebookDocument::isExpressionRequestId(QStringLiteral("b3f0c0de-0000-4000-8000-000000000000")));

        doc.addMathCell();
        doc.addMathCell();
        QVERIFY(doc.canUndo());
        doc.undo();
        QVERIFY(doc.canRedo());
        QSignalSpy undoSpy(&doc, &NotebookDocument::undoStateChanged);
        doc.clearUndoStack();
        QVERIFY(!doc.canUndo());
        QVERIFY(!doc.canRedo());
        QVERIFY(undoSpy.count() >= 1);

        const QString removedId = doc.cellModel()->cellAt(0)->id;
        QSignalSpy removedSpy(&doc, &NotebookDocument::cellRemoved);
        doc.removeCellDirect(0);
        QCOMPARE(doc.cellModel()->rowCount(), 0);
        QCOMPARE(removedSpy.count(), 1);
        QCOMPARE(removedSpy.first().at(0).toString(), removedId);
        QVERIFY(!doc.canUndo());

        GnuplotTheme theme;
        theme.foreground = QColor(QStringLiteral("#123456"));
        doc.applyTheme(theme);
        doc.syncToolPaths();

        const auto assets = doc.temporaryAssets();
        QVERIFY(assets);
        QVERIFY(assets->isValid());
    }
};

QTEST_MAIN(TestNotebookDocument)
#include "tst_notebookdocument.moc"
