#include "kwplink.h"

#include <cerrno>
#include <cstring>
#include <linux/can.h>
#include <net/if.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

QString KwpLink::open(const QString &iface, quint32 req, quint32 resp)
{
    close();
    sockaddr_can addr{};
    addr.can_family = AF_CAN;
    addr.can_ifindex = int(if_nametoindex(iface.toLocal8Bit().constData()));
    if (!addr.can_ifindex)
        return "Sučelje " + iface + " ne postoji";
    addr.can_addr.tp.rx_id = resp;
    addr.can_addr.tp.tx_id = req;
    m_fd = ::socket(PF_CAN, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, CAN_ISOTP);
    if (m_fd < 0)
        return QString("ISO-TP nije dostupan (sudo modprobe can-isotp): %1").arg(strerror(errno));
    if (::bind(m_fd, reinterpret_cast<sockaddr *>(&addr), sizeof addr) < 0) {
        const QString e = strerror(errno);
        close();
        return "Ne mogu otvoriti " + iface + ": " + e;
    }
    return {};
}

void KwpLink::close()
{
    if (m_fd >= 0)
        ::close(m_fd);
    m_fd = -1;
}

bool KwpLink::isReadOnly(const QByteArray &r)
{
    if (r.isEmpty())
        return false;
    switch (quint8(r[0])) {
    case 0x10: return r.size() == 2 && QByteArray::fromHex("c0810301").contains(r[1]);
    case 0x81:
    case 0x82:
    case 0x3E: return r.size() == 1;
    case 0x21: return r.size() == 2 || (r.size() == 3 && r[2] == 1);
    case 0x22: return r == QByteArray::fromHex("22f080");
    case 0x19: return r == QByteArray::fromHex("190209");
    case 0x17: return r == QByteArray::fromHex("17ff00");
    case 0x35: return r.size() == 6 && r[2] == 0 && r[3] == 0 && r[5] == 0x11;  // tablica rasporeda
    default: return false;
    }
}

bool KwpLink::matches(const QByteArray &req, const QByteArray &resp)
{
    if (resp.isEmpty() || quint8(resp[0]) != quint8(req[0]) + 0x40)
        return false;
    // Zakašnjeli odgovor na prethodni zahtjev ne smije proći kao ovaj.
    if (req[0] == 0x21)
        return resp.size() >= 2 && resp[1] == req[1];
    if (req[0] == 0x22)
        return resp.mid(1, 2) == req.mid(1, 2);
    if (req[0] == 0x35)
        return resp.size() > 7 && resp[1] == req[1] && resp[5] == req[4];
    return true;
}

KwpLink::Reply KwpLink::ask(const QByteArray &req, int timeoutMs, const std::atomic_bool *abort)
{
    if (!isReadOnly(req))
        return {Forbidden, {}, 0, "Zahtjev nije na popisu dopuštenih: " + req.toHex()};
    return exchange(req, timeoutMs, abort);
}

// Sve skupine grešaka: KWP 14 FF00, UDS 14 FFFFFF.
KwpLink::Reply KwpLink::clearFaults(bool uds, int timeoutMs, const std::atomic_bool *abort)
{
    return exchange(QByteArray::fromHex(uds ? "14ffffff" : "14ff00"), timeoutMs, abort);
}

KwpLink::Reply KwpLink::exchange(const QByteArray &req, int timeoutMs, const std::atomic_bool *abort)
{
    if (m_fd < 0)
        return {Failed, {}, 0, "Veza nije otvorena"};

    char buf[4096];
    while (::recv(m_fd, buf, sizeof buf, 0) > 0) { }  // odbaci zaostale odgovore

    m_last.start();
    if (::send(m_fd, req.constData(), size_t(req.size()), 0) < 0) {
        // EAGAIN: prethodni prijenos još traje; ostalo: sučelje je palo.
        // ENOBUFS: nitko na mreži ne potvrđuje okvire (kabel nije spojen).
        if (errno == EAGAIN || errno == ECOMM || errno == ENOBUFS)
            return {Timeout, {}, 0, {}};
        return {Failed, {}, 0, QString("Slanje nije uspjelo: %1").arg(strerror(errno))};
    }

    constexpr int MaxPendingMs = 20000;
    QElapsedTimer t;
    t.start();
    qint64 deadline = timeoutMs;
    while (t.elapsed() < deadline) {
        if (abort && abort->load())
            return {Aborted, {}, 0, {}};
        pollfd p{m_fd, POLLIN, 0};
        if (::poll(&p, 1, int(qMin<qint64>(50, deadline - t.elapsed()))) <= 0)
            continue;
        const ssize_t n = ::recv(m_fd, buf, sizeof buf, 0);
        if (n < 0) {
            if (errno == EAGAIN || errno == EINTR)
                continue;
            if (errno == ENETDOWN || errno == ENODEV)
                return {Failed, {}, 0, QString("CAN sučelje je palo: %1").arg(strerror(errno))};
            return {Timeout, {}, 0, {}};  // prekinut ISO-TP prijenos
        }
        const QByteArray r(buf, n);
        if (n >= 3 && quint8(r[0]) == 0x7F && r[1] == req[0]) {
            const int nrc = quint8(r[2]);
            if (nrc == 0x78) {  // ECU traži još vremena
                deadline = qMin<qint64>(t.elapsed() + timeoutMs, MaxPendingMs);
                continue;
            }
            return {Negative, r, nrc, {}};
        }
        if (matches(req, r))
            return {Ok, r, 0, {}};
    }
    return {Timeout, {}, 0, {}};
}
