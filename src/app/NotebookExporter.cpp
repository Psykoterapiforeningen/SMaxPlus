#include "NotebookExporter.h"
#include "engine/LatexEngine.h"
#include "math/LatexParser.h"

#include <QFile>
#include <QPageSize>
#include <QPrinter>
#include <QTextDocument>

namespace {

bool writeUtf8File(const QString &path, const QString &text, QString *errorOut)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        if (errorOut) {
            *errorOut = QStringLiteral("Could not write to %1: %2").arg(path, f.errorString());
        }
        return false;
    }
    f.write(text.toUtf8());
    return true;
}

QString escapeHtml(const QString &s)
{
    return s.toHtmlEscaped();
}

QString escapeLatexProse(const QString &s)
{
    QString out = s;
    out.replace(QLatin1Char('\\'), QStringLiteral("\\textbackslash{}"));
    out.replace(QLatin1Char('&'), QStringLiteral("\\&"));
    out.replace(QLatin1Char('%'), QStringLiteral("\\%"));
    out.replace(QLatin1Char('$'), QStringLiteral("\\$"));
    out.replace(QLatin1Char('#'), QStringLiteral("\\#"));
    out.replace(QLatin1Char('_'), QStringLiteral("\\_"));
    out.replace(QLatin1Char('{'), QStringLiteral("\\{"));
    out.replace(QLatin1Char('}'), QStringLiteral("\\}"));
    return out;
}

} // namespace

QString NotebookExporter::toMarkdown(const QString &title, const QVector<NotebookCell> &cells)
{
    QString out;
    out += QStringLiteral("# %1\n\n").arg(title);

    for (const NotebookCell &c : cells) {
        if (c.type == CellType::Markdown) {
            out += c.input.trimmed() + QStringLiteral("\n\n");
        } else if (c.type == CellType::Latex) {
            const QString body = c.input.trimmed();
            if (!body.isEmpty()) {
                if (LatexEngine::isLikelyBareMath(body)) {
                    out += QStringLiteral("$$\n%1\n$$\n\n").arg(body);
                } else {
                    out += QStringLiteral("```latex\n%1\n```\n\n").arg(body);
                }
            }
        } else if (c.type == CellType::Math) {
            out += QStringLiteral("```maxima\n%1\n```\n\n").arg(c.input.trimmed());
            if (!c.outputLatex.trimmed().isEmpty()) {
                out += QStringLiteral("$$\n%1\n$$\n\n").arg(LatexParser::preprocessMaximaLatex(c.outputLatex));
            } else if (!c.outputLinear.trimmed().isEmpty()) {
                out += QStringLiteral("```\n%1\n```\n\n").arg(c.outputLinear.trimmed());
            }
            if (!c.errorMessage.trimmed().isEmpty()) {
                out += QStringLiteral("> **Error:** `%1`\n\n").arg(c.errorMessage.trimmed());
            }
        } else if (c.type == CellType::Plot) {
            const QString heading = c.plot.title.trimmed().isEmpty()
                                        ? QStringLiteral("Gnuplot (%1)").arg(c.plot.mode)
                                        : c.plot.title.trimmed();
            out += QStringLiteral("### %1\n\n").arg(heading);
            if (c.plot.mode == QStringLiteral("script")) {
                out += QStringLiteral("```gnuplot\n%1\n```\n\n").arg(c.plot.rawScript.trimmed());
            } else {
                out += QStringLiteral("- **Mode:** `%1`\n- **Expressions:** `%2`\n- **X Range:** `[%3, %4]`\n\n")
                           .arg(c.plot.mode, c.plot.expressions)
                           .arg(c.plot.xMin)
                           .arg(c.plot.xMax);
            }
        }
    }
    return out;
}

QString NotebookExporter::toLatex(const QString &title,
                                  const QVector<NotebookCell> &cells,
                                  const QString &latexPreamble)
{
    QString out;
    out += QStringLiteral(
        "\\documentclass[11pt,a4paper]{article}\n"
        "\\usepackage[utf8]{inputenc}\n"
        "\\usepackage{amsmath,amssymb,mathtools,xcolor}\n"
        "\\usepackage{listings}\n"
        "\\usepackage{geometry}\n"
        "\\geometry{margin=2.2cm}\n");
    if (!latexPreamble.trimmed().isEmpty()) {
        out += QStringLiteral("% Notebook LaTeX preamble\n") + latexPreamble.trimmed() + QLatin1Char('\n');
    }
    out += QStringLiteral(
        "\\title{%1}\n"
        "\\date{\\today}\n"
        "\\begin{document}\n"
        "\\maketitle\n\n").arg(escapeLatexProse(title));

    for (const NotebookCell &c : cells) {
        if (c.type == CellType::Markdown) {
            for (const QString &line : c.input.split(QLatin1Char('\n'))) {
                const QString t = line.trimmed();
                if (t.startsWith(QStringLiteral("### "))) {
                    out += QStringLiteral("\\subsubsection*{%1}\n").arg(escapeLatexProse(t.mid(4)));
                } else if (t.startsWith(QStringLiteral("## "))) {
                    out += QStringLiteral("\\subsection*{%1}\n").arg(escapeLatexProse(t.mid(3)));
                } else if (t.startsWith(QStringLiteral("# "))) {
                    out += QStringLiteral("\\section*{%1}\n").arg(escapeLatexProse(t.mid(2)));
                } else if (!t.isEmpty()) {
                    out += escapeLatexProse(t) + QStringLiteral("\n\n");
                }
            }
        } else if (c.type == CellType::Latex) {
            const QString body = c.input.trimmed();
            if (!body.isEmpty()) {
                if (LatexEngine::isLikelyBareMath(body)) {
                    out += QStringLiteral("\\[\n%1\n\\]\n\n").arg(body);
                } else {
                    out += body + QStringLiteral("\n\n");
                }
            }
        } else if (c.type == CellType::Math) {
            out += QStringLiteral("\\begin{verbatim}\n%1\n\\end{verbatim}\n").arg(c.input.trimmed());
            if (!c.outputLatex.trimmed().isEmpty()) {
                out += QStringLiteral("\\[\n%1\n\\]\n\n").arg(LatexParser::preprocessMaximaLatex(c.outputLatex));
            }
        } else if (c.type == CellType::Plot) {
            const QString heading = c.plot.title.trimmed().isEmpty()
                                        ? QStringLiteral("Plot")
                                        : c.plot.title.trimmed();
            out += QStringLiteral("\\paragraph{%1}\n").arg(escapeLatexProse(heading));
            out += QStringLiteral("\\begin{verbatim}\n%1\n\\end{verbatim}\n\n")
                       .arg(c.plotGeneratedScript.trimmed().isEmpty() ? c.plot.expressions : c.plotGeneratedScript.trimmed());
        }
    }

    out += QStringLiteral("\\end{document}\n");
    return out;
}

QString NotebookExporter::toMaximaScript(const QString &title, const QVector<NotebookCell> &cells)
{
    QString out;
    out += QStringLiteral("/* SMaxPlus Maxima Export: %1 */\n\n").arg(title);

    for (const NotebookCell &c : cells) {
        if (c.type == CellType::Markdown || c.type == CellType::Latex) {
            QString safe = c.input.trimmed();
            safe.replace(QStringLiteral("*/"), QStringLiteral("* /"));
            out += QStringLiteral("/*\n%1\n*/\n\n").arg(safe);
        } else if (c.type == CellType::Math) {
            QString expr = c.input.trimmed();
            if (expr.isEmpty()) continue;
            if (!expr.endsWith(QLatin1Char(';')) && !expr.endsWith(QLatin1Char('$'))) {
                expr.append(QLatin1Char(';'));
            }
            out += expr + QStringLiteral("\n\n");
        } else if (c.type == CellType::Plot && c.plot.mode != QStringLiteral("script")) {
            out += QStringLiteral("/* Plot Cell (%1): %2 */\n").arg(c.plot.mode, c.plot.expressions);
            if (c.plot.mode == QStringLiteral("plot2d")) {
                out += QStringLiteral("plot2d([%1], [x, %2, %3]);\n\n")
                           .arg(c.plot.expressions)
                           .arg(c.plot.xMin)
                           .arg(c.plot.xMax);
            } else if (c.plot.mode == QStringLiteral("plot3d")) {
                out += QStringLiteral("plot3d(%1, [x, %2, %3], [y, %2, %3]);\n\n")
                           .arg(c.plot.expressions)
                           .arg(c.plot.xMin)
                           .arg(c.plot.xMax);
            }
        }
    }
    return out;
}

bool NotebookExporter::exportMarkdown(const QString &filePath,
                                      const QString &title,
                                      const QVector<NotebookCell> &cells,
                                      QString *errorOut)
{
    return writeUtf8File(filePath, toMarkdown(title, cells), errorOut);
}

bool NotebookExporter::exportLatex(const QString &filePath,
                                   const QString &title,
                                   const QVector<NotebookCell> &cells,
                                   QString *errorOut,
                                   const QString &latexPreamble)
{
    return writeUtf8File(filePath, toLatex(title, cells, latexPreamble), errorOut);
}

bool NotebookExporter::exportMaximaScript(const QString &filePath,
                                          const QString &title,
                                          const QVector<NotebookCell> &cells,
                                          QString *errorOut)
{
    return writeUtf8File(filePath, toMaximaScript(title, cells), errorOut);
}

bool NotebookExporter::exportPdf(const QString &filePath,
                                 const QString &title,
                                 const QVector<NotebookCell> &cells,
                                 QString *errorOut)
{
    QString html;
    html += QStringLiteral(
        "<html><head><style>"
        "body { font-family: 'Noto Sans', sans-serif; color: #232629; font-size: 10.5pt; }"
        "h1 { color: #1d6fa5; border-bottom: 2px solid #3daee9; padding-bottom: 4px; }"
        ".cell { border: 1px solid #d3dae3; border-radius: 6px; padding: 10px; margin: 10px 0; background: #fcfcfc; }"
        ".badge { color: #3daee9; font-weight: bold; font-family: monospace; font-size: 9pt; }"
        "pre.in { background: #eff0f1; padding: 8px; border-radius: 4px; font-family: monospace; }"
        "pre.out { background: #ffffff; padding: 8px; border-left: 3px solid #3daee9; font-family: monospace; }"
        ".err { color: #da4453; font-family: monospace; }"
        "</style></head><body>");
    html += QStringLiteral("<h1>%1</h1>").arg(escapeHtml(title));

    for (const NotebookCell &c : cells) {
        if (c.type == CellType::Markdown) {
            QTextDocument mdDoc;
            mdDoc.setMarkdown(c.input);
            html += QStringLiteral("<div class='cell'>%1</div>").arg(mdDoc.toHtml());
        } else if (c.type == CellType::Latex) {
            html += QStringLiteral("<div class='cell'>");
            if (!c.latexSvgPath.isEmpty() && QFile::exists(c.latexSvgPath)) {
                html += QStringLiteral("<p><img src=\"file://%1\"/></p>").arg(escapeHtml(c.latexSvgPath));
            } else {
                html += QStringLiteral("<pre class='out'>%1</pre>").arg(escapeHtml(c.input.trimmed()));
            }
            html += QStringLiteral("</div>");
        } else if (c.type == CellType::Math) {
            html += QStringLiteral("<div class='cell'>");
            html += QStringLiteral("<div class='badge'>[%1] Maxima</div>").arg(c.executionCount > 0 ? QString::number(c.executionCount) : QStringLiteral(" "));
            html += QStringLiteral("<pre class='in'>%1</pre>").arg(escapeHtml(c.input));
            if (!c.output2D.trimmed().isEmpty()) {
                html += QStringLiteral("<pre class='out'>%1</pre>").arg(escapeHtml(c.output2D));
            } else if (!c.outputLinear.trimmed().isEmpty()) {
                html += QStringLiteral("<pre class='out'>%1</pre>").arg(escapeHtml(c.outputLinear));
            }
            if (!c.errorMessage.trimmed().isEmpty()) {
                html += QStringLiteral("<div class='err'>%1</div>").arg(escapeHtml(c.errorMessage));
            }
            if (!c.capturedPlotSvgPath.isEmpty() && QFile::exists(c.capturedPlotSvgPath)) {
                html += QStringLiteral("<p><img src=\"file://%1\" width=\"500\"/></p>").arg(escapeHtml(c.capturedPlotSvgPath));
            }
            html += QStringLiteral("</div>");
        } else if (c.type == CellType::Plot) {
            html += QStringLiteral("<div class='cell'>");
            const QString heading = c.plot.title.trimmed().isEmpty() ? c.plot.expressions : c.plot.title;
            html += QStringLiteral("<div class='badge'>Gnuplot (%1) — %2</div>")
                        .arg(escapeHtml(c.plot.mode), escapeHtml(heading));
            if (!c.plotSvgPath.isEmpty() && QFile::exists(c.plotSvgPath)) {
                html += QStringLiteral("<p><img src=\"file://%1\" width=\"500\"/></p>").arg(escapeHtml(c.plotSvgPath));
            } else {
                html += QStringLiteral("<pre class='in'>%1</pre>")
                            .arg(escapeHtml(c.plot.mode == QStringLiteral("script") ? c.plot.rawScript : c.plot.expressions));
            }
            html += QStringLiteral("</div>");
        }
    }
    html += QStringLiteral("</body></html>");

    QPrinter printer(QPrinter::HighResolution);
    printer.setOutputFormat(QPrinter::PdfFormat);
    printer.setPageSize(QPageSize(QPageSize::A4));
    printer.setOutputFileName(filePath);

    QTextDocument doc;
    doc.setHtml(html);
    doc.print(&printer);

    if (!QFile::exists(filePath)) {
        if (errorOut) {
            *errorOut = QStringLiteral("Failed to write PDF file %1.").arg(filePath);
        }
        return false;
    }
    return true;
}
