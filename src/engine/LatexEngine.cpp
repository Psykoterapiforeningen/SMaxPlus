#include "LatexEngine.h"

#include <KLocalizedString>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QSet>
#include <QTemporaryDir>
#include <QTimer>

namespace {

constexpr int kPdflatexTimeoutMs = 20000;
constexpr int kDvisvgmTimeoutMs = 15000;

const auto kTexFile = QStringLiteral("cell.tex");
const auto kDviFile = QStringLiteral("cell.dvi");
const auto kSvgFile = QStringLiteral("cell.svg");

QString prepareJobDirectory(const QString &workDir)
{
    const QDir dir(workDir);
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        return {};
    }
    return dir.absoluteFilePath(QStringLiteral("latex-XXXXXX"));
}

void startPdfLatex(QProcess &process, const QString &executable, const QString &directory)
{
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("openin_any"), QStringLiteral("p"));
    environment.insert(QStringLiteral("openout_any"), QStringLiteral("p"));
    environment.remove(QStringLiteral("TEXMFOUTPUT"));
    process.setProcessEnvironment(environment);
    process.setWorkingDirectory(directory);
    process.start(executable, {
        QStringLiteral("-no-shell-escape"),
        QStringLiteral("-no-parse-first-line"),
        QStringLiteral("-interaction=nonstopmode"),
        QStringLiteral("-halt-on-error"),
        QStringLiteral("-output-format=dvi"),
        kTexFile,
    });
}

void startDvisvgm(QProcess &process, const QString &executable, const QString &directory)
{
    process.setWorkingDirectory(directory);
    process.start(executable, {
        QStringLiteral("--no-fonts"),
        QStringLiteral("--no-specials=ps,dvisvgm,pdf,em,html,tpic"),
        QStringLiteral("--exact-bbox"),
        QStringLiteral("--bbox=2pt"),
        QStringLiteral("--scale=1.65"),
        QStringLiteral("-o"),
        kSvgFile,
        kDviFile,
    });
}

bool publishSvg(const QString &directory, const QString &outputPath)
{
    const QString svgPath = QDir(directory).filePath(kSvgFile);
    return QFileInfo(svgPath).size() > 0 && QFile::copy(svgPath, outputPath);
}

bool isMathInnerEnvironment(const QString &envName)
{
    static const QSet<QString> kInnerEnvs = {
        QStringLiteral("matrix"),
        QStringLiteral("pmatrix"),
        QStringLiteral("bmatrix"),
        QStringLiteral("Bmatrix"),
        QStringLiteral("vmatrix"),
        QStringLiteral("Vmatrix"),
        QStringLiteral("smallmatrix"),
        QStringLiteral("cases"),
        QStringLiteral("dcases"),
        QStringLiteral("rcases"),
        QStringLiteral("aligned"),
        QStringLiteral("alignedat"),
        QStringLiteral("gathered"),
        QStringLiteral("split"),
        QStringLiteral("array"),
        QStringLiteral("subarray"),
    };
    return kInnerEnvs.contains(envName);
}

} // namespace

LatexEngine::LatexEngine(QObject *parent)
    : QObject(parent)
{
}

LatexEngine::~LatexEngine()
{
    cancelAll();
}

void LatexEngine::setPdflatexExecutable(const QString &path)
{
    m_pdflatexExecutable = path;
}

QString LatexEngine::pdflatexExecutable() const
{
    return m_pdflatexExecutable;
}

void LatexEngine::setDvisvgmExecutable(const QString &path)
{
    m_dvisvgmExecutable = path;
}

QString LatexEngine::dvisvgmExecutable() const
{
    return m_dvisvgmExecutable;
}

bool LatexEngine::isAvailable() const
{
    return !m_pdflatexExecutable.trimmed().isEmpty()
        && !m_dvisvgmExecutable.trimmed().isEmpty();
}

bool LatexEngine::isLikelyBareMath(const QString &source)
{
    const QString s = source.trimmed();
    if (s.isEmpty()) {
        return false;
    }

    // Explicit math delimiters or LaTeX document/prose commands mean body mode.
    if (s.contains(QLatin1Char('$'))
        || s.contains(QStringLiteral("\\["))
        || s.contains(QStringLiteral("\\("))) {
        return false;
    }

    static const QRegularExpression kProseCmdRe(
        QStringLiteral(R"(\\(?:section|subsection|subsubsection|paragraph|chapter|textbf|textit|emph|item|noindent|par|documentclass|usepackage|title|author|maketitle|centering|caption|label|ref|cite)\b)"));
    if (kProseCmdRe.match(s).hasMatch()) {
        return false;
    }

    // Check \begin{env}: top-level environments (align, equation, tabular, tikzpicture, itemize, ...)
    // must stay in body mode; math-inner environments (pmatrix, cases, aligned, ...) need math mode.
    static const QRegularExpression kBeginEnvRe(QStringLiteral(R"(\\begin\{([^}]+)\})"));
    auto it = kBeginEnvRe.globalMatch(s);
    while (it.hasNext()) {
        const QString envName = it.next().captured(1).trimmed();
        if (!isMathInnerEnvironment(envName)) {
            return false;
        }
    }

    // Check for multi-word natural prose without math tokens (\, ^, _, =, +, *, /, <, >).
    const bool hasMathSignals = s.contains(QLatin1Char('\\'))
        || s.contains(QLatin1Char('^'))
        || s.contains(QLatin1Char('_'))
        || s.contains(QLatin1Char('='))
        || s.contains(QLatin1Char('+'))
        || s.contains(QLatin1Char('*'))
        || s.contains(QLatin1Char('/'))
        || s.contains(QLatin1Char('<'))
        || s.contains(QLatin1Char('>'));

    if (!hasMathSignals) {
        static const QRegularExpression kWordRe(QStringLiteral(R"(\b[A-Za-z]{2,}\b)"));
        int wordCount = 0;
        auto wit = kWordRe.globalMatch(s);
        while (wit.hasNext()) {
            wit.next();
            if (++wordCount >= 2) {
                return false;
            }
        }
    }

    return true;
}

QString LatexEngine::buildDocument(const QString &cellSource,
                                   const QString &notebookPreamble,
                                   const QColor &foregroundColor,
                                   bool wrapBareMath)
{
    const QColor fg = foregroundColor.isValid() ? foregroundColor : QColor(QStringLiteral("#232629"));
    const QString hexFg = fg.name(QColor::HexRgb).mid(1).toUpper();

    QString doc;
    doc += QStringLiteral(
        "\\documentclass[12pt]{article}\n"
        "\\usepackage[utf8]{inputenc}\n"
        "\\usepackage{amsmath,amssymb,mathtools,xcolor}\n"
        "\\pagestyle{empty}\n"
        "\\setlength{\\textwidth}{42em}\n"
        "\\setlength{\\parindent}{0pt}\n");

    const QString trimmedPreamble = notebookPreamble.trimmed();
    if (!trimmedPreamble.isEmpty()) {
        doc += QStringLiteral("% Notebook LaTeX preamble\n");
        doc += trimmedPreamble + QLatin1Char('\n');
    }

    doc += QStringLiteral("\\definecolor{smaxfg}{HTML}{%1}\n").arg(hexFg);
    doc += QStringLiteral("\\begin{document}\n\\color{smaxfg}\n");

    const QString trimmedBody = cellSource.trimmed();
    if (wrapBareMath && isLikelyBareMath(trimmedBody)) {
        doc += QStringLiteral("\\[\n%1\n\\]\n").arg(trimmedBody);
    } else {
        doc += trimmedBody + QLatin1Char('\n');
    }

    doc += QStringLiteral("\\end{document}\n");
    return doc;
}

QString LatexEngine::extractLatexError(const QString &stdoutText, const QString &stderrText)
{
    const QString combined = stdoutText + QLatin1Char('\n') + stderrText;
    const QStringList lines = combined.split(QLatin1Char('\n'));

    QStringList extracted;
    for (int i = 0; i < lines.size(); ++i) {
        const QString line = lines[i].trimmed();
        if (line.startsWith(QStringLiteral("! "))) {
            extracted.append(line.mid(2).trimmed());
            // Capture the immediate line-number context if present (e.g. "l.14 ...")
            for (int j = i + 1; j < std::min(i + 5, static_cast<int>(lines.size())); ++j) {
                const QString ctx = lines[j].trimmed();
                if (ctx.startsWith(QStringLiteral("l."))) {
                    extracted.append(ctx);
                    break;
                }
            }
            if (extracted.size() >= 4) {
                break;
            }
        }
    }

    if (!extracted.isEmpty()) {
        return extracted.join(QLatin1Char('\n'));
    }

    // Fallback: take the last non-empty lines from stderr or stdout
    QStringList tail;
    for (int i = lines.size() - 1; i >= 0 && tail.size() < 4; --i) {
        const QString t = lines[i].trimmed();
        if (!t.isEmpty() && !t.startsWith(QStringLiteral("Transcript written on"))) {
            tail.prepend(t);
        }
    }
    return tail.isEmpty() ? QStringLiteral("LaTeX compilation failed.") : tail.join(QLatin1Char('\n'));
}

QString LatexEngine::stripMathDelimitersForFallback(const QString &source)
{
    QString s = source.trimmed();
    if (s.startsWith(QStringLiteral("$$")) && s.endsWith(QStringLiteral("$$")) && s.size() >= 4) {
        return s.mid(2, s.size() - 4).trimmed();
    }
    if (s.startsWith(QStringLiteral("\\[")) && s.endsWith(QStringLiteral("\\]")) && s.size() >= 4) {
        return s.mid(2, s.size() - 4).trimmed();
    }
    if (s.startsWith(QStringLiteral("\\(")) && s.endsWith(QStringLiteral("\\)")) && s.size() >= 4) {
        return s.mid(2, s.size() - 4).trimmed();
    }
    if (s.startsWith(QLatin1Char('$')) && s.endsWith(QLatin1Char('$')) && s.size() >= 2
        && s.indexOf(QLatin1Char('$'), 1) == s.size() - 1) {
        return s.mid(1, s.size() - 2).trimmed();
    }
    return s;
}

void LatexEngine::cancelAll()
{
    const QStringList keys = m_activeJobs.keys();
    for (const QString &key : keys) {
        cancelJob(key);
    }
}

void LatexEngine::cancelJob(const QString &requestId)
{
    auto it = m_activeJobs.find(requestId);
    if (it == m_activeJobs.end()) {
        return;
    }
    ActiveJob *job = it.value();
    m_activeJobs.erase(it);
    job->cancelled = true;
    if (job->timer) {
        job->timer->stop();
        job->timer->deleteLater();
    }
    if (job->process) {
        job->process->disconnect(this);
        if (job->process->state() != QProcess::NotRunning) {
            job->process->kill();
            job->process->waitForFinished(1000);
        }
        job->process->deleteLater();
    }
    delete job;
}

void LatexEngine::finishJob(const QString &requestId,
                            const QString &outputSvgPath,
                            const QString &errorMessage)
{
    auto it = m_activeJobs.find(requestId);
    if (it != m_activeJobs.end()) {
        ActiveJob *job = it.value();
        m_activeJobs.erase(it);
        if (job->timer) {
            job->timer->stop();
            job->timer->deleteLater();
        }
        if (job->process) {
            job->process->disconnect(this);
            job->process->deleteLater();
        }
        delete job;
    }
    Q_EMIT renderFinished(requestId, outputSvgPath, errorMessage);
}

void LatexEngine::renderAsync(const QString &requestId,
                              const QString &texDocument,
                              const QString &workDir,
                              const QString &outputSvgPath)
{
    cancelJob(requestId);

    if (m_pdflatexExecutable.trimmed().isEmpty()) {
        Q_EMIT renderFinished(requestId, QString(), QStringLiteral("pdflatex executable is not configured or not found."));
        return;
    }
    if (m_dvisvgmExecutable.trimmed().isEmpty()) {
        Q_EMIT renderFinished(requestId, QString(), QStringLiteral("dvisvgm executable is not configured or not found."));
        return;
    }

    const QString jobTemplate = prepareJobDirectory(workDir);
    auto directory = jobTemplate.isEmpty() ? nullptr : std::make_unique<QTemporaryDir>(jobTemplate);
    if (!directory || !directory->isValid()) {
        Q_EMIT renderFinished(requestId, {}, i18n("Could not create temporary LaTeX working directory."));
        return;
    }

    QFile::remove(outputSvgPath);
    {
        QFile f(directory->filePath(kTexFile));
        const auto texBytes = texDocument.toUtf8();
        if (!f.open(QIODevice::WriteOnly) || f.write(texBytes) != texBytes.size() || !f.flush()) {
            Q_EMIT renderFinished(requestId, {}, i18n("Failed to write temporary LaTeX file: %1", f.errorString()));
            return;
        }
    }

    auto *job = new ActiveJob();
    job->directory = std::move(directory);
    job->svgPath = outputSvgPath;

    auto *proc = new QProcess(this);
    job->process = proc;

    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    job->timer = timer;

    m_activeJobs.insert(requestId, job);

    connect(timer, &QTimer::timeout, this, [this, requestId]() {
        auto it = m_activeJobs.find(requestId);
        if (it == m_activeJobs.end()) {
            return;
        }
        ActiveJob *j = it.value();
        const QString stageName = (j->stage == 0) ? QStringLiteral("pdflatex") : QStringLiteral("dvisvgm");
        if (j->process && j->process->state() != QProcess::NotRunning) {
            j->process->disconnect(this);
            j->process->kill();
            j->process->waitForFinished(1000);
        }
        finishJob(requestId, QString(), QStringLiteral("%1 timed out.").arg(stageName));
    });

    connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this, requestId, proc](int exitCode, QProcess::ExitStatus exitStatus) {
                auto it = m_activeJobs.find(requestId);
                if (it == m_activeJobs.end() || it.value()->cancelled) {
                    return;
                }
                ActiveJob *j = it.value();
                const QString out = QString::fromUtf8(proc->readAllStandardOutput());
                const QString err = QString::fromUtf8(proc->readAllStandardError());

                if (exitStatus != QProcess::NormalExit || exitCode != 0) {
                    finishJob(requestId, QString(), extractLatexError(out, err));
                    return;
                }
                if (!QFileInfo::exists(j->directory->filePath(kDviFile))) {
                    finishJob(requestId, QString(), QStringLiteral("pdflatex completed without producing a DVI file."));
                    return;
                }
                startDvisvgmStage(requestId);
            });

    connect(proc, &QProcess::errorOccurred, this, [this, requestId, proc](QProcess::ProcessError) {
        auto it = m_activeJobs.find(requestId);
        if (it == m_activeJobs.end() || it.value()->cancelled) {
            return;
        }
        finishJob(requestId, QString(), QStringLiteral("Failed to run pdflatex: %1").arg(proc->errorString()));
    });

    timer->start(kPdflatexTimeoutMs);
    startPdfLatex(*proc, m_pdflatexExecutable, job->directory->path());
}

void LatexEngine::startDvisvgmStage(const QString &requestId)
{
    auto it = m_activeJobs.find(requestId);
    if (it == m_activeJobs.end()) {
        return;
    }
    ActiveJob *job = it.value();
    if (job->process) {
        job->process->disconnect(this);
        job->process->deleteLater();
    }

    job->stage = 1;
    auto *proc = new QProcess(this);
    job->process = proc;

    connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this, requestId, proc](int exitCode, QProcess::ExitStatus exitStatus) {
                auto jit = m_activeJobs.find(requestId);
                if (jit == m_activeJobs.end() || jit.value()->cancelled) {
                    return;
                }
                ActiveJob *j = jit.value();
                const QString err = QString::fromUtf8(proc->readAllStandardError()).trimmed();
                if (exitStatus != QProcess::NormalExit || exitCode != 0) {
                    finishJob(requestId, QString(), err.isEmpty() ? QStringLiteral("dvisvgm failed to convert DVI to SVG.") : err);
                    return;
                }
                if (!publishSvg(j->directory->path(), j->svgPath)) {
                    finishJob(requestId, {}, i18n("Could not save the rendered LaTeX SVG."));
                    return;
                }
                finishJob(requestId, j->svgPath, QString());
            });

    connect(proc, &QProcess::errorOccurred, this, [this, requestId, proc](QProcess::ProcessError) {
        auto jit = m_activeJobs.find(requestId);
        if (jit == m_activeJobs.end() || jit.value()->cancelled) {
            return;
        }
        finishJob(requestId, QString(), QStringLiteral("Failed to run dvisvgm: %1").arg(proc->errorString()));
    });

    if (job->timer) {
        job->timer->start(kDvisvgmTimeoutMs);
    }

    startDvisvgm(*proc, m_dvisvgmExecutable, job->directory->path());
}

bool LatexEngine::renderSync(const QString &texDocument,
                             const QString &workDir,
                             const QString &outputSvgPath,
                             QString *errorOut) const
{
    if (!isAvailable()) {
        if (errorOut) {
            *errorOut = QStringLiteral("pdflatex or dvisvgm is not available.");
        }
        return false;
    }

    const QString jobTemplate = prepareJobDirectory(workDir);
    QTemporaryDir directory(jobTemplate);
    if (jobTemplate.isEmpty() || !directory.isValid()) {
        if (errorOut) {
            *errorOut = i18n("Could not create temporary LaTeX working directory.");
        }
        return false;
    }

    QFile::remove(outputSvgPath);

    {
        QFile f(directory.filePath(kTexFile));
        const auto texBytes = texDocument.toUtf8();
        if (!f.open(QIODevice::WriteOnly) || f.write(texBytes) != texBytes.size() || !f.flush()) {
            if (errorOut) {
                *errorOut = f.errorString();
            }
            return false;
        }
    }

    QProcess pdfProc;
    startPdfLatex(pdfProc, m_pdflatexExecutable, directory.path());
    if (!pdfProc.waitForFinished(kPdflatexTimeoutMs)) {
        pdfProc.kill();
        if (errorOut) {
            *errorOut = QStringLiteral("pdflatex timed out.");
        }
        return false;
    }
    if (pdfProc.exitStatus() != QProcess::NormalExit || pdfProc.exitCode() != 0 || !QFileInfo::exists(directory.filePath(kDviFile))) {
        if (errorOut) {
            *errorOut = extractLatexError(
                QString::fromUtf8(pdfProc.readAllStandardOutput()),
                QString::fromUtf8(pdfProc.readAllStandardError()));
        }
        return false;
    }

    QProcess svgProc;
    startDvisvgm(svgProc, m_dvisvgmExecutable, directory.path());
    if (!svgProc.waitForFinished(kDvisvgmTimeoutMs)) {
        svgProc.kill();
        if (errorOut) {
            *errorOut = QStringLiteral("dvisvgm timed out.");
        }
        return false;
    }
    if (svgProc.exitStatus() != QProcess::NormalExit || svgProc.exitCode() != 0
        || !publishSvg(directory.path(), outputSvgPath)) {
        if (errorOut) {
            const QString err = QString::fromUtf8(svgProc.readAllStandardError()).trimmed();
            *errorOut = err.isEmpty() ? QStringLiteral("dvisvgm failed to convert DVI to SVG.") : err;
        }
        return false;
    }

    return true;
}
