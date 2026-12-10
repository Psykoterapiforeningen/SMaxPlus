#include "MathFormulaRenderer.h"
#include "LatexParser.h"

#include <QFontDatabase>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>
#include <algorithm>

namespace {
constexpr qreal kMinScriptPx = 10.0;
constexpr qreal kScriptScale = 0.72;
constexpr qreal kFracScale = 0.88;

qreal delimiterStrokeWidth(qreal pxSize)
{
    return qMax(1.1, pxSize * 0.075);
}

struct ResolvedTextRun {
    QFont font;
    QString text;
    bool italicPad = false;
};

QFont makePiFont(qreal pxSize, bool italic, bool bold)
{
    // DejaVu Math TeX Gyre and DejaVu Serif render π like a boxy Cyrillic 'п'.
    // Pick the first actually-installed serif/math font with a classic curved π
    // (checking QFontDatabase::hasFamily so fontconfig doesn't silently alias a
    // missing math font back to DejaVu Math).
    static const QStringList kPreferredPiFamilies = {
        QStringLiteral("STIX Two Math"),
        QStringLiteral("Latin Modern Math"),
        QStringLiteral("Cambria Math"),
        QStringLiteral("Noto Serif"),
        QStringLiteral("Liberation Serif"),
        QStringLiteral("Times New Roman"),
        QStringLiteral("Georgia"),
    };
    static const QString resolvedFamily = []() {
        for (const QString &fam : kPreferredPiFamilies) {
            if (QFontDatabase::hasFamily(fam)) {
                return fam;
            }
        }
        return QString();
    }();

    if (!resolvedFamily.isEmpty()) {
        QFont f(resolvedFamily);
        f.setPixelSize(qMax(9, qRound(pxSize)));
        f.setItalic(italic);
        f.setBold(bold);
        return f;
    }
    return MathFormulaRenderer::makeFont(pxSize, italic, bold);
}

ResolvedTextRun resolveTextRun(const QString &text, qreal pxSize, bool italic, bool bold)
{
    if (text == QStringLiteral("π")) {
        return {makePiFont(pxSize, italic, bold), text, italic};
    }
    return {MathFormulaRenderer::makeFont(pxSize, italic, bold), text, italic};
}
using BoxMetrics = MathFormulaRenderer::BoxMetrics;

struct ScriptPositions {
    qreal lowerBaseline;
    qreal upperBaseline;
};

ScriptPositions scriptPositions(const BoxMetrics &base, const BoxMetrics &lower,
                                const BoxMetrics &upper, qreal pxSize)
{
    const qreal gap = pxSize * 0.06;
    const qreal lowerBaseline = std::max({base.descent * 0.65, pxSize * 0.25, lower.ascent * 0.65 + gap});
    const qreal clearLowerTop = upper.descent + gap + qMax(0.0, lower.ascent - lowerBaseline);
    return {lowerBaseline, -std::max({base.ascent * 0.48, pxSize * 0.38, clearLowerTop})};
}

struct BigOperatorLayout {
    QFont font;
    BoxMetrics metrics;
    qreal glyphX;
    qreal glyphBaseline;
    qreal lowerX;
    qreal upperX;
    qreal lowerBaseline;
    qreal upperBaseline;
};

BigOperatorLayout bigOperatorLayout(const MathAst::Node &node, const BoxMetrics &lower,
                                    const BoxMetrics &upper, qreal pxSize)
{
    const bool isLimit = node.text == QStringLiteral("lim");
    const bool isIntegral = node.text == QStringLiteral("∫") || node.text == QStringLiteral("∬")
        || node.text == QStringLiteral("∭") || node.text == QStringLiteral("∮");
    const qreal opPx = isLimit ? pxSize : pxSize * 1.55;
    const QFont font = MathFormulaRenderer::makeFont(opPx, false, node.bold);
    const QFontMetricsF fm(font);
    const QRectF ink = fm.tightBoundingRect(node.text);
    const qreal bearing = qMax(0.0, -ink.left());
    const qreal width = bearing + qMax(fm.horizontalAdvance(node.text), ink.right());
    const qreal baseline = isLimit ? 0.0 : opPx * (isIntegral ? 0.14 : 0.12);
    const qreal ascent = qMax(fm.ascent(), -ink.top()) - baseline;
    const qreal descent = qMax(fm.descent(), ink.bottom()) + baseline;
    const qreal gap = pxSize * 0.10;

    BigOperatorLayout layout{font, {width, ascent, descent}, bearing, baseline, 0.0, 0.0, 0.0, 0.0};
    if (isIntegral) {
        const auto positions = scriptPositions(layout.metrics, lower, upper, pxSize);
        layout.lowerBaseline = positions.lowerBaseline;
        layout.upperBaseline = positions.upperBaseline;
        layout.lowerX = layout.upperX = width + gap;
        layout.metrics.width = layout.lowerX + qMax(lower.width, upper.width) + pxSize * 0.18;
    } else {
        layout.metrics.width = std::max({width, lower.width, upper.width}) + pxSize * 0.22;
        layout.glyphX += (layout.metrics.width - width) * 0.5;
        layout.lowerX = (layout.metrics.width - lower.width) * 0.5;
        layout.upperX = (layout.metrics.width - upper.width) * 0.5;
        layout.lowerBaseline = descent + gap + lower.ascent;
        layout.upperBaseline = -ascent - gap - upper.descent;
    }
    if (node.secondary) {
        layout.metrics.descent = qMax(descent, layout.lowerBaseline + lower.descent);
    }
    if (node.tertiary) {
        layout.metrics.ascent = qMax(ascent, upper.ascent - layout.upperBaseline);
    }
    return layout;
}

struct RadicalLayout {
    BoxMetrics metrics;
    qreal offset;
    qreal topGap;
    qreal indexBaseline;
};

RadicalLayout radicalLayout(const BoxMetrics &radicand, const BoxMetrics &index, qreal pxSize)
{
    const qreal hookWidth = pxSize * 0.58;
    const qreal topGap = pxSize * 0.18;
    const qreal offset = qMax(0.0, index.width - hookWidth * 0.45);
    const qreal indexBaseline = -(radicand.ascent + topGap) * 0.52 - index.descent;
    const qreal strokeHalf = qMax(1.2, pxSize * 0.07) * 0.5;
    return {
        {offset + hookWidth + radicand.width + pxSize * 0.12,
         qMax(radicand.ascent + topGap + strokeHalf, index.ascent - indexBaseline),
         radicand.descent + strokeHalf},
        offset, topGap, indexBaseline,
    };
}

struct RowLayout {
    qreal cursor = 0.0;
    qreal left = 0.0;
    qreal right = 0.0;
    BoxMetrics metrics;

    void append(const BoxMetrics &child)
    {
        if (child.ascent > 0.0 || child.descent > 0.0) {
            left = qMin(left, cursor);
            right = qMax(right, cursor + child.width);
        }
        cursor += child.width;
        metrics.width = qMax(right, cursor) - left;
        metrics.ascent = qMax(metrics.ascent, child.ascent);
        metrics.descent = qMax(metrics.descent, child.descent);
    }
};

struct MatrixLayout {
    QVector<qreal> widths;
    QVector<BoxMetrics> rows;
    QVector<QVector<BoxMetrics>> cells;
    qreal innerWidth = 0.0;
    qreal innerHeight = 0.0;
    qreal cellPx;
    qreal columnGap;
    qreal rowGap;
};

template<typename Measure>
MatrixLayout matrixLayout(const MathAst::Node &node, qreal pxSize, Measure measureCell)
{
    MatrixLayout layout;
    layout.cellPx = pxSize * 0.94;
    layout.columnGap = pxSize * 0.65;
    layout.rowGap = pxSize * 0.28;
    for (const auto &row : node.matrixRows) {
        if (row.size() > layout.widths.size()) {
            layout.widths.resize(row.size());
        }
        QVector<BoxMetrics> cells;
        cells.reserve(row.size());
        BoxMetrics rowBox;
        for (qsizetype c = 0; c < row.size(); ++c) {
            const BoxMetrics cell = measureCell(row.at(c), layout.cellPx);
            cells.append(cell);
            layout.widths[c] = qMax(layout.widths.at(c), cell.width);
            rowBox.ascent = qMax(rowBox.ascent, cell.ascent);
            rowBox.descent = qMax(rowBox.descent, cell.descent);
        }
        layout.cells.append(std::move(cells));
        layout.rows.append(rowBox);
        layout.innerHeight += rowBox.height();
    }
    for (qreal width : std::as_const(layout.widths)) {
        layout.innerWidth += width;
    }
    layout.innerWidth += qMax(qsizetype(0), layout.widths.size() - 1) * layout.columnGap;
    layout.innerHeight += qMax(qsizetype(0), layout.rows.size() - 1) * layout.rowGap;
    return layout;
}

qreal matrixCellOffset(MathAst::MatrixAlignment alignment, qsizetype column, qreal extraWidth)
{
    switch (alignment) {
    case MathAst::MatrixAlignment::Left:
        return 0.0;
    case MathAst::MatrixAlignment::AlternatingRightLeft:
        return column % 2 == 0 ? extraWidth : 0.0;
    case MathAst::MatrixAlignment::Center:
        return extraWidth * 0.5;
    }
    return 0.0;
}

} // namespace

QFont MathFormulaRenderer::makeFont(qreal pxSize, bool italic, bool bold)
{
    QFont f(QStringLiteral("STIX Two Math"));
    f.setStyleHint(QFont::Serif);
    f.setFamilies({
        QStringLiteral("STIX Two Math"),
        QStringLiteral("DejaVu Math TeX Gyre"),
        QStringLiteral("Latin Modern Math"),
        QStringLiteral("Cambria Math"),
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

MathFormulaRenderer::BoxMetrics MathFormulaRenderer::measure(const MathAst::NodePtr &node, qreal pxSize)
{
    using namespace MathAst;
    if (!node) {
        return {};
    }

    switch (node->kind) {
    case NodeKind::Row: {
        RowLayout row;
        for (const auto &ch : node->children) {
            row.append(measure(ch, pxSize));
        }
        if (row.metrics.ascent == 0.0 && row.metrics.descent == 0.0) {
            const QFontMetricsF fm(makeFont(pxSize));
            row.metrics.ascent = fm.ascent();
            row.metrics.descent = fm.descent();
        }
        return row.metrics;
    }

    case NodeKind::Text: {
        const ResolvedTextRun run = resolveTextRun(node->text, pxSize, node->italic, node->bold);
        const QFontMetricsF fm(run.font);
        const qreal italicPad = run.italicPad ? pxSize * 0.07 : 0.0;
        return {fm.horizontalAdvance(run.text) + italicPad, fm.ascent(), fm.descent()};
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
        const BoxMetrics index = measure(node->secondary, qMax(kMinScriptPx, pxSize * 0.58));
        return radicalLayout(inner, index, pxSize).metrics;
    }

    case NodeKind::Script: {
        const BoxMetrics base = measure(node->primary, pxSize);
        const qreal scriptPx = qMax(kMinScriptPx, pxSize * kScriptScale);
        const BoxMetrics lower = measure(node->secondary, scriptPx);
        const BoxMetrics upper = measure(node->tertiary, scriptPx);
        const auto positions = scriptPositions(base, lower, upper, pxSize);

        return {
            base.width + pxSize * 0.06 + qMax(lower.width, upper.width),
            node->tertiary ? qMax(base.ascent, upper.ascent - positions.upperBaseline) : base.ascent,
            node->secondary ? qMax(base.descent, positions.lowerBaseline + lower.descent) : base.descent,
        };
    }

    case NodeKind::BigOp: {
        const qreal limitPx = qMax(kMinScriptPx, pxSize * 0.65);
        const BoxMetrics lower = measure(node->secondary, limitPx);
        const BoxMetrics upper = measure(node->tertiary, limitPx);
        return bigOperatorLayout(*node, lower, upper, pxSize).metrics;
    }

    case NodeKind::Delimited: {
        const BoxMetrics body = measure(node->primary, pxSize);
        const qreal dW = pxSize * 0.36;
        const qreal leftW = node->leftDelim.isEmpty() ? 0.0 : dW;
        const qreal rightW = node->rightDelim.isEmpty() ? 0.0 : dW;
        const qreal heightPad = pxSize * 0.04 + delimiterStrokeWidth(pxSize) * 0.5;
        return {leftW + body.width + rightW + pxSize * 0.10, body.ascent + heightPad, body.descent + heightPad};
    }

    case NodeKind::Matrix: {
        const auto matrix = matrixLayout(*node, pxSize, measure);
        if (matrix.widths.isEmpty()) {
            return {pxSize, pxSize * 0.8, pxSize * 0.2};
        }
        const qreal dW = pxSize * 0.42;
        const qreal leftW = node->leftDelim.isEmpty() ? 0.0 : dW;
        const qreal rightW = node->rightDelim.isEmpty() ? 0.0 : dW;
        const qreal axisY = pxSize * 0.30;
        const qreal halfH = matrix.innerHeight * 0.5 + pxSize * 0.10
            + delimiterStrokeWidth(pxSize) * 0.5;
        return {leftW + matrix.innerWidth + rightW + pxSize * 0.24, axisY + halfH, qMax(0.0, halfH - axisY)};
    }
    }
    return {};
}

QSizeF MathFormulaRenderer::layoutSize(const MathAst::ParseResult &parsed,
                                       qreal fontSize,
                                       BoxMetrics *rootMetricsOut)
{
    BoxMetrics metrics;
    if (parsed.root) {
        metrics = measure(parsed.root, fontSize);
    } else {
        metrics = {0.0, fontSize, fontSize * 0.25};
    }
    if (rootMetricsOut) {
        *rootMetricsOut = metrics;
    }
    return QSizeF(
        qCeil(metrics.width + kPaddingX * 2.0),
        qCeil(qMax(fontSize * 1.4, metrics.height()) + kPaddingY * 2.0));
}

void MathFormulaRenderer::drawDelimiter(QPainter *p,
                                        const QString &delim,
                                        qreal x,
                                        qreal topY,
                                        qreal height,
                                        qreal pxSize,
                                        const QColor &textColor)
{
    if (delim.isEmpty()) {
        return;
    }
    const qreal w = pxSize * 0.34;
    const qreal strokeW = delimiterStrokeWidth(pxSize);

    p->save();
    QPen pen(textColor, strokeW, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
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
    } else if (delim == QStringLiteral("⌊") || delim == QStringLiteral("⌋")
               || delim == QStringLiteral("⌈") || delim == QStringLiteral("⌉")) {
        const bool left = delim == QStringLiteral("⌊") || delim == QStringLiteral("⌈");
        const bool floor = delim == QStringLiteral("⌊") || delim == QStringLiteral("⌋");
        const qreal verticalX = x + w * (left ? 0.25 : 0.75);
        const qreal tickX = x + w * (left ? 0.80 : 0.20);
        const qreal bottomY = topY + height;
        const qreal tickY = floor ? bottomY : topY;
        p->drawLine(QPointF(verticalX, topY), QPointF(verticalX, bottomY));
        p->drawLine(QPointF(verticalX, tickY), QPointF(tickX, tickY));
    } else if (delim == QStringLiteral("⟨") || delim == QStringLiteral("⟩")) {
        const bool left = delim == QStringLiteral("⟨");
        const qreal outerX = x + w * (left ? 0.82 : 0.18);
        const qreal tipX = x + w * (left ? 0.18 : 0.82);
        QPainterPath path;
        path.moveTo(outerX, topY);
        path.lineTo(tipX, topY + height * 0.5);
        path.lineTo(outerX, topY + height);
        p->drawPath(path);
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

void MathFormulaRenderer::drawNode(QPainter *p,
                                   const MathAst::NodePtr &node,
                                   qreal x,
                                   qreal baselineY,
                                   qreal pxSize,
                                   const QColor &textColor)
{
    using namespace MathAst;
    if (!node) {
        return;
    }

    switch (node->kind) {
    case NodeKind::Row: {
        RowLayout row;
        QVector<qreal> starts;
        starts.reserve(node->children.size());
        for (const auto &ch : node->children) {
            starts.append(row.cursor);
            row.append(measure(ch, pxSize));
        }
        for (qsizetype i = 0; i < node->children.size(); ++i) {
            drawNode(p, node->children.at(i), x + starts.at(i) - row.left, baselineY, pxSize, textColor);
        }
        break;
    }

    case NodeKind::Text: {
        const ResolvedTextRun run = resolveTextRun(node->text, pxSize, node->italic, node->bold);
        p->setFont(run.font);
        p->setPen(textColor);
        p->drawText(QPointF(x, baselineY), run.text);
        break;
    }

    case NodeKind::Operator: {
        p->setFont(makeFont(pxSize, false, false));
        p->setPen(textColor);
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

        const qreal numX = x + (totalW - num.width) * 0.5;
        const qreal numBaseline = axisY - ruleHalf - gap - num.descent;
        drawNode(p, node->primary, numX, numBaseline, childPx, textColor);

        p->save();
        p->setPen(QPen(textColor, qMax(1.1, pxSize * 0.065), Qt::SolidLine, Qt::RoundCap));
        p->drawLine(QPointF(x + hPad * 0.4, axisY), QPointF(x + totalW - hPad * 0.4, axisY));
        p->restore();

        const qreal denX = x + (totalW - den.width) * 0.5;
        const qreal denBaseline = axisY + ruleHalf + gap + den.ascent;
        drawNode(p, node->secondary, denX, denBaseline, childPx, textColor);
        break;
    }

    case NodeKind::Sqrt: {
        const BoxMetrics inner = measure(node->primary, pxSize);
        const qreal hookW = pxSize * 0.58;
        const qreal idxPx = qMax(kMinScriptPx, pxSize * 0.58);
        const BoxMetrics index = measure(node->secondary, idxPx);
        const auto layout = radicalLayout(inner, index, pxSize);
        drawNode(p, node->secondary, x, baselineY + layout.indexBaseline, idxPx, textColor);

        const qreal radX = x + layout.offset;
        const qreal topY = baselineY - inner.ascent - layout.topGap;
        const qreal botY = baselineY + inner.descent;
        const qreal midY = topY + (botY - topY) * 0.58;

        p->save();
        p->setPen(QPen(textColor, qMax(1.2, pxSize * 0.07), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath radical;
        radical.moveTo(radX + hookW * 0.05, midY);
        radical.lineTo(radX + hookW * 0.28, midY - pxSize * 0.06);
        radical.lineTo(radX + hookW * 0.52, botY);
        radical.lineTo(radX + hookW * 0.92, topY);
        radical.lineTo(x + layout.metrics.width - pxSize * 0.05, topY);
        p->drawPath(radical);
        p->restore();

        drawNode(p, node->primary, radX + hookW, baselineY, pxSize, textColor);
        break;
    }

    case NodeKind::Script: {
        const BoxMetrics base = measure(node->primary, pxSize);
        const qreal scriptPx = qMax(kMinScriptPx, pxSize * kScriptScale);
        const BoxMetrics lower = measure(node->secondary, scriptPx);
        const BoxMetrics upper = measure(node->tertiary, scriptPx);
        const auto positions = scriptPositions(base, lower, upper, pxSize);
        const qreal scriptX = x + base.width + pxSize * 0.06;

        drawNode(p, node->primary, x, baselineY, pxSize, textColor);
        drawNode(p, node->tertiary, scriptX, baselineY + positions.upperBaseline, scriptPx, textColor);
        drawNode(p, node->secondary, scriptX, baselineY + positions.lowerBaseline, scriptPx, textColor);
        break;
    }

    case NodeKind::BigOp: {
        const qreal limitPx = qMax(kMinScriptPx, pxSize * 0.65);
        const BoxMetrics lower = measure(node->secondary, limitPx);
        const BoxMetrics upper = measure(node->tertiary, limitPx);
        const auto layout = bigOperatorLayout(*node, lower, upper, pxSize);

        p->setFont(layout.font);
        p->setPen(textColor);
        p->drawText(QPointF(x + layout.glyphX, baselineY + layout.glyphBaseline), node->text);
        drawNode(p, node->tertiary, x + layout.upperX, baselineY + layout.upperBaseline, limitPx, textColor);
        drawNode(p, node->secondary, x + layout.lowerX, baselineY + layout.lowerBaseline, limitPx, textColor);
        break;
    }

    case NodeKind::Delimited: {
        const BoxMetrics body = measure(node->primary, pxSize);
        const qreal dW = pxSize * 0.36;
        const qreal leftW = node->leftDelim.isEmpty() ? 0.0 : dW;
        const qreal topY = baselineY - body.ascent - pxSize * 0.04;
        const qreal totalH = body.height() + pxSize * 0.08;

        if (!node->leftDelim.isEmpty()) {
            drawDelimiter(p, node->leftDelim, x, topY, totalH, pxSize, textColor);
        }
        drawNode(p, node->primary, x + leftW + pxSize * 0.05, baselineY, pxSize, textColor);
        if (!node->rightDelim.isEmpty()) {
            drawDelimiter(p, node->rightDelim, x + leftW + body.width + pxSize * 0.10, topY, totalH, pxSize, textColor);
        }
        break;
    }

    case NodeKind::Matrix: {
        const auto matrix = matrixLayout(*node, pxSize, measure);
        if (matrix.widths.isEmpty()) {
            break;
        }

        const qreal dW = pxSize * 0.42;
        const qreal leftW = node->leftDelim.isEmpty() ? 0.0 : dW;
        const qreal axisY = baselineY - pxSize * 0.30;
        const qreal topY = axisY - matrix.innerHeight * 0.5;
        const qreal delimTop = topY - pxSize * 0.10;
        const qreal delimH = matrix.innerHeight + pxSize * 0.20;

        if (!node->leftDelim.isEmpty()) {
            drawDelimiter(p, node->leftDelim, x, delimTop, delimH, pxSize, textColor);
        }

        qreal curY = topY;
        for (qsizetype r = 0; r < matrix.rows.size(); ++r) {
            const qreal rowBaseY = curY + matrix.rows.at(r).ascent;
            qreal curX = x + leftW + pxSize * 0.12;
            for (qsizetype c = 0; c < matrix.cells.at(r).size(); ++c) {
                const auto &cellNode = node->matrixRows.at(r).at(c);
                const BoxMetrics cell = matrix.cells.at(r).at(c);
                const qreal extraWidth = matrix.widths.at(c) - cell.width;
                const qreal offset = matrixCellOffset(node->matrixAlignment, c, extraWidth);
                drawNode(p, cellNode, curX + offset, rowBaseY, matrix.cellPx, textColor);
                curX += matrix.widths.at(c) + matrix.columnGap;
            }
            curY += matrix.rows.at(r).height() + matrix.rowGap;
        }

        if (!node->rightDelim.isEmpty()) {
            drawDelimiter(p, node->rightDelim, x + leftW + matrix.innerWidth + pxSize * 0.20, delimTop, delimH, pxSize, textColor);
        }
        break;
    }
    }
}

void MathFormulaRenderer::paint(QPainter *painter,
                                const MathAst::ParseResult &parsed,
                                const BoxMetrics &rootMetrics,
                                qreal fontSize,
                                const QColor &textColor)
{
    if (!painter || !parsed.root) {
        return;
    }
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setRenderHint(QPainter::TextAntialiasing, true);

    const qreal baselineY = kPaddingY + rootMetrics.ascent;
    drawNode(painter, parsed.root, kPaddingX, baselineY, fontSize, textColor);
}

QImage MathFormulaRenderer::renderToImage(const QString &latex,
                                          qreal fontSize,
                                          const QColor &textColor,
                                          qreal scaleFactor,
                                          QSizeF *logicalSizeOut,
                                          const QColor &backgroundColor)
{
    if (latex.trimmed().isEmpty()) {
        return {};
    }
    const MathAst::ParseResult parsed = LatexParser::parse(latex);
    if (!parsed.root) {
        return {};
    }
    const qreal clampedFont = qBound(10.0, fontSize, 42.0);
    const qreal clampedScale = qBound(1.0, scaleFactor, 6.0);

    BoxMetrics rootMetrics;
    const QSizeF logicalSize = layoutSize(parsed, clampedFont, &rootMetrics);

    const int imgW = qMax(1, qCeil(logicalSize.width() * clampedScale));
    const int imgH = qMax(1, qCeil(logicalSize.height() * clampedScale));

    QImage raw(imgW, imgH, QImage::Format_ARGB32_Premultiplied);
    raw.fill(Qt::transparent);
    raw.setDevicePixelRatio(clampedScale);

    QPainter painter(&raw);
    paint(&painter, parsed, rootMetrics, clampedFont, textColor);
    painter.end();
    raw.setDevicePixelRatio(1.0);

    // Tightly crop to actual non-transparent ink bounds plus symmetric padding
    int minX = raw.width();
    int minY = raw.height();
    int maxX = -1;
    int maxY = -1;
    for (int y = 0; y < raw.height(); ++y) {
        const QRgb *row = reinterpret_cast<const QRgb *>(raw.constScanLine(y));
        for (int x = 0; x < raw.width(); ++x) {
            if (qAlpha(row[x]) > 0) {
                if (x < minX) minX = x;
                if (x > maxX) maxX = x;
                if (y < minY) minY = y;
                if (y > maxY) maxY = y;
            }
        }
    }

    QImage cropped;
    if (maxX >= minX && maxY >= minY) {
        const int pad = qMax(2, qRound(6.0 * clampedScale));
        const int cropW = (maxX - minX + 1) + pad * 2;
        const int cropH = (maxY - minY + 1) + pad * 2;
        cropped = QImage(cropW, cropH, QImage::Format_ARGB32_Premultiplied);
        cropped.fill(backgroundColor.isValid() ? backgroundColor : Qt::transparent);
        QPainter cp(&cropped);
        cp.drawImage(QPoint(pad, pad), raw, QRect(minX, minY, maxX - minX + 1, maxY - minY + 1));
        cp.end();
    } else {
        cropped = QImage(raw.size(), QImage::Format_ARGB32_Premultiplied);
        cropped.fill(backgroundColor.isValid() ? backgroundColor : Qt::transparent);
        QPainter cp(&cropped);
        cp.drawImage(cropped.rect(), raw);
        cp.end();
    }

    if (logicalSizeOut) {
        *logicalSizeOut = QSizeF(cropped.width() / clampedScale, cropped.height() / clampedScale);
    }
    cropped.setDevicePixelRatio(clampedScale);
    return cropped;
}

bool MathFormulaRenderer::renderToPngFile(const QString &latex,
                                          const QString &filePath,
                                          qreal fontSize,
                                          const QColor &textColor,
                                          qreal scaleFactor,
                                          QSizeF *logicalSizeOut)
{
    const QImage image = renderToImage(latex, fontSize, textColor, scaleFactor, logicalSizeOut);
    if (image.isNull()) {
        return false;
    }
    return image.save(filePath, "PNG");
}
