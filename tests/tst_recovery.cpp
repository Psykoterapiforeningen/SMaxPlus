#include "app/NotebookSerializer.h"
#include "app/WorkspaceManager.h"

#include <KLocalizedString>
#include <QImage>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

class TestRecovery : public QObject
{
    Q_OBJECT

    static QStringList snapshots(const QString &dir)
    {
        return QDir(dir).entryList({QStringLiteral("*.smax")}, QDir::Files);
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        KLocalizedString::setApplicationDomain(QByteArrayLiteral("smaxplus"));
    }

    void interruptedProcess()
    {
        const QString childDirectory = qEnvironmentVariable("SMAX_TEST_RECOVERY_DIRECTORY");
        if (!childDirectory.isEmpty()) {
            WorkspaceManager child(nullptr);
            child.startRecovery(childDirectory);
            child.createNotebook()->cellModel()->updateInput(0, QStringLiteral("integrate(x,x)"));
            child.autosave();
            QTest::qWait(30000); // The parent ends this process without running destructors.
            QFAIL("Parent did not stop the child");
        }

        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QProcess child;
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("SMAX_TEST_RECOVERY_DIRECTORY"), directory.path());
        child.setProcessEnvironment(env);
        child.start(QCoreApplication::applicationFilePath(), {QStringLiteral("interruptedProcess")});
        QVERIFY(child.waitForStarted());
        QTRY_COMPARE_WITH_TIMEOUT(snapshots(directory.path()).size(), 1, 10000);
        child.kill();
        QVERIFY(child.waitForFinished());
        const QFileInfo file(directory.filePath(snapshots(directory.path()).first()));
#ifdef Q_OS_UNIX
        QVERIFY(!(file.permissions() & (QFileDevice::ReadGroup | QFileDevice::ReadOther)));
#endif
        WorkspaceManager next(nullptr);
        next.startRecovery(directory.path());
        QCOMPARE(next.recoveryEntries().size(), 1);
        QVERIFY(next.recoverNotebook(0));
        QCOMPARE(next.currentDocument()->cellModel()->cellAt(0)->input, QStringLiteral("integrate(x,x)"));
    }

    void newNotebookSurvivesTwoCrashes()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        {
            WorkspaceManager first(nullptr);
            first.startRecovery(dir.path());
            auto *doc = first.createNotebook();
            first.autosave();
            QVERIFY(snapshots(dir.path()).isEmpty());
            doc->setTitle(QStringLiteral("Draft"));
            doc->setLatexPreamble(QStringLiteral("% preview"));
            doc->setExportPdfCellFrames(true);
            doc->cellModel()->updateInput(0, QStringLiteral("x:42"));
            first.autosave();
            QTRY_COMPARE(snapshots(dir.path()).size(), 1);
            QVERIFY(doc->isDirty());
            QVERIFY(doc->canUndo());
            QVERIFY(doc->filePath().isEmpty());

            // A second running instance must not offer this notebook.
            WorkspaceManager second(nullptr);
            second.startRecovery(dir.path());
            QVERIFY(second.recoveryEntries().isEmpty());
            doc->cellModel()->updateInput(0, QStringLiteral("x:43"));
            first.autosave();
            SerializedNotebook saved;
            const auto draft = dir.filePath(snapshots(dir.path()).first());
            QTRY_VERIFY(NotebookSerializer::loadFromFile(draft, &saved)
                        && saved.allCells().at(0).input == QStringLiteral("x:43"));
            QCOMPARE(snapshots(dir.path()).size(), 1);
        }
        {
            WorkspaceManager next(nullptr);
            next.startRecovery(dir.path());
            QCOMPARE(next.recoveryEntries().size(), 1);
            const auto entry = next.recoveryEntries().first().toMap();
            QCOMPARE(entry.value(QStringLiteral("title")).toString(), QStringLiteral("Draft"));
            QVERIFY(entry.value(QStringLiteral("modified")).toDateTime().isValid());
            QVERIFY(next.recoverNotebook(0));
            QVERIFY(next.recoveryEntries().isEmpty());
            auto *doc = next.currentDocument();
            QVERIFY(doc->isDirty());
            QVERIFY(doc->filePath().isEmpty());
            QVERIFY(!doc->maximaRunning());
            QVERIFY(!doc->externalLatexAllowed());
            QCOMPARE(doc->latexPreamble(), QStringLiteral("% preview"));
            QVERIFY(doc->exportPdfCellFrames());
            QCOMPARE(doc->cellModel()->cellAt(0)->input, QStringLiteral("x:43"));
            doc->addMathCell();
            doc->undo();
            QVERIFY(doc->isDirty());
            QVERIFY(!next.saveNotebook(doc, dir.filePath(QStringLiteral("missing/file.smax"))));
            QCOMPARE(snapshots(dir.path()).size(), 1);
        }
        WorkspaceManager again(nullptr);
        again.startRecovery(dir.path());
        QVERIFY(again.recoverNotebook(0));
        QVERIFY(again.saveNotebook(again.currentDocument(), dir.filePath(QStringLiteral("final.smax"))));
        QCOMPARE(snapshots(dir.path()), QStringList{QStringLiteral("final.smax")});
    }

    void savedNotebookKeepsOriginalAndLinkedImages()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto recovery = dir.filePath(QStringLiteral("recovery"));
        const auto path = dir.filePath(QStringLiteral("original.smax"));
        const auto imagePath = dir.filePath(QStringLiteral("figure.png"));
        QImage image(4, 4, QImage::Format_ARGB32);
        image.fill(Qt::red);
        QVERIFY(image.save(imagePath));
        {
            WorkspaceManager first(nullptr);
            first.startRecovery(recovery);
            auto *doc = first.createNotebook();
            doc->setTitle(QStringLiteral("Original"));
            QVERIFY(first.saveNotebook(doc, path));
            doc->addImageCell();
            QVERIFY(doc->setImageFromFile(1, imagePath, false));
            doc->setTitle(QStringLiteral("Edited"));
            first.autosave();
        }
        SerializedNotebook original;
        QVERIFY(NotebookSerializer::loadFromFile(path, &original));
        QCOMPARE(original.title, QStringLiteral("Original"));
        QCOMPARE(original.allCells().size(), 1);
        WorkspaceManager next(nullptr);
        next.startRecovery(recovery);
        QCOMPARE(next.recoveryEntries().size(), 1);
        QCOMPARE(next.recoveryEntries().first().toMap().value(QStringLiteral("source")).toString(), path);
        QVERIFY(next.recoverNotebook(0));
        auto *doc = next.currentDocument();
        QCOMPARE(doc->title(), QStringLiteral("Edited"));
        QCOMPARE(doc->cellModel()->cellAt(1)->image.filePath, imagePath);
        QVERIFY(doc->filePath().isEmpty());
        QVERIFY(!next.saveDocument(doc));
        next.closeDocument(doc);
        QVERIFY(snapshots(recovery).isEmpty());
    }

    void multiPageRecoveryRoundTrip()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QString secondPageId;
        {
            WorkspaceManager ws(nullptr);
            ws.startRecovery(dir.path());
            auto *doc = ws.createNotebook();
            doc->setTitle(QStringLiteral("Paged"));
            doc->addPage(QStringLiteral("Second"));
            secondPageId = doc->activePageId();
            doc->cellModel()->updateInput(0, QStringLiteral("second page"));
            ws.autosave();
            QTRY_COMPARE(snapshots(dir.path()).size(), 1);
        }
        WorkspaceManager next(nullptr);
        next.startRecovery(dir.path());
        QCOMPARE(next.recoveryEntries().size(), 1);
        const QVariantMap preview = next.recoveryEntries().first().toMap();
        QCOMPARE(preview.value(QStringLiteral("count")).toInt(), 2);
        QCOMPARE(preview.value(QStringLiteral("pageCount")).toInt(), 2);
        QVERIFY(next.recoverNotebook(0));
        auto *doc = next.currentDocument();
        QCOMPARE(doc->pageCount(), 2);
        QCOMPARE(doc->pageAt(0)->title, QStringLiteral("Page 1"));
        QCOMPARE(doc->pageAt(1)->title, QStringLiteral("Second"));
        QCOMPARE(doc->activePageId(), secondPageId);
        QCOMPARE(doc->cellModel()->cellAt(0)->input, QStringLiteral("second page"));
        QCOMPARE(doc->cellModelForPage(0)->rowCount(), 1);
        QCOMPARE(doc->cellModelForPage(0)->cellAt(0)->input, QString());
    }

    void cleanOrDiscardedTabsLeaveNoRecovery()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        {
            WorkspaceManager ws(nullptr);
            ws.startRecovery(dir.path());
            auto *a = ws.createNotebook();
            auto *b = ws.createNotebook();
            a->addMathCell();
            b->setTitle(QStringLiteral("B"));
            ws.autosave();
            QTRY_COMPARE(snapshots(dir.path()).size(), 2);
            a->undo();
            QVERIFY(!a->isDirty());
            QTRY_COMPARE(snapshots(dir.path()).size(), 1);
            b->setTitle(QStringLiteral("Changed"));
            ws.autosave();
            ws.closeDocument(b);
            a->setTitle(QStringLiteral("Discard on quit"));
            ws.autosave();
            ws.finishRecovery();
        }
        QVERIFY(snapshots(dir.path()).isEmpty());
    }

    void corruptRecoveryRequiresExplicitDiscard()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        {
            WorkspaceManager ws(nullptr);
            ws.startRecovery(dir.path());
            ws.createNotebook()->setTitle(QStringLiteral("Broken"));
            ws.autosave();
        }
        QCOMPARE(snapshots(dir.path()).size(), 1);
        QFile file(dir.filePath(snapshots(dir.path()).first()));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("{");
        file.close();
        WorkspaceManager ws(nullptr);
        ws.startRecovery(dir.path());
        QVERIFY(!ws.recoverNotebook(-1));
        QVERIFY(!ws.recoverNotebook(0));
        QVERIFY(!ws.currentDocument());
        QCOMPARE(ws.recoveryEntries().size(), 1);
        QVERIFY(!ws.notificationText().isEmpty());
        ws.finishRecovery();
        QVERIFY(file.exists());
        ws.discardRecovery(0);
        QVERIFY(!file.exists());
    }

    void externalChangesRequireNewDestination()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        WorkspaceManager ws(nullptr);
        auto *first = ws.createNotebook();
        const auto path = dir.filePath(QStringLiteral("saved.smax"));
        first->setTitle(QStringLiteral("AAAA"));
        QVERIFY(ws.saveNotebook(first, path));
        auto *second = ws.openNotebookFile(path);
        QVERIFY(second);
        first->setTitle(QStringLiteral("BBBB"));
        QVERIFY(ws.saveNotebook(first));
        second->setTitle(QStringLiteral("CCCC"));
        QString error;
        QVERIFY(!ws.saveNotebook(second, path, &error));
        QVERIFY(error.contains(QStringLiteral("Save As")));
        QVERIFY(second->isDirty());
        SerializedNotebook original;
        QVERIFY(NotebookSerializer::loadFromFile(path, &original));
        QCOMPARE(original.title, QStringLiteral("BBBB"));
        QVERIFY(ws.saveNotebook(second, dir.filePath(QStringLiteral("copy.smax"))));
        QVERIFY(QFile::remove(path));
        first->setTitle(QStringLiteral("DDDD"));
        QVERIFY(!ws.saveNotebook(first));
        QVERIFY(!QFile::exists(path));
    }

    void failedCalculationKeepsPreviousOutput()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        {
            WorkspaceManager first(nullptr);
            first.startRecovery(directory.path());
            auto *doc = first.createNotebook();
            auto *session = doc->findChild<MaximaSession *>();
            QVERIFY(session);
            session->setMaximaExecutable(directory.filePath(QStringLiteral("absent-maxima")));
            doc->cellModel()->mutableCellAt(0)->outputLinear = QStringLiteral("4");
            doc->cellModel()->updateInput(0, QStringLiteral("2+3"));
            doc->evaluateCell(0);
            QTRY_VERIFY(!doc->cellModel()->cellAt(0)->busy);
            QVERIFY(!doc->cellModel()->cellAt(0)->errorMessage.isEmpty());
            first.autosave();
        }
        WorkspaceManager next(nullptr);
        next.startRecovery(directory.path());
        QVERIFY(next.recoverNotebook(0));
        const auto *cell = next.currentDocument()->cellModel()->cellAt(0);
        QCOMPARE(cell->input, QStringLiteral("2+3"));
        QCOMPARE(cell->outputLinear, QStringLiteral("4"));
        QVERIFY(!cell->errorMessage.isEmpty());
        QVERIFY(!cell->busy);
        QVERIFY(!next.currentDocument()->maximaRunning());
    }

    void intervalAndFailureRetry()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        AppSettings settings;
        settings.setAutosaveSeconds(0);
        QCOMPARE(AppSettings().autosaveSeconds(), 0);
        WorkspaceManager ws(&settings);
        const auto storage = dir.filePath(QStringLiteral("storage"));
        QFile obstruction(storage);
        QVERIFY(obstruction.open(QIODevice::WriteOnly));
        obstruction.close();
        ws.startRecovery(storage);
        ws.createNotebook()->setTitle(QStringLiteral("Unsaved"));
        ws.autosave();
        QVERIFY(ws.notificationText().isEmpty());
        settings.setAutosaveSeconds(1);
        QTRY_COMPARE(ws.notificationType(), 3);
        QVERIFY(obstruction.remove());
        QTRY_COMPARE(snapshots(storage).size(), 1);
        settings.resetToDefaults();
        QCOMPARE(settings.autosaveSeconds(), 30);
    }
};

QTEST_MAIN(TestRecovery)
#include "tst_recovery.moc"
