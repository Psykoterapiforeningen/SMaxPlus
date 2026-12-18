#pragma once

#include "CellModel.h"
#include "SymbolRegistry.h"

#include <QString>
#include <QStringList>
#include <QUndoCommand>
#include <QVector>
#include <utility>

class NotebookDocument;
struct CellLocation;

enum UndoCommandId {
    EditInputCommandId = 1001,
    EditPlotStateCommandId = 1002,
    EditImageStateCommandId = 1003,
    EditImageMetadataCommandId = 1004,
    EditCellTitleCommandId = 1005,
};

class CellTextEditCommand : public QUndoCommand
{
public:
    CellTextEditCommand(NotebookDocument *doc,
                        QString cellId,
                        QString oldText,
                        QString newText,
                        const QString &text,
                        QUndoCommand *parent = nullptr);

    bool mergeWith(const QUndoCommand *other) override;
    void undo() override;
    void redo() override;

protected:
    virtual void applyText(CellModel *model, int row, const QString &value) const = 0;

private:
    NotebookDocument *m_doc = nullptr;
    QString m_cellId;
    QString m_oldText;
    QString m_newText;
    bool m_mergeable = false;
    bool m_firstRedo = true;
    qint64 m_timestampMs = 0;
};

class KeyedCellEditCommand : public QUndoCommand
{
public:
    KeyedCellEditCommand(NotebookDocument *doc,
                         QString cellId,
                         QString mergeKey,
                         const QString &text,
                         QUndoCommand *parent = nullptr);

protected:
    template <typename Derived>
    const Derived *matchMerge(const QUndoCommand *other) const;
    CellLocation locateCell(bool activate) const;
    bool consumeFirstRedo() { return std::exchange(m_firstRedo, false); }
    NotebookDocument *document() const { return m_doc; }
    const QString &cellId() const { return m_cellId; }

    NotebookDocument *m_doc = nullptr;
    QString m_cellId;
    QString m_mergeKey;
    bool m_firstRedo = true;
    qint64 m_timestampMs = 0;
};

class InsertCellCommand : public QUndoCommand
{
public:
    InsertCellCommand(NotebookDocument *doc,
                      NotebookCell cell,
                      int row,
                      bool renderPlotAfterInsert,
                      const QString &text,
                      QUndoCommand *parent = nullptr);

    void undo() override;
    void redo() override;

private:
    NotebookDocument *m_doc = nullptr;
    NotebookCell m_cell;
    int m_row = 0;
    bool m_renderPlotAfterInsert = false;
    QString m_pageId;
    QVector<SymbolEntry> m_removedSymbols;
    bool m_firstRedo = true;
};

class RemoveCellCommand : public QUndoCommand
{
public:
    struct DetachedPlotState {
        QString plotCellId;
        QString boundMathCellId;
        QString boundPlotScript;
        QString plotMode;
        QString plotRawScript;
    };

    RemoveCellCommand(NotebookDocument *doc,
                      int row,
                      const QString &text,
                      QUndoCommand *parent = nullptr);

    void undo() override;
    void redo() override;

private:
    NotebookDocument *m_doc = nullptr;
    NotebookCell m_removedCell;
    int m_row = 0;
    QString m_pageId;
    QVector<DetachedPlotState> m_detachedPlots;
    QVector<SymbolEntry> m_removedSymbols;
};

class MoveCellCommand : public QUndoCommand
{
public:
    MoveCellCommand(NotebookDocument *doc,
                    const QString &pageId,
                    int fromRow,
                    int toRow,
                    const QString &text,
                    QUndoCommand *parent = nullptr);

    void undo() override;
    void redo() override;

private:
    NotebookDocument *m_doc = nullptr;
    QString m_pageId;
    int m_fromRow = 0;
    int m_toRow = 0;
};

class EditCellInputCommand : public CellTextEditCommand
{
public:
    using CellTextEditCommand::CellTextEditCommand;
    int id() const override { return EditInputCommandId; }

protected:
    void applyText(CellModel *model, int row, const QString &value) const override;
};

class EditCellTitleCommand : public CellTextEditCommand
{
public:
    using CellTextEditCommand::CellTextEditCommand;
    int id() const override { return EditCellTitleCommandId; }

protected:
    void applyText(CellModel *model, int row, const QString &value) const override;
};

class EditPlotStateCommand : public KeyedCellEditCommand
{
public:
    EditPlotStateCommand(NotebookDocument *doc,
                         QString cellId,
                         QString mergeKey,
                         PlotSpec beforePlot,
                         QStringList beforeCustomFields,
                         bool beforeBoundAutoUpdate,
                         PlotSpec afterPlot,
                         QStringList afterCustomFields,
                         bool afterBoundAutoUpdate,
                         bool renderOnInitialRedo,
                         const QString &text,
                         QUndoCommand *parent = nullptr);

    int id() const override { return EditPlotStateCommandId; }
    bool mergeWith(const QUndoCommand *other) override;
    void undo() override;
    void redo() override;

private:
    void applyState(const PlotSpec &spec, const QStringList &customFields, bool boundAutoUpdate,
                    bool triggerRender, bool activate);

    PlotSpec m_beforePlot;
    QStringList m_beforeCustomFields;
    bool m_beforeBoundAutoUpdate = true;
    PlotSpec m_afterPlot;
    QStringList m_afterCustomFields;
    bool m_afterBoundAutoUpdate = true;
    bool m_renderOnInitialRedo = false;
};

class UnbindPlotCellCommand : public QUndoCommand
{
public:
    UnbindPlotCellCommand(NotebookDocument *doc,
                          int row,
                          const QString &text,
                          QUndoCommand *parent = nullptr);

    void undo() override;
    void redo() override;

private:
    NotebookDocument *m_doc = nullptr;
    QString m_plotCellId;
    QString m_beforeBoundMathCellId;
    QString m_beforeBoundPlotScript;
    QString m_beforePlotMode;
    QString m_beforeRawScript;
    QString m_afterPlotMode;
    QString m_afterRawScript;
    bool m_firstRedo = true;
};

class ClearOutputsCommand : public QUndoCommand
{
public:
    struct CellOutputSnapshot {
        QString cellId;
        int executionCount = 0;
        QString outputLatex;
        QString outputLinear;
        QString output2D;
        QString errorMessage;
        QString capturedPlotScript;
        QString capturedPlotGeneratedScript;
        QString capturedPlotSvgPath;
        QString capturedPlotError;
        QString plotGeneratedScript;
        QHash<QString, QString> plotResolvedPlaceholders;
        QRectF plotRenderedBounds;
        bool outdated = false;
        QString plotSvgPath;
        QString plotError;
        QString luaOutput;
        bool luaHasValue = false;
    };

    ClearOutputsCommand(NotebookDocument *doc,
                        QVector<CellOutputSnapshot> snapshots,
                        const QString &text,
                        QUndoCommand *parent = nullptr);

    void undo() override;
    void redo() override;

private:
    void apply(bool restore);

    NotebookDocument *m_doc = nullptr;
    QVector<CellOutputSnapshot> m_snapshots;
};

class EditImageStateCommand : public KeyedCellEditCommand
{
public:
    EditImageStateCommand(NotebookDocument *doc,
                          QString cellId,
                          QString mergeKey,
                          ImageSpec beforeImage,
                          ImageSpec afterImage,
                          const QString &text,
                          QUndoCommand *parent = nullptr);

    int id() const override { return EditImageStateCommandId; }
    bool mergeWith(const QUndoCommand *other) override;
    void undo() override;
    void redo() override;

private:
    void applyState(const ImageSpec &spec, const QString &absPath, bool activate);

    ImageSpec m_beforeImage;
    ImageSpec m_afterImage;
    QString m_beforeAbsPath;
    QString m_afterAbsPath;
};

class EditImageMetadataCommand : public KeyedCellEditCommand
{
public:
    struct ImageMetadata {
        QString caption;
        int widthPercent = 0;
        QString alignment = QStringLiteral("center");

        bool operator==(const ImageMetadata &) const = default;
    };

    EditImageMetadataCommand(NotebookDocument *doc,
                             QString cellId,
                             QString mergeKey,
                             ImageMetadata beforeMetadata,
                             ImageMetadata afterMetadata,
                             const QString &text,
                             QUndoCommand *parent = nullptr);

    int id() const override { return EditImageMetadataCommandId; }
    bool mergeWith(const QUndoCommand *other) override;
    void undo() override;
    void redo() override;

private:
    void applyMetadata(const ImageMetadata &meta, bool activate);

    ImageMetadata m_before;
    ImageMetadata m_after;
};

class AddPageCommand : public QUndoCommand
{
public:
    AddPageCommand(NotebookDocument *doc,
                   int pageIndex,
                   QString pageId,
                   QString title,
                   QVector<NotebookCell> initialCells,
                   bool outlineCollapsed,
                   bool switchToNew,
                   const QString &text,
                   QUndoCommand *parent = nullptr);

    void undo() override;
    void redo() override;

private:
    NotebookDocument *m_doc = nullptr;
    int m_pageIndex = 0;
    QString m_pageId;
    QString m_title;
    QVector<NotebookCell> m_initialCells;
    bool m_outlineCollapsed = false;
    bool m_switchToNew = true;
    QString m_previousActivePageId;
    QHash<QString, QVector<SymbolEntry>> m_removedSymbols;
    bool m_firstRedo = true;
};

class RemovePageCommand : public QUndoCommand
{
public:
    RemovePageCommand(NotebookDocument *doc,
                      int pageIndex,
                      const QString &text,
                      QUndoCommand *parent = nullptr);

    void undo() override;
    void redo() override;

private:
    NotebookDocument *m_doc = nullptr;
    int m_pageIndex = 0;
    QString m_pageId;
    QString m_title;
    bool m_outlineCollapsed = false;
    QVector<NotebookCell> m_removedCells;
    QString m_previousActivePageId;
    QVector<RemoveCellCommand::DetachedPlotState> m_detachedPlots;
    QHash<QString, QVector<SymbolEntry>> m_removedSymbols;
};

class RenamePageCommand : public QUndoCommand
{
public:
    RenamePageCommand(NotebookDocument *doc,
                      QString pageId,
                      QString oldTitle,
                      QString newTitle,
                      const QString &text,
                      QUndoCommand *parent = nullptr);

    void undo() override;
    void redo() override;

private:
    NotebookDocument *m_doc = nullptr;
    QString m_pageId;
    QString m_oldTitle;
    QString m_newTitle;
};

class MovePageCommand : public QUndoCommand
{
public:
    MovePageCommand(NotebookDocument *doc,
                    int fromIndex,
                    int toIndex,
                    const QString &text,
                    QUndoCommand *parent = nullptr);

    void undo() override;
    void redo() override;

private:
    NotebookDocument *m_doc = nullptr;
    int m_fromIndex = 0;
    int m_toIndex = 0;
};

class MoveCellToPageCommand : public QUndoCommand
{
public:
    MoveCellToPageCommand(NotebookDocument *doc,
                          QString cellId,
                          QString sourcePageId,
                          int sourceRow,
                          QString targetPageId,
                          int targetRow,
                          const QString &text,
                          QUndoCommand *parent = nullptr);

    void undo() override;
    void redo() override;

private:
    NotebookDocument *m_doc = nullptr;
    QString m_cellId;
    QString m_sourcePageId;
    int m_sourceRow = -1;
    QString m_targetPageId;
    int m_targetRow = -1;
};
