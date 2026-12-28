#include "broadcastlistener.h"

#include <QSet>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <linux/can.h>
#include <linux/can/raw.h>
#include <net/if.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {
constexpr quint32 SpeedId = 0x38D;
constexpr int StaleMs = 2000;
constexpr int SilentMs = 3000;

qint64 nowMs()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
}

void SpeedGuard::update(int raw)
{
    m_raw = raw;
    m_at = nowMs();
}

bool SpeedGuard::known() const { return m_raw >= 0 && m_raw != 0xFFFF && nowMs() - m_at < 1500; }
bool SpeedGuard::stationary() const { return known() && m_raw == 0; }

BroadcastListener::BroadcastListener(const Decoder *decoder, SpeedGuard *guard)
    : m_decoder(decoder), m_guard(guard), m_timer(this)
{
    m_timer.setInterval(250);
    connect(&m_timer, &QTimer::timeout, this, &BroadcastListener::publish);
}

void BroadcastListener::start(const QString &iface)
{
    stop();
    m_fd = ::socket(PF_CAN, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, CAN_RAW);
    QSet<quint32> ids{SpeedId};
    for (const auto &b : m_decoder->broadcast() + m_decoder->extraSignals())
        ids << b.id;
    QList<can_filter> filters;
    for (quint32 id : ids)
        filters << can_filter{id, CAN_SFF_MASK | CAN_EFF_FLAG | CAN_RTR_FLAG};
    sockaddr_can addr{};
    addr.can_family = AF_CAN;
    addr.can_ifindex = int(if_nametoindex(iface.toLocal8Bit().constData()));
    if (m_fd < 0 || !addr.can_ifindex
        || ::setsockopt(m_fd, SOL_CAN_RAW, CAN_RAW_FILTER, filters.constData(),
                        socklen_t(filters.size() * qsizetype(sizeof(can_filter)))) < 0
        || ::bind(m_fd, reinterpret_cast<sockaddr *>(&addr), sizeof addr) < 0) {
        const QString e = strerror(errno);
        stop();
        emit failed("Ne mogu slušati na " + iface + ": " + e);
        return;
    }
    m_clock.start();
    m_lastFrame = 0;
    m_reportedSilent = false;
    m_notifier = new QSocketNotifier(m_fd, QSocketNotifier::Read, this);
    connect(m_notifier, &QSocketNotifier::activated, this, &BroadcastListener::readFrames);
    m_timer.start();
}

void BroadcastListener::stop()
{
    m_timer.stop();
    delete m_notifier;
    m_notifier = nullptr;
    if (m_fd >= 0)
        ::close(m_fd);
    m_fd = -1;
    m_last.clear();
}

void BroadcastListener::readFrames()
{
    can_frame f;
    ssize_t n;
    while ((n = ::read(m_fd, &f, sizeof f)) == ssize_t(sizeof f)) {
        const quint32 id = f.can_id & CAN_SFF_MASK;
        const QByteArray data(reinterpret_cast<const char *>(f.data), qMin<int>(f.can_dlc, 8));
        if (id == SpeedId && data.size() >= 2)
            m_guard->update(quint8(data[0]) << 8 | quint8(data[1]));
        m_lastFrame = m_clock.elapsed();
        m_last[id] = {data, m_lastFrame};
    }
    if (n < 0 && errno != EAGAIN && errno != EINTR) {
        const QString e = strerror(errno);
        stop();
        emit failed("CAN sučelje je palo: " + e);
    }
}

void BroadcastListener::publish()
{
    // Cijela mreža šuti (kabel prebačen, kontakt ugašen): zadrži zadnje vrijednosti.
    const qint64 quiet = m_clock.elapsed() - m_lastFrame;
    if (quiet > SilentMs && !m_reportedSilent) {
        m_reportedSilent = true;
        emit silent();
    }
    if (quiet > 500)
        return;
    m_reportedSilent = false;

    QList<Value> out;
    for (const auto &b : m_decoder->extraSignals()) {
        const auto f = m_last.constFind(b.id);
        if (f != m_last.cend() && m_clock.elapsed() - f->at < StaleMs && b.def.end <= f->data.size() * 8)
            out << Decoder::decodeFrame(b, f->data);
    }
    for (const auto &b : m_decoder->broadcast()) {
        const auto f = m_last.constFind(b.id);
        if (f != m_last.cend() && m_clock.elapsed() - f->at < StaleMs) {
            out << Decoder::decodeFrame(b, f->data);
        } else {
            Value v;
            v.key = b.key;
            v.group = b.group;
            v.name = b.def.name;
            v.text = "nema prometa";
            out << v;
        }
    }
    emit values(out);
}
