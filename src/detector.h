#pragma once
#include <QObject>
#include <QStringList>
#include <atomic>

// Prepoznaje na kojem su paru pinova sučelja: CAN IS (6/14) po prometu, samo
// slušanjem; dijagnostički CAN (3/8) tek kad na tihom sučelju odgovori BSI.
class Detector : public QObject
{
    Q_OBJECT
public:
    void abort() { m_abort = true; }
    void prepare() { m_abort = false; }

public slots:
    void detect(const QStringList &ifaces, bool wantIs, bool wantBsi);

signals:
    // Prazno ime = nije nađeno; hint kaže zašto.
    void detected(const QString &isIface, const QString &bsiIface, const QString &hint);

private:
    std::atomic_bool m_abort{false};
};
