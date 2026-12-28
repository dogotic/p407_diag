#pragma once
#include "decoder.h"

#include <QElapsedTimer>
#include <QObject>
#include <QSocketNotifier>
#include <QTimer>
#include <atomic>

// Zadnja brzina s CAN IS (0x38D). Dijagnostika je dopuštena samo dok je
// svježa i točno 0.
class SpeedGuard
{
public:
    void update(int raw);
    void reset() { m_raw = -1; }
    bool stationary() const;
    bool known() const;
    bool moving() const { return m_raw > 0 && m_raw != 0xFFFF; }   // zadnje poznato stanje

private:
    std::atomic_int m_raw{-1};
    std::atomic<qint64> m_at{0};
};

// Pasivno slušanje redovnog prometa; ništa ne šalje na mrežu.
class BroadcastListener : public QObject
{
    Q_OBJECT
public:
    BroadcastListener(const Decoder *decoder, SpeedGuard *guard);

public slots:
    void start(const QString &iface);
    void stop();

signals:
    void values(const QList<Value> &values);
    void failed(const QString &error);
    void silent();   // nema prometa dulje od 3 s

private:
    void readFrames();
    void publish();
    struct Frame { QByteArray data; qint64 at; };

    const Decoder *m_decoder;
    SpeedGuard *m_guard;
    int m_fd = -1;
    QSocketNotifier *m_notifier = nullptr;
    QTimer m_timer;
    QElapsedTimer m_clock;
    qint64 m_lastFrame = 0;
    bool m_reportedSilent = false;
    QHash<quint32, Frame> m_last;
};
