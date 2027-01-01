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
    Q_PROPERTY(qreal viewportX READ viewportX WRITE setViewportX NOTIFY viewportChanged)
    Q_PROPERTY(qreal viewportY READ viewportY WRITE setViewportY NOTIFY viewportChanged)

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

    qreal viewportX() const;
    void setViewportX(qreal x);

    qreal viewportY() const;
    void setViewportY(qreal y);

    void paint(QPainter *painter) override;

Q_SIGNALS:
    void latexChanged();
    void textColorChanged();
    void accentColorChanged();
    void fontSizeChanged();
    void viewportChanged();

private:
    void relayout();

    QString m_latex;
    QColor m_textColor = QColor(QStringLiteral("#232629"));
    QColor m_accentColor = QColor(QStringLiteral("#3daee9"));
    qreal m_fontSize = 18.0;
    qreal m_viewportX = 0.0;
    qreal m_viewportY = 0.0;
    bool m_fallbackRecommended = false;
    MathFormulaRenderer::Layout m_layout;
};
