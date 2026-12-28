#include "timechart.h"

#include <QDateTime>
#include <QPainter>
#include <algorithm>
#include <cmath>

namespace {
constexpr double GapSeconds = 20;  // dulja praznina = prekid linije

double niceStep(double range, int ticks)
{
    const double raw = range / ticks, mag = std::pow(10, std::floor(std::log10(raw)));
    for (double m : {1., 2., 5.})
        if (raw <= m * mag)
            return m * mag;
    return 10 * mag;
}

bool byTime(const QPointF &p, double t) { return p.x() < t; }
}

TimeChart::TimeChart(QQuickItem *parent) : QQuickPaintedItem(parent)
{
    setAntialiasing(true);
    connect(this, &TimeChart::changed, this, [this] { update(); });
}

void TimeChart::setHistory(History *h)
{
    m_history = h;
    emit changed();
}

const QPointF *TimeChart::nearest(const QList<QPointF> &pts) const
{
    if (m_hover < 0 || pts.isEmpty())
        return nullptr;
    const double t = m_end - m_span * (1 - m_hover);
    auto it = std::lower_bound(pts.cbegin(), pts.cend(), t, byTime);
    if (it == pts.cend() || (it != pts.cbegin() && t - (it - 1)->x() < it->x() - t))
        --it;
    if (it->x() < m_end - m_span || std::abs(it->x() - t) > GapSeconds)
        return nullptr;
    return &*it;
}

QString TimeChart::hoverText() const
{
    const auto pts = m_history ? m_history->points(m_key) : QList<QPointF>();
    const QPointF *p = nearest(pts);
    if (!p)
        return {};
    return QString("%1  ·  %2").arg(QString::number(p->y(), 'g', 10),
                                    QDateTime::fromMSecsSinceEpoch(qint64(p->x() * 1000)).toString("HH:mm:ss"));
}

void TimeChart::paint(QPainter *p)
{
    const auto pts = m_history ? m_history->points(m_key) : QList<QPointF>();
    const QRectF plot(plotLeft(), 8, width() - plotLeft() - plotRight(), height() - 30);
    if (plot.width() < 20 || plot.height() < 20)
        return;
    const double t0 = m_end - m_span;
    // Jedna točka prije ruba, da linija ulazi u graf.
    auto first = std::lower_bound(pts.cbegin(), pts.cend(), t0, byTime);
    if (first != pts.cbegin())
        --first;

    p->setRenderHint(QPainter::Antialiasing);
    if (first == pts.cend()) {
        p->setPen(m_text);
        p->drawText(plot, Qt::AlignCenter, "Još nema podataka");
        return;
    }
    const auto [lo, hi] = std::minmax_element(first, pts.cend(), [](auto &a, auto &b) { return a.y() < b.y(); });
    double y0 = lo->y(), y1 = hi->y();
    if (y1 - y0 < 1e-9) {
        const double pad = std::max(1., std::abs(y0) * .05);
        y0 -= pad;
        y1 += pad;
    }
    const double step = niceStep(y1 - y0, 4);
    y0 = std::floor(y0 / step) * step;
    y1 = std::ceil(y1 / step) * step;
    auto X = [&](double t) { return plot.left() + (t - t0) / m_span * plot.width(); };
    auto Y = [&](double v) { return plot.bottom() - (v - y0) / (y1 - y0) * plot.height(); };

    const int decimals = std::max(0, int(std::ceil(-std::log10(step) - 1e-9)));
    for (int i = 0; y0 + i * step <= y1 + step / 2; ++i) {
        const double v = y0 + i * step;
        p->setPen(QPen(m_grid, 1));
        p->drawLine(QPointF(plot.left(), Y(v)), QPointF(plot.right(), Y(v)));
        p->setPen(m_text);
        p->drawText(QRectF(0, Y(v) - 9, plot.left() - 8, 18), Qt::AlignRight | Qt::AlignVCenter,
                    QString::number(v, 'f', decimals));
    }
    const double tStep = m_span <= 60 ? 15 : m_span <= 300 ? 60 : m_span <= 900 ? 180 : 600;
    for (double t = std::ceil(t0 / tStep) * tStep; t <= m_end; t += tStep) {
        const double x = X(t);
        if (x - plot.left() < 24 || plot.right() - x < 24)
            continue;
        p->drawText(QRectF(x - 40, plot.bottom() + 4, 80, 18), Qt::AlignCenter,
                    QDateTime::fromSecsSinceEpoch(qint64(t)).toString("HH:mm:ss"));
    }

    p->save();
    p->setClipRect(plot.adjusted(0, -7, 7, 7));
    p->setPen(QPen(m_line, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    QPolygonF line;
    for (auto it = first; it != pts.cend(); ++it) {
        if (!line.isEmpty() && it->x() - (it - 1)->x() > GapSeconds) {
            p->drawPolyline(line);
            line.clear();
        }
        line << QPointF(X(it->x()), Y(it->y()));
    }
    p->drawPolyline(line);

    const QPointF *mark = nearest(pts);
    if (mark) {
        p->setPen(QPen(m_text, 1));
        p->drawLine(QPointF(X(mark->x()), plot.top()), QPointF(X(mark->x()), plot.bottom()));
    } else {
        mark = &pts.last();
    }
    p->setPen(QPen(m_surface, 2));
    p->setBrush(m_line);
    p->drawEllipse(QPointF(X(mark->x()), Y(mark->y())), 5, 5);
    p->restore();
}
