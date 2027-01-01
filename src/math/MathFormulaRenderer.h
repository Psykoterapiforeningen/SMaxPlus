#pragma once

#include "MathAst.h"

#include <QColor>
#include <QFont>
#include <QImage>
#include <QSizeF>
#include <QString>

class QPainter;

/**
 * Renders parsed LaTeX math ASTs to QPainter/QImage.
 *
 * Threading contract: functions that touch QFontDatabase, QFontMetricsF, or
 * QPainter::drawText (makeFont, measure, layoutSize, prepareLayout, paint,
 * renderToImage, renderToPngFile) must be called on the GUI thread.
 */
class MathFormulaRenderer
{
    struct LayoutData;
    class LayoutBuilder;

public:
    struct BoxMetrics {
        qreal width = 0.0;
        qreal ascent = 0.0;
        qreal descent = 0.0;
        qreal height() const { return ascent + descent; }
    };

    class Layout
    {
    public:
        QSizeF size() const { return m_size; }

    private:
        friend class MathFormulaRenderer;
        QSizeF m_size;
        std::shared_ptr<const LayoutData> m_data;
    };

    static constexpr qreal kPaddingX = 10.0;
    static constexpr qreal kPaddingY = 8.0;

    static QFont makeFont(qreal pxSize, bool italic = false, bool bold = false);

    static BoxMetrics measure(const MathAst::NodePtr &node, qreal pxSize);
    static QSizeF layoutSize(const MathAst::ParseResult &parsed, qreal fontSize, BoxMetrics *rootMetricsOut = nullptr);

    static Layout prepareLayout(const MathAst::ParseResult &parsed, qreal fontSize);

    static void paint(QPainter *painter,
                      const Layout &layout,
                      const QColor &textColor,
                      const QRectF &clipRect = QRectF());

    static void paint(QPainter *painter,
                      const MathAst::ParseResult &parsed,
                      const BoxMetrics &rootMetrics,
                      qreal fontSize,
                      const QColor &textColor);

    static QImage renderToImage(const QString &latex,
                                qreal fontSize = 18.0,
                                const QColor &textColor = QColor(QStringLiteral("#232629")),
                                qreal scaleFactor = 3.0,
                                QSizeF *logicalSizeOut = nullptr,
                                const QColor &backgroundColor = Qt::transparent);

    static bool renderToPngFile(const QString &latex,
                                const QString &filePath,
                                qreal fontSize = 18.0,
                                const QColor &textColor = QColor(QStringLiteral("#232629")),
                                qreal scaleFactor = 3.0,
                                QSizeF *logicalSizeOut = nullptr);

private:
    static Layout buildLayout(const MathAst::ParseResult &parsed, qreal fontSize, const BoxMetrics *rootMetrics);
};
