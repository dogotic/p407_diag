#pragma once
#include "history.h"

#include <QColor>
#include <QPointer>
#include <QQuickPaintedItem>

// Graf jednog mjerenja kroz vrijeme. Više mjerenja = više grafova s
// istom vremenskom osi, jer se jedinice razlikuju.
class TimeChart : public QQuickPaintedItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(History *history MEMBER m_history WRITE setHistory NOTIFY changed)
    Q_PROPERTY(QString key MEMBER m_key NOTIFY changed)
    Q_PROPERTY(double endTime MEMBER m_end NOTIFY changed)      // s od epohe
    Q_PROPERTY(double span MEMBER m_span NOTIFY changed)        // s
    Q_PROPERTY(double hover MEMBER m_hover NOTIFY changed)      // 0..1, < 0 = nema
    Q_PROPERTY(QString hoverText READ hoverText NOTIFY changed)
    Q_PROPERTY(QColor lineColor MEMBER m_line NOTIFY changed)
    Q_PROPERTY(QColor gridColor MEMBER m_grid NOTIFY changed)
    Q_PROPERTY(QColor textColor MEMBER m_text NOTIFY changed)
    Q_PROPERTY(QColor surfaceColor MEMBER m_surface NOTIFY changed)
    Q_PROPERTY(double plotLeft READ plotLeft CONSTANT)
    Q_PROPERTY(double plotRight READ plotRight CONSTANT)
public:
    explicit TimeChart(QQuickItem *parent = nullptr);
    void paint(QPainter *p) override;
    void setHistory(History *h);
    QString hoverText() const;
    double plotLeft() const { return 56; }
    double plotRight() const { return 14; }

signals:
    void changed();

private:
    const QPointF *nearest(const QList<QPointF> &pts) const;

    QPointer<History> m_history;
    QString m_key;
    double m_end = 0, m_span = 60, m_hover = -1;
    QColor m_line, m_grid, m_text, m_surface;
};
