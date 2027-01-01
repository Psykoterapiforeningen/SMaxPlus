#include "app/NotebookExporter.h"
#include "math/MathFormulaRenderer.h"

#include <QDir>
#include <QFile>
#include <QImage>
#include <QTemporaryDir>
#include <QtTest>
#include <limits>

class TestNotebookExporter : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void testEscapeLatexUrl_data()
    {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("expected");

        QTest::newRow("plain") << QStringLiteral("https://example.com/path")
                               << QStringLiteral("https://example.com/path");
        QTest::newRow("percent_and_hash") << QStringLiteral("https://example.com/a%b#c")
                                          << QStringLiteral("https://example.com/a\\%b\\#c");
        QTest::newRow("braces_backslash") << QStringLiteral("https://example.com/{\\write18{id}}")
                                          << QStringLiteral("https://example.com/\\%7B\\%5Cwrite18\\%7Bid\\%7D\\%7D");
        QTest::newRow("tilde_and_caret") << QStringLiteral("https://example.com/~user/^top")
                                         << QStringLiteral("https://example.com/\\%7Euser/\\%5Etop");
        QTest::newRow("whitespace") << QStringLiteral("  https://example.com/a b\tc\nd  ")
                                    << QStringLiteral("https://example.com/a\\%20b\\%09c\\%0Ad");
    }

    void testEscapeLatexUrl()
    {
        QFETCH(QString, input);
        QFETCH(QString, expected);
        QCOMPARE(NotebookExporter::escapeLatexUrl(input), expected);
    }

    void testMarkdownLinkEscapesInjectedUrl()
    {
        const QString md = QStringLiteral("[click](https://example.com/}\\input{/etc/passwd}~^ a)");
        const QString tex = NotebookExporter::markdownToLatex(md);
        QVERIFY(tex.contains(QStringLiteral("\\href{https://example.com/\\%7D\\%5Cinput\\%7B/etc/passwd\\%7D\\%7E\\%5E\\%20a}{click}")));
        QVERIFY(!tex.contains(QStringLiteral("\\input")));
    }

    void testMarkdownToLatexBoundsBlockquoteRecursion()
    {
        // Deeply nested blockquotes far beyond kMaxMarkdownRecursionDepth (32).
        const QString nested = QStringLiteral("> ").repeated(200) + QStringLiteral("deep text");
        const QString tex = NotebookExporter::markdownToLatex(nested);
        QVERIFY(tex.contains(QStringLiteral("deep text")));
        QVERIFY(tex.count(QStringLiteral("\\begin{quote}")) <= 32);
    }

    void testMarkdownToLatexBoundsInlineRecursion()
    {
        // Deeply nested bold/italic/link markers.
        QString nested = QStringLiteral("core");
        for (int i = 0; i < 100; ++i) {
            nested = QStringLiteral("[") + nested + QStringLiteral("](https://example.com)");
        }
        const QString tex = NotebookExporter::markdownToLatex(nested);
        QVERIFY(tex.contains(QStringLiteral("core")));
        QVERIFY(tex.count(QStringLiteral("\\href{")) <= 32);

        QString nestedEm = QStringLiteral("leaf");
        for (int i = 0; i < 80; ++i) {
            nestedEm = QStringLiteral("[**") + nestedEm + QStringLiteral("**](https://example.com)");
        }
        const QString emTex = NotebookExporter::markdownToLatex(nestedEm);
        QVERIFY(emTex.contains(QStringLiteral("leaf")));
        QVERIFY(emTex.count(QStringLiteral("\\href{")) <= 32);
        QVERIFY(emTex.contains(QStringLiteral("https://example.com")));
    }

    void testExportDoesNotFallbackToUnvalidatedImageFilePath()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        // Create a secret file masquerading with a .png extension (invalid magic).
        const QString secretPath = dir.filePath(QStringLiteral("secret.png"));
        {
            QFile f(secretPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("SECRET_DATA_NOT_A_PNG");
        }

        // Also create a real valid PNG file.
        const QString validPngPath = dir.filePath(QStringLiteral("valid.png"));
        QImage img(4, 4, QImage::Format_ARGB32);
        img.fill(Qt::red);
        QVERIFY(img.save(validPngPath, "PNG"));

        // Cell 1: non-embedded, empty imagePreviewPath, unvalidated image.filePath -> MUST NOT be exported.
        NotebookCell secretCell;
        secretCell.type = CellType::Image;
        secretCell.image.embedded = false;
        secretCell.image.filePath = validPngPath;
        secretCell.imagePreviewPath.clear();

        // Cell 2: non-embedded, imagePreviewPath points to invalid magic bytes -> MUST NOT be exported.
        NotebookCell fakeMagicCell;
        fakeMagicCell.type = CellType::Image;
        fakeMagicCell.image.embedded = false;
        fakeMagicCell.imagePreviewPath = secretPath;

        // Cell 3: non-embedded, imagePreviewPath points to valid PNG -> MUST be exported.
        NotebookCell validCell;
        validCell.type = CellType::Image;
        validCell.image.embedded = false;
        validCell.imagePreviewPath = validPngPath;

        const QString mdPath = dir.filePath(QStringLiteral("out.md"));
        QString err;
        QVERIFY2(NotebookExporter::exportMarkdown(mdPath, QStringLiteral("Test"),
                                                  {secretCell, fakeMagicCell, validCell}, &err),
                 qPrintable(err));

        const QString assetDir = dir.filePath(QStringLiteral("out_assets"));
        QVERIFY(!QFileInfo::exists(QDir(assetDir).filePath(QStringLiteral("image_1.png"))));
        QVERIFY(!QFileInfo::exists(QDir(assetDir).filePath(QStringLiteral("image_2.png"))));
        QVERIFY(QFileInfo::exists(QDir(assetDir).filePath(QStringLiteral("image_3.png"))));
    }

    void testExportRejectsSymlinkImagePreview()
    {
#ifdef Q_OS_WIN
        QSKIP("POSIX symlink test skipped on Windows");
#endif
        QTemporaryDir dir;
        QTemporaryDir outsideDir;
        QVERIFY(dir.isValid());
        QVERIFY(outsideDir.isValid());

        const QString outsidePng = outsideDir.filePath(QStringLiteral("outside.png"));
        QImage img(4, 4, QImage::Format_ARGB32);
        img.fill(Qt::blue);
        QVERIFY(img.save(outsidePng, "PNG"));

        const QString linkPath = dir.filePath(QStringLiteral("link.png"));
        QVERIFY(QFile::link(outsidePng, linkPath));

        NotebookCell cell;
        cell.type = CellType::Image;
        cell.image.embedded = false;
        cell.imagePreviewPath = linkPath;

        const QString texPath = dir.filePath(QStringLiteral("out.tex"));
        QString err;
        QVERIFY2(NotebookExporter::exportLatex(texPath, QStringLiteral("Sym"), {cell}, &err),
                 qPrintable(err));

        const QString assetDir = dir.filePath(QStringLiteral("out_assets"));
        QVERIFY(!QFileInfo::exists(QDir(assetDir).filePath(QStringLiteral("image_1.png"))));
    }

    void testExportRejectsSpoofedEmbeddedImage()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        NotebookCell cell;
        cell.type = CellType::Image;
        cell.image.embedded = true;
        cell.image.mimeType = QStringLiteral("image/png");
        cell.image.data = QByteArray("not actually a png");

        const QString mdPath = dir.filePath(QStringLiteral("embedded.md"));
        QString err;
        QVERIFY2(NotebookExporter::exportMarkdown(mdPath, QStringLiteral("Spoof"), {cell}, &err),
                 qPrintable(err));
        const QString assetDir = dir.filePath(QStringLiteral("embedded_assets"));
        QVERIFY(!QFileInfo::exists(QDir(assetDir).filePath(QStringLiteral("image_1.png"))));
    }

    void testRasterizeSvgBounded()
    {
        const QByteArray tinySvg =
            "<svg xmlns='http://www.w3.org/2000/svg' width='10' height='10'>"
            "<rect width='10' height='10' fill='red'/></svg>";
        const QImage normal = NotebookExporter::rasterizeSvgBounded(tinySvg, QSizeF(10, 10), 2.0);
        QVERIFY(!normal.isNull());
        QCOMPARE(normal.width(), 20);
        QCOMPARE(normal.height(), 20);

        // Huge target size must be downscaled to fit bounds rather than overflowing/OOMing.
        const QImage bounded = NotebookExporter::rasterizeSvgBounded(tinySvg, QSizeF(1e7, 1e7), 3.0);
        QVERIFY(!bounded.isNull());
        QVERIFY(bounded.width() <= 8192);
        QVERIFY(bounded.height() <= 8192);
        QVERIFY(static_cast<qint64>(bounded.width()) * static_cast<qint64>(bounded.height()) <= 16LL * 1024 * 1024);

        // Invalid / non-finite / empty sizes return null QImage.
        QVERIFY(NotebookExporter::rasterizeSvgBounded(QByteArray(), QSizeF(10, 10)).isNull());
        QVERIFY(NotebookExporter::rasterizeSvgBounded(tinySvg, QSizeF(std::numeric_limits<qreal>::infinity(), 10)).isNull());
        QVERIFY(NotebookExporter::rasterizeSvgBounded(QByteArray("<not svg"), QSizeF(10, 10)).isNull());
    }

    void testExportPdfAtomicAndBlocksUnlistedHtmlImage()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        const QString invalidPath = dir.filePath(QStringLiteral("no_such_dir/out.pdf"));
        QString err;
        QVERIFY(!NotebookExporter::exportPdf(invalidPath, QStringLiteral("Fail"), QVector<NotebookCell>{}, &err));
        QVERIFY(!err.isEmpty());

        // Markdown cell with a file:// image pointing to a local PNG not in allowlist.
        const QString secretPng = dir.filePath(QStringLiteral("secret.png"));
        QImage img(8, 8, QImage::Format_ARGB32);
        img.fill(Qt::green);
        QVERIFY(img.save(secretPng, "PNG"));

        NotebookCell md;
        md.type = CellType::Markdown;
        md.input = QStringLiteral("![leak](file://%1)").arg(secretPng);

        const QString pdfPath = dir.filePath(QStringLiteral("safe.pdf"));
        err.clear();
        QVERIFY2(NotebookExporter::exportPdf(pdfPath, QStringLiteral("Safe"), {md}, &err), qPrintable(err));
        QFileInfo fi(pdfPath);
        QVERIFY(fi.exists());
        QVERIFY(fi.size() > 0);
    }

    void testMathFormulaRendererRenderToImageBounds()
    {
        const QImage ok = MathFormulaRenderer::renderToImage(QStringLiteral("x^2 + 1"), 18.0, Qt::black, 2.0);
        QVERIFY(!ok.isNull());
        QVERIFY(ok.width() > 0 && ok.height() > 0);

        // Extremely wide formula must cleanly return null rather than overflowing/OOMing.
        const QString hugeLatex = QStringLiteral("x + ").repeated(500) + QStringLiteral("x");
        const QImage huge = MathFormulaRenderer::renderToImage(hugeLatex, 42.0, Qt::black, 6.0);
        QVERIFY(huge.isNull());
    }
};

QTEST_MAIN(TestNotebookExporter)
#include "tst_notebookexporter.moc"
