#include "PlotTrace.h"

#include <QRegularExpression>
#include <QXmlStreamReader>
#include <algorithm>
#include <cmath>

namespace {
constexpr int maxMarkers = 128;

double interpolate(QPointF a, QPointF b, double x)
{
    return std::lerp(a.y(), b.y(), (x - a.x()) / (b.x() - a.x()));
}
}

PlotTrace PlotTrace::fromSvg(const QByteArray &svg, const QRectF &bounds, const QRectF &terminal)
{
    if (!bounds.isValid() || !terminal.isValid()) return {};
    PlotTrace trace;
    trace.m_bounds = bounds;
    QXmlStreamReader xml(svg);
    QSizeF size;
    bool foundSvg = false;
    int groupDepth = 0;
    int plotDepth = 0;
    static const QRegularExpression vertex(QStringLiteral("([ML])\\s*([0-9.]+),([0-9.]+)"));
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isEndElement() && xml.name() == u"g") {
            if (groupDepth == plotDepth) plotDepth = 0;
            --groupDepth;
        }
        if (!xml.isStartElement()) continue;
        if (xml.name() == u"svg") {
            const auto view = xml.attributes().value(u"viewBox").toString().simplified().split(u' ');
            if (view.size() != 4) return {};
            bool okW = false;
            bool okH = false;
            const double w = view[2].toDouble(&okW);
            const double h = view[3].toDouble(&okH);
            if (!okW || !okH || !std::isfinite(w) || !std::isfinite(h) || w <= 0.0 || h <= 0.0) return {};
            size = QSizeF(w, h);
            foundSvg = true;
            trace.m_area = QRectF(terminal.left() / size.width(), 1 - terminal.bottom() / size.height(),
                                  terminal.width() / size.width(), terminal.height() / size.height());
        } else if (xml.name() == u"g") {
            ++groupDepth;
            if (xml.attributes().value(u"id").startsWith(u"gnuplot_plot_")) plotDepth = groupDepth;
        } else if (plotDepth && xml.name() == u"path" && foundSvg) {
            Curve curve;
            auto flush = [&]() {
                // A legend sample is a single horizontal line.
                if (curve.size() >= 3) trace.m_curves.append(std::move(curve));
                curve.clear();
            };
            const QString data = xml.attributes().value(u"d").toString();
            auto matches = vertex.globalMatch(data);
            while (matches.hasNext()) {
                const auto match = matches.next();
                const QPointF point(match.capturedView(2).toDouble() / size.width(),
                                    match.capturedView(3).toDouble() / size.height());
                if (match.capturedView(1) == u"M" || (!curve.isEmpty() && (point.x() <= curve.last().x()
                    || std::abs(point.y() - curve.last().y()) > 0.9 * trace.m_area.height()))) {
                    flush();
                }
                curve.append(point);
            }
            flush();
        }
    }
    if (xml.hasError() || !foundSvg) return {};
    // Gnuplot reports terminal and path coordinates rounded to 0.01 SVG units.
    trace.detect(0.01 / size.height());
    return trace;
}

QVariantMap PlotTrace::coordinates(QPointF point) const
{
    const double x = m_bounds.left() + (point.x() - m_area.left()) * m_bounds.width() / m_area.width();
    const double y = m_bounds.top() + (m_area.bottom() - point.y()) * m_bounds.height() / m_area.height();
    return {{QStringLiteral("u"), point.x()}, {QStringLiteral("v"), point.y()},
            {QStringLiteral("x"), x}, {QStringLiteral("y"), y}};
}

QVariantMap PlotTrace::at(double u, double v) const
{
    if (!m_area.adjusted(-0.0001, -0.0001, 0.0001, 0.0001).contains(QPointF(u, v))) return {};
    double best = 2;
    double y = 0;
    for (const auto &curve : m_curves) {
        if (u < curve.first().x() || u > curve.last().x()) continue;
        auto it = std::lower_bound(curve.begin() + 1, curve.end(), u,
                                   [](QPointF p, double x) { return p.x() < x; });
        const double current = interpolate(*(it - 1), *it, u);
        if (std::abs(v - current) < best) {
            best = std::abs(v - current);
            y = current;
        }
    }
    return best < 2 ? coordinates({u, y}) : QVariantMap{};
}

void PlotTrace::mark(QPointF point, const QString &kind)
{
    if (m_markers.size() >= maxMarkers) return;
    auto marker = coordinates(point);
    marker.insert(QStringLiteral("kind"), kind);
    if (kind == QStringLiteral("root")) marker.insert(QStringLiteral("y"), 0.0);
    m_markers.append(marker);
}

void PlotTrace::detect(double tolerance)
{
    const double zero = m_area.bottom() + m_bounds.top() * m_area.height() / m_bounds.height();
    for (const auto &curve : std::as_const(m_curves)) {
        int slope = 0;
        int previous = 0;
        for (int i = 1; i < curve.size() && m_markers.size() < maxMarkers; ++i) {
            const auto a = curve.at(i - 1);
            const auto b = curve.at(i);
            if (a.y() == b.y()) continue;
            const int direction = b.y() > a.y() ? 1 : -1;
            bool tangentRoot = false;
            // Flat tops can span several samples after SVG rounding.
            if (slope && direction != slope) {
                const auto first = curve.at(previous);
                const auto before = curve.at(previous - 1);
                const double midpoint = (first.x() + a.x()) / 2;
                QPointF turn(midpoint, a.y());
                // Two equal samples can straddle a turning point. Fit a local
                // parabola using the adjacent slopes to test for a tangent root.
                if (previous == i - 2) {
                    const double left = (first.y() - before.y()) / (first.x() - before.x());
                    const double right = (b.y() - a.y()) / (b.x() - a.x());
                    const double curvature = (right - left) / (b.x() + a.x() - first.x() - before.x());
                    const double half = a.x() - midpoint;
                    turn.setY(a.y() - curvature * half * half);
                }
                tangentRoot = std::abs(turn.y() - zero) <= tolerance
                    && (b.y() - zero) * (a.y() - zero) >= 0;
                if (tangentRoot) turn.setY(zero);
                mark(turn, direction > 0 ? QStringLiteral("maximum") : QStringLiteral("minimum"));
                if (tangentRoot) mark(turn, QStringLiteral("root"));
            }
            slope = direction;
            previous = i;
            if (!tangentRoot && ((a.y() - zero) * (b.y() - zero) < 0 || a.y() == zero
                || (i == curve.size() - 1 && b.y() == zero))) {
                mark({std::lerp(a.x(), b.x(), (zero - a.y()) / (b.y() - a.y())), zero}, QStringLiteral("root"));
            }
        }
    }

    // Merge sorted line segments, without assuming matching sample locations.
    // Bound the work on very fragmented or dense plots.
    int budget = 500000;
    for (int i = 0; i < m_curves.size(); ++i) {
        const auto &a = m_curves.at(i);
        for (int j = 0; j < i; ++j) {
            const auto &b = m_curves.at(j);
            int p = 1, q = 1;
            while (p < a.size() && q < b.size()) {
                if (--budget <= 0 || m_markers.size() >= maxMarkers) return;
                const double left = std::max(a[p - 1].x(), b[q - 1].x());
                const double right = std::min(a[p].x(), b[q].x());
                if (left < right) {
                    auto delta = [&](double x) {
                        return interpolate(a[p - 1], a[p], x) - interpolate(b[q - 1], b[q], x);
                    };
                    const double d0 = delta(left), d1 = delta(right);
                    if (d0 * d1 < 0 || (d0 == 0 && d1 != 0)) {
                        const double x = std::lerp(left, right, d0 / (d0 - d1));
                        mark({x, interpolate(a[p - 1], a[p], x)}, QStringLiteral("intersection"));
                    }
                }
                if (a[p].x() <= right) ++p;
                if (b[q].x() <= right) ++q;
            }
        }
    }
}
