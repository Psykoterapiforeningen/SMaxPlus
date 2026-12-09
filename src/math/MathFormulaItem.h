#pragma once

#include "MathAst.h"
#include "MathFormulaRenderer.h"

#include <QColor>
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
    void rebuildLayout();

    QString m_latex;
    QColor m_textColor = QColor(QStringLiteral("#232629"));
    QColor m_accentColor = QColor(QStringLiteral("#3daee9"));
    qreal m_fontSize = 18.0;
    MathAst::ParseResult m_parsed;
    MathFormulaRenderer::BoxMetrics m_rootMetrics;
};
