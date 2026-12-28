#include "detector.h"
#include "kwplink.h"

#include <QElapsedTimer>
#include <linux/can.h>
#include <net/if.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

void Detector::detect(const QStringList &ifaces, bool wantIs, bool wantBsi)
{
    constexpr int ListenMs = 1200, Enough = 5, BsiTimeout = 3000;
    struct Port { QString name; int powertrain = 0, other = 0; };
    std::vector<Port> ports;
    std::vector<pollfd> fds;
    for (const auto &name : ifaces) {
        sockaddr_can a{};
        a.can_family = AF_CAN;
        a.can_ifindex = int(if_nametoindex(name.toLocal8Bit().constData()));
        const int fd = ::socket(PF_CAN, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, CAN_RAW);
        if (fd < 0)
            continue;
        if (!a.can_ifindex || ::bind(fd, reinterpret_cast<sockaddr *>(&a), sizeof a) < 0) {
            ::close(fd);
            continue;
        }
        ports.push_back({name});
        fds.push_back({fd, POLLIN, 0});
    }

    QElapsedTimer t;
    t.start();
    auto done = [&] {
        for (const auto &p : ports)
            if (p.powertrain < Enough)
                return false;
        return true;
    };
    while (t.elapsed() < ListenMs && !m_abort && !done()) {
        if (::poll(fds.data(), nfds_t(fds.size()), 50) <= 0)
            continue;
        for (size_t i = 0; i < fds.size(); ++i) {
            can_frame f;
            while (::read(fds[i].fd, &f, sizeof f) == ssize_t(sizeof f)) {
                const quint32 id = f.can_id & CAN_EFF_MASK;
                // Okretaji (motor) i brzina (ABS) postoje samo na CAN IS.
                ++(id == 0x208 || id == 0x38D ? ports[i].powertrain : ports[i].other);
            }
        }
    }
    for (const auto &p : fds)
        ::close(p.fd);

    QString is, bsi;
    int silent = 0, busy = 0;
    for (const auto &p : ports) {
        if (p.powertrain) {
            ++busy;
            if (is.isEmpty())
                is = p.name;
        }
    }
    for (const auto &p : ports) {
        if (p.powertrain || p.other || !wantBsi || !bsi.isEmpty() || m_abort)
            continue;
        ++silent;
        KwpLink link;
        if (!link.open(p.name, 0x752, 0x652).isEmpty())
            continue;
        const auto r = link.ask(QByteArray::fromHex("10c0"), BsiTimeout, &m_abort);
        if (r.status == KwpLink::Ok || r.status == KwpLink::Negative) {
            bsi = p.name;
            link.ask(QByteArray::fromHex("1081"), 500);
        }
    }
    if (m_abort)
        return;

    QString hint;
    if (ports.empty())
        hint = "Nijedno CAN sučelje nije podignuto";
    else if (busy > 1)
        hint = "Oba sučelja su na pinovima 6/14";
    else if (is.isEmpty() && bsi.isEmpty())
        hint = silent ? "Sučelje šuti, a BSI ne odgovara: uključi kontakt i provjeri žice"
                      : "Ne prepoznajem promet na sučelju";
    emit detected(wantIs ? is : QString(), bsi, hint);
}
