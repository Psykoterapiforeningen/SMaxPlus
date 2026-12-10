#include "MathFormulaRenderer.h"
#include "LatexParser.h"

#include <QFontDatabase>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>
#include <algorithm>

namespace {
// One parsed level can contribute both a row and a script node.
constexpr int kMaxRenderDepth = MathAst::kMaxNestingDepth * 2;
constexpr qreal kMinScriptPx = 10.0;
constexpr qreal kScriptScale = 0.72;
constexpr qreal kFracScale = 0.88;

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
    return measureNode(node, pxSize, 0);
}

MathFormulaRenderer::BoxMetrics MathFormulaRenderer::measureNode(const MathAst::NodePtr &node, qreal pxSize, int depth)
{
    using namespace MathAst;
    if (!node || depth >= kMaxRenderDepth) {
        return {};
    }

    switch (node->kind) {
    case NodeKind::Row: {
        BoxMetrics total;
        for (const auto &ch : node->children) {
            const BoxMetrics cm = measureNode(ch, pxSize, depth + 1);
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
        const ResolvedTextRun run = resolveTextRun(node->text, pxSize, node->italic, node->bold);
        const QFontMetricsF fm(run.font);
        const qreal italicPad = run.italicPad ? pxSize * 0.07 : 0.0;
        return {fm.horizontalAdvance(run.text) + italicPad, fm.ascent(), fm.descent()};
    }

    case NodeKind::Operator: {
        const QFontMetricsF fm(makeFont(pxSize, false, node->bold));
        const qreal pad = pxSize * 0.24;
        return {fm.horizontalAdvance(node->text) + pad * 2.0, fm.ascent(), fm.descent()};
    }

    case NodeKind::Space: {
        return {node->spaceEm * pxSize, 0.0, 0.0};
    }

    case NodeKind::Fraction: {
        const qreal childPx = qMax(kMinScriptPx, pxSize * kFracScale);
        const BoxMetrics num = measureNode(node->primary, childPx, depth + 1);
        const BoxMetrics den = measureNode(node->secondary, childPx, depth + 1);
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
        const BoxMetrics inner = measureNode(node->primary, pxSize, depth + 1);
        const qreal hookW = pxSize * 0.58;
        const qreal topGap = pxSize * 0.18;
        const qreal rPad = pxSize * 0.12;
        qreal indexExtraW = 0.0;
        qreal indexExtraAsc = 0.0;
        if (node->secondary) {
            const BoxMetrics idx = measureNode(node->secondary, qMax(kMinScriptPx, pxSize * 0.58), depth + 1);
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
        const BoxMetrics base = measureNode(node->primary, pxSize, depth + 1);
        const qreal scriptPx = qMax(kMinScriptPx, pxSize * kScriptScale);
        BoxMetrics subM;
        BoxMetrics supM;
        if (node->secondary) subM = measureNode(node->secondary, scriptPx, depth + 1);
        if (node->tertiary) supM = measureNode(node->tertiary, scriptPx, depth + 1);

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
        const QFontMetricsF fm(makeFont(opPx, false, node->bold));
        const qreal opW = fm.horizontalAdvance(node->text);
        const qreal opAsc = isLim ? fm.ascent() : opPx * 0.65;
        const qreal opDesc = isLim ? fm.descent() : opPx * 0.35;

        const qreal limPx = qMax(kMinScriptPx, pxSize * 0.65);
        BoxMetrics lowerM = node->secondary ? measureNode(node->secondary, limPx, depth + 1) : BoxMetrics{};
        BoxMetrics upperM = node->tertiary ? measureNode(node->tertiary, limPx, depth + 1) : BoxMetrics{};

        if (node->text == QStringLiteral("∫") || node->text == QStringLiteral("∬")) {
            const qreal w = opW + pxSize * 0.14 + qMax(lowerM.width, upperM.width) + pxSize * 0.18;
            const qreal asc = qMax(opAsc, opAsc * 0.72 + upperM.ascent);
            const qreal desc = qMax(opDesc, opDesc * 0.72 + lowerM.descent);
            return {w, asc, desc};
        }

        const qreal w = std::max({opW, lowerM.width, upperM.width}) + pxSize * 0.22;
        const qreal gap = pxSize * 0.10;
        const qreal asc = opAsc + (node->tertiary ? (gap + upperM.height()) : 0.0);
        const qreal desc = opDesc + (node->secondary ? (gap + lowerM.height()) : 0.0);
        return {w, asc, desc};
    }

    case NodeKind::Delimited: {
        const BoxMetrics body = measureNode(node->primary, pxSize, depth + 1);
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
                const BoxMetrics cm = measureNode(node->matrixRows.at(r).at(c), pxSize * 0.94, depth + 1);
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
    const qreal strokeW = qMax(1.1, pxSize * 0.075);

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
                                   const QColor &textColor,
                                   int depth)
{
    using namespace MathAst;
    if (!node || depth >= kMaxRenderDepth) {
        return;
    }

    switch (node->kind) {
    case NodeKind::Row: {
        qreal curX = x;
        for (const auto &ch : node->children) {
            drawNode(p, ch, curX, baselineY, pxSize, textColor, depth + 1);
            curX += measureNode(ch, pxSize, depth + 1).width;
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
        p->setFont(makeFont(pxSize, false, node->bold));
        p->setPen(textColor);
        p->drawText(QPointF(x + pxSize * 0.24, baselineY), node->text);
        break;
    }

    case NodeKind::Space:
        break;

    case NodeKind::Fraction: {
        const qreal childPx = qMax(kMinScriptPx, pxSize * kFracScale);
        const BoxMetrics num = measureNode(node->primary, childPx, depth + 1);
        const BoxMetrics den = measureNode(node->secondary, childPx, depth + 1);
        const qreal contentW = qMax(num.width, den.width);
        const qreal hPad = pxSize * 0.18;
        const qreal totalW = contentW + hPad * 2.0;
        const qreal axisY = baselineY - pxSize * 0.30;
        const qreal gap = pxSize * 0.16;
        const qreal ruleHalf = qMax(1.0, pxSize * 0.04);

        const qreal numX = x + (totalW - num.width) * 0.5;
        const qreal numBaseline = axisY - ruleHalf - gap - num.descent;
        drawNode(p, node->primary, numX, numBaseline, childPx, textColor, depth + 1);

        p->save();
        p->setPen(QPen(textColor, qMax(1.1, pxSize * 0.065), Qt::SolidLine, Qt::RoundCap));
        p->drawLine(QPointF(x + hPad * 0.4, axisY), QPointF(x + totalW - hPad * 0.4, axisY));
        p->restore();

        const qreal denX = x + (totalW - den.width) * 0.5;
        const qreal denBaseline = axisY + ruleHalf + gap + den.ascent;
        drawNode(p, node->secondary, denX, denBaseline, childPx, textColor, depth + 1);
        break;
    }

    case NodeKind::Sqrt: {
        const BoxMetrics inner = measureNode(node->primary, pxSize, depth + 1);
        const qreal hookW = pxSize * 0.58;
        const qreal topGap = pxSize * 0.16;
        const qreal rPad = pxSize * 0.12;
        qreal indexExtraW = 0.0;
        if (node->secondary) {
            const qreal idxPx = qMax(kMinScriptPx, pxSize * 0.58);
            const BoxMetrics idx = measureNode(node->secondary, idxPx, depth + 1);
            indexExtraW = qMax(0.0, idx.width - hookW * 0.45);
            drawNode(p, node->secondary, x, baselineY - inner.ascent * 0.52, idxPx, textColor, depth + 1);
        }

        const qreal radX = x + indexExtraW;
        const qreal topY = baselineY - inner.ascent - topGap;
        const qreal botY = baselineY + inner.descent;
        const qreal midY = topY + (botY - topY) * 0.58;

        p->save();
        p->setPen(QPen(textColor, qMax(1.2, pxSize * 0.07), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath radical;
        radical.moveTo(radX + hookW * 0.05, midY);
        radical.lineTo(radX + hookW * 0.28, midY - pxSize * 0.06);
        radical.lineTo(radX + hookW * 0.52, botY);
        radical.lineTo(radX + hookW * 0.92, topY);
        radical.lineTo(radX + hookW + inner.width + rPad * 0.6, topY);
        p->drawPath(radical);
        p->restore();

        drawNode(p, node->primary, radX + hookW, baselineY, pxSize, textColor, depth + 1);
        break;
    }

    case NodeKind::Script: {
        const BoxMetrics base = measureNode(node->primary, pxSize, depth + 1);
        const qreal scriptPx = qMax(kMinScriptPx, pxSize * kScriptScale);
        drawNode(p, node->primary, x, baselineY, pxSize, textColor, depth + 1);

        const qreal scriptX = x + base.width + pxSize * 0.06;
        if (node->tertiary) {
            const qreal supShift = qMax(base.ascent * 0.48, pxSize * 0.38);
            drawNode(p, node->tertiary, scriptX, baselineY - supShift, scriptPx, textColor, depth + 1);
        }
        if (node->secondary) {
            const qreal subShift = qMax(base.descent * 0.65, pxSize * 0.25);
            drawNode(p, node->secondary, scriptX, baselineY + subShift, scriptPx, textColor, depth + 1);
        }
        break;
    }

    case NodeKind::BigOp: {
        const bool isLim = (node->text == QStringLiteral("lim"));
        const bool isInt = (node->text == QStringLiteral("∫") || node->text == QStringLiteral("∬"));
        const qreal opPx = isLim ? pxSize : pxSize * 1.55;
        const QFont opFont = makeFont(opPx, false, node->bold);
        const QFontMetricsF fm(opFont);
        const qreal opW = fm.horizontalAdvance(node->text);
        const qreal limPx = qMax(kMinScriptPx, pxSize * 0.65);

        const BoxMetrics lowerM = node->secondary ? measureNode(node->secondary, limPx, depth + 1) : BoxMetrics{};
        const BoxMetrics upperM = node->tertiary ? measureNode(node->tertiary, limPx, depth + 1) : BoxMetrics{};

        if (isInt) {
            p->setFont(opFont);
            p->setPen(textColor);
            p->drawText(QPointF(x, baselineY + opPx * 0.14), node->text);
            const qreal limX = x + opW + pxSize * 0.10;
            if (node->tertiary) {
                drawNode(p, node->tertiary, limX, baselineY - opPx * 0.45, limPx, textColor, depth + 1);
            }
            if (node->secondary) {
                drawNode(p, node->secondary, limX, baselineY + opPx * 0.32, limPx, textColor, depth + 1);
            }
        } else {
            const qreal totalW = std::max({opW, lowerM.width, upperM.width}) + pxSize * 0.22;
            const qreal opAsc = isLim ? fm.ascent() : opPx * 0.65;
            const qreal opDesc = isLim ? fm.descent() : opPx * 0.35;
            const qreal gap = pxSize * 0.10;

            p->setFont(opFont);
            p->setPen(textColor);
            p->drawText(QPointF(x + (totalW - opW) * 0.5, baselineY + (isLim ? 0.0 : opPx * 0.12)), node->text);

            if (node->tertiary) {
                const qreal upX = x + (totalW - upperM.width) * 0.5;
                const qreal upBase = baselineY - opAsc - gap - upperM.descent;
                drawNode(p, node->tertiary, upX, upBase, limPx, textColor, depth + 1);
            }
            if (node->secondary) {
                const qreal loX = x + (totalW - lowerM.width) * 0.5;
                const qreal loBase = baselineY + opDesc + gap + lowerM.ascent;
                drawNode(p, node->secondary, loX, loBase, limPx, textColor, depth + 1);
            }
        }
        break;
    }

    case NodeKind::Delimited: {
        const BoxMetrics body = measureNode(node->primary, pxSize, depth + 1);
        const qreal dW = pxSize * 0.36;
        const qreal leftW = node->leftDelim.isEmpty() ? 0.0 : dW;
        const qreal topY = baselineY - body.ascent - pxSize * 0.04;
        const qreal totalH = body.height() + pxSize * 0.08;

        if (!node->leftDelim.isEmpty()) {
            drawDelimiter(p, node->leftDelim, x, topY, totalH, pxSize, textColor);
        }
        drawNode(p, node->primary, x + leftW + pxSize * 0.05, baselineY, pxSize, textColor, depth + 1);
        if (!node->rightDelim.isEmpty()) {
            drawDelimiter(p, node->rightDelim, x + leftW + body.width + pxSize * 0.10, topY, totalH, pxSize, textColor);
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
                const BoxMetrics cm = measureNode(node->matrixRows.at(r).at(c), cellPx, depth + 1);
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
            drawDelimiter(p, node->leftDelim, x, delimTop, delimH, pxSize, textColor);
        }

        qreal curY = topY;
        for (int r = 0; r < rows; ++r) {
            const qreal rowBaseY = curY + rowAsc[r];
            qreal curX = x + leftW + pxSize * 0.12;
            for (int c = 0; c < node->matrixRows.at(r).size(); ++c) {
                const auto &cellNode = node->matrixRows.at(r).at(c);
                const BoxMetrics cm = measureNode(cellNode, cellPx, depth + 1);
                drawNode(p, cellNode, curX + (colW[c] - cm.width) * 0.5, rowBaseY, cellPx, textColor, depth + 1);
                curX += colW[c] + colGap;
            }
            curY += rowAsc[r] + rowDesc[r] + rowGap;
        }

        if (!node->rightDelim.isEmpty()) {
            drawDelimiter(p, node->rightDelim, x + leftW + innerW + pxSize * 0.20, delimTop, delimH, pxSize, textColor);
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
    drawNode(painter, parsed.root, kPaddingX, baselineY, fontSize, textColor, 0);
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
