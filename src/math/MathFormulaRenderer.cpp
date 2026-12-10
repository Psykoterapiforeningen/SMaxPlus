#include "MathFormulaRenderer.h"
#include "LatexParser.h"

#include <QFontDatabase>
#include <QFontMetricsF>
#include <QHash>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>
#include <algorithm>
#include <variant>

namespace {
constexpr qreal kMinScriptPx = 10.0;
constexpr qreal kScriptScale = 0.72;
constexpr qreal kFracScale = 0.88;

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

using BoxMetrics = MathFormulaRenderer::BoxMetrics;

QSizeF paddedSize(const BoxMetrics &metrics, qreal fontSize)
{
    return QSizeF(
        qCeil(metrics.width + MathFormulaRenderer::kPaddingX * 2.0),
        qCeil(qMax(fontSize * 1.4, metrics.height()) + MathFormulaRenderer::kPaddingY * 2.0));
}

struct TextCommand {
    QString text;
    QFont font;
    QPointF baseline;

    void paint(QPainter &painter, const QColor &color) const
    {
        painter.setFont(font);
        painter.setPen(color);
        painter.drawText(baseline, text);
    }
};

struct CenteredTextCommand {
    QString text;
    QFont font;
    QRectF rect;

    void paint(QPainter &painter, const QColor &color) const
    {
        painter.setFont(font);
        painter.setPen(color);
        painter.drawText(rect, Qt::AlignCenter, text);
    }
};

struct PathCommand {
    QPainterPath path;
    qreal width;

    void paint(QPainter &painter, const QColor &color) const
    {
        painter.setPen(QPen(color, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(path);
    }
};

struct FontMetrics {
    QFont font;
    QFontMetricsF metrics;
};

} // namespace

struct MathFormulaRenderer::LayoutData {
    QVector<std::variant<TextCommand, CenteredTextCommand, PathCommand>> commands;
};

// One parsed level can contribute both a row and a script node.
constexpr int kMaxRenderDepth = MathAst::kMaxNestingDepth * 2;

class MathFormulaRenderer::LayoutBuilder
{
public:
    BoxMetrics measure(const MathAst::NodePtr &node, qreal pxSize, int depth = 0);
    void recordNode(const MathAst::NodePtr &node, qreal x, qreal baselineY, qreal pxSize, int depth = 0);
    LayoutData data;

private:
    using BoxKey = std::pair<const MathAst::Node *, qreal>;

    BoxMetrics measureNode(const MathAst::NodePtr &node, qreal pxSize, int depth);
    BoxMetrics measured(const MathAst::NodePtr &node, qreal pxSize) const;
    const FontMetrics &fontMetrics(qreal pxSize, bool italic = false, bool bold = false, bool pi = false);
    void recordDelimiter(const QString &delim, qreal x, qreal topY, qreal height, qreal pxSize);

    QHash<BoxKey, BoxMetrics> m_boxes;
    QHash<int, FontMetrics> m_fonts;
};

const FontMetrics &MathFormulaRenderer::LayoutBuilder::fontMetrics(qreal pxSize, bool italic, bool bold, bool pi)
{
    const int pixels = qMax(9, qRound(pxSize));
    const int key = pixels * 8 + int(italic) + 2 * int(bold) + 4 * int(pi);
    auto cached = m_fonts.constFind(key);
    if (cached == m_fonts.cend()) {
        const QFont font = pi ? makePiFont(pixels, italic, bold) : makeFont(pixels, italic, bold);
        cached = m_fonts.insert(key, {font, QFontMetricsF(font)});
    }
    return cached.value();
}

MathFormulaRenderer::BoxMetrics MathFormulaRenderer::LayoutBuilder::measure(const MathAst::NodePtr &node, qreal pxSize, int depth)
{
    if (!node || depth >= kMaxRenderDepth) {
        return {};
    }
    const BoxKey key(node.get(), pxSize);
    auto cached = m_boxes.constFind(key);
    if (cached == m_boxes.cend()) {
        const BoxMetrics box = measureNode(node, pxSize, depth);
        cached = m_boxes.insert(key, box);
    }
    return cached.value();
}

MathFormulaRenderer::BoxMetrics MathFormulaRenderer::LayoutBuilder::measured(const MathAst::NodePtr &node, qreal pxSize) const
{
    if (!node) {
        return {};
    }
    const auto box = m_boxes.constFind({node.get(), pxSize});
    Q_ASSERT(box != m_boxes.cend());
    return box == m_boxes.cend() ? BoxMetrics{} : box.value();
}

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
    return LayoutBuilder().measure(node, pxSize);
}

MathFormulaRenderer::BoxMetrics MathFormulaRenderer::LayoutBuilder::measureNode(const MathAst::NodePtr &node, qreal pxSize, int depth)
{
    using namespace MathAst;
    switch (node->kind) {
    case NodeKind::Row: {
        BoxMetrics total;
        for (const auto &ch : node->children) {
            const BoxMetrics cm = measure(ch, pxSize, depth + 1);
            total.width += cm.width;
            total.ascent = qMax(total.ascent, cm.ascent);
            total.descent = qMax(total.descent, cm.descent);
        }
        if (total.ascent == 0.0 && total.descent == 0.0) {
            const QFontMetricsF &fm = fontMetrics(pxSize, false, node->bold).metrics;
            total.ascent = fm.ascent();
            total.descent = fm.descent();
        }
        return total;
    }

    case NodeKind::Text: {
        const bool pi = node->text == QStringLiteral("π");
        const auto &fm = fontMetrics(pxSize, node->italic, node->bold, pi).metrics;
        const qreal italicPad = node->italic ? pxSize * 0.07 : 0.0;
        return {fm.horizontalAdvance(node->text) + italicPad, fm.ascent(), fm.descent()};
    }

    case NodeKind::Operator: {
        const auto &fm = fontMetrics(pxSize, false, node->bold).metrics;
        const qreal pad = pxSize * 0.24;
        return {fm.horizontalAdvance(node->text) + pad * 2.0, fm.ascent(), fm.descent()};
    }

    case NodeKind::Space: {
        return {node->spaceEm * pxSize, 0.0, 0.0};
    }

    case NodeKind::Fraction: {
        const qreal childPx = qMax(kMinScriptPx, pxSize * kFracScale);
        const BoxMetrics num = measure(node->primary, childPx, depth + 1);
        const BoxMetrics den = measure(node->secondary, childPx, depth + 1);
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
        const BoxMetrics inner = measure(node->primary, pxSize, depth + 1);
        const qreal hookW = pxSize * 0.58;
        const qreal topGap = pxSize * 0.18;
        const qreal rPad = pxSize * 0.12;
        qreal indexExtraW = 0.0;
        qreal indexExtraAsc = 0.0;
        if (node->secondary) {
            const BoxMetrics idx = measure(node->secondary, qMax(kMinScriptPx, pxSize * 0.58), depth + 1);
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
        const BoxMetrics base = measure(node->primary, pxSize, depth + 1);
        const qreal scriptPx = qMax(kMinScriptPx, pxSize * kScriptScale);
        BoxMetrics subM;
        BoxMetrics supM;
        if (node->secondary) subM = measure(node->secondary, scriptPx, depth + 1);
        if (node->tertiary) supM = measure(node->tertiary, scriptPx, depth + 1);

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
        const auto &fm = fontMetrics(opPx, false, node->bold).metrics;
        const qreal opW = fm.horizontalAdvance(node->text);
        const qreal opAsc = isLim ? fm.ascent() : opPx * 0.65;
        const qreal opDesc = isLim ? fm.descent() : opPx * 0.35;

        const qreal limPx = qMax(kMinScriptPx, pxSize * 0.65);
        BoxMetrics lowerM = node->secondary ? measure(node->secondary, limPx, depth + 1) : BoxMetrics{};
        BoxMetrics upperM = node->tertiary ? measure(node->tertiary, limPx, depth + 1) : BoxMetrics{};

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
        const BoxMetrics body = measure(node->primary, pxSize, depth + 1);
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
                const BoxMetrics cm = measure(node->matrixRows.at(r).at(c), pxSize * 0.94, depth + 1);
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
    return paddedSize(metrics, fontSize);
}

void MathFormulaRenderer::LayoutBuilder::recordDelimiter(const QString &delim, qreal x, qreal topY,
                                                          qreal height, qreal pxSize)
{
    if (delim.isEmpty()) {
        return;
    }
    const qreal w = pxSize * 0.34;
    const qreal strokeW = qMax(1.1, pxSize * 0.075);

    QPainterPath path;
    const auto line = [&path](QPointF from, QPointF to) {
        path.moveTo(from);
        path.lineTo(to);
    };

    if (delim == QStringLiteral("(")) {
        path.moveTo(x + w * 0.85, topY);
        path.cubicTo(x + w * 0.15, topY + height * 0.25,
                     x + w * 0.15, topY + height * 0.75,
                     x + w * 0.85, topY + height);
    } else if (delim == QStringLiteral(")")) {
        path.moveTo(x + w * 0.15, topY);
        path.cubicTo(x + w * 0.85, topY + height * 0.25,
                     x + w * 0.85, topY + height * 0.75,
                     x + w * 0.15, topY + height);
    } else if (delim == QStringLiteral("[")) {
        const qreal tick = w * 0.55;
        line(QPointF(x + w * 0.25 + tick, topY), QPointF(x + w * 0.25, topY));
        line(QPointF(x + w * 0.25, topY), QPointF(x + w * 0.25, topY + height));
        line(QPointF(x + w * 0.25, topY + height), QPointF(x + w * 0.25 + tick, topY + height));
    } else if (delim == QStringLiteral("]")) {
        const qreal tick = w * 0.55;
        line(QPointF(x + w * 0.75 - tick, topY), QPointF(x + w * 0.75, topY));
        line(QPointF(x + w * 0.75, topY), QPointF(x + w * 0.75, topY + height));
        line(QPointF(x + w * 0.75, topY + height), QPointF(x + w * 0.75 - tick, topY + height));
    } else if (delim == QStringLiteral("{")) {
        const qreal midY = topY + height * 0.5;
        path.moveTo(x + w * 0.85, topY);
        path.quadTo(x + w * 0.45, topY, x + w * 0.45, topY + height * 0.15);
        path.lineTo(x + w * 0.45, midY - height * 0.08);
        path.quadTo(x + w * 0.45, midY, x + w * 0.15, midY);
        path.quadTo(x + w * 0.45, midY, x + w * 0.45, midY + height * 0.08);
        path.lineTo(x + w * 0.45, topY + height * 0.85);
        path.quadTo(x + w * 0.45, topY + height, x + w * 0.85, topY + height);
    } else if (delim == QStringLiteral("}")) {
        const qreal midY = topY + height * 0.5;
        path.moveTo(x + w * 0.15, topY);
        path.quadTo(x + w * 0.55, topY, x + w * 0.55, topY + height * 0.15);
        path.lineTo(x + w * 0.55, midY - height * 0.08);
        path.quadTo(x + w * 0.55, midY, x + w * 0.85, midY);
        path.quadTo(x + w * 0.55, midY, x + w * 0.55, midY + height * 0.08);
        path.lineTo(x + w * 0.55, topY + height * 0.85);
        path.quadTo(x + w * 0.55, topY + height, x + w * 0.15, topY + height);
    } else if (delim == QStringLiteral("|")) {
        line(QPointF(x + w * 0.5, topY), QPointF(x + w * 0.5, topY + height));
    } else if (delim == QStringLiteral("‖")) {
        line(QPointF(x + w * 0.35, topY), QPointF(x + w * 0.35, topY + height));
        line(QPointF(x + w * 0.65, topY), QPointF(x + w * 0.65, topY + height));
    } else {
        data.commands.append(CenteredTextCommand{delim, fontMetrics(pxSize).font, QRectF(x, topY, w, height)});
        return;
    }

    data.commands.append(PathCommand{std::move(path), strokeW});
}

void MathFormulaRenderer::LayoutBuilder::recordNode(const MathAst::NodePtr &node, qreal x, qreal baselineY, qreal pxSize, int depth)
{
    using namespace MathAst;
    if (!node || depth >= kMaxRenderDepth) {
        return;
    }

    switch (node->kind) {
    case NodeKind::Row: {
        qreal curX = x;
        for (const auto &ch : node->children) {
            recordNode(ch, curX, baselineY, pxSize, depth + 1);
            curX += measured(ch, pxSize).width;
        }
        break;
    }

    case NodeKind::Text: {
        const bool pi = node->text == QStringLiteral("π");
        const auto &font = fontMetrics(pxSize, node->italic, node->bold, pi).font;
        data.commands.append(TextCommand{node->text, font, QPointF(x, baselineY)});
        break;
    }

    case NodeKind::Operator: {
        data.commands.append(TextCommand{node->text, fontMetrics(pxSize, false, node->bold).font,
                                         QPointF(x + pxSize * 0.24, baselineY)});
        break;
    }

    case NodeKind::Space:
        break;

    case NodeKind::Fraction: {
        const qreal childPx = qMax(kMinScriptPx, pxSize * kFracScale);
        const BoxMetrics num = measured(node->primary, childPx);
        const BoxMetrics den = measured(node->secondary, childPx);
        const qreal contentW = qMax(num.width, den.width);
        const qreal hPad = pxSize * 0.18;
        const qreal totalW = contentW + hPad * 2.0;
        const qreal axisY = baselineY - pxSize * 0.30;
        const qreal gap = pxSize * 0.16;
        const qreal ruleHalf = qMax(1.0, pxSize * 0.04);

        const qreal numX = x + (totalW - num.width) * 0.5;
        const qreal numBaseline = axisY - ruleHalf - gap - num.descent;
        recordNode(node->primary, numX, numBaseline, childPx, depth + 1);

        QPainterPath rule(QPointF(x + hPad * 0.4, axisY));
        rule.lineTo(QPointF(x + totalW - hPad * 0.4, axisY));
        data.commands.append(PathCommand{std::move(rule), qMax(1.1, pxSize * 0.065)});

        const qreal denX = x + (totalW - den.width) * 0.5;
        const qreal denBaseline = axisY + ruleHalf + gap + den.ascent;
        recordNode(node->secondary, denX, denBaseline, childPx, depth + 1);
        break;
    }

    case NodeKind::Sqrt: {
        const BoxMetrics inner = measured(node->primary, pxSize);
        const qreal hookW = pxSize * 0.58;
        const qreal topGap = pxSize * 0.16;
        const qreal rPad = pxSize * 0.12;
        qreal indexExtraW = 0.0;
        if (node->secondary) {
            const qreal idxPx = qMax(kMinScriptPx, pxSize * 0.58);
            const BoxMetrics idx = measured(node->secondary, idxPx);
            indexExtraW = qMax(0.0, idx.width - hookW * 0.45);
            recordNode(node->secondary, x, baselineY - inner.ascent * 0.52, idxPx, depth + 1);
        }

        const qreal radX = x + indexExtraW;
        const qreal topY = baselineY - inner.ascent - topGap;
        const qreal botY = baselineY + inner.descent;
        const qreal midY = topY + (botY - topY) * 0.58;

        QPainterPath radical;
        radical.moveTo(radX + hookW * 0.05, midY);
        radical.lineTo(radX + hookW * 0.28, midY - pxSize * 0.06);
        radical.lineTo(radX + hookW * 0.52, botY);
        radical.lineTo(radX + hookW * 0.92, topY);
        radical.lineTo(radX + hookW + inner.width + rPad * 0.6, topY);
        data.commands.append(PathCommand{std::move(radical), qMax(1.2, pxSize * 0.07)});

        recordNode(node->primary, radX + hookW, baselineY, pxSize, depth + 1);
        break;
    }

    case NodeKind::Script: {
        const BoxMetrics base = measured(node->primary, pxSize);
        const qreal scriptPx = qMax(kMinScriptPx, pxSize * kScriptScale);
        recordNode(node->primary, x, baselineY, pxSize, depth + 1);

        const qreal scriptX = x + base.width + pxSize * 0.06;
        if (node->tertiary) {
            const qreal supShift = qMax(base.ascent * 0.48, pxSize * 0.38);
            recordNode(node->tertiary, scriptX, baselineY - supShift, scriptPx, depth + 1);
        }
        if (node->secondary) {
            const qreal subShift = qMax(base.descent * 0.65, pxSize * 0.25);
            recordNode(node->secondary, scriptX, baselineY + subShift, scriptPx, depth + 1);
        }
        break;
    }

    case NodeKind::BigOp: {
        const bool isLim = (node->text == QStringLiteral("lim"));
        const bool isInt = (node->text == QStringLiteral("∫") || node->text == QStringLiteral("∬"));
        const qreal opPx = isLim ? pxSize : pxSize * 1.55;
        const auto &op = fontMetrics(opPx, false, node->bold);
        const auto &fm = op.metrics;
        const qreal opW = fm.horizontalAdvance(node->text);
        const qreal limPx = qMax(kMinScriptPx, pxSize * 0.65);

        const BoxMetrics lowerM = node->secondary ? measured(node->secondary, limPx) : BoxMetrics{};
        const BoxMetrics upperM = node->tertiary ? measured(node->tertiary, limPx) : BoxMetrics{};

        if (isInt) {
            data.commands.append(TextCommand{node->text, op.font, QPointF(x, baselineY + opPx * 0.14)});
            const qreal limX = x + opW + pxSize * 0.10;
            if (node->tertiary) {
                recordNode(node->tertiary, limX, baselineY - opPx * 0.45, limPx, depth + 1);
            }
            if (node->secondary) {
                recordNode(node->secondary, limX, baselineY + opPx * 0.32, limPx, depth + 1);
            }
        } else {
            const qreal totalW = std::max({opW, lowerM.width, upperM.width}) + pxSize * 0.22;
            const qreal opAsc = isLim ? fm.ascent() : opPx * 0.65;
            const qreal opDesc = isLim ? fm.descent() : opPx * 0.35;
            const qreal gap = pxSize * 0.10;

            const QPointF baseline(x + (totalW - opW) * 0.5, baselineY + (isLim ? 0.0 : opPx * 0.12));
            data.commands.append(TextCommand{node->text, op.font, baseline});

            if (node->tertiary) {
                const qreal upX = x + (totalW - upperM.width) * 0.5;
                const qreal upBase = baselineY - opAsc - gap - upperM.descent;
                recordNode(node->tertiary, upX, upBase, limPx, depth + 1);
            }
            if (node->secondary) {
                const qreal loX = x + (totalW - lowerM.width) * 0.5;
                const qreal loBase = baselineY + opDesc + gap + lowerM.ascent;
                recordNode(node->secondary, loX, loBase, limPx, depth + 1);
            }
        }
        break;
    }

    case NodeKind::Delimited: {
        const BoxMetrics body = measured(node->primary, pxSize);
        const qreal dW = pxSize * 0.36;
        const qreal leftW = node->leftDelim.isEmpty() ? 0.0 : dW;
        const qreal topY = baselineY - body.ascent - pxSize * 0.04;
        const qreal totalH = body.height() + pxSize * 0.08;

        if (!node->leftDelim.isEmpty()) {
            recordDelimiter(node->leftDelim, x, topY, totalH, pxSize);
        }
        recordNode(node->primary, x + leftW + pxSize * 0.05, baselineY, pxSize, depth + 1);
        if (!node->rightDelim.isEmpty()) {
            recordDelimiter(node->rightDelim, x + leftW + body.width + pxSize * 0.10, topY, totalH, pxSize);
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
                const BoxMetrics cm = measured(node->matrixRows.at(r).at(c), cellPx);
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
            recordDelimiter(node->leftDelim, x, delimTop, delimH, pxSize);
        }

        qreal curY = topY;
        for (int r = 0; r < rows; ++r) {
            const qreal rowBaseY = curY + rowAsc[r];
            qreal curX = x + leftW + pxSize * 0.12;
            for (int c = 0; c < node->matrixRows.at(r).size(); ++c) {
                const auto &cellNode = node->matrixRows.at(r).at(c);
                const BoxMetrics cm = measured(cellNode, cellPx);
                recordNode(cellNode, curX + (colW[c] - cm.width) * 0.5, rowBaseY, cellPx, depth + 1);
                curX += colW[c] + colGap;
            }
            curY += rowAsc[r] + rowDesc[r] + rowGap;
        }

        if (!node->rightDelim.isEmpty()) {
            recordDelimiter(node->rightDelim, x + leftW + innerW + pxSize * 0.20, delimTop, delimH, pxSize);
        }
        break;
    }
    }
}

MathFormulaRenderer::Layout MathFormulaRenderer::buildLayout(const MathAst::ParseResult &parsed,
                                                              qreal fontSize, const BoxMetrics *rootMetrics)
{
    LayoutBuilder builder;
    const BoxMetrics measured = parsed.root ? builder.measure(parsed.root, fontSize) : BoxMetrics{0.0, fontSize, fontSize * 0.25};
    const BoxMetrics &box = rootMetrics ? *rootMetrics : measured;
    Layout layout;
    layout.m_size = paddedSize(box, fontSize);
    if (parsed.root) {
        builder.recordNode(parsed.root, kPaddingX, kPaddingY + box.ascent, fontSize);
        layout.m_data = std::make_shared<LayoutData>(std::move(builder.data));
    }
    return layout;
}

MathFormulaRenderer::Layout MathFormulaRenderer::prepareLayout(const MathAst::ParseResult &parsed, qreal fontSize)
{
    return buildLayout(parsed, fontSize, nullptr);
}

void MathFormulaRenderer::paint(QPainter *painter, const Layout &layout, const QColor &textColor)
{
    if (!painter || !layout.m_data) {
        return;
    }
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setRenderHint(QPainter::TextAntialiasing, true);
    for (const auto &command : layout.m_data->commands) {
        std::visit([&](const auto &op) { op.paint(*painter, textColor); }, command);
    }
    painter->restore();
}

void MathFormulaRenderer::paint(QPainter *painter, const MathAst::ParseResult &parsed, const BoxMetrics &rootMetrics,
                                qreal fontSize, const QColor &textColor)
{
    paint(painter, buildLayout(parsed, fontSize, &rootMetrics), textColor);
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

    const Layout layout = prepareLayout(parsed, clampedFont);
    const QSizeF logicalSize = layout.size();

    const int imgW = qMax(1, qCeil(logicalSize.width() * clampedScale));
    const int imgH = qMax(1, qCeil(logicalSize.height() * clampedScale));

    QImage raw(imgW, imgH, QImage::Format_ARGB32_Premultiplied);
    raw.fill(Qt::transparent);
    raw.setDevicePixelRatio(clampedScale);

    QPainter painter(&raw);
    paint(&painter, layout, textColor);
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
