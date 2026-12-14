#include "SymbolRegistry.h"

#include "engine/GnuplotEngine.h"
#include "engine/LuaFunctionTranslator.h"

#include <KLocalizedString>
#include <algorithm>

namespace {

constexpr qsizetype kMaxIdentifierLength = 128;

bool isNegativeNumber(const QString &value)
{
    if (!value.startsWith(QLatin1Char('-'))) {
        return false;
    }
    bool ok = false;
    value.toDouble(&ok);
    return ok;
}

} // namespace

bool SymbolRegistry::isValidIdentifier(const QString &name)
{
    if (name.isEmpty() || name.size() > kMaxIdentifierLength) {
        return false;
    }
    const QChar first = name.at(0);
    const bool asciiLetter = (first >= QLatin1Char('a') && first <= QLatin1Char('z'))
        || (first >= QLatin1Char('A') && first <= QLatin1Char('Z'));
    if (!asciiLetter && first != QLatin1Char('_')) {
        return false;
    }
    for (qsizetype i = 1; i < name.size(); ++i) {
        const QChar ch = name.at(i);
        const bool asciiLetterOrDigit = (ch >= QLatin1Char('a') && ch <= QLatin1Char('z'))
            || (ch >= QLatin1Char('A') && ch <= QLatin1Char('Z'))
            || (ch >= QLatin1Char('0') && ch <= QLatin1Char('9'));
        if (!asciiLetterOrDigit && ch != QLatin1Char('_')) {
            return false;
        }
    }
    return true;
}

QString SymbolRegistry::originToString(SymbolOrigin origin)
{
    return origin == SymbolOrigin::Lua ? QStringLiteral("lua") : QStringLiteral("maxima");
}

QString SymbolRegistry::formatForMaxima(const SymbolEntry &entry)
{
    if (entry.isFunction) {
        QString output;
        if (LuaFunctionTranslator::toMaximaLambda(entry.value, &output)) {
            return output;
        }
        return {};
    }
    if (entry.origin == SymbolOrigin::Maxima) {
        return entry.value;
    }
    if (entry.isString) {
        QString escaped = entry.value;
        escaped.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
        escaped.replace(QLatin1Char('"'), QStringLiteral("\\\""));
        return QLatin1Char('"') + escaped + QLatin1Char('"');
    }
    if (isNegativeNumber(entry.value)) {
        return QLatin1Char('(') + entry.value + QLatin1Char(')');
    }
    return entry.value;
}

QString SymbolRegistry::formatForGnuplot(const SymbolEntry &entry)
{
    if (entry.isFunction) {
        // Gnuplot has no lambda values; keep the canonical source so the plot
        // engine can inline-expand a following call like ${f}(x).
        return entry.value;
    }
    if (entry.origin == SymbolOrigin::Maxima) {
        return GnuplotEngine::maximaExprToGnuplot(entry.value);
    }
    if (entry.isString) {
        return entry.value;
    }
    if (isNegativeNumber(entry.value)) {
        return QLatin1Char('(') + entry.value + QLatin1Char(')');
    }
    return entry.value;
}

void SymbolRegistry::rebuildActive()
{
    m_active.clear();
    for (auto cellIt = m_cellSymbols.cbegin(); cellIt != m_cellSymbols.cend(); ++cellIt) {
        for (auto entryIt = cellIt->cbegin(); entryIt != cellIt->cend(); ++entryIt) {
            const SymbolEntry &entry = entryIt.value();
            auto activeIt = m_active.find(entryIt.key());
            if (activeIt == m_active.end()
                || entry.revision > activeIt->revision
                || (entry.revision == activeIt->revision && entry.ownerCellId < activeIt->ownerCellId)) {
                m_active.insert(entryIt.key(), entry);
            }
        }
    }
}

bool SymbolRegistry::replaceSymbolsForCell(const QString &cellId, SymbolOrigin origin,
                                           const QVector<SymbolStagedWrite> &staged)
{
    if (cellId.isEmpty()) {
        return false;
    }

    const auto oldIt = m_cellSymbols.constFind(cellId);
    const QHash<QString, SymbolEntry> previous = oldIt == m_cellSymbols.cend()
        ? QHash<QString, SymbolEntry>{}
        : oldIt.value();

    QHash<QString, SymbolEntry> next;
    next.reserve(staged.size());
    for (const SymbolStagedWrite &write : staged) {
        if (!isValidIdentifier(write.name)) {
            continue;
        }
        const auto previousIt = previous.constFind(write.name);
        const auto activeIt = m_active.constFind(write.name);
        const bool isCurrentOwner = activeIt != m_active.cend() && activeIt->ownerCellId == cellId;
        if (previousIt != previous.cend()
            && isCurrentOwner
            && previousIt->value == write.value
            && previousIt->origin == origin
            && previousIt->isString == write.isString
            && previousIt->isFunction == write.isFunction) {
            next.insert(write.name, previousIt.value());
            continue;
        }
        SymbolEntry entry;
        entry.name = write.name;
        entry.value = write.value;
        entry.origin = origin;
        entry.ownerCellId = cellId;
        entry.revision = m_nextRevision++;
        entry.isString = write.isString;
        entry.isFunction = write.isFunction;
        next.insert(write.name, entry);
    }

    if (previous == next) {
        return false;
    }

    if (next.isEmpty()) {
        m_cellSymbols.remove(cellId);
    } else {
        m_cellSymbols.insert(cellId, next);
    }

    const QHash<QString, SymbolEntry> oldActive = m_active;
    rebuildActive();
    return oldActive != m_active;
}

bool SymbolRegistry::setSymbol(const QString &name, const QString &value, SymbolOrigin origin,
                               const QString &ownerCellId, bool isString, bool isFunction)
{
    if (!isValidIdentifier(name) || ownerCellId.isEmpty()) {
        return false;
    }
    QHash<QString, SymbolEntry> &cellSymbols = m_cellSymbols[ownerCellId];
    const auto existing = cellSymbols.constFind(name);
    const auto activeIt = m_active.constFind(name);
    const bool isCurrentOwner = activeIt != m_active.cend() && activeIt->ownerCellId == ownerCellId;
    if (existing != cellSymbols.cend()
        && isCurrentOwner
        && existing->value == value
        && existing->origin == origin
        && existing->isString == isString
        && existing->isFunction == isFunction) {
        return false;
    }
    SymbolEntry entry;
    entry.name = name;
    entry.value = value;
    entry.origin = origin;
    entry.ownerCellId = ownerCellId;
    entry.revision = m_nextRevision++;
    entry.isString = isString;
    entry.isFunction = isFunction;
    cellSymbols.insert(name, entry);
    rebuildActive();
    return true;
}

bool SymbolRegistry::removeSymbolsForCell(const QString &cellId)
{
    if (cellId.isEmpty() || !m_cellSymbols.contains(cellId)) {
        return false;
    }
    m_cellSymbols.remove(cellId);
    rebuildActive();
    return true;
}

QVector<SymbolEntry> SymbolRegistry::snapshotForCell(const QString &cellId) const
{
    QVector<SymbolEntry> result;
    const auto it = m_cellSymbols.constFind(cellId);
    if (it == m_cellSymbols.cend()) {
        return result;
    }
    result.reserve(it->size());
    for (const SymbolEntry &entry : it.value()) {
        result.append(entry);
    }
    std::sort(result.begin(), result.end(), [](const SymbolEntry &a, const SymbolEntry &b) {
        return a.name < b.name;
    });
    return result;
}

bool SymbolRegistry::restoreForCell(const QString &cellId, const QVector<SymbolEntry> &entries)
{
    if (cellId.isEmpty()) {
        return false;
    }

    QHash<QString, SymbolEntry> next;
    next.reserve(entries.size());
    quint64 maxRevision = 0;
    for (const SymbolEntry &restored : entries) {
        if (!isValidIdentifier(restored.name)) {
            continue;
        }
        SymbolEntry entry = restored;
        entry.ownerCellId = cellId;
        next.insert(entry.name, entry);
        maxRevision = std::max(maxRevision, entry.revision);
    }

    const auto oldIt = m_cellSymbols.constFind(cellId);
    const QHash<QString, SymbolEntry> previous = oldIt == m_cellSymbols.cend()
        ? QHash<QString, SymbolEntry>{}
        : oldIt.value();
    if (previous == next) {
        return false;
    }

    if (next.isEmpty()) {
        m_cellSymbols.remove(cellId);
    } else {
        m_cellSymbols.insert(cellId, next);
        if (maxRevision >= m_nextRevision) {
            m_nextRevision = maxRevision + 1;
        }
    }
    rebuildActive();
    return true;
}

bool SymbolRegistry::clearOrigin(SymbolOrigin origin)
{
    bool changed = false;
    for (auto it = m_cellSymbols.begin(); it != m_cellSymbols.end();) {
        QHash<QString, SymbolEntry> &symbols = it.value();
        for (auto entryIt = symbols.begin(); entryIt != symbols.end();) {
            if (entryIt->origin == origin) {
                entryIt = symbols.erase(entryIt);
                changed = true;
            } else {
                ++entryIt;
            }
        }
        if (symbols.isEmpty()) {
            it = m_cellSymbols.erase(it);
        } else {
            ++it;
        }
    }
    if (!changed) {
        return false;
    }
    rebuildActive();
    return true;
}

bool SymbolRegistry::removeSymbol(const QString &name, SymbolOrigin origin)
{
    if (!isValidIdentifier(name)) {
        return false;
    }
    bool changed = false;
    for (auto it = m_cellSymbols.begin(); it != m_cellSymbols.end();) {
        QHash<QString, SymbolEntry> &symbols = it.value();
        const auto entryIt = symbols.find(name);
        if (entryIt != symbols.end() && entryIt->origin == origin) {
            symbols.erase(entryIt);
            changed = true;
        }
        if (symbols.isEmpty()) {
            it = m_cellSymbols.erase(it);
        } else {
            ++it;
        }
    }
    if (!changed) {
        return false;
    }
    rebuildActive();
    return true;
}

void SymbolRegistry::clear()
{
    m_cellSymbols.clear();
    m_active.clear();
}

std::optional<SymbolEntry> SymbolRegistry::lookup(const QString &name) const
{
    const auto it = m_active.constFind(name);
    if (it == m_active.cend()) {
        return std::nullopt;
    }
    return it.value();
}

bool SymbolRegistry::contains(const QString &name) const
{
    return m_active.contains(name);
}

QVector<SymbolEntry> SymbolRegistry::entries() const
{
    QVector<SymbolEntry> result;
    result.reserve(m_active.size());
    for (const SymbolEntry &entry : m_active) {
        result.append(entry);
    }
    std::sort(result.begin(), result.end(), [](const SymbolEntry &a, const SymbolEntry &b) {
        return a.name < b.name;
    });
    return result;
}

QVector<SymbolEntry> SymbolRegistry::entriesForCell(const QString &cellId) const
{
    QVector<SymbolEntry> result;
    const auto it = m_cellSymbols.constFind(cellId);
    if (it == m_cellSymbols.cend()) {
        return result;
    }
    result.reserve(it->size());
    for (const SymbolEntry &entry : it.value()) {
        const auto activeIt = m_active.constFind(entry.name);
        if (activeIt != m_active.cend() && activeIt->ownerCellId == cellId) {
            result.append(entry);
        }
    }
    std::sort(result.begin(), result.end(), [](const SymbolEntry &a, const SymbolEntry &b) {
        return a.name < b.name;
    });
    return result;
}

QVariantList SymbolRegistry::toVariantList() const
{
    QVariantList list;
    const QVector<SymbolEntry> all = entries();
    list.reserve(all.size());
    for (const SymbolEntry &entry : all) {
        list.append(QVariantMap{
            {QStringLiteral("name"), entry.name},
            {QStringLiteral("value"), entry.value},
            {QStringLiteral("origin"), originToString(entry.origin)},
            {QStringLiteral("ownerCellId"), entry.ownerCellId},
            {QStringLiteral("isString"), entry.isString},
            {QStringLiteral("isFunction"), entry.isFunction},
        });
    }
    return list;
}

QVariantList SymbolRegistry::toVariantListForCell(const QString &cellId) const
{
    QVariantList list;
    const QVector<SymbolEntry> owned = entriesForCell(cellId);
    list.reserve(owned.size());
    for (const SymbolEntry &entry : owned) {
        list.append(QVariantMap{
            {QStringLiteral("name"), entry.name},
            {QStringLiteral("value"), entry.value},
            {QStringLiteral("origin"), originToString(entry.origin)},
            {QStringLiteral("ownerCellId"), entry.ownerCellId},
            {QStringLiteral("isString"), entry.isString},
            {QStringLiteral("isFunction"), entry.isFunction},
        });
    }
    return list;
}

QString SymbolRegistry::describe() const
{
    QStringList lines;
    const QVector<SymbolEntry> all = entries();
    lines.reserve(all.size());
    for (const SymbolEntry &entry : all) {
        lines.append(QStringLiteral("%1 = %2 [%3]")
                         .arg(entry.name, entry.value, originToString(entry.origin)));
    }
    return lines.join(QLatin1Char('\n'));
}

QString SymbolRegistry::describeForCell(const QString &cellId) const
{
    QStringList lines;
    const QVector<SymbolEntry> owned = entriesForCell(cellId);
    lines.reserve(owned.size());
    for (const SymbolEntry &entry : owned) {
        lines.append(QStringLiteral("%1 = %2 [%3]")
                         .arg(entry.name, entry.value, originToString(entry.origin)));
    }
    return lines.join(QLatin1Char('\n'));
}

SymbolRegistry::SubstitutionResult SymbolRegistry::substituteMathPlaceholders(const QString &input) const
{
    SubstitutionResult result;
    QString output;
    output.reserve(input.size());

    qsizetype i = 0;
    while (i < input.size()) {
        const QChar ch = input.at(i);

        if (ch == QLatin1Char('\\') && i + 2 < input.size()
            && input.at(i + 1) == QLatin1Char('$') && input.at(i + 2) == QLatin1Char('{')) {
            output += QStringLiteral("${");
            i += 3;
            continue;
        }

        if (ch == QLatin1Char('/') && i + 1 < input.size() && input.at(i + 1) == QLatin1Char('*')) {
            const qsizetype start = i;
            int depth = 1;
            i += 2;
            while (i < input.size() && depth > 0) {
                if (input.at(i) == QLatin1Char('/') && i + 1 < input.size()
                    && input.at(i + 1) == QLatin1Char('*')) {
                    ++depth;
                    i += 2;
                } else if (input.at(i) == QLatin1Char('*') && i + 1 < input.size()
                           && input.at(i + 1) == QLatin1Char('/')) {
                    --depth;
                    i += 2;
                } else {
                    ++i;
                }
            }
            output += input.mid(start, i - start);
            continue;
        }

        if (ch == QLatin1Char('$') && i + 1 < input.size() && input.at(i + 1) == QLatin1Char('{')) {
            const qsizetype close = input.indexOf(QLatin1Char('}'), i + 2);
            if (close < 0) {
                result.ok = false;
                result.error = i18n("Unclosed placeholder starting with '${'.");
                result.output.clear();
                return result;
            }
            const QString raw = input.mid(i + 2, close - (i + 2)).trimmed();
            if (raw.isEmpty()) {
                result.ok = false;
                result.error = i18n("Empty symbol placeholder ${}.");
                result.output.clear();
                return result;
            }
            if (!isValidIdentifier(raw)) {
                QString callName;
                QStringList callArguments;
                if (LuaFunctionTranslator::parseCall(raw, &callName, &callArguments)) {
                    const std::optional<SymbolEntry> functionEntry = lookup(callName);
                    if (functionEntry && functionEntry->isFunction) {
                        QString translated;
                        QString error;
                        if (!LuaFunctionTranslator::toMaximaCall(functionEntry->value, callArguments,
                                                                 &translated, &error)) {
                            result.ok = false;
                            result.error = i18n("Lua function '%1' cannot be called from Maxima: %2",
                                                callName, error);
                            result.output.clear();
                            return result;
                        }
                        output += translated;
                        result.referencedSymbols.append(callName);
                        i = close + 1;
                        continue;
                    }
                }
                result.ok = false;
                result.error = i18n("Invalid symbol name in placeholder: ${%1}", raw);
                result.output.clear();
                return result;
            }
            const std::optional<SymbolEntry> entry = lookup(raw);
            if (!entry) {
                result.ok = false;
                result.error = i18n("Unknown symbol in placeholder: ${%1}", raw);
                result.output.clear();
                return result;
            }
            if (entry->isFunction) {
                QString translated;
                QString error;
                if (!LuaFunctionTranslator::toMaximaLambda(entry->value, &translated, &error)) {
                    result.ok = false;
                    result.error = i18n("Lua function '%1' cannot be called from Maxima: %2",
                                        raw, error);
                    result.output.clear();
                    return result;
                }
                output += translated;
            } else {
                output += formatForMaxima(*entry);
            }
            result.referencedSymbols.append(raw);
            i = close + 1;
            continue;
        }

        output += ch;
        ++i;
    }

    result.output = output;
    return result;
}
