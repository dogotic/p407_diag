#pragma once
#include <QByteArray>
#include <QElapsedTimer>
#include <QString>
#include <atomic>

// Jedna ISO-TP veza prema jednom ECU-u (KWP2000, kernel CAN_ISOTP).
// Sinkrono, za radnu nit. ask() propušta samo zahtjeve koji čitaju; jedino što mijenja
// stanje računala je clearFaults().
class KwpLink
{
public:
    enum Status { Ok, Negative, Timeout, Aborted, Failed, Forbidden };
    struct Reply {
        Status status = Failed;
        QByteArray data;   // cijeli odgovor
        int nrc = 0;
        QString error;
        bool ok() const { return status == Ok; }
    };

    KwpLink() = default;
    ~KwpLink() { close(); }
    KwpLink(const KwpLink &) = delete;
    KwpLink &operator=(const KwpLink &) = delete;

    QString open(const QString &iface, quint32 req, quint32 resp);  // prazno = uspjeh
    void close();
    bool isOpen() const { return m_fd >= 0; }

    Reply ask(const QByteArray &req, int timeoutMs, const std::atomic_bool *abort = nullptr);
    Reply clearFaults(bool uds, int timeoutMs, const std::atomic_bool *abort = nullptr);
    qint64 idleMs() const { return m_last.isValid() ? m_last.elapsed() : 0; }

    static bool isReadOnly(const QByteArray &req);
    static bool matches(const QByteArray &req, const QByteArray &resp);

private:
    Reply exchange(const QByteArray &req, int timeoutMs, const std::atomic_bool *abort);
    int m_fd = -1;
    QElapsedTimer m_last;
};
