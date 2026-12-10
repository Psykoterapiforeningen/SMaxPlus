#pragma once

#include "MathAst.h"

#include <QColor>
#include <QFont>
#include <QImage>
#include <QSizeF>
#include <QString>

class QPainter;

class MathFormulaRenderer
{
public:
    struct BoxMetrics {
        qreal width = 0.0;
        qreal ascent = 0.0;
        qreal descent = 0.0;
        qreal height() const { return ascent + descent; }
    };

    static constexpr qreal kPaddingX = 10.0;
    static constexpr qreal kPaddingY = 8.0;

    static QFont makeFont(qreal pxSize, bool italic = false, bool bold = false);

    static BoxMetrics measure(const MathAst::NodePtr &node, qreal pxSize);
    static QSizeF layoutSize(const MathAst::ParseResult &parsed, qreal fontSize, BoxMetrics *rootMetricsOut = nullptr);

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
    static BoxMetrics measureNode(const MathAst::NodePtr &node, qreal pxSize, int depth);
    static void drawNode(QPainter *p,
                         const MathAst::NodePtr &node,
                         qreal x,
                         qreal baselineY,
                         qreal pxSize,
                         const QColor &textColor,
                         int depth);
    static void drawDelimiter(QPainter *p,
                              const QString &delim,
                              qreal x,
                              qreal topY,
                              qreal height,
                              qreal pxSize,
                              const QColor &textColor);
};
