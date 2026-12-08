#pragma once

#include "MathAst.h"

#include <QColor>
#include <QFont>
#include <QQuickPaintedItem>
#include <QString>

class MathFormulaItem : public QQuickPaintedItem
{
    Q_OBJECT

    Q_PROPERTY(QString latex READ latex WRITE setLatex NOTIFY latexChanged)
    Q_PROPERTY(QColor textColor READ textColor WRITE setTextColor NOTIFY textColorChanged)
    Q_PROPERTY(QColor accentColor READ accentColor WRITE setAccentColor NOTIFY accentColorChanged)
    Q_PROPERTY(qreal fontSize READ fontSize WRITE setFontSize NOTIFY fontSizeChanged)
    Q_PROPERTY(bool fallbackRecommended READ fallbackRecommended NOTIFY latexChanged)

public:
    explicit MathFormulaItem(QQuickItem *parent = nullptr);

    QString latex() const;
    void setLatex(const QString &latex);

    QColor textColor() const;
    void setTextColor(const QColor &color);

    QColor accentColor() const;
    void setAccentColor(const QColor &color);

    qreal fontSize() const;
    void setFontSize(qreal size);

    bool fallbackRecommended() const;

    void paint(QPainter *painter) override;

Q_SIGNALS:
    void latexChanged();
    void textColorChanged();
    void accentColorChanged();
    void fontSizeChanged();

private:
    struct BoxMetrics {
        qreal width = 0.0;
        qreal ascent = 0.0;
        qreal descent = 0.0;
        qreal height() const { return ascent + descent; }
    };

    void rebuildLayout();
    QFont makeFont(qreal pxSize, bool italic = false, bool bold = false) const;
    BoxMetrics measure(const MathAst::NodePtr &node, qreal pxSize) const;
    void drawNode(QPainter *p, const MathAst::NodePtr &node, qreal x, qreal baselineY, qreal pxSize) const;
    void drawDelimiter(QPainter *p, const QString &delim, qreal x, qreal topY, qreal height, qreal pxSize) const;

    QString m_latex;
    QColor m_textColor = QColor(QStringLiteral("#232629"));
    QColor m_accentColor = QColor(QStringLiteral("#3daee9"));
    qreal m_fontSize = 18.0;
    MathAst::ParseResult m_parsed;
    BoxMetrics m_rootMetrics;
};
