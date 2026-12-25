#include "WorkspaceManager.h"
#include "NotebookExporter.h"
#include "NotebookSerializer.h"
#include "engine/LatexEngine.h"
#include "math/LatexParser.h"
#include "math/MathFormulaRenderer.h"

#include <KLocalizedString>
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QImage>
#include <QMimeData>
#include <QPainter>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QUuid>
#include <QtConcurrentRun>

int WorkspaceManager::clearLuaCellFiles()
{
    const QString root = m_settings ? m_settings->resolvedLuaCellFilesDirectory()
                                    : LuaCellFileStore::defaultRootDirectory();
    return LuaCellFileStore::sweepStale(root);
}

WorkspaceManager::WorkspaceManager(AppSettings *settings, QObject *parent)
    : QObject(parent)
    , m_settings(settings)
{
    connect(&m_recovery, &NotebookRecovery::entriesChanged, this, &WorkspaceManager::recoveryEntriesChanged);
    connect(&m_recovery, &NotebookRecovery::error, this, [this](const QString &message) {
        showNotification(message, 3);
    });
    if (m_settings) {
        connect(m_settings, &AppSettings::toolStatusChanged, this, [this]() {
            for (NotebookDocument *doc : std::as_const(m_documents)) {
                doc->syncToolPaths();
            }
        });
    }
}

WorkspaceManager::~WorkspaceManager()
{
    for (auto *watcher : findChildren<QFutureWatcherBase *>()) {
        watcher->disconnect(this);
        watcher->waitForFinished();
    }
}

void WorkspaceManager::startRecovery(const QString &directory)
{
    m_recovery.start(directory, m_settings);
    for (auto *doc : std::as_const(m_documents)) m_recovery.track(doc);
}

void WorkspaceManager::autosave() { m_recovery.autosave(); }
void WorkspaceManager::finishRecovery() { m_recovery.finish(); }
QVariantList WorkspaceManager::recoveryEntries() const { return m_recovery.entries(); }
void WorkspaceManager::discardRecovery(int index) { m_recovery.discard(index); }

bool WorkspaceManager::recoverNotebook(int index)
{
    const QString path = m_recovery.pathAt(index);
    if (path.isEmpty()) return false;
    SerializedNotebook loaded;
    QString error;
    if (!NotebookSerializer::loadFromFile(path, &loaded, &error)) {
        showNotification(i18n("Could not recover the notebook. The copy was kept at %1. %2", path, error), 3);
        return false;
    }
    addLoadedNotebook(std::move(loaded), {}, {}, index);
    showNotification(i18n("Recovered an unsaved copy. Use Save As to keep your work."), 1);
    return true;
}

QVariantList WorkspaceManager::documentsVariant() const
{
    QVariantList list;
    list.reserve(m_documents.size());
    for (NotebookDocument *doc : m_documents) {
        list.append(QVariant::fromValue(doc));
    }
    return list;
}

int WorkspaceManager::currentIndex() const { return m_currentIndex; }

void WorkspaceManager::setCurrentIndex(int index)
{
    if (index < -1 || index >= m_documents.size() || index == m_currentIndex) {
        return;
    }
    m_currentIndex = index;
    m_inspectorCellId.clear();
    m_lastInspectorRow = -2;
    Q_EMIT currentIndexChanged();
    Q_EMIT inspectorCellChanged();
}

NotebookDocument *WorkspaceManager::currentDocument() const
{
    if (m_currentIndex < 0 || m_currentIndex >= m_documents.size()) {
        return nullptr;
    }
    return m_documents.at(m_currentIndex);
}

QString WorkspaceManager::inspectorCellId() const { return m_inspectorCellId; }

void WorkspaceManager::setInspectorCellId(const QString &cellId)
{
    if (m_inspectorCellId == cellId) return;
    m_inspectorCellId = cellId;
    m_lastInspectorRow = -2;
    Q_EMIT inspectorCellChanged();
}

int WorkspaceManager::inspectorCellRow() const
{
    NotebookDocument *doc = currentDocument();
    if (!doc || m_inspectorCellId.isEmpty()) {
        return -1;
    }
    return doc->cellModel()->indexOfId(m_inspectorCellId);
}

QString WorkspaceManager::notificationText() const { return m_notificationText; }
int WorkspaceManager::notificationType() const { return m_notificationType; }

QString WorkspaceManager::referenceQuery() const { return m_referenceQuery; }
bool WorkspaceManager::referenceExact() const { return m_referenceExact; }
int WorkspaceManager::referenceRequestRevision() const { return m_referenceRequestRevision; }

bool WorkspaceManager::consumeReferenceRequest()
{
    if (m_referenceRequestRevision == m_lastHandledReferenceRevision) {
        return false;
    }
    m_lastHandledReferenceRevision = m_referenceRequestRevision;
    return true;
}


void WorkspaceManager::attachDocument(NotebookDocument *doc)
{
    if (!doc) return;
    m_recovery.track(doc);
    connect(doc, &NotebookDocument::helpLookupRequested, this, [this](const QString &query, bool exact) {
        openReference(query, exact);
    });
    connect(doc, &NotebookDocument::notificationRequested, this, [this](const QString &text, int type) {
        showNotification(text, type);
    });
    auto emitInspectorIfActive = [this, doc]() {
        if (doc == currentDocument()) {
            m_lastInspectorRow = -2;
            if (!m_inspectorCellId.isEmpty()) {
                Q_EMIT inspectorCellChanged();
            }
        }
    };
    connect(doc, &NotebookDocument::activePageChanged, this, emitInspectorIfActive);
    // Track the inspector target's row across every page. The cell's page may
    // change, so compare the resolved row instead of connecting to one CellModel.
    connect(doc, &NotebookDocument::contentModified, this, [this, doc]() {
        if (doc != currentDocument() || m_inspectorCellId.isEmpty()) {
            return;
        }
        const CellModel *model = doc->cellModel();
        const int row = model ? model->rowOfId(m_inspectorCellId) : -1;
        if (row != m_lastInspectorRow) {
            m_lastInspectorRow = row;
            Q_EMIT inspectorCellChanged();
        }
    });
}

void WorkspaceManager::showNotification(const QString &text, int type)
{
    m_notificationText = text;
    m_notificationType = type;
    Q_EMIT notificationChanged();
}

void WorkspaceManager::clearNotification()
{
    if (m_notificationText.isEmpty()) return;
    m_notificationText.clear();
    Q_EMIT notificationChanged();
}

void WorkspaceManager::openCellInInspector(const QString &cellId)
{
    if (NotebookDocument *doc = currentDocument()) {
        const CellLocation loc = doc->findCellById(cellId);
        if (loc && loc.pageId != doc->activePageId()) {
            doc->setActivePageById(loc.pageId);
        }
    }
    setInspectorCellId(cellId);
    Q_EMIT inspectorRequested();
}

void WorkspaceManager::openPlotInInspector(const QString &cellId)
{
    openCellInInspector(cellId);
}

void WorkspaceManager::openReference(const QString &query, bool exact)
{
    m_referenceQuery = query.trimmed();
    m_referenceExact = exact;
    m_referenceRequestRevision++;
    Q_EMIT referenceRequested(m_referenceQuery, m_referenceExact);
}

void WorkspaceManager::createWelcomeNotebook()
{
    auto *doc = new NotebookDocument(m_settings, this);
    doc->loadTitle(i18n("Welcome to SMaxPlus"));
    doc->applyTheme(m_currentTheme);

    QVector<NotebookCell> cells;

    NotebookCell intro;
    intro.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    intro.type = CellType::Markdown;
    intro.editing = false;
    intro.input = i18n(
        "## Welcome to SMaxPlus\n"
        "A mathematical notebook powered by **Maxima** and **Gnuplot**.\n\n"
        "- **Evaluate**: Press **Shift+Enter** inside any cell (**Ctrl+Shift+Enter** for all pages, **Ctrl+Alt+Return** for the active page).\n"
        "- **LaTeX Cells**: Insert rich LaTeX math or prose (**Ctrl+Shift+L**) with optional per-notebook packages and macros in **Notebook Settings…** (**Ctrl+Shift+,**).\n"
        "- **Autocomplete & Reference**: Press **Tab** or **Ctrl+Space** for Maxima completions and parameter hints, and **F1** (or `? topic`) to look up documentation in the **Reference** panel.\n"
        "- **Notebook Pages**: Organize long notebooks into named pages with the **Pages** panel; all pages share one Maxima session, and **Notebook → New Page** (**Ctrl+Shift+T**) adds one.\n"
        "- **Dockable Panels**: Arrange **Palette**, **Outline**, **Pages**, **Inspector**, **Symbols**, and **Reference** across the left and right panels by dragging tabs.\n"
        "- **Undo & Collapse**: Use **Ctrl+Z** / **Ctrl+Shift+Z** to undo or redo edits, and click a cell's left chevron to collapse it (plots also have a separate chevron to collapse just the image).\n"
        "- **Themes & AI**: Open **Settings** (**Ctrl+,**) to switch themes and Light/Dark mode, customize plot styles, or enable the optional local **AI / MCP Server**.");
    cells.append(intro);

    NotebookCell calc;
    calc.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    calc.type = CellType::Math;
    calc.input = QStringLiteral("integrate(x^2 / (1 + x^2), x)");
    cells.append(calc);

    NotebookCell solveCell;
    solveCell.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    solveCell.type = CellType::Math;
    solveCell.input = QStringLiteral("solve(a*x^2 + b*x + c = 0, x)");
    cells.append(solveCell);

    NotebookCell matrixCell;
    matrixCell.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    matrixCell.type = CellType::Math;
    matrixCell.input = QStringLiteral("M : matrix([2, -1], [-1, 2]); invert(M)");
    cells.append(matrixCell);

    NotebookCell latexCell;
    latexCell.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    latexCell.type = CellType::Latex;
    latexCell.editing = false;
    latexCell.input = QStringLiteral(R"(\int_{-\infty}^{\infty} e^{-x^2}\,dx = \sqrt{\pi})");
    cells.append(latexCell);

    NotebookCell plotIntro;
    plotIntro.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    plotIntro.type = CellType::Markdown;
    plotIntro.editing = false;
    plotIntro.input = i18n(
        "### Plotting & Inspector\n"
        "Run `plot2d(...)` or `plot3d(...)` in a Math cell to render an inline plot, then click **Extract to Plot Cell** to turn it into a linked Gnuplot cell. "
        "Select any Plot or Image cell to configure its options in the **Inspector** panel.");
    cells.append(plotIntro);

    NotebookCell inlinePlotCell;
    inlinePlotCell.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    inlinePlotCell.type = CellType::Math;
    inlinePlotCell.input = QStringLiteral("plot2d([sin(x), cos(x)], [x, -%pi, %pi])");
    cells.append(inlinePlotCell);

    NotebookCell plotCell;
    plotCell.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    plotCell.type = CellType::Plot;
    plotCell.plot.mode = QStringLiteral("plot2d");
    plotCell.plot.title = i18n("Damped Harmonic Oscillator");
    plotCell.plot.expressions = QStringLiteral("exp(-0.2*x)*cos(3*x), exp(-0.2*x), -exp(-0.2*x)");
    plotCell.plot.xLabel = i18n("t (s)");
    plotCell.plot.yLabel = i18n("Amplitude");
    plotCell.plot.xMin = 0.0;
    plotCell.plot.xMax = 15.0;
    plotCell.plot.autoY = true;
    plotCell.plot.showGrid = true;
    plotCell.plot.showLegend = true;
    cells.append(plotCell);

    doc->cellModel()->setCells(std::move(cells));
    doc->clearUndoStack();
    doc->setDirty(false);
    attachDocument(doc);

    m_documents.append(doc);
    Q_EMIT documentsChanged();
    setCurrentIndex(m_documents.size() - 1);
    setInspectorCellId(plotCell.id);
}

QVector<NotebookDocument *> WorkspaceManager::documents() const
{
    return m_documents;
}

NotebookDocument *WorkspaceManager::documentById(const QString &id) const
{
    for (NotebookDocument *doc : m_documents) {
        if (doc->id() == id) {
            return doc;
        }
    }
    return nullptr;
}

int WorkspaceManager::indexOfDocument(const NotebookDocument *doc) const
{
    for (int i = 0; i < m_documents.size(); ++i) {
        if (m_documents.at(i) == doc) {
            return i;
        }
    }
    return -1;
}

QStringList WorkspaceManager::notebookExportFormats()
{
    return {QStringLiteral("pdf"), QStringLiteral("tex"), QStringLiteral("md"), QStringLiteral("mac")};
}

QString WorkspaceManager::pathWithExtension(const QString &path, const QString &format)
{
    if (path.isEmpty() || format.isEmpty()) {
        return path;
    }
    const QString ext = QStringLiteral(".") + format;
    if (path.endsWith(ext, Qt::CaseInsensitive)) {
        return path;
    }
    return path + ext;
}

NotebookDocument *WorkspaceManager::createNotebook()
{
    auto *doc = new NotebookDocument(m_settings, this);
    doc->loadTitle(i18n("Notebook %1", m_untitledCounter++));
    doc->applyTheme(m_currentTheme);
    doc->addMathCell();
    doc->clearUndoStack();
    doc->setDirty(false);
    attachDocument(doc);

    m_documents.append(doc);
    Q_EMIT documentsChanged();
    setCurrentIndex(m_documents.size() - 1);
    return doc;
}

void WorkspaceManager::newNotebook()
{
    createNotebook();
}

void WorkspaceManager::closeNotebook(int index)
{
    if (index < 0 || index >= m_documents.size()) {
        return;
    }
    NotebookDocument *doc = m_documents.takeAt(index);
    m_recovery.forget(doc);
    m_fileHashes.remove(doc);
    doc->deleteLater();

    if (m_documents.isEmpty()) {
        m_currentIndex = -1;
        Q_EMIT documentsChanged();
        newNotebook();
        return;
    }

    const bool removedCurrent = index == m_currentIndex;
    const bool indexChanged = index < m_currentIndex;
    if (indexChanged) {
        --m_currentIndex;
    } else if (removedCurrent) {
        m_currentIndex = qMin(index, m_documents.size() - 1);
    }
    if (removedCurrent) {
        m_inspectorCellId.clear();
        m_lastInspectorRow = -2;
    }
    Q_EMIT documentsChanged();
    if (indexChanged || removedCurrent) {
        Q_EMIT currentIndexChanged();
    }
    if (removedCurrent) {
        Q_EMIT inspectorCellChanged();
    }
}

void WorkspaceManager::closeDocument(NotebookDocument *doc)
{
    closeNotebook(indexOfDocument(doc));
}

NotebookDocument *WorkspaceManager::documentAt(int index) const
{
    if (index < 0 || index >= m_documents.size()) {
        return nullptr;
    }
    return m_documents.at(index);
}

bool WorkspaceManager::containsDocument(NotebookDocument *doc) const
{
    return doc && indexOfDocument(doc) >= 0;
}

void WorkspaceManager::activateDocument(NotebookDocument *doc)
{
    const int index = indexOfDocument(doc);
    if (index >= 0) {
        setCurrentIndex(index);
    }
}

bool WorkspaceManager::hasDirtyDocuments() const
{
    for (const NotebookDocument *doc : m_documents) {
        if (doc && doc->isDirty()) {
            return true;
        }
    }
    return false;
}

QVariantList WorkspaceManager::dirtyDocuments() const
{
    QVariantList list;
    for (NotebookDocument *doc : m_documents) {
        if (doc && doc->isDirty()) {
            list.append(QVariant::fromValue(doc));
        }
    }
    return list;
}

QString WorkspaceManager::localPathFromUrl(const QUrl &url) const
{
    if (url.isLocalFile()) {
        return url.toLocalFile();
    }
    return url.toString(QUrl::FullyDecoded);
}

NotebookDocument *WorkspaceManager::openNotebookFile(const QString &path, QString *errorOut)
{
    if (path.isEmpty()) {
        if (errorOut) *errorOut = i18n("No file path given.");
        return nullptr;
    }
    SerializedNotebook loaded;
    QString err;
    QByteArray fileHash;
    if (!NotebookSerializer::loadFromFile(path, &loaded, &err, &fileHash)) {
        showNotification(err, 3);
        if (errorOut) *errorOut = err;
        return nullptr;
    }

    auto *doc = addLoadedNotebook(std::move(loaded), path, fileHash);
    showNotification(i18n("Opened %1", QFileInfo(path).fileName()), 1);
    return doc;
}

NotebookDocument *WorkspaceManager::addLoadedNotebook(SerializedNotebook &&loaded, const QString &path,
                                                       const QByteArray &fileHash, int recoveryIndex)
{
    auto *doc = new NotebookDocument(m_settings, this);
    doc->requireLatexTrust();
    doc->setFilePath(path);
    if (recoveryIndex >= 0 || !NotebookDocument::isPlaceholderTitle(loaded.title)) {
        doc->loadTitle(loaded.title);
    }
    doc->loadLatexPreamble(loaded.latexPreamble);
    doc->loadExportOptions(loaded.exportOptions);
    doc->loadSliderSettings(loaded.sliders);
    doc->applyTheme(m_currentTheme);
    doc->loadPages(std::move(loaded.pages), loaded.activePageId);
    doc->clearUndoStack();
    if (recoveryIndex >= 0) {
        doc->markRecovered();
        m_recovery.adopt(recoveryIndex, doc);
    } else {
        doc->setDirty(false);
        m_fileHashes.insert(doc, fileHash);
    }
    doc->refreshAllImageCells();
    doc->renderAllLatexCells();
    attachDocument(doc);

    m_documents.append(doc);
    Q_EMIT documentsChanged();
    setCurrentIndex(m_documents.size() - 1);
    return doc;
}

bool WorkspaceManager::openNotebookUrl(const QUrl &fileUrl)
{
    return openNotebookFile(localPathFromUrl(fileUrl)) != nullptr;
}

bool WorkspaceManager::saveNotebook(NotebookDocument *doc, const QString &path, QString *errorOut)
{
    if (!doc) {
        if (errorOut) *errorOut = i18n("No notebook to save.");
        return false;
    }
    const QString oldPath = doc->filePath();
    const QString targetPath = !path.isEmpty() ? path : oldPath;
    if (targetPath.isEmpty()) {
        if (errorOut) *errorOut = i18n("The notebook has no file path yet; use Save As.");
        return false;
    }
    if (m_recovery.ownsPath(targetPath)) {
        const QString message = i18n("Choose a save location outside the recovery folder.");
        showNotification(message, 3);
        if (errorOut) *errorOut = message;
        return false;
    }
    const bool changingPath = targetPath != oldPath && (oldPath.isEmpty() || QFileInfo(targetPath) != QFileInfo(oldPath));
    QByteArray fileHash = changingPath ? QByteArray() : m_fileHashes.value(doc);
    const QString targetTitle = (changingPath && NotebookDocument::isPlaceholderTitle(doc->title()))
        ? QFileInfo(targetPath).completeBaseName()
        : doc->title();

    SerializedNotebook snapshot;
    snapshot.title = targetTitle;
    snapshot.latexPreamble = doc->latexPreamble();
    snapshot.exportOptions = doc->exportOptions();
    snapshot.activePageId = doc->activePageId();
    snapshot.pages = doc->snapshotPages();
    snapshot.sliders = doc->sliderSettings();
    if (changingPath) {
        for (SerializedPage &page : snapshot.pages) {
            for (qsizetype i = 0; i < page.cells.size(); ++i) {
                const auto &c = page.cells.at(i);
                if (c.type != CellType::Image || c.image.filePath.isEmpty()) {
                    continue;
                }
                const QString absPath = NotebookDocument::resolveImagePath(c.image.filePath, oldPath);
                const QString storedPath = NotebookDocument::makeStoredImagePath(absPath, targetPath);
                if (c.image.filePath != storedPath) {
                    page.cells[i].image.filePath = storedPath;
                }
            }
        }
    }

    QString err;
    if (!NotebookSerializer::saveToFile(targetPath, snapshot, &err, &fileHash)) {
        showNotification(err, 3);
        if (errorOut) *errorOut = err;
        return false;
    }
    m_fileHashes.insert(doc, fileHash);
    if (changingPath) {
        doc->setFilePath(targetPath);
    }
    doc->setDirty(false);
    showNotification(i18n("Saved %1", QFileInfo(doc->filePath()).fileName()), 1);
    return true;
}

bool WorkspaceManager::saveDocument(NotebookDocument *doc)
{
    if (!doc || doc->filePath().isEmpty()) {
        return false;
    }
    return saveNotebook(doc);
}

bool WorkspaceManager::saveDocumentAs(NotebookDocument *doc, const QUrl &fileUrl)
{
    if (!doc) {
        return false;
    }
    const QString path = pathWithExtension(localPathFromUrl(fileUrl), QStringLiteral("smax"));
    if (path.isEmpty()) {
        return false;
    }
    return saveNotebook(doc, path);
}

bool WorkspaceManager::saveCurrentNotebook()
{
    return saveDocument(currentDocument());
}

bool WorkspaceManager::saveCurrentNotebookAs(const QUrl &fileUrl)
{
    return saveDocumentAs(currentDocument(), fileUrl);
}

struct WorkspaceManager::ExportSnapshot
{
    QVector<ExportPage> pages;
    std::shared_ptr<const QTemporaryDir> temporaryAssets;
    QVector<std::optional<PlotExport>> plots;
    NotebookExportOptions options;
    QString title;
    QString latexPreamble;
    QString gnuplot;
    QString pdflatex;
    QString dvisvgm;
};

struct WorkspaceManager::ExportResult
{
    QString error;
    int skippedMath = 0;
    int skippedLua = 0;
};

WorkspaceManager::ExportSnapshot WorkspaceManager::snapshotForExport(const NotebookDocument &doc,
                                                                     const QString &format,
                                                                     bool currentPageOnly) const
{
    ExportSnapshot snapshot;
    if (currentPageOnly) {
        if (const NotebookPage *page = doc.pageAt(doc.activePageIndex())) {
            ExportPage exportPage;
            exportPage.title = page->title;
            if (page->cells) {
                exportPage.cells = page->cells->cells();
            }
            snapshot.pages.append(std::move(exportPage));
        }
    } else {
        for (int pageIndex = 0; pageIndex < doc.pageCount(); ++pageIndex) {
            if (const NotebookPage *page = doc.pageAt(pageIndex)) {
                ExportPage exportPage;
                exportPage.title = page->title;
                if (page->cells) {
                    exportPage.cells = page->cells->cells();
                }
                snapshot.pages.append(std::move(exportPage));
            }
        }
    }
    snapshot.temporaryAssets = doc.temporaryAssets();
    snapshot.options = doc.exportOptions();
    snapshot.title = doc.title();
    snapshot.latexPreamble = doc.latexPreamble();
    if (m_settings) {
        snapshot.gnuplot = m_settings->resolvedGnuplotPath();
        if (format == QStringLiteral("pdf") && doc.externalLatexAllowed() && m_settings->latexPdflatexActive()) {
            snapshot.pdflatex = m_settings->resolvedPdflatexPath();
            snapshot.dvisvgm = m_settings->resolvedDvisvgmPath();
        }
    } else if (format == QStringLiteral("pdf")) {
        snapshot.gnuplot = QStandardPaths::findExecutable(QStringLiteral("gnuplot"));
    }
    if (format != QStringLiteral("mac")) {
        for (const ExportPage &page : snapshot.pages) {
            for (const NotebookCell &cell : page.cells) {
                snapshot.plots.append(doc.plotExportForCell(cell));
            }
        }
    }
    return snapshot;
}

NotebookExportAssets WorkspaceManager::preparePdfAssets(const ExportSnapshot &snapshot,
                                                        const QString &assetDirPath)
{
    NotebookExportAssets pdfAssets;
    if (assetDirPath.isEmpty()) {
        return pdfAssets;
    }

    const auto &pages = snapshot.pages;
    const auto &exportOpts = snapshot.options;
    GnuplotEngine gnuplot;
    gnuplot.setGnuplotExecutable(snapshot.gnuplot);
    auto renderPlot = [&](int row, const QString &output, const QString &outputFormat) {
        const auto &plot = snapshot.plots.at(row);
        return plot && plot->render(gnuplot, output, outputFormat, nullptr);
    };

    QSet<QString> extracted;
    for (const ExportPage &page : pages) {
        for (const NotebookCell &c : page.cells) {
            if (c.type == CellType::Plot && !c.boundMathCellId.isEmpty()) {
                extracted.insert(c.boundMathCellId);
            }
        }
    }

    const bool usePdflatex = !snapshot.pdflatex.isEmpty() && !snapshot.dvisvgm.isEmpty();
    LatexEngine pdfLatex;
    if (usePdflatex) {
        pdfLatex.setPdflatexExecutable(snapshot.pdflatex);
        pdfLatex.setDvisvgmExecutable(snapshot.dvisvgm);
    }

    const QDir assetDir(assetDirPath);
    int globalIndex = 0;
    for (const ExportPage &page : pages) {
        for (const NotebookCell &cell : page.cells) {
            const int i = globalIndex++;
            if (cell.type == CellType::Plot) {
                const QString svgOut = assetDir.filePath(QStringLiteral("pdf_plot_%1.svg").arg(i));
                if (renderPlot(i, svgOut, QStringLiteral("svg"))) {
                    pdfAssets.plotGraphics.insert(i, {svgOut, 0.0, 0.0});
                }
            } else if (cell.type == CellType::Math) {
                if (!cell.capturedPlotScript.trimmed().isEmpty() && !extracted.contains(cell.id)) {
                    const QString svgOut = assetDir.filePath(QStringLiteral("pdf_cap_%1.svg").arg(i));
                    if (renderPlot(i, svgOut, QStringLiteral("svg"))) {
                        pdfAssets.capturedPlotGraphics.insert(i, {svgOut, 0.0, 0.0});
                    }
                }
                const bool wantsLatexRender = !NotebookExporter::isCapturedPlotArtifactOutput(cell)
                                              && (cell.outputViewMode == QStringLiteral("math2d") || cell.outputViewMode.isEmpty())
                                              && exportOpts.math2dAsLatex;
                if (usePdflatex && wantsLatexRender && !cell.outputLatex.trimmed().isEmpty()) {
                    const QString svgOut = assetDir.filePath(QStringLiteral("pdf_math_latex_%1.svg").arg(i));
                    const QString body = LatexParser::preprocessMaximaLatex(cell.outputLatex).trimmed();
                    const QString texDoc = LatexEngine::buildDocument(
                        QStringLiteral("\\[\n%1\n\\]").arg(body),
                        snapshot.latexPreamble,
                        QColor(QStringLiteral("#232629")),
                        false);
                    if (pdfLatex.renderSync(texDoc, assetDirPath, svgOut)) {
                        pdfAssets.mathGraphics.insert(i, {svgOut, 0.0, 0.0});
                    }
                }
            } else if (cell.type == CellType::Latex && !cell.input.trimmed().isEmpty() && usePdflatex) {
                const QString svgOut = assetDir.filePath(QStringLiteral("pdf_latex_%1.svg").arg(i));
                const QString texDoc = LatexEngine::buildDocument(
                    cell.input, snapshot.latexPreamble, QColor(QStringLiteral("#232629")));
                if (pdfLatex.renderSync(texDoc, assetDirPath, svgOut)) {
                    pdfAssets.latexGraphics.insert(i, {svgOut, 0.0, 0.0});
                }
            }
        }
    }
    return pdfAssets;
}

WorkspaceManager::ExportResult WorkspaceManager::finalizeExportResult(const ExportSnapshot &snapshot,
                                                                      const QString &format,
                                                                      bool ok,
                                                                      const QString &error)
{
    if (!ok) {
        return {error.isEmpty() ? i18n("Export failed.") : error};
    }
    const bool isReportFormat = format == QStringLiteral("pdf") || format == QStringLiteral("tex")
        || format == QStringLiteral("md");
    return {{},
            isReportFormat ? NotebookExporter::countUnevaluatedMathCells(snapshot.pages) : 0,
            isReportFormat ? NotebookExporter::countUnevaluatedLuaCells(snapshot.pages) : 0};
}

WorkspaceManager::ExportResult WorkspaceManager::writeNotebookExport(const ExportSnapshot &snapshot,
                                                                       const QString &path, const QString &format)
{
    QString err;
    bool ok = false;
    const auto &pages = snapshot.pages;
    const auto &exportOpts = snapshot.options;
    GnuplotEngine gnuplot;
    gnuplot.setGnuplotExecutable(snapshot.gnuplot);
    auto renderPlot = [&](int row, const QString &output, const QString &outputFormat) {
        const auto &plot = snapshot.plots.at(row);
        return plot && plot->render(gnuplot, output, outputFormat, nullptr);
    };

    auto extractedMathIds = [&pages]() {
        QSet<QString> ids;
        for (const ExportPage &page : pages) {
            for (const NotebookCell &c : page.cells) {
                if (c.type == CellType::Plot && !c.boundMathCellId.isEmpty()) {
                    ids.insert(c.boundMathCellId);
                }
            }
        }
        return ids;
    };

    auto renderCompanionPlotAssets = [&](NotebookExportAssets &assets, bool latexSafe) {
        const QSet<QString> extracted = extractedMathIds();
        const QFileInfo fi(path);
        const QString assetDirName = latexSafe
                                         ? NotebookExporter::latexAssetDirName(path)
                                         : (fi.completeBaseName() + QStringLiteral("_assets"));
        const QString assetDirAbs = fi.dir().filePath(assetDirName);
        bool dirCreatedByUs = false;
        const bool dirExistedBefore = QDir(assetDirAbs).exists();

        auto ensureAssetDir = [&]() -> bool {
            if (QDir(assetDirAbs).exists()) return true;
            if (QDir().mkpath(assetDirAbs)) {
                dirCreatedByUs = true;
                return true;
            }
            return false;
        };

        int exportedPlots = 0;
        if (!snapshot.gnuplot.isEmpty()) {
            int globalIndex = 0;
            for (const ExportPage &page : pages) {
                for (const NotebookCell &cell : page.cells) {
                    const int i = globalIndex++;
                    if (cell.type == CellType::Plot) {
                        if (ensureAssetDir()) {
                            const QString fileName = QStringLiteral("plot_%1.png").arg(i + 1);
                            const QString absOut = QDir(assetDirAbs).filePath(fileName);
                            if (renderPlot(i, absOut, QStringLiteral("png"))) {
                                assets.plotGraphics.insert(i, {assetDirName + QLatin1Char('/') + fileName, 0.0, 0.0});
                                ++exportedPlots;
                            }
                        }
                    } else if (cell.type == CellType::Math
                               && !cell.capturedPlotScript.trimmed().isEmpty()
                               && !extracted.contains(cell.id)) {
                        if (ensureAssetDir()) {
                            const QString fileName = QStringLiteral("captured_plot_%1.png").arg(i + 1);
                            const QString absOut = QDir(assetDirAbs).filePath(fileName);
                            if (renderPlot(i, absOut, QStringLiteral("png"))) {
                                assets.capturedPlotGraphics.insert(i, {assetDirName + QLatin1Char('/') + fileName, 0.0, 0.0});
                                ++exportedPlots;
                            }
                        }
                    }
                }
            }
        }
        if (dirCreatedByUs && !dirExistedBefore && exportedPlots == 0) {
            QDir().rmdir(assetDirAbs);
        }
    };

    if (format == QStringLiteral("md")) {
        NotebookExportAssets mdAssets;
        renderCompanionPlotAssets(mdAssets, false);
        ok = NotebookExporter::exportMarkdown(path, snapshot.title, pages, &err, exportOpts, &mdAssets);
    } else if (format == QStringLiteral("tex")) {
        NotebookExportAssets texAssets;
        renderCompanionPlotAssets(texAssets, true);
        ok = NotebookExporter::exportLatex(path, snapshot.title, pages, &err, snapshot.latexPreamble, exportOpts, &texAssets);
    } else if (format == QStringLiteral("mac")) {
        ok = NotebookExporter::exportMaximaScript(path, snapshot.title, pages, &err);
    } else if (format == QStringLiteral("pdf")) {
        QTemporaryDir pdfAssetDir;
        const NotebookExportAssets pdfAssets = pdfAssetDir.isValid()
            ? preparePdfAssets(snapshot, pdfAssetDir.path())
            : NotebookExportAssets{};
        ok = NotebookExporter::exportPdf(path, snapshot.title, pages, &err, exportOpts, &pdfAssets);
    } else {
        err = i18n("Unsupported export format: %1", format);
    }

    return finalizeExportResult(snapshot, format, ok, err);
}

void WorkspaceManager::showExportResult(const QString &path, const ExportResult &result)
{
    if (!result.error.isEmpty()) {
        showNotification(result.error, 3);
    } else if (result.skippedMath > 0 && result.skippedLua > 0) {
        const QString mathMessage = i18np("1 unevaluated Math cell",
                                          "%1 unevaluated Math cells",
                                          result.skippedMath);
        const QString luaMessage = i18np("1 unevaluated Lua cell",
                                         "%1 unevaluated Lua cells",
                                         result.skippedLua);
        showNotification(
            i18n("Exported %1 — %2 and %3 were skipped. Evaluate all cells (Ctrl+Shift+Enter) to include them.",
                 QFileInfo(path).fileName(), mathMessage, luaMessage),
            2);
    } else if (result.skippedMath > 0) {
        showNotification(
            i18np("Exported %2 — 1 unevaluated Math cell was skipped. Evaluate all cells (Ctrl+Shift+Enter) to include it.",
                  "Exported %2 — %1 unevaluated Math cells were skipped. Evaluate all cells (Ctrl+Shift+Enter) to include them.",
                  result.skippedMath,
                  QFileInfo(path).fileName()),
            2);
    } else if (result.skippedLua > 0) {
        showNotification(
            i18np("Exported %2 — 1 unevaluated Lua cell was skipped. Evaluate all cells (Ctrl+Shift+Enter) to include it.",
                  "Exported %2 — %1 unevaluated Lua cells were skipped. Evaluate all cells (Ctrl+Shift+Enter) to include them.",
                  result.skippedLua,
                  QFileInfo(path).fileName()),
            2);
    } else {
        showNotification(i18n("Exported %1", QFileInfo(path).fileName()), 1);
    }
}

QString WorkspaceManager::reserveExportPath(const QString &path)
{
    const QFileInfo target(path);
    QString key = target.canonicalFilePath();
    if (key.isEmpty()) {
        const QString parent = target.dir().canonicalPath();
        key = parent.isEmpty() ? target.absoluteFilePath() : QDir(parent).filePath(target.fileName());
    }
    key = QDir::cleanPath(key);
#ifdef Q_OS_WIN
    key = key.toCaseFolded();
#endif
    if (m_pendingExportPaths.contains(key)) {
        return {};
    }
    m_pendingExportPaths.insert(key);
    return key;
}

QStringList WorkspaceManager::reserveNotebookExportPaths(const QString &path, const QString &format)
{
    const QString key = reserveExportPath(path);
    if (key.isEmpty()) {
        return {};
    }
    if (format != QStringLiteral("md") && format != QStringLiteral("tex")) {
        return {key};
    }

    const QFileInfo target(path);
    const QString assetDirName = (format == QStringLiteral("tex"))
        ? NotebookExporter::latexAssetDirName(path)
        : (target.completeBaseName() + QStringLiteral("_assets"));
    const QString assetDirectory = target.dir().filePath(assetDirName);
    const QString assetKey = reserveExportPath(assetDirectory);
    if (assetKey.isEmpty()) {
        m_pendingExportPaths.remove(key);
        return {};
    }
    return {key, assetKey};
}

bool WorkspaceManager::exportNotebook(NotebookDocument *doc, const QString &rawPath, const QString &format,
                                      QString *errorOut, bool currentPageOnly)
{
    if (!doc || rawPath.isEmpty()) {
        if (errorOut) {
            *errorOut = !doc ? i18n("No notebook to export.") : i18n("No file path given.");
        }
        return false;
    }
    const QString path = pathWithExtension(rawPath, format);
    const QStringList keys = reserveNotebookExportPaths(path, format);
    if (keys.isEmpty()) {
        if (errorOut) {
            *errorOut = i18n("An export to this path is already running.");
        }
        return false;
    }
    const ExportResult result = writeNotebookExport(snapshotForExport(*doc, format, currentPageOnly), path, format);
    for (const auto &key : keys) {
        m_pendingExportPaths.remove(key);
    }
    showExportResult(path, result);
    if (errorOut) {
        *errorOut = result.error;
    }
    return result.error.isEmpty();
}

bool WorkspaceManager::exportNotebookAsync(NotebookDocument *doc, const QString &rawPath, const QString &format,
                                           ExportDone done, bool currentPageOnly)
{
    if (!doc || rawPath.isEmpty()) {
        const QString error = !doc ? i18n("No notebook to export.") : i18n("No file path given.");
        showNotification(error, 3);
        if (done) {
            done(error);
        }
        return false;
    }
    const QString path = pathWithExtension(rawPath, format);
    const QStringList keys = reserveNotebookExportPaths(path, format);
    if (keys.isEmpty()) {
        const QString error = i18n("An export to this path is already running.");
        showNotification(error, 3);
        if (done) {
            done(error);
        }
        return false;
    }

    const auto snapshot = snapshotForExport(*doc, format, currentPageOnly);
    showNotification(i18n("Exporting %1…", QFileInfo(path).fileName()));
    if (format == QStringLiteral("pdf")) {
        // Render external plot/LaTeX SVGs off the GUI thread, then finalize PDF
        // output (QTextDocument / QPdfWriter / MathFormulaRenderer) on the GUI thread.
        auto pdfAssetDir = std::make_shared<QTemporaryDir>();
        const QString assetDirPath = pdfAssetDir->isValid() ? pdfAssetDir->path() : QString();
        auto *watcher = new QFutureWatcher<NotebookExportAssets>(this);
        connect(watcher, &QFutureWatcher<NotebookExportAssets>::finished, this,
                [this, watcher, snapshot, pdfAssetDir, path, format, keys, done] {
                    const NotebookExportAssets pdfAssets = watcher->result();
                    watcher->deleteLater();
                    QString err;
                    const bool ok = NotebookExporter::exportPdf(
                        path, snapshot.title, snapshot.pages, &err, snapshot.options, &pdfAssets);
                    const ExportResult result = finalizeExportResult(snapshot, format, ok, err);
                    for (const auto &key : keys) {
                        m_pendingExportPaths.remove(key);
                    }
                    showExportResult(path, result);
                    if (done) {
                        done(result.error);
                    }
                });
        watcher->setFuture(QtConcurrent::run([snapshot, assetDirPath] {
            return preparePdfAssets(snapshot, assetDirPath);
        }));
        return true;
    }

    auto *watcher = new QFutureWatcher<ExportResult>(this);
    connect(watcher, &QFutureWatcher<ExportResult>::finished, this, [this, watcher, path, keys, done] {
        const auto result = watcher->result();
        watcher->deleteLater();
        for (const auto &key : keys) {
            m_pendingExportPaths.remove(key);
        }
        showExportResult(path, result);
        if (done) {
            done(result.error);
        }
    });
    watcher->setFuture(QtConcurrent::run([snapshot, path, format] {
        return writeNotebookExport(snapshot, path, format);
    }));
    return true;
}

bool WorkspaceManager::exportCurrentNotebook(const QUrl &fileUrl, const QString &format, bool currentPageOnly)
{
    return exportNotebookAsync(currentDocument(), localPathFromUrl(fileUrl), format, {}, currentPageOnly);
}

bool WorkspaceManager::exportPlotAsync(NotebookDocument *doc, int row, const QString &rawPath, const QString &format,
                                       ExportDone done)
{
    const auto plot = doc ? doc->plotExport(row) : std::nullopt;
    const bool formatValid = format == QStringLiteral("svg") || format == QStringLiteral("png");
    const QString path = rawPath.isEmpty() ? QString() : pathWithExtension(rawPath, format);
    if (!plot || !formatValid || path.isEmpty()) {
        const QString error = !plot ? i18n("This cell does not contain a plot to export.")
            : !formatValid ? i18n("Unsupported plot format: %1", format) : i18n("No file path given.");
        showNotification(error, 3);
        if (done) {
            done(error);
        }
        return false;
    }
    const QString key = reserveExportPath(path);
    if (key.isEmpty()) {
        const QString error = i18n("An export to this path is already running.");
        showNotification(error, 3);
        if (done) {
            done(error);
        }
        return false;
    }

    auto *watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, path, key, done] {
        const QString error = watcher->result();
        watcher->deleteLater();
        m_pendingExportPaths.remove(key);
        showNotification(error.isEmpty() ? i18n("Exported plot to %1", QFileInfo(path).fileName()) : error,
                         error.isEmpty() ? 1 : 3);
        if (done) {
            done(error);
        }
    });
    showNotification(i18n("Exporting plot to %1…", QFileInfo(path).fileName()));
    const QString executable = m_settings ? m_settings->resolvedGnuplotPath()
        : QStandardPaths::findExecutable(QStringLiteral("gnuplot"));
    watcher->setFuture(QtConcurrent::run([plot = *plot, path, format, executable] {
        GnuplotEngine engine;
        engine.setGnuplotExecutable(executable);
        QString error;
        if (!plot.render(engine, path, format, &error) && error.isEmpty()) {
            error = i18n("Plot export failed.");
        }
        return error;
    }));
    return true;
}

bool WorkspaceManager::exportCellPlotUrl(int row, const QUrl &fileUrl, const QString &format)
{
    return exportPlotAsync(currentDocument(), row, localPathFromUrl(fileUrl), format);
}

void WorkspaceManager::updateBreezeTheme(const QColor &background,
                                         const QColor &foreground,
                                         const QColor &gridColor,
                                         const QColor &accentColor)
{
    m_currentTheme.background = background;
    m_currentTheme.foreground = foreground;
    m_currentTheme.gridColor = gridColor;
    m_currentTheme.accentColor = accentColor;
    for (NotebookDocument *doc : std::as_const(m_documents)) {
        doc->applyTheme(m_currentTheme);
    }
}

void WorkspaceManager::copyToClipboard(const QString &text)
{
    if (QClipboard *cb = QGuiApplication::clipboard()) {
        cb->setText(text);
        showNotification(i18n("Copied to clipboard"), 0);
    }
}

bool WorkspaceManager::copyCellOutput(int row)
{
    NotebookDocument *doc = currentDocument();
    if (!doc) {
        return false;
    }
    const NotebookCell *cell = doc->cellModel()->cellAt(row);
    if (!cell) {
        return false;
    }
    QClipboard *cb = QGuiApplication::clipboard();
    if (!cb) {
        showNotification(i18n("Clipboard is unavailable."), 3);
        return false;
    }

    if (cell->type == CellType::Lua) {
        if (cell->luaOutput.isEmpty()) {
            return false;
        }
        cb->setText(cell->luaOutput);
        showNotification(i18n("Copied Lua output to clipboard"), 0);
        return true;
    }
    if (cell->type != CellType::Math) {
        return false;
    }

    const QString mode = cell->outputViewMode;
    if (mode == QStringLiteral("maxima")) {
        if (cell->input.trimmed().isEmpty()) {
            return false;
        }
        cb->setText(cell->input);
        showNotification(i18n("Copied Maxima code to clipboard"), 0);
        return true;
    }
    if (mode == QStringLiteral("latex")) {
        if (cell->outputLatex.trimmed().isEmpty()) {
            return false;
        }
        cb->setText(cell->outputLatex);
        showNotification(i18n("Copied LaTeX to clipboard"), 0);
        return true;
    }
    if (mode == QStringLiteral("linear")) {
        if (cell->outputLinear.trimmed().isEmpty()) {
            return false;
        }
        cb->setText(cell->outputLinear);
        showNotification(i18n("Copied linear result to clipboard"), 0);
        return true;
    }
    if (mode == QStringLiteral("unicode2d")) {
        const QString text = !cell->output2D.trimmed().isEmpty() ? cell->output2D : cell->outputLinear;
        if (text.trimmed().isEmpty()) {
            return false;
        }
        cb->setText(text);
        showNotification(i18n("Copied 2D text result to clipboard"), 0);
        return true;
    }

    // Default: "math2d" -> copy tightly-cropped rendered 2D Math image (white background for readability)
    if (!cell->outputLatex.trimmed().isEmpty()) {
        QImage formula = MathFormulaRenderer::renderToImage(
            cell->outputLatex, 18.0, QColor(QStringLiteral("#232629")), 3.0, nullptr, Qt::white);
        if (!formula.isNull()) {
            formula.setDevicePixelRatio(1.0);
            cb->setImage(formula);
            showNotification(i18n("Copied rendered 2D math image to clipboard"), 0);
            return true;
        }
    }

    const QString fallback = !cell->output2D.trimmed().isEmpty() ? cell->output2D : cell->outputLinear;
    if (fallback.trimmed().isEmpty()) {
        return false;
    }
    cb->setText(fallback);
    showNotification(i18n("Copied result to clipboard"), 0);
    return true;
}

bool WorkspaceManager::copyCellPlot(int row, const QString &format)
{
    const auto *doc = currentDocument();
    const auto plot = doc ? doc->plotExport(row) : std::nullopt;
    if (!plot) {
        showNotification(i18n("This cell does not contain a plot to copy."), 3);
        return false;
    }
    const bool svg = format == QStringLiteral("svg");
    if (!svg && format != QStringLiteral("png")) {
        showNotification(i18n("Unsupported plot format: %1", format), 3);
        return false;
    }

    struct ClipboardPlot {
        QString error;
        QByteArray svgBytes;
        QImage image;
    };

    auto *watcher = new QFutureWatcher<ClipboardPlot>(this);
    const auto revision = ++m_plotCopyRevision;
    connect(watcher, &QFutureWatcher<ClipboardPlot>::finished, this, [this, watcher, revision, svg] {
        const auto result = watcher->result();
        watcher->deleteLater();
        if (revision != m_plotCopyRevision) {
            return;
        }
        if (!result.error.isEmpty()) {
            showNotification(result.error, 3);
            return;
        }
        QClipboard *clipboard = QGuiApplication::clipboard();
        if (!clipboard) {
            showNotification(i18n("Clipboard is unavailable."), 3);
            return;
        }
        if (svg) {
            auto *mime = new QMimeData;
            mime->setData(QStringLiteral("image/svg+xml"), result.svgBytes);
            mime->setText(QString::fromUtf8(result.svgBytes));
            clipboard->setMimeData(mime);
            showNotification(i18n("Copied plot SVG to clipboard"));
        } else {
            clipboard->setImage(result.image);
            showNotification(i18n("Copied plot PNG to clipboard"));
        }
    });
    showNotification(i18n("Rendering plot for clipboard…"));
    const QString executable = m_settings ? m_settings->resolvedGnuplotPath()
        : QStandardPaths::findExecutable(QStringLiteral("gnuplot"));
    watcher->setFuture(QtConcurrent::run([plot = *plot, format, svg, executable]() -> ClipboardPlot {
        QTemporaryDir directory;
        if (!directory.isValid()) {
            return {i18n("Failed to create a temporary directory for the plot.")};
        }

        const QString path = directory.filePath(QStringLiteral("plot.") + format);
        GnuplotEngine engine;
        engine.setGnuplotExecutable(executable);
        ClipboardPlot result;
        if (!plot.render(engine, path, format, &result.error)) {
            if (result.error.isEmpty()) {
                result.error = i18n("Plot rendering failed.");
            }
        } else if (svg) {
            QFile file(path);
            if (file.open(QIODevice::ReadOnly)) {
                result.svgBytes = file.readAll();
            }
            if (result.svgBytes.isEmpty()) {
                result.error = i18n("Failed to read the rendered SVG.");
            }
        } else {
            result.image.load(path);
            if (result.image.isNull()) {
                result.error = i18n("Failed to read the rendered PNG.");
            }
        }
        return result;
    }));
    return true;
}

bool WorkspaceManager::exportCellImageUrl(int row, const QUrl &fileUrl)
{
    NotebookDocument *doc = currentDocument();
    if (!doc) return false;
    QString path = localPathFromUrl(fileUrl);
    if (path.isEmpty()) return false;
    if (const NotebookCell *cell = doc->cellModel()->cellAt(row)) {
        if (QFileInfo(path).suffix().isEmpty() && !cell->image.mimeType.isEmpty()) {
            path += QLatin1Char('.') + NotebookDocument::extensionForMimeType(cell->image.mimeType);
        }
    }
    if (!doc->exportImageCell(row, path)) {
        showNotification(doc->lastError(), 3);
        return false;
    }
    showNotification(i18n("Exported image to %1", QFileInfo(path).fileName()), 1);
    return true;
}

bool WorkspaceManager::copyCellImage(int row)
{
    NotebookDocument *doc = currentDocument();
    if (!doc) return false;
    if (!doc->copyImageCellToClipboard(row)) {
        showNotification(i18n("Could not copy image to clipboard"), 3);
        return false;
    }
    showNotification(i18n("Copied image to clipboard"), 0);
    return true;
}
