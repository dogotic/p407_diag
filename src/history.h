#pragma once
#include <QHash>
#include <QList>
#include <QObject>
#include <QPointF>
#include <QQmlEngine>

// Zadnjih sat vremena svakog mjerenja, za graf. x = sekunde od epohe.
class History : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Dostupno kroz Backend")
public:
    static constexpr int MaxSeconds = 3600;
    using QObject::QObject;

    void add(const QString &key, double t, double v);
    void clear();
    const QList<QPointF> points(const QString &key) const { return m_data.value(key); }

signals:
    void cleared();

private:
    QHash<QString, QList<QPointF>> m_data;
};
