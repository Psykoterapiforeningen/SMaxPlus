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
    if (m_latex.isEmpty()) {
        m_layout = {};
        m_fallbackRecommended = false;
        setImplicitWidth(0.0);
        setImplicitHeight(0.0);
        update();
    } else {
        relayout();
    }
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
}

qreal MathFormulaItem::fontSize() const { return m_fontSize; }
void MathFormulaItem::setFontSize(qreal size)
{
    size = qBound(10.0, size, 42.0);
    if (qFuzzyCompare(m_fontSize, size)) {
        return;
    }
    m_fontSize = size;
    if (!m_latex.isEmpty()) {
        relayout();
    }
    Q_EMIT fontSizeChanged();
}

bool MathFormulaItem::fallbackRecommended() const
{
    return m_fallbackRecommended;
}

qreal MathFormulaItem::viewportX() const { return m_viewportX; }
void MathFormulaItem::setViewportX(qreal x)
{
    if (qFuzzyCompare(m_viewportX, x)) {
        return;
    }
    m_viewportX = x;
    Q_EMIT viewportChanged();
    update();
}

qreal MathFormulaItem::viewportY() const { return m_viewportY; }
void MathFormulaItem::setViewportY(qreal y)
{
    if (qFuzzyCompare(m_viewportY, y)) {
        return;
    }
    m_viewportY = y;
    Q_EMIT viewportChanged();
    update();
}

void MathFormulaItem::relayout()
{
    const MathAst::ParseResult parsed = LatexParser::parse(m_latex);
    m_fallbackRecommended = !parsed.ok || parsed.unknownCommandCount > 0;
    m_layout = MathFormulaRenderer::prepareLayout(parsed, m_fontSize);
    const QSizeF sz = m_layout.size();
    setImplicitWidth(sz.width());
    setImplicitHeight(sz.height());
    update();
}

void MathFormulaItem::paint(QPainter *painter)
{
    if (m_viewportX != 0.0 || m_viewportY != 0.0) {
        painter->translate(-m_viewportX, -m_viewportY);
    }
    MathFormulaRenderer::paint(painter, m_layout, m_textColor, QRectF(m_viewportX, m_viewportY, width(), height()));
}
