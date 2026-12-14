#include "SymbolRegistry.h"

#include "engine/GnuplotEngine.h"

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

bool isCallIdentifierStart(QChar ch)
{
    return ch == QLatin1Char('_')
        || (ch >= QLatin1Char('a') && ch <= QLatin1Char('z'))
        || (ch >= QLatin1Char('A') && ch <= QLatin1Char('Z'))
        || ch.unicode() >= 0x80;
}

bool isCallIdentifierPart(QChar ch)
{
    return isCallIdentifierStart(ch)
        || (ch >= QLatin1Char('0') && ch <= QLatin1Char('9'));
}

int callShortStringEnd(const QString &text, int pos)
{
    const QChar quote = text.at(pos);
    ++pos;
    while (pos < text.size()) {
        if (text.at(pos) == QLatin1Char('\\')) {
            pos += 2;
            continue;
        }
        if (text.at(pos) == quote) {
            return pos + 1;
        }
        ++pos;
    }
    return pos;
}

qsizetype mathPlaceholderEnd(const QString &text, qsizetype openBraceIndex)
{
    int depth = 1;
    for (qsizetype i = openBraceIndex + 1; i < text.size(); ++i) {
        const QChar ch = text.at(i);
        if (ch == QLatin1Char('"') || ch == QLatin1Char('\'')) {
            i = callShortStringEnd(text, static_cast<int>(i)) - 1;
            if (i < openBraceIndex) {
                return -1;
            }
            continue;
        }
        if (ch == QLatin1Char('{')) {
            ++depth;
        } else if (ch == QLatin1Char('}')) {
            --depth;
            if (depth == 0) {
                return i;
            }
        }
    }
    return -1;
}

} // namespace

bool SymbolRegistry::parseFunctionCall(const QString &text, QString *nameOut,
                                       QStringList *argumentsOut, QString *errorOut)
{
    if (errorOut) {
        errorOut->clear();
    }
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty() || !isCallIdentifierStart(trimmed.at(0))) {
        return false;
    }
    int i = 1;
    while (i < trimmed.size() && isCallIdentifierPart(trimmed.at(i))) {
        ++i;
    }
    const QString name = trimmed.left(i);
    while (i < trimmed.size() && trimmed.at(i).isSpace()) {
        ++i;
    }
    if (i >= trimmed.size() || trimmed.at(i) != QLatin1Char('(')) {
        return false;
    }
    const int open = i;
    int parenDepth = 0;
    int bracketDepth = 0;
    int braceDepth = 0;
    int close = -1;
    for (; i < trimmed.size(); ++i) {
        const QChar ch = trimmed.at(i);
        if (ch == QLatin1Char('"') || ch == QLatin1Char('\'')) {
            i = callShortStringEnd(trimmed, static_cast<int>(i)) - 1;
            continue;
        }
        if (ch == QLatin1Char('(')) {
            ++parenDepth;
        } else if (ch == QLatin1Char(')')) {
            --parenDepth;
            if (parenDepth == 0) {
                close = i;
                break;
            }
        } else if (ch == QLatin1Char('[')) {
            ++bracketDepth;
        } else if (ch == QLatin1Char(']')) {
            --bracketDepth;
        } else if (ch == QLatin1Char('{')) {
            ++braceDepth;
        } else if (ch == QLatin1Char('}')) {
            --braceDepth;
        }
        if (parenDepth < 0 || bracketDepth < 0 || braceDepth < 0) {
            return false;
        }
    }
    if (close < 0) {
        return false;
    }
    for (int after = close + 1; after < trimmed.size(); ++after) {
        if (!trimmed.at(after).isSpace()) {
            return false;
        }
    }

    QStringList arguments;
    const QString inner = trimmed.mid(open + 1, close - open - 1).trimmed();
    if (!inner.isEmpty()) {
        int depth = 0;
        int start = 0;
        for (int j = 0; j <= inner.size(); ++j) {
            const bool atEnd = j == inner.size();
            const QChar ch = atEnd ? QChar() : inner.at(j);
            if (!atEnd && (ch == QLatin1Char('"') || ch == QLatin1Char('\''))) {
                j = callShortStringEnd(inner, j) - 1;
                continue;
            }
            if (!atEnd && (ch == QLatin1Char('(') || ch == QLatin1Char('[') || ch == QLatin1Char('{'))) {
                ++depth;
                continue;
            }
            if (!atEnd && (ch == QLatin1Char(')') || ch == QLatin1Char(']') || ch == QLatin1Char('}'))) {
                --depth;
                if (depth < 0) {
                    return false;
                }
                continue;
            }
            if (atEnd || (ch == QLatin1Char(',') && depth == 0)) {
                const QString argument = inner.mid(start, j - start).trimmed();
                if (argument.isEmpty()) {
                    if (errorOut) {
                        *errorOut = i18n("Empty argument in Lua function call.");
                    }
                    return false;
                }
                arguments.append(argument);
                start = j + 1;
            }
        }
        if (depth != 0) {
            return false;
        }
    }
    if (nameOut) {
        *nameOut = name;
    }
    if (argumentsOut) {
        *argumentsOut = arguments;
    }
    return true;
}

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
        return {};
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

SymbolRegistry::SubstitutionResult SymbolRegistry::substituteMathPlaceholders(
    const QString &input, const QHash<QString, QString> &resolvedLuaCalls) const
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
            const qsizetype close = mathPlaceholderEnd(input, i + 1);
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
                QString callError;
                if (parseFunctionCall(raw, &callName, &callArguments, &callError)) {
                    const std::optional<SymbolEntry> functionEntry = lookup(callName);
                    if (functionEntry && functionEntry->isFunction) {
                        if (resolvedLuaCalls.contains(raw)) {
                            output += resolvedLuaCalls.value(raw);
                            result.referencedSymbols.append(callName);
                        } else {
                            if (!result.pendingLuaCalls.contains(raw)) {
                                result.pendingLuaCalls.append(raw);
                            }
                            output += input.mid(i, close + 1 - i);
                        }
                        i = close + 1;
                        continue;
                    }
                }
                if (!callError.isEmpty()) {
                    result.ok = false;
                    result.error = i18n("Invalid Lua function call in placeholder '${%1}': %2",
                                        raw, callError);
                    result.output.clear();
                    return result;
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
                result.ok = false;
                result.error = i18n("Lua function '%1' must be called as ${%1(...)}.", raw);
                result.output.clear();
                return result;
            }
            output += formatForMaxima(*entry);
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
