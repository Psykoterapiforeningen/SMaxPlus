#pragma once

#include <QRectF>
#include <QVariantMap>

// Piecewise-linear curves in normalized SVG coordinates. Gnuplot's actual
// axis and terminal bounds account for titles, labels, margins and autoscale.
class PlotTrace
{
public:
    static PlotTrace fromSvg(const QByteArray &svg, const QRectF &bounds, const QRectF &terminal);
    QVariantMap at(double u, double v) const;
    QVariantList markers() const { return m_markers; }

private:
    using Curve = QList<QPointF>;
    QVariantMap coordinates(QPointF point) const;
    void detect(double tolerance);
    void mark(QPointF point, const QString &kind);

    QRectF m_bounds;
    QRectF m_area;
    QList<Curve> m_curves;
    QVariantList m_markers;
};
