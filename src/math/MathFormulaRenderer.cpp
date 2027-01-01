#include "MathFormulaRenderer.h"
#include "LatexParser.h"

#include <QFontDatabase>
#include <QFontMetricsF>
#include <QHash>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <variant>

namespace {
constexpr qreal kMinScriptPx = 10.0;
constexpr qreal kScriptScale = 0.72;
constexpr qreal kFracScale = 0.88;
constexpr int kMaxRenderDimensionPx = 8192;
constexpr qint64 kMaxRenderPixels = 16LL * 1024 * 1024; // 16 MP (~64 MiB ARGB32)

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

using BoxMetrics = MathFormulaRenderer::BoxMetrics;

QSizeF paddedSize(const BoxMetrics &metrics, qreal fontSize)
{
    return QSizeF(
        qCeil(metrics.width + MathFormulaRenderer::kPaddingX * 2.0),
        qCeil(qMax(fontSize * 1.4, metrics.height()) + MathFormulaRenderer::kPaddingY * 2.0));
}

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


struct TextCommand {
    QString text;
    uint16_t fontIndex = 0;
    QPointF baseline;
    qreal minX = 0.0;
    qreal maxX = 0.0;
};

struct CenteredTextCommand {
    QString text;
    uint16_t fontIndex = 0;
    QRectF rect;
};

struct PathCommand {
    QPainterPath path;
    QRectF bounds;
    qreal width = 0.0;
};

struct FontMetrics {
    QFont font;
    QFontMetricsF metrics;
    uint16_t fontIndex = 0;
};

} // namespace

struct MathFormulaRenderer::LayoutData {
    QVector<QFont> fonts;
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
        const uint16_t index = static_cast<uint16_t>(data.fonts.size());
        data.fonts.append(font);
        cached = m_fonts.insert(key, {font, QFontMetricsF(font), index});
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
        RowLayout row;
        for (const auto &ch : node->children) {
            row.append(measure(ch, pxSize, depth + 1));
        }
        if (row.metrics.ascent == 0.0 && row.metrics.descent == 0.0) {
            const QFontMetricsF &fm = fontMetrics(pxSize).metrics;
            row.metrics.ascent = fm.ascent();
            row.metrics.descent = fm.descent();
        }
        return row.metrics;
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
        const BoxMetrics index = measure(node->secondary, qMax(kMinScriptPx, pxSize * 0.58), depth + 1);
        return radicalLayout(inner, index, pxSize).metrics;
    }

    case NodeKind::Script: {
        const BoxMetrics base = measure(node->primary, pxSize, depth + 1);
        const qreal scriptPx = qMax(kMinScriptPx, pxSize * kScriptScale);
        const BoxMetrics lower = measure(node->secondary, scriptPx, depth + 1);
        const BoxMetrics upper = measure(node->tertiary, scriptPx, depth + 1);
        const auto positions = scriptPositions(base, lower, upper, pxSize);

        return {
            base.width + pxSize * 0.06 + qMax(lower.width, upper.width),
            node->tertiary ? qMax(base.ascent, upper.ascent - positions.upperBaseline) : base.ascent,
            node->secondary ? qMax(base.descent, positions.lowerBaseline + lower.descent) : base.descent,
        };
    }

    case NodeKind::BigOp: {
        const qreal limitPx = qMax(kMinScriptPx, pxSize * 0.65);
        const BoxMetrics lower = measure(node->secondary, limitPx, depth + 1);
        const BoxMetrics upper = measure(node->tertiary, limitPx, depth + 1);
        return bigOperatorLayout(*node, lower, upper, pxSize).metrics;
    }

    case NodeKind::Delimited: {
        const BoxMetrics body = measure(node->primary, pxSize, depth + 1);
        const qreal dW = pxSize * 0.36;
        const qreal leftW = node->leftDelim.isEmpty() ? 0.0 : dW;
        const qreal rightW = node->rightDelim.isEmpty() ? 0.0 : dW;
        const qreal heightPad = pxSize * 0.04 + delimiterStrokeWidth(pxSize) * 0.5;
        return {leftW + body.width + rightW + pxSize * 0.10, body.ascent + heightPad, body.descent + heightPad};
    }

    case NodeKind::Matrix: {
        const auto matrix = matrixLayout(*node, pxSize, [&](const MathAst::NodePtr &cell, qreal cpx) { return measure(cell, cpx, depth + 1); });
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
    return paddedSize(metrics, fontSize);
}

void MathFormulaRenderer::LayoutBuilder::recordDelimiter(const QString &delim, qreal x, qreal topY,
                                                          qreal height, qreal pxSize)
{
    if (delim.isEmpty()) {
        return;
    }
    const qreal w = pxSize * 0.34;
    const qreal strokeW = delimiterStrokeWidth(pxSize);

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
    } else if (delim == QStringLiteral("⌊") || delim == QStringLiteral("⌋")
               || delim == QStringLiteral("⌈") || delim == QStringLiteral("⌉")) {
        const bool left = delim == QStringLiteral("⌊") || delim == QStringLiteral("⌈");
        const bool floor = delim == QStringLiteral("⌊") || delim == QStringLiteral("⌋");
        const qreal verticalX = x + w * (left ? 0.25 : 0.75);
        const qreal tickX = x + w * (left ? 0.80 : 0.20);
        const qreal bottomY = topY + height;
        const qreal tickY = floor ? bottomY : topY;
        line(QPointF(verticalX, topY), QPointF(verticalX, bottomY));
        line(QPointF(verticalX, tickY), QPointF(tickX, tickY));
    } else if (delim == QStringLiteral("⟨") || delim == QStringLiteral("⟩")) {
        const bool left = delim == QStringLiteral("⟨");
        const qreal outerX = x + w * (left ? 0.82 : 0.18);
        const qreal tipX = x + w * (left ? 0.18 : 0.82);
        path.moveTo(outerX, topY);
        path.lineTo(tipX, topY + height * 0.5);
        path.lineTo(outerX, topY + height);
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
        const uint16_t fontIdx = fontMetrics(pxSize).fontIndex;
        data.commands.append(CenteredTextCommand{delim, fontIdx, QRectF(x, topY, w, height)});
        return;
    }

    const QRectF bounds = path.boundingRect();
    data.commands.append(PathCommand{std::move(path), bounds, strokeW});
}

void MathFormulaRenderer::LayoutBuilder::recordNode(const MathAst::NodePtr &node, qreal x, qreal baselineY, qreal pxSize, int depth)
{
    using namespace MathAst;
    if (!node || depth >= kMaxRenderDepth) {
        return;
    }

    switch (node->kind) {
    case NodeKind::Row: {
        RowLayout row;
        QVector<qreal> starts;
        starts.reserve(node->children.size());
        for (const auto &ch : node->children) {
            starts.append(row.cursor);
            row.append(measured(ch, pxSize));
        }
        for (qsizetype i = 0; i < node->children.size(); ++i) {
            recordNode(node->children.at(i), x + starts.at(i) - row.left, baselineY, pxSize, depth + 1);
        }
        break;
    }

    case NodeKind::Text: {
        const bool pi = node->text == QStringLiteral("π");
        const auto &fm = fontMetrics(pxSize, node->italic, node->bold, pi);
        const qreal italicPad = node->italic ? pxSize * 0.07 : 0.0;
        const BoxMetrics box = measured(node, pxSize);
        const qreal width = box.width > 0.0 ? box.width : (fm.metrics.horizontalAdvance(node->text) + italicPad);
        data.commands.append(TextCommand{node->text, fm.fontIndex, QPointF(x, baselineY), x, x + width});
        break;
    }

    case NodeKind::Operator: {
        const auto &fm = fontMetrics(pxSize, false, node->bold);
        const qreal pad = pxSize * 0.24;
        const qreal drawX = x + pad;
        const qreal advance = fm.metrics.horizontalAdvance(node->text);
        data.commands.append(TextCommand{node->text, fm.fontIndex, QPointF(drawX, baselineY), drawX, drawX + advance});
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
        const QRectF ruleBounds = rule.boundingRect();
        data.commands.append(PathCommand{std::move(rule), ruleBounds, qMax(1.1, pxSize * 0.065)});

        const qreal denX = x + (totalW - den.width) * 0.5;
        const qreal denBaseline = axisY + ruleHalf + gap + den.ascent;
        recordNode(node->secondary, denX, denBaseline, childPx, depth + 1);
        break;
    }

    case NodeKind::Sqrt: {
        const BoxMetrics inner = measured(node->primary, pxSize);
        const qreal hookW = pxSize * 0.58;
        const qreal idxPx = qMax(kMinScriptPx, pxSize * 0.58);
        const BoxMetrics index = measured(node->secondary, idxPx);
        const auto layout = radicalLayout(inner, index, pxSize);
        recordNode(node->secondary, x, baselineY + layout.indexBaseline, idxPx, depth + 1);

        const qreal radX = x + layout.offset;
        const qreal topY = baselineY - inner.ascent - layout.topGap;
        const qreal botY = baselineY + inner.descent;
        const qreal midY = topY + (botY - topY) * 0.58;

        QPainterPath radical;
        radical.moveTo(radX + hookW * 0.05, midY);
        radical.lineTo(radX + hookW * 0.28, midY - pxSize * 0.06);
        radical.lineTo(radX + hookW * 0.52, botY);
        radical.lineTo(radX + hookW * 0.92, topY);
        radical.lineTo(x + layout.metrics.width - pxSize * 0.05, topY);
        const QRectF radBounds = radical.boundingRect();
        data.commands.append(PathCommand{std::move(radical), radBounds, qMax(1.0, pxSize * 0.06)});

        recordNode(node->primary, radX + hookW, baselineY, pxSize, depth + 1);
        break;
    }

    case NodeKind::Script: {
        const BoxMetrics base = measured(node->primary, pxSize);
        const qreal scriptPx = qMax(kMinScriptPx, pxSize * kScriptScale);
        const BoxMetrics lower = measured(node->secondary, scriptPx);
        const BoxMetrics upper = measured(node->tertiary, scriptPx);
        const auto positions = scriptPositions(base, lower, upper, pxSize);
        const qreal scriptX = x + base.width + pxSize * 0.06;

        recordNode(node->primary, x, baselineY, pxSize, depth + 1);
        recordNode(node->tertiary, scriptX, baselineY + positions.upperBaseline, scriptPx, depth + 1);
        recordNode(node->secondary, scriptX, baselineY + positions.lowerBaseline, scriptPx, depth + 1);
        break;
    }

    case NodeKind::BigOp: {
        const qreal limitPx = qMax(kMinScriptPx, pxSize * 0.65);
        const BoxMetrics lower = measured(node->secondary, limitPx);
        const BoxMetrics upper = measured(node->tertiary, limitPx);
        const auto layout = bigOperatorLayout(*node, lower, upper, pxSize);

        const bool isLimit = node->text == QStringLiteral("lim");
        const qreal opPx = isLimit ? pxSize : pxSize * 1.55;
        const auto &opFm = fontMetrics(opPx, false, node->bold);
        const qreal drawX = x + layout.glyphX;
        const qreal opWidth = qMax(opFm.metrics.horizontalAdvance(node->text), layout.metrics.width - layout.glyphX);
        data.commands.append(TextCommand{node->text, opFm.fontIndex,
                                         QPointF(drawX, baselineY + layout.glyphBaseline),
                                         drawX, drawX + opWidth});
        recordNode(node->tertiary, x + layout.upperX, baselineY + layout.upperBaseline, limitPx, depth + 1);
        recordNode(node->secondary, x + layout.lowerX, baselineY + layout.lowerBaseline, limitPx, depth + 1);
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
        const auto matrix = matrixLayout(*node, pxSize, [&](const MathAst::NodePtr &cell, qreal cpx) { return measured(cell, cpx); });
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
            recordDelimiter(node->leftDelim, x, delimTop, delimH, pxSize);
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
                recordNode(cellNode, curX + offset, rowBaseY, matrix.cellPx, depth + 1);
                curX += matrix.widths.at(c) + matrix.columnGap;
            }
            curY += matrix.rows.at(r).height() + matrix.rowGap;
        }

        if (!node->rightDelim.isEmpty()) {
            recordDelimiter(node->rightDelim, x + leftW + matrix.innerWidth + pxSize * 0.20, delimTop, delimH, pxSize);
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

void MathFormulaRenderer::paint(QPainter *painter, const Layout &layout, const QColor &textColor, const QRectF &clipRect)
{
    if (!painter || !layout.m_data) {
        return;
    }
    const bool useClip = clipRect.isValid() && clipRect.width() > 0.0 && clipRect.height() > 0.0;
    const qreal clipLeft = clipRect.left() - 16.0;
    const qreal clipRight = clipRect.right() + 16.0;
    const auto &fonts = layout.m_data->fonts;

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setRenderHint(QPainter::TextAntialiasing, true);

    int activeFontIndex = -1;
    bool textPenSet = false;
    for (const auto &command : layout.m_data->commands) {
        std::visit([&](const auto &op) {
            using T = std::decay_t<decltype(op)>;
            if constexpr (std::is_same_v<T, TextCommand>) {
                if (useClip && (op.maxX < clipLeft || op.minX > clipRight)) {
                    return;
                }
                if (activeFontIndex != op.fontIndex && op.fontIndex < fonts.size()) {
                    painter->setFont(fonts.at(op.fontIndex));
                    activeFontIndex = op.fontIndex;
                }
                if (!textPenSet) {
                    painter->setPen(textColor);
                    textPenSet = true;
                }
                painter->drawText(op.baseline, op.text);
            } else if constexpr (std::is_same_v<T, CenteredTextCommand>) {
                if (useClip && !op.rect.intersects(clipRect.adjusted(-16.0, -16.0, 16.0, 16.0))) {
                    return;
                }
                if (activeFontIndex != op.fontIndex && op.fontIndex < fonts.size()) {
                    painter->setFont(fonts.at(op.fontIndex));
                    activeFontIndex = op.fontIndex;
                }
                if (!textPenSet) {
                    painter->setPen(textColor);
                    textPenSet = true;
                }
                painter->drawText(op.rect, Qt::AlignCenter, op.text);
            } else if constexpr (std::is_same_v<T, PathCommand>) {
                if (useClip) {
                    const qreal pad = op.width + 2.0;
                    if (!op.bounds.adjusted(-pad, -pad, pad, pad).intersects(clipRect)) {
                        return;
                    }
                }
                painter->setPen(QPen(textColor, op.width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                painter->setBrush(Qt::NoBrush);
                textPenSet = false;
                painter->drawPath(op.path);
            }
        }, command);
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

    if (!std::isfinite(logicalSize.width()) || !std::isfinite(logicalSize.height())
        || logicalSize.width() <= 0.0 || logicalSize.height() <= 0.0) {
        return {};
    }

    const qreal scaledW = logicalSize.width() * clampedScale;
    const qreal scaledH = logicalSize.height() * clampedScale;
    if (!std::isfinite(scaledW) || !std::isfinite(scaledH)
        || scaledW > kMaxRenderDimensionPx || scaledH > kMaxRenderDimensionPx
        || scaledW * scaledH > static_cast<qreal>(kMaxRenderPixels)) {
        return {};
    }

    const int imgW = qMax(1, static_cast<int>(std::ceil(scaledW)));
    const int imgH = qMax(1, static_cast<int>(std::ceil(scaledH)));
    if (imgW <= 0 || imgH <= 0
        || imgW > kMaxRenderDimensionPx || imgH > kMaxRenderDimensionPx
        || static_cast<qint64>(imgW) * static_cast<qint64>(imgH) > kMaxRenderPixels) {
        return {};
    }

    QImage raw(imgW, imgH, QImage::Format_ARGB32_Premultiplied);
    if (raw.isNull()) {
        return {};
    }
    raw.fill(Qt::transparent);
    raw.setDevicePixelRatio(clampedScale);

    QPainter painter(&raw);
    if (!painter.isActive()) {
        return {};
    }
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
        const qint64 pad = qMax(2, qRound(6.0 * clampedScale));
        const qint64 cropW = (static_cast<qint64>(maxX) - minX + 1) + pad * 2;
        const qint64 cropH = (static_cast<qint64>(maxY) - minY + 1) + pad * 2;
        if (cropW <= 0 || cropH <= 0
            || cropW > kMaxRenderDimensionPx || cropH > kMaxRenderDimensionPx
            || cropW * cropH > kMaxRenderPixels) {
            return {};
        }
        cropped = QImage(static_cast<int>(cropW), static_cast<int>(cropH), QImage::Format_ARGB32_Premultiplied);
        if (cropped.isNull()) {
            return {};
        }
        cropped.fill(backgroundColor.isValid() ? backgroundColor : Qt::transparent);
        QPainter cp(&cropped);
        if (!cp.isActive()) {
            return {};
        }
        cp.drawImage(QPoint(static_cast<int>(pad), static_cast<int>(pad)), raw, QRect(minX, minY, maxX - minX + 1, maxY - minY + 1));
        cp.end();
    } else {
        cropped = QImage(raw.size(), QImage::Format_ARGB32_Premultiplied);
        if (cropped.isNull()) {
            return {};
        }
        cropped.fill(backgroundColor.isValid() ? backgroundColor : Qt::transparent);
        QPainter cp(&cropped);
        if (!cp.isActive()) {
            return {};
        }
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
