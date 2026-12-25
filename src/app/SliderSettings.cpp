#include "SliderSettings.h"
#include "engine/GnuplotEngine.h"
#include "engine/MaximaSession.h"

#include <QRegularExpression>
#include <cmath>

bool VariableSlider::valid() const
{
    static const QRegularExpression identifier(QStringLiteral("\\A[A-Za-z][A-Za-z0-9_]{0,63}\\z"));
    static const QSet<QString> reserved{
        QStringLiteral("true"), QStringLiteral("false"), QStringLiteral("if"), QStringLiteral("then"),
        QStringLiteral("else"), QStringLiteral("and"), QStringLiteral("or"), QStringLiteral("not"),
        QStringLiteral("for"), QStringLiteral("do"), QStringLiteral("in"), QStringLiteral("while"),
        QStringLiteral("inf"), QStringLiteral("minf"), QStringLiteral("und"), QStringLiteral("ind"),
        QStringLiteral("infinity"), QStringLiteral("numer"), QStringLiteral("fpprec"), QStringLiteral("linel"),
        QStringLiteral("display2d"), QStringLiteral("values"), QStringLiteral("functions")
    };
    return identifier.match(name).hasMatch() && !reserved.contains(name)
        && std::isfinite(minimum) && std::isfinite(maximum) && std::isfinite(value)
        && minimum < maximum && value >= minimum && value <= maximum
        && step > 0 && step <= maximum - minimum
        && minimum + step > minimum && maximum - step < maximum
        && (maximum - minimum) / step <= 1e9 && speed >= 1 && speed <= 30;
}

double VariableSlider::snapped(double position) const
{
    if (position <= minimum) return minimum;
    if (position >= maximum) return maximum;
    const double tick = std::round((position - minimum) / step);
    // Keep decimal steps such as 0.1 from accumulating floating-point noise.
    if (minimum < 0 && maximum >= 0 && qFuzzyCompare(-minimum, tick * step)) return 0;
    const double result = QString::number(minimum + tick * step, 'g', 15).toDouble();
    return qBound(minimum, result, maximum);
}

QVariantMap VariableSlider::toMap() const
{
    return {{QStringLiteral("name"), name}, {QStringLiteral("minimum"), minimum},
            {QStringLiteral("maximum"), maximum}, {QStringLiteral("step"), step},
            {QStringLiteral("value"), value}, {QStringLiteral("speed"), speed}};
}

int SliderSettings::indexOf(const QString &name) const
{
    for (int i = 0; i < items.size(); ++i) {
        if (items.at(i).name == name) return i;
    }
    return -1;
}

bool SliderSettings::configure(VariableSlider slider)
{
    if (!slider.valid()) return false;
    slider.value = slider.snapped(slider.value);
    const int index = indexOf(slider.name);
    if (index >= 0) items[index] = slider;
    else if (items.size() < 64) items.append(slider);
    else return false;
    return true;
}

QString SliderSettings::bind(const QString &input) const
{
    if (items.isEmpty()) return input;
    const auto normalized = MaximaSession::normalizeExpression(input);
    if (normalized.isEmpty()) return {};
    QStringList bindings;
    for (const auto &slider : items) {
        bindings << slider.name + u':' + QString::number(slider.value, 'g', 15);
    }
    // Dynamic scope also reaches calls to previously defined functions. Leaving
    // the block restores any original session variables when a slider is removed.
    return QStringLiteral("block([%1],eval_string(\"%2\"))")
        .arg(bindings.join(u','), MaximaSession::escapeForMaximaString(normalized));
}

namespace {
// Mask quoted text and nested Maxima comments, retaining statement boundaries.
QString codeOnly(QString code)
{
    bool quoted = false;
    int depth = 0;
    for (int i = 0; i < code.size(); ++i) {
        const auto ch = code.at(i);
        const auto next = i + 1 < code.size() ? code.at(i + 1) : QChar();
        if (!quoted && ch == u'/' && next == u'*') {
            ++depth;
            code[i] = u' ';
            code[++i] = u' ';
        } else if (depth && ch == u'*' && next == u'/') {
            --depth;
            code[i] = u' ';
            code[++i] = u' ';
        } else if (depth) {
            code[i] = u' ';
        } else if (quoted && ch == u'\\' && !next.isNull()) {
            code[i] = u' ';
            code[++i] = u' ';
        } else if (ch == u'"') {
            quoted = !quoted;
            code[i] = u' ';
        } else if (quoted) {
            code[i] = u' ';
        }
    }
    return code;
}
}

QSet<QString> SliderSettings::dependentCells(const QVector<NotebookCell> &cells, const QString &name)
{
    static const QRegularExpression separator(QStringLiteral("[;$]"));
    static const QRegularExpression identifier(QStringLiteral("[\\w%]+"));
    static const QRegularExpression assignment(QStringLiteral(
        "^\\s*([\\w%]+)\\s*(?:\\(([^()]*)\\)\\s*:=|:(?!=))"));
    QSet<QString> changed{name};
    QSet<QString> affected;
    for (const auto &cell : cells) {
        if (cell.type == CellType::Plot && !cell.boundMathCellId.isEmpty()) continue;
        if (cell.type != CellType::Math && cell.type != CellType::Plot) continue;
        const QString source = cell.type == CellType::Math
            ? cell.input : GnuplotEngine::extractPlotSpecPlaceholders(cell.plot).join(u';');
        for (const auto &statement : codeOnly(source).split(separator, Qt::SkipEmptyParts)) {
            const auto def = assignment.match(statement);
            QSet<QString> locals;
            for (const auto &param : def.captured(2).split(u',', Qt::SkipEmptyParts)) {
                locals.insert(param.trimmed());
            }
            auto tokens = identifier.globalMatch(statement, def.hasMatch() ? def.capturedEnd() : 0);
            bool depends = false;
            while (tokens.hasNext()) {
                const auto token = tokens.next().captured();
                if (changed.contains(token) && !locals.contains(token)) {
                    depends = true;
                    break;
                }
            }
            if (depends) affected.insert(cell.id);
            if (cell.type == CellType::Math && def.hasMatch()) {
                if (depends) changed.insert(def.captured(1));
                else if (def.captured(1) != name) changed.remove(def.captured(1));
            }
        }
    }
    for (const auto &cell : cells) {
        if (!cell.boundMathCellId.isEmpty() && affected.contains(cell.boundMathCellId)) affected.insert(cell.id);
    }
    return affected;
}
