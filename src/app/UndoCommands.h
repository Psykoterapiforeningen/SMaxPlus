#pragma once

#include "CellModel.h"

#include <QString>
#include <QStringList>
#include <QUndoCommand>
#include <QVector>

class NotebookDocument;

enum UndoCommandId {
    EditInputCommandId = 1001,
    EditPlotStateCommandId = 1002,
    EditImageStateCommandId = 1003,
    EditImageMetadataCommandId = 1004,
    EditCellTitleCommandId = 1005,
};

class InsertCellCommand : public QUndoCommand
{
public:
    InsertCellCommand(NotebookDocument *doc,
                      NotebookCell cell,
                      int row,
                      int page,
                      bool renderPlotAfterInsert,
                      const QString &text,
                      QUndoCommand *parent = nullptr);

    void undo() override;
    void redo() override;

private:
    NotebookDocument *m_doc = nullptr;
    NotebookCell m_cell;
    int m_row = 0;
    int m_page = 0;
    bool m_renderPlotAfterInsert = false;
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
    int m_page = 0;
    QVector<DetachedPlotState> m_detachedPlots;
};

class MoveCellCommand : public QUndoCommand
{
public:
    MoveCellCommand(NotebookDocument *doc,
                    int fromRow,
                    int toRow,
                    int toPage,
                    const QString &text,
                    QUndoCommand *parent = nullptr);

    void undo() override;
    void redo() override;

private:
    NotebookDocument *m_doc = nullptr;
    int m_fromRow = 0;
    int m_toRow = 0;
    int m_fromPage = 0;
    int m_toPage = 0;
};

class EditCellInputCommand : public QUndoCommand
{
public:
    EditCellInputCommand(NotebookDocument *doc,
                         QString cellId,
                         QString oldText,
                         QString newText,
                         const QString &text,
                         QUndoCommand *parent = nullptr);

    int id() const override { return EditInputCommandId; }
    bool mergeWith(const QUndoCommand *other) override;
    void undo() override;
    void redo() override;

private:
    NotebookDocument *m_doc = nullptr;
    QString m_cellId;
    QString m_oldText;
    QString m_newText;
    bool m_mergeable = false;
    qint64 m_timestampMs = 0;
};

class EditCellTitleCommand : public QUndoCommand
{
public:
    EditCellTitleCommand(NotebookDocument *doc,
                         QString cellId,
                         QString oldTitle,
                         QString newTitle,
                         const QString &text,
                         QUndoCommand *parent = nullptr);

    int id() const override { return EditCellTitleCommandId; }
    bool mergeWith(const QUndoCommand *other) override;
    void undo() override;
    void redo() override;

private:
    NotebookDocument *m_doc = nullptr;
    QString m_cellId;
    QString m_oldTitle;
    QString m_newTitle;
    bool m_mergeable = false;
    qint64 m_timestampMs = 0;
};

class EditPlotStateCommand : public QUndoCommand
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
    void applyState(const PlotSpec &spec, const QStringList &customFields, bool boundAutoUpdate, bool triggerRender);

    NotebookDocument *m_doc = nullptr;
    QString m_cellId;
    QString m_mergeKey;
    PlotSpec m_beforePlot;
    QStringList m_beforeCustomFields;
    bool m_beforeBoundAutoUpdate = true;
    PlotSpec m_afterPlot;
    QStringList m_afterCustomFields;
    bool m_afterBoundAutoUpdate = true;
    bool m_renderOnInitialRedo = false;
    bool m_firstRedo = true;
    qint64 m_timestampMs = 0;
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
        QString plotSvgPath;
        QString plotError;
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

class EditImageStateCommand : public QUndoCommand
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
    void applyState(const ImageSpec &spec, const QString &absPath);

    NotebookDocument *m_doc = nullptr;
    QString m_cellId;
    QString m_mergeKey;
    ImageSpec m_beforeImage;
    ImageSpec m_afterImage;
    QString m_beforeAbsPath;
    QString m_afterAbsPath;
    qint64 m_timestampMs = 0;
};

class EditImageMetadataCommand : public QUndoCommand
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
    void applyMetadata(const ImageMetadata &meta);

    NotebookDocument *m_doc = nullptr;
    QString m_cellId;
    QString m_mergeKey;
    ImageMetadata m_before;
    ImageMetadata m_after;
    qint64 m_timestampMs = 0;
};
