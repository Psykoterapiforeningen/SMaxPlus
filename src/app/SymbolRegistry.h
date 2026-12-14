#pragma once

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVector>
#include <optional>

enum class SymbolOrigin {
    Maxima = 0,
    Lua = 1,
};

struct SymbolEntry {
    QString name;
    QString value;        // Canonical string representation (numeric, symbolic, or plain string)
    SymbolOrigin origin = SymbolOrigin::Maxima;
    QString ownerCellId;
    quint64 revision = 0; // Monotonically increasing write order (last-writer-wins)
    bool isString = false; // True when Lua wrote a Lua string value (so Maxima substitution quotes it)
    bool isFunction = false; // True when value is a Lua function expression

    bool operator==(const SymbolEntry &) const = default;
};

struct SymbolStagedWrite {
    QString name;
    QString value;
    bool isString = false;
    bool isFunction = false;
};

// Document-owned shared symbol registry. Each cell owns a set of symbol writes;
// the active value for a name is the write with the highest revision. Removing
// or re-evaluating a cell therefore reveals the most recent remaining writer.
class SymbolRegistry
{
public:
    struct SubstitutionResult {
        bool ok = true;
        QString output;
        QString error;
        QStringList referencedSymbols;
        QStringList pendingLuaCalls;
    };

    static bool isValidIdentifier(const QString &name);
    static bool parseFunctionCall(const QString &text, QString *nameOut,
                                  QStringList *argumentsOut, QString *errorOut = nullptr);
    static QString originToString(SymbolOrigin origin);
    static QString formatForMaxima(const SymbolEntry &entry);
    static QString formatForGnuplot(const SymbolEntry &entry);

    bool replaceSymbolsForCell(const QString &cellId, SymbolOrigin origin,
                               const QVector<SymbolStagedWrite> &staged);
    bool setSymbol(const QString &name, const QString &value, SymbolOrigin origin,
                   const QString &ownerCellId, bool isString = false, bool isFunction = false);
    bool removeSymbolsForCell(const QString &cellId);
    QVector<SymbolEntry> snapshotForCell(const QString &cellId) const;
    bool restoreForCell(const QString &cellId, const QVector<SymbolEntry> &entries);
    bool clearOrigin(SymbolOrigin origin);
    bool removeSymbol(const QString &name, SymbolOrigin origin);
    void clear();

    std::optional<SymbolEntry> lookup(const QString &name) const;
    bool contains(const QString &name) const;
    QVector<SymbolEntry> entries() const;
    QVector<SymbolEntry> entriesForCell(const QString &cellId) const;
    QVariantList toVariantList() const;
    QVariantList toVariantListForCell(const QString &cellId) const;
    QString describe() const;
    QString describeForCell(const QString &cellId) const;

    SubstitutionResult substituteMathPlaceholders(
        const QString &input,
        const QHash<QString, QString> &resolvedLuaCalls = {}) const;

private:
    void rebuildActive();

    QHash<QString, QHash<QString, SymbolEntry>> m_cellSymbols;
    QHash<QString, SymbolEntry> m_active;
    quint64 m_nextRevision = 1;
};
