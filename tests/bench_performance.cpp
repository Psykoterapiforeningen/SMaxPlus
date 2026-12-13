// One workload per process so peak RSS is independent of previous workloads.
#include "app/NotebookDocument.h"
#include "app/NotebookSerializer.h"
#include "engine/MaximaReference.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <cstdio>
#include <sys/resource.h>
#include <utility>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QString op = app.arguments().value(1);
    const int n = app.arguments().value(2).toInt();
    QTemporaryDir tmp;
    if (!tmp.isValid() || n <= 0) return 1;

    const QString path = tmp.filePath(QStringLiteral("file.smax"));
    MaximaReference ref;
    NotebookDocument doc(nullptr);
    QVector<NotebookCell> cells;
    QStringList symbols;
    QString script = QStringLiteral("set title \"test\"\nplot '-' with lines\n");
    if (op == u"plot") {
        script += QStringLiteral("  1.234567890123  4.567890123  7.890123456\n").repeated(n);
        script += QStringLiteral("e\nunset output\n");
    } else if (op == u"search" || op == u"completion") {
        for (int i = n; i >= 1; --i) {
            symbols.append(QStringLiteral("symbol_%1").arg(i));
        }
    } else if (op == u"append" || op == u"clear" || op == u"save" || op == u"load" || op == u"image") {
        cells.reserve(n);
        for (int i = 0; i < n; ++i) {
            auto cell = CellModel::createDefaultCell(op == u"image" ? CellType::Image : CellType::Math);
            cell.input = QStringLiteral("cos(x);");
            cell.outputLinear = QStringLiteral("cos(x)");
            cell.outputLatex = QStringLiteral("\\cos(x)");
            if (op == u"image") {
                cell.image.data = QByteArray(1024 * 1024, char(i));
            }
            cells.append(std::move(cell));
        }
        if (op == u"clear") {
            doc.cellModel()->setCells(std::move(cells));
        } else if (op == u"load") {
            if (!NotebookSerializer::saveToFile(path, QStringLiteral("ab"), cells)) return 2;
            cells = {};
        }
    } else {
        return 1;
    }

    qsizetype count = 0;
    QElapsedTimer timer;
    timer.start();
    if (op == u"append") {
        for (const auto &cell : std::as_const(cells)) {
            doc.cellModel()->insertCell(cell);
        }
    } else if (op == u"clear") {
        doc.clearOutputs();
        doc.undo();
    } else if (op == u"save" || op == u"image") {
        if (!NotebookSerializer::saveToFile(path, QStringLiteral("ab"), cells)) return 2;
    } else if (op == u"load") {
        SerializedNotebook notebook;
        if (!NotebookSerializer::loadFromFile(path, &notebook)) return 3;
        count += notebook.allCells().size();
    } else if (op == u"plot") {
        for (int i = 0; i < 3; ++i) {
            count += GnuplotEngine::parseMaximaPlot(QStringLiteral("plot2d(sin(x),[x,0,1])"), script).expressions.size();
            count += GnuplotEngine::cleanMaximaRawScript(script).size();
            count += GnuplotEngine::restyleMaximaPlotScript(script, GnuplotTheme{}, QStringLiteral("/tmp/out.svg")).size();
        }
    } else {
        for (int i = 0; i < 20; ++i) {
            if (op == u"search") {
                count += ref.searchReference(QStringLiteral("sym"), {}, {}, {}, symbols, 100).size();
            } else {
                count += ref.completions(QStringLiteral("sym"), 3, {}, {}, symbols, QStringLiteral("parens"), 30).size();
            }
        }
    }
    const double ms = timer.nsecsElapsed() / 1e6;
    struct rusage usage {};
    if (getrusage(RUSAGE_SELF, &usage) != 0) return 4;
    std::printf("%.3f %ld %lld\n", ms, usage.ru_maxrss, qlonglong(count + doc.cellModel()->rowCount()));
}
