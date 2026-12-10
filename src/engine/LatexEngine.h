#pragma once

#include <QColor>
#include <QHash>
#include <QObject>
#include <QQueue>
#include <QString>

class QProcess;
class QTimer;

class LatexEngine : public QObject
{
    Q_OBJECT

public:
    explicit LatexEngine(QObject *parent = nullptr);
    ~LatexEngine() override;

    void setPdflatexExecutable(const QString &path);
    QString pdflatexExecutable() const;

    void setDvisvgmExecutable(const QString &path);
    QString dvisvgmExecutable() const;

    bool isAvailable() const;

    // Pure helpers (unit-testable without spawning processes)
    static bool isLikelyBareMath(const QString &source);
    static QString buildDocument(const QString &cellSource,
                                 const QString &notebookPreamble,
                                 const QColor &foregroundColor,
                                 bool wrapBareMath = true);
    static QString extractLatexError(const QString &stdoutText, const QString &stderrText);
    static QString stripMathDelimitersForFallback(const QString &source);

    void renderAsync(const QString &requestId,
                     const QString &texDocument,
                     const QString &workDir,
                     const QString &outputSvgPath);

    bool renderSync(const QString &texDocument,
                    const QString &workDir,
                    const QString &outputSvgPath,
                    QString *errorOut = nullptr) const;

    void cancelRender(const QString &requestId);
    void cancelAll();

Q_SIGNALS:
    void renderFinished(const QString &requestId,
                        const QString &outputSvgPath,
                        const QString &errorMessage);

private:
    struct PendingJob {
        QString requestId;
        QString texDocument;
        QString workDir;
        QString outputSvgPath;
    };

    struct ActiveJob {
        QProcess *process = nullptr;
        QTimer *timer = nullptr;
        QString dviPath;
        QString svgPath;
        int stage = 0; // 0 = pdflatex, 1 = dvisvgm
        bool cancelled = false;
    };

    void startPendingJobs();
    void startRenderJob(const PendingJob &pending);
    void cancelJob(const QString &requestId);
    void finishJob(const QString &requestId, const QString &outputSvgPath, const QString &errorMessage);
    void startDvisvgmStage(const QString &requestId);
    static QString sanitizeJobName(const QString &requestId);

    QString m_pdflatexExecutable;
    QString m_dvisvgmExecutable;
    QHash<QString, ActiveJob *> m_activeJobs;
    QQueue<PendingJob> m_pendingJobs;
    bool m_startingJobs = false;
};
