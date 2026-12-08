#include "MathFormulaItem.h"
#include "LatexParser.h"

#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>
#include <algorithm>

namespace {
constexpr qreal kPaddingX = 10.0;
constexpr qreal kPaddingY = 8.0;
constexpr qreal kMinScriptPx = 10.0;
constexpr qreal kScriptScale = 0.72;
constexpr qreal kFracScale = 0.88;
} // namespace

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

QFont MathFormulaItem::makeFont(qreal pxSize, bool italic, bool bold) const
{
    QFont f(QStringLiteral("STIX Two Math"));
    f.setStyleHint(QFont::Serif);
    f.setFamilies({
        QStringLiteral("STIX Two Math"),
        QStringLiteral("DejaVu Serif"),
        QStringLiteral("Liberation Serif"),
        QStringLiteral("Noto Serif"),
        QStringLiteral("Serif"),
    });
    f.setPixelSize(qMax(9, qRound(pxSize)));
    f.setItalic(italic);
    f.setBold(bold);
    return f;
}

void MathFormulaItem::rebuildLayout()
{
    m_parsed = LatexParser::parse(m_latex);
    if (m_parsed.root) {
        m_rootMetrics = measure(m_parsed.root, m_fontSize);
    } else {
        m_rootMetrics = {0, m_fontSize, m_fontSize * 0.25};
    }
    setImplicitWidth(qCeil(m_rootMetrics.width + kPaddingX * 2.0));
    setImplicitHeight(qCeil(qMax(m_fontSize * 1.4, m_rootMetrics.height()) + kPaddingY * 2.0));
    update();
}

MathFormulaItem::BoxMetrics MathFormulaItem::measure(const MathAst::NodePtr &node, qreal pxSize) const
{
    using namespace MathAst;
    if (!node) {
        return {};
    }

    switch (node->kind) {
    case NodeKind::Row: {
        BoxMetrics total;
        for (const auto &ch : node->children) {
            const BoxMetrics cm = measure(ch, pxSize);
            total.width += cm.width;
            total.ascent = qMax(total.ascent, cm.ascent);
            total.descent = qMax(total.descent, cm.descent);
        }
        if (total.ascent == 0.0 && total.descent == 0.0) {
            const QFontMetricsF fm(makeFont(pxSize));
            total.ascent = fm.ascent();
            total.descent = fm.descent();
        }
        return total;
    }

    case NodeKind::Text: {
        const QFontMetricsF fm(makeFont(pxSize, node->italic, node->bold));
        const qreal italicPad = node->italic ? pxSize * 0.07 : 0.0;
        return {fm.horizontalAdvance(node->text) + italicPad, fm.ascent(), fm.descent()};
    }

    case NodeKind::Operator: {
        const QFontMetricsF fm(makeFont(pxSize, false, false));
        const qreal pad = pxSize * 0.24;
        return {fm.horizontalAdvance(node->text) + pad * 2.0, fm.ascent(), fm.descent()};
    }

    case NodeKind::Space: {
        return {node->spaceEm * pxSize, 0.0, 0.0};
    }

    case NodeKind::Fraction: {
        const qreal childPx = qMax(kMinScriptPx, pxSize * kFracScale);
        const BoxMetrics num = measure(node->primary, childPx);
        const BoxMetrics den = measure(node->secondary, childPx);
        const qreal axisY = pxSize * 0.30;
        const qreal gap = pxSize * 0.16;
        const qreal ruleHalf = qMax(1.0, pxSize * 0.04);
        const qreal hPad = pxSize * 0.18;
        return {
            qMax(num.width, den.width) + hPad * 2.0,
            axisY + ruleHalf + gap + num.height(),
            qMax(0.0, -axisY + ruleHalf + gap + den.height()),
        };
    }

    case NodeKind::Sqrt: {
        const BoxMetrics inner = measure(node->primary, pxSize);
        const qreal hookW = pxSize * 0.58;
        const qreal topGap = pxSize * 0.18;
        const qreal rPad = pxSize * 0.12;
        qreal indexExtraW = 0.0;
        qreal indexExtraAsc = 0.0;
        if (node->secondary) {
            const BoxMetrics idx = measure(node->secondary, qMax(kMinScriptPx, pxSize * 0.58));
            indexExtraW = qMax(0.0, idx.width - hookW * 0.45);
            indexExtraAsc = qMax(0.0, idx.height() * 0.4);
        }
        return {
            indexExtraW + hookW + inner.width + rPad,
            inner.ascent + topGap + indexExtraAsc,
            inner.descent + pxSize * 0.06,
        };
    }

    case NodeKind::Script: {
        const BoxMetrics base = measure(node->primary, pxSize);
        const qreal scriptPx = qMax(kMinScriptPx, pxSize * kScriptScale);
        BoxMetrics subM;
        BoxMetrics supM;
        if (node->secondary) subM = measure(node->secondary, scriptPx);
        if (node->tertiary) supM = measure(node->tertiary, scriptPx);

        const qreal supShift = qMax(base.ascent * 0.48, pxSize * 0.38);
        const qreal subShift = qMax(base.descent * 0.65, pxSize * 0.25);

        qreal asc = base.ascent;
        qreal desc = base.descent;
        if (node->tertiary) {
            asc = qMax(asc, supShift + supM.ascent);
        }
        if (node->secondary) {
            desc = qMax(desc, subShift + subM.descent);
        }
        const qreal gap = pxSize * 0.06;
        return {base.width + gap + qMax(subM.width, supM.width), asc, desc};
    }

    case NodeKind::BigOp: {
        const bool isLim = (node->text == QStringLiteral("lim"));
        const qreal opPx = isLim ? pxSize : pxSize * 1.55;
        const QFontMetricsF fm(makeFont(opPx, false, false));
        const qreal opW = fm.horizontalAdvance(node->text);
        const qreal opAsc = isLim ? fm.ascent() : opPx * 0.65;
        const qreal opDesc = isLim ? fm.descent() : opPx * 0.35;

        const qreal limPx = qMax(kMinScriptPx, pxSize * 0.65);
        BoxMetrics lowerM = node->secondary ? measure(node->secondary, limPx) : BoxMetrics{};
        BoxMetrics upperM = node->tertiary ? measure(node->tertiary, limPx) : BoxMetrics{};

        if (node->text == QStringLiteral("∫") || node->text == QStringLiteral("∬")) {
            // Limits placed to the side of integral sign
            const qreal w = opW + pxSize * 0.14 + qMax(lowerM.width, upperM.width) + pxSize * 0.18;
            const qreal asc = qMax(opAsc, opAsc * 0.72 + upperM.ascent);
            const qreal desc = qMax(opDesc, opDesc * 0.72 + lowerM.descent);
            return {w, asc, desc};
        }

        // Stacked above/below for sum, prod, lim
        const qreal w = std::max({opW, lowerM.width, upperM.width}) + pxSize * 0.22;
        const qreal gap = pxSize * 0.10;
        const qreal asc = opAsc + (node->tertiary ? (gap + upperM.height()) : 0.0);
        const qreal desc = opDesc + (node->secondary ? (gap + lowerM.height()) : 0.0);
        return {w, asc, desc};
    }

    case NodeKind::Delimited: {
        const BoxMetrics body = measure(node->primary, pxSize);
        const qreal dW = pxSize * 0.36;
        const qreal leftW = node->leftDelim.isEmpty() ? 0.0 : dW;
        const qreal rightW = node->rightDelim.isEmpty() ? 0.0 : dW;
        return {leftW + body.width + rightW + pxSize * 0.10, body.ascent + pxSize * 0.06, body.descent + pxSize * 0.06};
    }

    case NodeKind::Matrix: {
        const int rows = node->matrixRows.size();
        int cols = 0;
        for (const auto &r : node->matrixRows) {
            cols = qMax(cols, r.size());
        }
        if (rows == 0 || cols == 0) {
            return {pxSize, pxSize * 0.8, pxSize * 0.2};
        }
        QVector<qreal> colW(cols, 0.0);
        QVector<qreal> rowAsc(rows, 0.0);
        QVector<qreal> rowDesc(rows, 0.0);
        for (int r = 0; r < rows; ++r) {
            for (int c = 0; c < node->matrixRows.at(r).size(); ++c) {
                const BoxMetrics cm = measure(node->matrixRows.at(r).at(c), pxSize * 0.94);
                colW[c] = qMax(colW[c], cm.width);
                rowAsc[r] = qMax(rowAsc[r], cm.ascent);
                rowDesc[r] = qMax(rowDesc[r], cm.descent);
            }
        }
        const qreal colGap = pxSize * 0.65;
        const qreal rowGap = pxSize * 0.28;
        qreal innerW = 0.0;
        for (int c = 0; c < cols; ++c) {
            innerW += colW[c];
            if (c + 1 < cols) innerW += colGap;
        }
        qreal innerH = 0.0;
        for (int r = 0; r < rows; ++r) {
            innerH += rowAsc[r] + rowDesc[r];
            if (r + 1 < rows) innerH += rowGap;
        }
        const qreal dW = pxSize * 0.42;
        const qreal leftW = node->leftDelim.isEmpty() ? 0.0 : dW;
        const qreal rightW = node->rightDelim.isEmpty() ? 0.0 : dW;
        const qreal axisY = pxSize * 0.30;
        const qreal halfH = innerH * 0.5 + pxSize * 0.14;
        return {leftW + innerW + rightW + pxSize * 0.24, axisY + halfH, qMax(0.0, halfH - axisY)};
    }
    }
    return {};
}

void MathFormulaItem::drawDelimiter(QPainter *p,
                                    const QString &delim,
                                    qreal x,
                                    qreal topY,
                                    qreal height,
                                    qreal pxSize) const
{
    if (delim.isEmpty()) {
        return;
    }
    const qreal w = pxSize * 0.34;
    const qreal strokeW = qMax(1.1, pxSize * 0.075);

    p->save();
    QPen pen(m_textColor, strokeW, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p->setPen(pen);
    p->setBrush(Qt::NoBrush);

    if (delim == QStringLiteral("(")) {
        QPainterPath path;
        path.moveTo(x + w * 0.85, topY);
        path.cubicTo(x + w * 0.15, topY + height * 0.25,
                     x + w * 0.15, topY + height * 0.75,
                     x + w * 0.85, topY + height);
        p->drawPath(path);
    } else if (delim == QStringLiteral(")")) {
        QPainterPath path;
        path.moveTo(x + w * 0.15, topY);
        path.cubicTo(x + w * 0.85, topY + height * 0.25,
                     x + w * 0.85, topY + height * 0.75,
                     x + w * 0.15, topY + height);
        p->drawPath(path);
    } else if (delim == QStringLiteral("[")) {
        const qreal tick = w * 0.55;
        p->drawLine(QPointF(x + w * 0.25 + tick, topY), QPointF(x + w * 0.25, topY));
        p->drawLine(QPointF(x + w * 0.25, topY), QPointF(x + w * 0.25, topY + height));
        p->drawLine(QPointF(x + w * 0.25, topY + height), QPointF(x + w * 0.25 + tick, topY + height));
    } else if (delim == QStringLiteral("]")) {
        const qreal tick = w * 0.55;
        p->drawLine(QPointF(x + w * 0.75 - tick, topY), QPointF(x + w * 0.75, topY));
        p->drawLine(QPointF(x + w * 0.75, topY), QPointF(x + w * 0.75, topY + height));
        p->drawLine(QPointF(x + w * 0.75, topY + height), QPointF(x + w * 0.75 - tick, topY + height));
    } else if (delim == QStringLiteral("{")) {
        const qreal midY = topY + height * 0.5;
        QPainterPath path;
        path.moveTo(x + w * 0.85, topY);
        path.quadTo(x + w * 0.45, topY, x + w * 0.45, topY + height * 0.15);
        path.lineTo(x + w * 0.45, midY - height * 0.08);
        path.quadTo(x + w * 0.45, midY, x + w * 0.15, midY);
        path.quadTo(x + w * 0.45, midY, x + w * 0.45, midY + height * 0.08);
        path.lineTo(x + w * 0.45, topY + height * 0.85);
        path.quadTo(x + w * 0.45, topY + height, x + w * 0.85, topY + height);
        p->drawPath(path);
    } else if (delim == QStringLiteral("}")) {
        const qreal midY = topY + height * 0.5;
        QPainterPath path;
        path.moveTo(x + w * 0.15, topY);
        path.quadTo(x + w * 0.55, topY, x + w * 0.55, topY + height * 0.15);
        path.lineTo(x + w * 0.55, midY - height * 0.08);
        path.quadTo(x + w * 0.55, midY, x + w * 0.85, midY);
        path.quadTo(x + w * 0.55, midY, x + w * 0.55, midY + height * 0.08);
        path.lineTo(x + w * 0.55, topY + height * 0.85);
        path.quadTo(x + w * 0.55, topY + height, x + w * 0.15, topY + height);
        p->drawPath(path);
    } else if (delim == QStringLiteral("|")) {
        p->drawLine(QPointF(x + w * 0.5, topY), QPointF(x + w * 0.5, topY + height));
    } else if (delim == QStringLiteral("‖")) {
        p->drawLine(QPointF(x + w * 0.35, topY), QPointF(x + w * 0.35, topY + height));
        p->drawLine(QPointF(x + w * 0.65, topY), QPointF(x + w * 0.65, topY + height));
    } else {
        p->setFont(makeFont(pxSize));
        p->drawText(QRectF(x, topY, w, height), Qt::AlignCenter, delim);
    }

    p->restore();
}

void MathFormulaItem::drawNode(QPainter *p,
                               const MathAst::NodePtr &node,
                               qreal x,
                               qreal baselineY,
                               qreal pxSize) const
{
    using namespace MathAst;
    if (!node) {
        return;
    }

    switch (node->kind) {
    case NodeKind::Row: {
        qreal curX = x;
        for (const auto &ch : node->children) {
            drawNode(p, ch, curX, baselineY, pxSize);
            curX += measure(ch, pxSize).width;
        }
        break;
    }

    case NodeKind::Text: {
        p->setFont(makeFont(pxSize, node->italic, node->bold));
        p->setPen(m_textColor);
        p->drawText(QPointF(x, baselineY), node->text);
        break;
    }

    case NodeKind::Operator: {
        p->setFont(makeFont(pxSize, false, false));
        p->setPen(m_textColor);
        p->drawText(QPointF(x + pxSize * 0.24, baselineY), node->text);
        break;
    }

    case NodeKind::Space:
        break;

    case NodeKind::Fraction: {
        const qreal childPx = qMax(kMinScriptPx, pxSize * kFracScale);
        const BoxMetrics num = measure(node->primary, childPx);
        const BoxMetrics den = measure(node->secondary, childPx);
        const qreal contentW = qMax(num.width, den.width);
        const qreal hPad = pxSize * 0.18;
        const qreal totalW = contentW + hPad * 2.0;
        const qreal axisY = baselineY - pxSize * 0.30;
        const qreal gap = pxSize * 0.16;
        const qreal ruleHalf = qMax(1.0, pxSize * 0.04);

        // Draw numerator centered above fraction bar
        const qreal numX = x + (totalW - num.width) * 0.5;
        const qreal numBaseline = axisY - ruleHalf - gap - num.descent;
        drawNode(p, node->primary, numX, numBaseline, childPx);

        // Draw fraction bar
        p->save();
        p->setPen(QPen(m_textColor, qMax(1.1, pxSize * 0.065), Qt::SolidLine, Qt::RoundCap));
        p->drawLine(QPointF(x + hPad * 0.4, axisY), QPointF(x + totalW - hPad * 0.4, axisY));
        p->restore();

        // Draw denominator centered below fraction bar
        const qreal denX = x + (totalW - den.width) * 0.5;
        const qreal denBaseline = axisY + ruleHalf + gap + den.ascent;
        drawNode(p, node->secondary, denX, denBaseline, childPx);
        break;
    }

    case NodeKind::Sqrt: {
        const BoxMetrics inner = measure(node->primary, pxSize);
        const qreal hookW = pxSize * 0.58;
        const qreal topGap = pxSize * 0.16;
        const qreal rPad = pxSize * 0.12;
        qreal indexExtraW = 0.0;
        if (node->secondary) {
            const qreal idxPx = qMax(kMinScriptPx, pxSize * 0.58);
            const BoxMetrics idx = measure(node->secondary, idxPx);
            indexExtraW = qMax(0.0, idx.width - hookW * 0.45);
            drawNode(p, node->secondary, x, baselineY - inner.ascent * 0.52, idxPx);
        }

        const qreal radX = x + indexExtraW;
        const qreal topY = baselineY - inner.ascent - topGap;
        const qreal botY = baselineY + inner.descent;
        const qreal midY = topY + (botY - topY) * 0.58;

        p->save();
        p->setPen(QPen(m_textColor, qMax(1.2, pxSize * 0.07), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath radical;
        radical.moveTo(radX + hookW * 0.05, midY);
        radical.lineTo(radX + hookW * 0.28, midY - pxSize * 0.06);
        radical.lineTo(radX + hookW * 0.52, botY);
        radical.lineTo(radX + hookW * 0.92, topY);
        radical.lineTo(radX + hookW + inner.width + rPad * 0.6, topY);
        p->drawPath(radical);
        p->restore();

        drawNode(p, node->primary, radX + hookW, baselineY, pxSize);
        break;
    }

    case NodeKind::Script: {
        const BoxMetrics base = measure(node->primary, pxSize);
        const qreal scriptPx = qMax(kMinScriptPx, pxSize * kScriptScale);
        drawNode(p, node->primary, x, baselineY, pxSize);

        const qreal scriptX = x + base.width + pxSize * 0.06;
        if (node->tertiary) {
            const qreal supShift = qMax(base.ascent * 0.48, pxSize * 0.38);
            drawNode(p, node->tertiary, scriptX, baselineY - supShift, scriptPx);
        }
        if (node->secondary) {
            const qreal subShift = qMax(base.descent * 0.65, pxSize * 0.25);
            drawNode(p, node->secondary, scriptX, baselineY + subShift, scriptPx);
        }
        break;
    }

    case NodeKind::BigOp: {
        const bool isLim = (node->text == QStringLiteral("lim"));
        const bool isInt = (node->text == QStringLiteral("∫") || node->text == QStringLiteral("∬"));
        const qreal opPx = isLim ? pxSize : pxSize * 1.55;
        const QFont opFont = makeFont(opPx, false, false);
        const QFontMetricsF fm(opFont);
        const qreal opW = fm.horizontalAdvance(node->text);
        const qreal limPx = qMax(kMinScriptPx, pxSize * 0.65);

        const BoxMetrics lowerM = node->secondary ? measure(node->secondary, limPx) : BoxMetrics{};
        const BoxMetrics upperM = node->tertiary ? measure(node->tertiary, limPx) : BoxMetrics{};

        if (isInt) {
            p->setFont(opFont);
            p->setPen(m_textColor);
            p->drawText(QPointF(x, baselineY + opPx * 0.14), node->text);
            const qreal limX = x + opW + pxSize * 0.10;
            if (node->tertiary) {
                drawNode(p, node->tertiary, limX, baselineY - opPx * 0.45, limPx);
            }
            if (node->secondary) {
                drawNode(p, node->secondary, limX, baselineY + opPx * 0.32, limPx);
            }
        } else {
            const qreal totalW = std::max({opW, lowerM.width, upperM.width}) + pxSize * 0.22;
            const qreal opAsc = isLim ? fm.ascent() : opPx * 0.65;
            const qreal opDesc = isLim ? fm.descent() : opPx * 0.35;
            const qreal gap = pxSize * 0.10;

            p->setFont(opFont);
            p->setPen(m_textColor);
            p->drawText(QPointF(x + (totalW - opW) * 0.5, baselineY + (isLim ? 0.0 : opPx * 0.12)), node->text);

            if (node->tertiary) {
                const qreal upX = x + (totalW - upperM.width) * 0.5;
                const qreal upBase = baselineY - opAsc - gap - upperM.descent;
                drawNode(p, node->tertiary, upX, upBase, limPx);
            }
            if (node->secondary) {
                const qreal loX = x + (totalW - lowerM.width) * 0.5;
                const qreal loBase = baselineY + opDesc + gap + lowerM.ascent;
                drawNode(p, node->secondary, loX, loBase, limPx);
            }
        }
        break;
    }

    case NodeKind::Delimited: {
        const BoxMetrics body = measure(node->primary, pxSize);
        const qreal dW = pxSize * 0.36;
        const qreal leftW = node->leftDelim.isEmpty() ? 0.0 : dW;
        const qreal topY = baselineY - body.ascent - pxSize * 0.04;
        const qreal totalH = body.height() + pxSize * 0.08;

        if (!node->leftDelim.isEmpty()) {
            drawDelimiter(p, node->leftDelim, x, topY, totalH, pxSize);
        }
        drawNode(p, node->primary, x + leftW + pxSize * 0.05, baselineY, pxSize);
        if (!node->rightDelim.isEmpty()) {
            drawDelimiter(p, node->rightDelim, x + leftW + body.width + pxSize * 0.10, topY, totalH, pxSize);
        }
        break;
    }

    case NodeKind::Matrix: {
        const int rows = node->matrixRows.size();
        int cols = 0;
        for (const auto &r : node->matrixRows) cols = qMax(cols, r.size());
        if (rows == 0 || cols == 0) break;

        const qreal cellPx = pxSize * 0.94;
        QVector<qreal> colW(cols, 0.0);
        QVector<qreal> rowAsc(rows, 0.0);
        QVector<qreal> rowDesc(rows, 0.0);
        for (int r = 0; r < rows; ++r) {
            for (int c = 0; c < node->matrixRows.at(r).size(); ++c) {
                const BoxMetrics cm = measure(node->matrixRows.at(r).at(c), cellPx);
                colW[c] = qMax(colW[c], cm.width);
                rowAsc[r] = qMax(rowAsc[r], cm.ascent);
                rowDesc[r] = qMax(rowDesc[r], cm.descent);
            }
        }

        const qreal colGap = pxSize * 0.65;
        const qreal rowGap = pxSize * 0.28;
        qreal innerW = 0.0;
        for (int c = 0; c < cols; ++c) {
            innerW += colW[c];
            if (c + 1 < cols) innerW += colGap;
        }
        qreal innerH = 0.0;
        for (int r = 0; r < rows; ++r) {
            innerH += rowAsc[r] + rowDesc[r];
            if (r + 1 < rows) innerH += rowGap;
        }

        const qreal dW = pxSize * 0.42;
        const qreal leftW = node->leftDelim.isEmpty() ? 0.0 : dW;
        const qreal axisY = baselineY - pxSize * 0.30;
        const qreal topY = axisY - innerH * 0.5;
        const qreal delimTop = topY - pxSize * 0.10;
        const qreal delimH = innerH + pxSize * 0.20;

        if (!node->leftDelim.isEmpty()) {
            drawDelimiter(p, node->leftDelim, x, delimTop, delimH, pxSize);
        }

        qreal curY = topY;
        for (int r = 0; r < rows; ++r) {
            const qreal rowBaseY = curY + rowAsc[r];
            qreal curX = x + leftW + pxSize * 0.12;
            for (int c = 0; c < node->matrixRows.at(r).size(); ++c) {
                const auto &cellNode = node->matrixRows.at(r).at(c);
                const BoxMetrics cm = measure(cellNode, cellPx);
                drawNode(p, cellNode, curX + (colW[c] - cm.width) * 0.5, rowBaseY, cellPx);
                curX += colW[c] + colGap;
            }
            curY += rowAsc[r] + rowDesc[r] + rowGap;
        }

        if (!node->rightDelim.isEmpty()) {
            drawDelimiter(p, node->rightDelim, x + leftW + innerW + pxSize * 0.20, delimTop, delimH, pxSize);
        }
        break;
    }
    }
}

void MathFormulaItem::paint(QPainter *painter)
{
    if (!m_parsed.root) {
        return;
    }
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setRenderHint(QPainter::TextAntialiasing, true);

    const qreal baselineY = kPaddingY + m_rootMetrics.ascent;
    drawNode(painter, m_parsed.root, kPaddingX, baselineY, m_fontSize);
}
