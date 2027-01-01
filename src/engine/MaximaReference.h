#pragma once

#include <QCache>
#include <QHash>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>
#include <functional>

struct MaximaDocEntry {
    QString name;
    QString kind;       // "function", "constant", "variable", "keyword"
    QString category;   // "Calculus", "Algebra", "Simplification", "Matrices", "Functions", "Plotting", "Programming", "Constants"
    QStringList signatures;
    QStringList params; // Primary parameter names for insertion & calltips
    QString summary;
    QString details;
    QStringList examples;
    QStringList seeAlso;
};

struct MaximaToken {
    QString prefix;
    QString fullWord;
    int startPos = 0;
    int endPos = 0;
    bool inStringOrComment = false;
    bool nextCharIsIdent = false;
    bool nextCharIsOpenParen = false;
    bool restOfLineEmpty = true;
};

struct MaximaHelpQuery {
    bool isHelpQuery = false;
    bool exact = true;
    QString topic;
};

class MaximaReference : public QObject
{
    Q_OBJECT

    Q_PROPERTY(QStringList categories READ categories CONSTANT)
    Q_PROPERTY(int indexedSymbolCount READ indexedSymbolCount NOTIFY indexedSymbolsChanged)
    Q_PROPERTY(bool manualLoading READ manualLoading NOTIFY manualStateChanged)
    Q_PROPERTY(QString currentManualTopic READ currentManualTopic NOTIFY manualStateChanged)
    Q_PROPERTY(QString currentManualText READ currentManualText NOTIFY manualStateChanged)
    Q_PROPERTY(QVariantList currentManualBlocks READ currentManualBlocks NOTIFY manualStateChanged)
    Q_PROPERTY(QString currentManualError READ currentManualError NOTIFY manualStateChanged)

public:
    explicit MaximaReference(QObject *parent = nullptr);
    ~MaximaReference() override;

    void setMaximaExecutable(const QString &path);
    QString maximaExecutable() const { return m_executable; }

    void setProcessTimeoutMs(int timeoutMs) { m_processTimeoutMs = qMax(50, timeoutMs); }
    int processTimeoutMs() const { return m_processTimeoutMs; }

    QStringList categories() const;
    int indexedSymbolCount() const { return m_indexedSymbols.size(); }
    bool manualLoading() const { return m_manualLoading; }
    QString currentManualTopic() const { return m_currentManualTopic; }
    QString currentManualText() const { return m_currentManualText; }
    QVariantList currentManualBlocks() const { return m_currentManualBlocks; }
    QString currentManualError() const { return m_currentManualError; }

    static MaximaToken extractTokenAtCursor(const QString &text, int cursorPos);
    static MaximaHelpQuery parseHelpQuery(const QString &input);
    static QString cleanDescribeOutput(const QString &rawStdout, const QString &topic);
    static QString buildManualLookupScript(const QString &topic);
    static QVariantList parseManualBlocks(const QString &cleanedText);
    static QStringList parseAproposOutput(const QString &rawStdout);
    static void parseUserFunctionSpec(const QString &rawName, QString *outBaseName, QStringList *outParams);
    static QString symbolCacheFilePath();
    static QString symbolCacheHeader(const QString &executablePath);

    Q_INVOKABLE QVariantMap ghostCompletion(const QString &text,
                                            int cursorPos,
                                            const QVariantList &userVariables,
                                            const QVariantList &userFunctions,
                                            const QStringList &sessionSymbols,
                                            int minPrefixLength = 2,
                                            const QString &insertMode = QStringLiteral("parens")) const;

    Q_INVOKABLE QVariantList completions(const QString &text,
                                         int cursorPos,
                                         const QVariantList &userVariables,
                                         const QVariantList &userFunctions,
                                         const QStringList &sessionSymbols,
                                         const QString &insertMode = QStringLiteral("parens"),
                                         int maxResults = 30) const;

    Q_INVOKABLE QVariantMap calltipContext(const QString &text,
                                           int cursorPos,
                                           const QVariantList &userFunctions) const;

    Q_INVOKABLE QString symbolForHelpLookup(const QString &text, int cursorPos) const;

    Q_INVOKABLE QVariantList searchReference(const QString &query,
                                             const QString &category,
                                             const QVariantList &userVariables,
                                             const QVariantList &userFunctions,
                                             const QStringList &sessionSymbols,
                                             int maxResults = 100) const;

    Q_INVOKABLE QVariantMap lookupEntry(const QString &name,
                                        const QVariantList &userVariables,
                                        const QVariantList &userFunctions) const;

    Q_INVOKABLE void fetchManualEntry(const QString &topic);
    Q_INVOKABLE void refreshSymbolIndex();

Q_SIGNALS:
    void indexedSymbolsChanged();
    void manualStateChanged();

private:
    struct CompletionCandidate {
        QString name;
        QString kind;
        QString category;
        QString signature;
        QStringList params;
        QString summary;
        QString source; // "session", "builtin", "indexed"
        int priority = 0;
    };

    void initCatalog();
    void setManualFailure(const QString &error);
    template <typename OnFinished>
    void startSubprocess(QProcess *&slot, const QStringList &args, OnFinished &&onFinished,
                         std::function<void()> onTimeout = {}, std::function<void()> onStartFailed = {});
    QVector<CompletionCandidate> collectCandidates(const QString &prefix,
                                                   bool allowSubstring,
                                                   const QVariantList &userVariables,
                                                   const QVariantList &userFunctions,
                                                   const QStringList &sessionSymbols,
                                                   int maxResults) const;
    static QVariantMap buildInsertionPayload(const CompletionCandidate &cand,
                                             const MaximaToken &tok,
                                             const QString &insertMode);
    static bool isIdentChar(QChar ch);
    static bool isIdentStart(QChar ch);

    QString m_executable;
    int m_processTimeoutMs = 15000;
    QVector<MaximaDocEntry> m_catalog;
    QHash<QString, int> m_catalogIndex;
    QStringList m_indexedSymbols;

    QCache<QString, QString> m_manualCache{4 * 1024 * 1024}; // Approximate UTF-16 bytes, including negative lookups
    QProcess *m_manualProcess = nullptr;
    QProcess *m_indexProcess = nullptr;
    bool m_manualLoading = false;
    QString m_currentManualTopic;
    QString m_currentManualText;
    QVariantList m_currentManualBlocks;
    QString m_currentManualError;
};
