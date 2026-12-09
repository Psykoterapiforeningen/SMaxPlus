#include "MathFormulaItem.h"
#include "LatexParser.h"

#include <QPainter>

MathFormulaItem::MathFormulaItem(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
    setAntialiasing(true);
    setRenderTarget(QQuickPaintedItem::FramebufferObject);
}

QString MathFormulaItem::latex() const { return m_latex; }
void MathFormulaItem::setLatex(const QString &latex)
{
    if (m_latex == latex) {
        return;
    }
    m_latex = latex;
    rebuildLayout();
    Q_EMIT latexChanged();
}

QColor MathFormulaItem::textColor() const { return m_textColor; }
void MathFormulaItem::setTextColor(const QColor &color)
{
    if (m_textColor == color) {
        return;
    }
    m_textColor = color;
    Q_EMIT textColorChanged();
    update();
}

QColor MathFormulaItem::accentColor() const { return m_accentColor; }
void MathFormulaItem::setAccentColor(const QColor &color)
{
    if (m_accentColor == color) {
        return;
    }
    m_accentColor = color;
    Q_EMIT accentColorChanged();
    update();
}

qreal MathFormulaItem::fontSize() const { return m_fontSize; }
void MathFormulaItem::setFontSize(qreal size)
{
    size = qBound(10.0, size, 42.0);
    if (qFuzzyCompare(m_fontSize, size)) {
        return;
    }
    m_fontSize = size;
    rebuildLayout();
    Q_EMIT fontSizeChanged();
}

bool MathFormulaItem::fallbackRecommended() const
{
    return !m_parsed.ok || m_parsed.unknownCommandCount > 0;
}

void MathFormulaItem::rebuildLayout()
{
    m_parsed = LatexParser::parse(m_latex);
    const QSizeF sz = MathFormulaRenderer::layoutSize(m_parsed, m_fontSize, &m_rootMetrics);
    setImplicitWidth(sz.width());
    setImplicitHeight(sz.height());
    update();
}

void MathFormulaItem::paint(QPainter *painter)
{
    MathFormulaRenderer::paint(painter, m_parsed, m_rootMetrics, m_fontSize, m_textColor);
}
