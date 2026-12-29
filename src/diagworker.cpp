#include "diagworker.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>

using namespace Qt::StringLiterals;

namespace {
constexpr int BsiTimeout = 3000;     // BSI zna kasniti preko 1 s
constexpr int EcuTimeout = 1000;
constexpr int RetryMs = 2000;
constexpr int GapMs = 20;
constexpr int KeepAliveMs = 1000;
constexpr int LostAfter = 3;         // uzastopnih timeouta, motor i ABS
constexpr int BsiLostAfter = 6;      // BSI zna preskočiti i nekoliko zona zaredom
const QStringList MapRoots{"b0", "c0", "d0"};

QByteArray cmd(const char *hex) { return QByteArray::fromHex(hex); }
QByteArray readZone(const QString &zone) { return QByteArray::fromHex("21" + zone.toLatin1()); }
QString toHex(const QByteArray &b) { return QString::fromLatin1(b.toHex(' ')).toUpper(); }

QString describe(const KwpLink::Reply &r)
{
    switch (r.status) {
    case KwpLink::Negative:
        if (r.nrc == 0x22)
            return "uvjeti nisu ispunjeni (NRC 22)";
        return QString("odbijeno, NRC %1").arg(r.nrc, 2, 16, QChar('0')).toUpper();
    case KwpLink::Timeout: return "nema odgovora";
    default: return r.error;
    }
}
}

DiagWorker::DiagWorker(Decoder *decoder, const SpeedGuard *guard, const QString &cacheDir)
    : m_decoder(decoder), m_guard(guard), m_cacheDir(cacheDir), m_timer(this)
{
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &DiagWorker::step);
    m_clock.start();
}

void DiagWorker::startBsi(const QString &iface)
{
    stop();
    if (const QString e = m_bsi.open(iface, 0x752, 0x652); !e.isEmpty()) {
        emit status(Error, e);
        return;
    }
    m_mode = Bsi;
    m_iface = iface;
    m_phase = Open;
    m_timeouts = 0;
    emit status(Busy, "Otvaram sesiju s BSI-om…");
    m_timer.start(0);
}

void DiagWorker::startEngine(const QString &iface)
{
    stop();
    for (const auto &def : m_decoder->ecus()) {
        auto s = std::make_unique<Session>();
        s->def = def;
        if (const QString e = s->link.open(iface, def.req, def.resp); !e.isEmpty()) {
            m_sessions.clear();
            emit status(Error, e);
            return;
        }
        m_sessions.push_back(std::move(s));
    }
    m_mode = Engine;
    m_iface = iface;
    emit status(Good, "Samo slušam promet na CAN IS");
}

void DiagWorker::stop()
{
    m_timer.stop();
    m_abort = false;  // zatvaranje sesije mora proći
    closeSessions();
    closeWatch();
    m_watch.reset();
    if (m_bsiOpen)
        m_bsi.ask(cmd("1081"), 500);
    m_bsiOpen = false;
    m_bsi.close();
    m_sessions.clear();
    m_mode = Off;
    m_faultsWanted = false;
    m_scanQueue.clear();
    m_scanTotal = 0;
    m_clearReq = 0;
    if (m_live) {
        m_live = false;
        emit liveDiagChanged(false);
    }
    emit status(Idle, "Nije spojeno");
}

void DiagWorker::fail(const QString &why)
{
    stop();
    emit status(Error, why);
}

void DiagWorker::setFocusZone(const QString &zone) { m_focus = zone; }

void DiagWorker::readFaults()
{
    if (m_mode == Off) {
        emit faultsDone();
        return;
    }
    m_faultsWanted = true;
    if (!m_timer.isActive())
        m_timer.start(0);
}

void DiagWorker::scan()
{
    if (m_mode == Off || !m_scanQueue.isEmpty()) {
        emit faultsDone();
        return;
    }
    for (const auto &t : m_decoder->targets())
        if (t.powertrain == (m_mode == Engine))
            m_scanQueue << t;
    m_fullScan = true;
    m_scanTotal = int(m_scanQueue.size());
    if (!m_timer.isActive())
        m_timer.start(0);
}

void DiagWorker::readEcu(quint32 req)
{
    const auto t = m_decoder->target(req);
    if (m_mode == Off || !m_scanQueue.isEmpty() || !t.req || t.powertrain != (m_mode == Engine)) {
        emit faultsDone();
        return;
    }
    m_scanQueue << t;
    m_scanTotal = 1;
    m_fullScan = false;
    if (!m_timer.isActive())
        m_timer.start(0);
}

void DiagWorker::clearEcu(quint32 req)
{
    if (m_scanQueue.isEmpty())
        m_clearReq = req;
    readEcu(req);
}

bool DiagWorker::halted() const
{
    return m_abort || (m_mode == Engine ? !m_guard->stationary() : m_guard->moving());
}

EcuReport DiagWorker::blankReport(quint32 req) const
{
    const auto t = m_decoder->target(req);
    EcuReport r;
    r.req = req;
    r.name = t.name;
    r.powertrain = t.powertrain;
    return r;
}

void DiagWorker::abortFaults(const QString &why)
{
    if (!m_faultsWanted && m_scanQueue.isEmpty())
        return;
    m_faultsWanted = false;
    m_scanQueue.clear();
    m_clearReq = 0;
    emit status(Warning, "Čitanje grešaka prekinuto: " + why);
    emit faultsDone();
}

// Broj dijela i greške preko već otvorene sesije.
void DiagWorker::readReport(KwpLink &link, bool uds, EcuReport &out)
{
    out.answered = true;
    const auto id = link.ask(cmd(uds ? "22f080" : "2180"), m_scanTimeout * 2, &m_abort);
    const int skip = uds ? 3 : 2;
    if (id.ok() && id.data.size() >= skip + 5)
        out.part = QString::fromLatin1(id.data.mid(skip, 5).toHex()).toUpper();
    const auto f = link.ask(cmd(uds ? "190209" : "17ff00"), m_scanTimeout * 2, &m_abort);
    if (f.ok()) {
        out.raw = toHex(f.data);
        out.faults = m_decoder->decodeFaults(out.req, f.data);
    } else {
        out.error = describe(f);
    }
}

void DiagWorker::clearFaults(KwpLink &link, bool uds, EcuReport &out)
{
    if (!out.error.isEmpty()) {
        m_clearError = "greške se ne mogu pročitati (" + out.error + "), pa nisu ni brisane";
        return;
    }
    if (halted()) {
        m_clearError = "auto se kreće ili je čitanje prekinuto";
        return;
    }
    emit report(out);
    const auto r = link.clearFaults(uds, 5000, &m_abort);   // bez ponavljanja: novo čitanje pokazuje ishod
    m_clearError = r.ok() ? QString() : describe(r);
    readReport(link, uds, out);
}

EcuReport DiagWorker::scanOne(const ScanTarget &t, bool clear)
{
    EcuReport out = blankReport(t.req);
    KwpLink link;
    if (const QString e = link.open(m_iface, t.req, t.resp); !e.isEmpty()) {
        out.error = e;
        return out;
    }
    for (const auto &session : t.sessions) {
        KwpLink::Reply r;
        for (int tries = 0; tries < 2 && !m_abort; ++tries) {   // prvi zahtjev zna ostati bez odgovora
            if (m_bsiOpen && m_bsi.idleMs() >= KeepAliveMs)
                m_bsi.ask(cmd("3e"), 500, &m_abort);
            r = link.ask(session, m_scanTimeout, &m_abort);
            if (r.status != KwpLink::Timeout)
                break;
        }
        if (r.status == KwpLink::Negative) {
            out.answered = true;
            out.error = "sesija odbijena, " + describe(r);
            continue;
        }
        if (r.status == KwpLink::Timeout && !out.answered)
            return out;   // šuti: nije ugrađeno ili nije na ovom paru
        if (!r.ok())
            continue;
        const bool uds = session == cmd("1003");
        out.error.clear();
        readReport(link, uds, out);
        if (clear)
            clearFaults(link, uds, out);
        link.ask(session == cmd("81") ? cmd("82") : uds ? cmd("1001") : cmd("1081"), 500);
        return out;
    }
    return out;
}

int DiagWorker::stepScan()
{
    closeWatch();   // isto računalo ne smije imati dvije sesije
    const auto t = m_scanQueue.first();
    emit scanProgress(m_scanTotal - int(m_scanQueue.size()), m_scanTotal, t.name);
    const bool clear = m_clearReq == t.req;
    m_clearError = "računalo ne otvara sesiju";
    EcuReport r;
    if (m_mode == Bsi && t.req == 0x752) {   // sesija je već otvorena
        r = blankReport(t.req);
        readReport(m_bsi, false, r);
        if (clear)
            clearFaults(m_bsi, false, r);
    } else {
        r = scanOne(t, clear);
    }
    if (m_abort)
        return -1;
    emit report(r);
    if (clear) {
        m_clearReq = 0;
        emit cleared(t.req, m_clearError);
    }
    m_scanQueue.removeFirst();
    if (m_scanQueue.isEmpty()) {
        emit scanProgress(m_scanTotal, m_scanTotal, {});
        if (m_fullScan)
            emit scanCompleted();
        emit faultsDone();
    }
    return GapMs;
}

void DiagWorker::step()
{
    const int delay = m_mode == Bsi ? stepBsi() : m_mode == Engine ? stepEngine() : -1;
    if (delay >= 0 && m_mode != Off)
        m_timer.start(delay);
}

// ---- BSI ----

KwpLink::Reply DiagWorker::askBsi(const QByteArray &req, int tries)
{
    KwpLink::Reply r;
    do {
        r = m_bsi.ask(req, BsiTimeout, &m_abort);
    } while (r.status == KwpLink::Timeout && --tries > 0);
    if (r.status == KwpLink::Ok || r.status == KwpLink::Negative)
        m_timeouts = 0;
    else if (r.status == KwpLink::Timeout)
        ++m_timeouts;
    return r;
}

int DiagWorker::bsiLost(const QString &why)
{
    m_bsiOpen = false;
    m_phase = Open;
    m_timeouts = 0;
    abortFaults(why);
    emit status(Warning, why + " Pokušavam ponovo…");
    emit lost();
    return RetryMs;
}

int DiagWorker::stepBsi()
{
    // Brzina je poznata samo ako je spojen i par 6/14.
    if (m_guard->moving()) {
        if (m_bsiOpen)
            m_bsi.ask(cmd("1081"), 500);
        m_bsiOpen = false;
        m_phase = Open;
        abortFaults("auto se kreće");
        endWatch("Auto se kreće: čitanje je zaustavljeno");
        emit status(Warning, "Auto se kreće: BSI sesija je zatvorena");
        return 500;
    }
    if (m_phase == Open) {
        const auto r = askBsi(cmd("10c0"));
        if (r.status == KwpLink::Aborted)
            return -1;
        if (r.status == KwpLink::Failed) {
            fail(r.error);
            return -1;
        }
        if (!r.ok())
            return bsiLost("BSI ne otvara sesiju (" + describe(r) + "). Provjeri kontakt i jesi li na pinovima 3/8.");
        m_bsiOpen = true;
        m_phase = Ident;
        return 0;
    }

    if (m_phase == Ident) {
        emit status(Busy, "Čitam identifikaciju BSI-a…");
        const auto id = askBsi(cmd("2180"), 2);
        if (id.status == KwpLink::Aborted)
            return -1;
        if (id.status == KwpLink::Failed) {
            fail(id.error);
            return -1;
        }
        if (id.status == KwpLink::Timeout)
            return bsiLost("BSI je prestao odgovarati.");
        const auto fe = askBsi(cmd("21fe"), 2);
        m_partNumber = id.ok() && id.data.size() >= 7 ? QString::fromLatin1(id.data.mid(2, 5).toHex()) : QString();
        emitIdent(id.data, fe.ok() ? fe.data : QByteArray());
        m_staticZones = m_decoder->bsiZones('b', 'b');
        // VIN odmah: skeniranje ide prije ostalih zona, a popis računala sprema se po VIN-u.
        const auto vin = askBsi(readZone("b0"), 2);
        if (vin.status == KwpLink::Aborted)
            return -1;
        if (vin.ok()) {
            emit values(m_decoder->decodeBsi("b0", vin.data.mid(2)));
            m_staticZones.removeAll("b0");
        }
        m_pollZones.clear();
        for (const auto &z : m_decoder->bsiZones('c', 'd'))
            m_pollZones << Zone{z};
        m_pollIndex = 0;
        if (loadMap()) {
            m_phase = Static;
        } else {
            m_phase = Map;
            m_map.clear();
            m_mapRoot = 0;
            m_mapBlock = 1;
            m_mapComplete = true;
        }
        return 0;
    }

    if (m_timeouts >= BsiLostAfter)
        return bsiLost("BSI je prestao odgovarati.");

    if (m_phase == Map) {
        const QString root = MapRoots[m_mapRoot];
        emit status(Busy, QString("Čitam raspored parametara: %1, blok %2 (samo prvi put)")
                              .arg(root.toUpper()).arg(m_mapBlock));
        QByteArray req = QByteArray::fromHex("35" + root.toLatin1() + "0000");
        req += char(m_mapBlock);
        req += char(0x11);
        const auto r = askBsi(req, 2);
        if (r.status == KwpLink::Aborted)
            return -1;
        if (r.status == KwpLink::Failed) {
            fail(r.error);
            return -1;
        }
        bool last = true;
        if (r.ok()) {
            m_map[root] << r.data;
            last = quint8(r.data[2]) == 0xFF;
        } else {
            m_mapComplete = false;
        }
        if (!last && m_mapBlock < 63) {
            ++m_mapBlock;
        } else {
            m_mapBlock = 1;
            if (++m_mapRoot == MapRoots.size()) {
                m_decoder->setLayout(m_map);
                if (m_mapComplete)
                    saveMap(m_map);
                m_phase = Static;
            }
        }
        return GapMs;
    }

    if (m_faultsWanted) {
        readBsiFaults();
        return GapMs;
    }
    if (!m_scanQueue.isEmpty())
        return stepScan();
    if (m_watch) {
        if (m_bsi.idleMs() >= KeepAliveMs)
            m_bsi.ask(cmd("3e"), 500, &m_abort);
        return stepWatch();
    }

    if (m_phase == Static) {
        if (m_staticZones.isEmpty()) {
            m_phase = Poll;
            return 0;
        }
        const QString z = m_staticZones.takeFirst();
        emit status(Busy, "Čitam opremu i konfiguraciju: zona " + z.toUpper());
        const auto r = askBsi(readZone(z), 2);
        if (r.status == KwpLink::Aborted)
            return -1;
        if (r.status == KwpLink::Failed) {
            fail(r.error);
            return -1;
        }
        if (r.ok())
            emit values(m_decoder->decodeBsi(z, r.data.mid(2)));
        return GapMs;
    }

    // Poll: sljedeća zona koja nije na pauzi
    Zone *zone = nullptr;
    for (int i = 0; i < m_pollZones.size() && !zone; ++i) {
        auto &z = m_pollZones[m_pollIndex++ % m_pollZones.size()];
        m_pollIndex %= m_pollZones.size();
        if (!m_focus.isEmpty() && z.id != m_focus)
            continue;
        if (z.cooldown > 0) {
            --z.cooldown;
            continue;
        }
        zone = &z;
    }
    if (!zone) {
        if (m_bsi.idleMs() >= KeepAliveMs)
            askBsi(cmd("3e"));
        return 200;
    }
    const auto r = askBsi(readZone(zone->id));
    switch (r.status) {
    case KwpLink::Ok:
        emit values(m_decoder->decodeBsi(zone->id, r.data.mid(2)));
        emit status(Good, "BSI spojen, podaci uživo");
        break;
    case KwpLink::Aborted:
        return -1;
    case KwpLink::Negative:
        if (r.nrc == 0x80 || r.nrc == 0x7F || r.nrc == 0x7E)
            return bsiLost("BSI je zatvorio sesiju.");
        if (r.nrc == 0x11 || r.nrc == 0x12 || r.nrc == 0x31) {
            const QString id = zone->id;
            m_pollZones.removeIf([&](const Zone &z) { return z.id == id; });
            m_pollIndex = 0;
            break;
        }
        zone->cooldown = 5;
        break;
    case KwpLink::Timeout:
        zone->cooldown = 5;
        break;
    default:
        fail(r.error);
        return -1;
    }
    return m_focus.isEmpty() ? GapMs : 100;
}

void DiagWorker::emitIdent(const QByteArray &z80, const QByteArray &fe)
{
    auto pn = [](const QByteArray &b) { return QString::fromLatin1(b.toHex()); };
    QList<Value> out;
    auto add = [&](const QString &idx, const QString &name, const QString &text, const QByteArray &raw) {
        Value v;
        v.group = "BSI/80";
        v.key = "BSI/80/" + idx;
        v.name = name;
        v.text = text;
        v.raw = toHex(raw);
        out << v;
    };
    if (!m_partNumber.isEmpty())
        add("pn", "Broj dijela BSI-a", m_partNumber, z80.mid(2, 5));
    if (fe.size() >= 5)
        add("sw", "Softver BSI-a", "96" + pn(fe.last(3)) + "80", fe.last(3));
    emit values(out);
}

QString DiagWorker::mapPath() const { return m_cacheDir + "/bsi_map_" + m_partNumber + ".json"; }

bool DiagWorker::loadMap()
{
    if (m_partNumber.isEmpty())
        return false;
    QFile f(mapPath());
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const auto o = QJsonDocument::fromJson(f.readAll()).object();
    Decoder::RawMap map;
    for (const auto &root : MapRoots) {
        for (const auto &b : o[root].toArray())
            map[root] << QByteArray::fromHex(b.toString().toLatin1());
        if (map.value(root).isEmpty())
            return false;
    }
    m_decoder->setLayout(map);
    return true;
}

void DiagWorker::saveMap(const Decoder::RawMap &map) const
{
    if (m_partNumber.isEmpty() || !QDir().mkpath(m_cacheDir))
        return;
    QJsonObject o;
    for (auto it = map.begin(); it != map.end(); ++it) {
        QJsonArray blocks;
        for (const auto &b : it.value())
            blocks << QString::fromLatin1(b.toHex());
        o[it.key()] = blocks;
    }
    QSaveFile f(mapPath());
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(o).toJson());
        f.commit();
    }
}

void DiagWorker::readBsiFaults()
{
    const auto r = askBsi(cmd("17ff00"), 2);
    if (r.status == KwpLink::Aborted)
        return;
    m_faultsWanted = false;
    EcuReport out = blankReport(0x752);
    out.answered = true;
    out.part = m_partNumber;
    if (r.ok()) {
        out.raw = toHex(r.data);
        out.faults = m_decoder->decodeFaults(out.req, r.data);
    } else {
        out.error = describe(r);
    }
    emit report(out);
    emit faultsDone();
}

// ---- Motor + ABS ----

void DiagWorker::setLiveDiag(bool on)
{
    if (m_mode != Engine)
        on = false;
    if (on && !m_guard->stationary()) {
        emit status(Warning, m_guard->known() ? u"Auto se kreće, dijagnostika nije dopuštena"_s
                                              : u"Brzina nije poznata, dijagnostika nije dopuštena"_s);
        on = false;
    }
    if (on != m_live && !on)
        closeSessions();
    if (on)
        endWatch({});
    m_live = on;
    emit liveDiagChanged(on);
    if (on)
        m_timer.start(0);
    else if (m_mode == Engine && m_guard->stationary())
        emit status(Good, "Samo slušam promet na CAN IS");
}

QString DiagWorker::openSession(Session &s)
{
    const auto r = s.link.ask(cmd("81"), EcuTimeout, &m_abort);
    s.open = r.ok();
    s.timeouts = 0;
    return r.ok() ? QString() : describe(r);
}

// Raspored vrijedi samo za točno taj softver; neke zone možda traže "21 xx 01".
void DiagWorker::discoverZones(Session &s)
{
    s.zones.clear();
    s.order.clear();
    s.next = 0;
    QString problem;
    const auto fe = s.link.ask(cmd("21fe"), EcuTimeout, &m_abort);
    if (!fe.ok() || !fe.data.endsWith(s.def.ident)) {
        problem = "drugi softver ECU-a, ne dekodiram";
    } else {
        QStringList missing;
        for (const auto &z : s.def.zones.keys()) {
            for (const auto &req : {readZone(z), readZone(z) + char(1)}) {
                if (m_abort || !m_guard->stationary())
                    return;
                keepAlive();
                if (s.link.ask(req, EcuTimeout, &m_abort).ok()) {
                    s.zones.insert(z, req);
                    break;
                }
            }
            if (!s.zones.contains(z))
                missing << z.toUpper();
        }
        if (!missing.isEmpty())
            problem = "ne odgovara na zone " + missing.join(", ");
    }
    s.order = s.zones.keys();
    Value v;
    v.group = "DIAG/" + s.def.key;
    v.key = v.group + "/status";
    v.name = "Dijagnostičke zone";
    v.text = problem.isEmpty() ? u"sve dostupne"_s : problem;
    emit values({v});
}

void DiagWorker::closeSessions()
{
    for (auto &s : m_sessions) {
        if (s->open)
            s->link.ask(cmd("82"), 300);
        s->open = false;
        s->retryAt = 0;
    }
}

void DiagWorker::keepAlive()
{
    for (auto &s : m_sessions)
        if (s->open && s->link.idleMs() >= KeepAliveMs)
            s->link.ask(cmd("3e"), 300, &m_abort);
}

int DiagWorker::stepEngine()
{
    if ((m_live || m_watch || m_faultsWanted || !m_scanQueue.isEmpty()) && !m_guard->stationary()) {
        const QString why = m_guard->known() ? "Auto se kreće: dijagnostika je zatvorena"
                                             : "Brzina nije poznata: dijagnostika je zatvorena";
        closeSessions();
        if (m_live) {
            m_live = false;
            emit liveDiagChanged(false);
        }
        abortFaults(why);
        endWatch(why);
        emit status(Warning, why);
        return -1;
    }
    if (m_faultsWanted) {
        closeWatch();
        readEngineFaults();
        return m_live || m_watch || !m_scanQueue.isEmpty() ? GapMs : -1;
    }
    if (!m_scanQueue.isEmpty()) {
        closeSessions();   // žive zone se poslije same ponovo otvore
        const int delay = stepScan();
        return delay >= 0 && (m_live || m_watch || !m_scanQueue.isEmpty()) ? delay : -1;
    }
    if (m_watch)
        return stepWatch();
    if (!m_live)
        return -1;

    keepAlive();
    auto &s = *m_sessions[m_sessionIndex++ % m_sessions.size()];
    if (!s.open) {
        if (m_clock.elapsed() < s.retryAt)
            return GapMs;
        emit status(Busy, "Otvaram sesiju: " + s.def.title);
        const QString e = openSession(s);
        if (m_abort)
            return -1;
        if (!s.open) {
            s.retryAt = m_clock.elapsed() + 5000;
            emit status(Warning, s.def.key + ": sesija nije otvorena (" + e + ")");
            return GapMs;
        }
        discoverZones(s);
        return GapMs;
    }
    if (s.order.isEmpty())
        return GapMs;
    const QString z = s.order[s.next++ % s.order.size()];
    const auto r = s.link.ask(s.zones[z], EcuTimeout, &m_abort);
    if (r.status == KwpLink::Aborted)
        return -1;
    if (r.status == KwpLink::Failed) {
        fail(r.error);
        return -1;
    }
    if (r.ok()) {
        s.timeouts = 0;
        emit values(Decoder::decodeEcu(s.def, z, r.data.mid(2)));
        emit status(Good, "Dijagnostika uživo: auto mora stajati");
    } else if (r.status == KwpLink::Timeout && ++s.timeouts >= LostAfter) {
        s.open = false;
        s.retryAt = m_clock.elapsed() + 5000;
        emit status(Warning, s.def.key + ": prestao odgovarati");
    }
    return GapMs;
}

void DiagWorker::readEngineFaults()
{
    m_faultsWanted = false;
    for (auto &sp : m_sessions) {
        auto &s = *sp;
        if (m_abort)
            return;
        EcuReport out = blankReport(s.def.req);
        if (!m_guard->stationary()) {
            out.error = "auto se kreće ili brzina nije poznata";
            emit report(out);
            continue;
        }
        const bool wasOpen = s.open;
        if (!wasOpen)
            out.error = openSession(s);
        if (s.open) {
            readReport(s.link, false, out);
            if (!wasOpen) {
                s.link.ask(cmd("82"), 300);
                s.open = false;
            }
        }
        emit report(out);
    }
    emit faultsDone();
}

// ---- Žive zone jednog računala ----

void DiagWorker::watch(quint32 req, int token)
{
    unwatch();
    const auto t = m_decoder->target(req);
    if (m_mode == Off || !t.req || t.powertrain != (m_mode == Engine)) {
        emit watchEnded(token, "Računalo nije na spojenom paru pinova");
        return;
    }
    if (m_decoder->models(req).isEmpty()) {
        emit watchEnded(token, "Za ovo računalo nema opisanih živih podataka");
        return;
    }
    if (m_mode == Engine && !m_guard->stationary()) {
        emit watchEnded(token, m_guard->known() ? "Auto se kreće, dijagnostika nije dopuštena"
                                                : "Brzina nije poznata, dijagnostika nije dopuštena");
        return;
    }
    if (m_live)
        setLiveDiag(false);
    auto w = std::make_unique<Watch>();
    w->target = t;
    w->token = token;
    if (const QString e = w->link.open(m_iface, t.req, t.resp); !e.isEmpty()) {
        emit watchEnded(token, e);
        return;
    }
    m_watch = std::move(w);
    emit watchStatus(token, Busy, "Otvaram sesiju…");
    if (!m_timer.isActive())
        m_timer.start(0);
}

void DiagWorker::unwatch()
{
    if (!m_watch)
        return;
    closeWatch();
    m_watch.reset();
    if (m_mode == Engine)
        emit status(Good, "Samo slušam promet na CAN IS");
}

void DiagWorker::closeWatch()
{
    if (!m_watch || m_watch->session.isEmpty())
        return;
    m_watch->link.ask(m_watch->session == cmd("81") ? cmd("82") : cmd("1081"), 300);
    m_watch->session.clear();
}

void DiagWorker::endWatch(const QString &why)
{
    if (!m_watch)
        return;
    const int token = m_watch->token;
    closeWatch();
    m_watch.reset();
    emit watchEnded(token, why);
}

bool DiagWorker::openWatch()
{
    auto &w = *m_watch;
    if (m_clock.elapsed() < w.retryAt)
        return false;
    // Auto može krenuti i usred otvaranja; stepBsi i stepEngine tada završe čitanje.
    KwpLink::Reply r;
    for (const auto &session : w.target.sessions) {
        if (session == cmd("1003"))
            continue;   // zone 21xx postoje samo u KWP sesiji
        for (int tries = 0; tries < 2 && !halted(); ++tries) {
            r = w.link.ask(session, m_scanTimeout, &m_abort);
            if (r.status != KwpLink::Timeout)
                break;
        }
        if (r.ok()) {
            w.session = session;
            break;
        }
    }
    if (halted())
        return false;
    if (w.session.isEmpty()) {
        w.retryAt = m_clock.elapsed() + 5000;
        emit watchStatus(w.token, Warning, "Sesija nije otvorena (" + describe(r) + "), pokušavam ponovo…");
        return false;
    }
    w.timeouts = 0;
    if (w.planned)
        return true;

    QMap<QByteArray, QByteArray> idents;
    for (const auto &m : m_decoder->models(w.target.req)) {
        if (idents.contains(m.identRequest))
            continue;
        auto id = w.link.ask(m.identRequest, m_scanTimeout * 2, &m_abort);
        if (id.status == KwpLink::Timeout && !halted())
            id = w.link.ask(m.identRequest, m_scanTimeout * 2, &m_abort);
        if (halted())
            return false;
        // Bez odgovora se ne zna koji raspored vrijedi; odbijenica je konačan odgovor.
        if (id.status == KwpLink::Timeout) {
            closeWatch();
            w.retryAt = m_clock.elapsed() + 5000;
            emit watchStatus(w.token, Warning, "Računalo ne javlja broj softvera, pokušavam ponovo…");
            return false;
        }
        idents[m.identRequest] = id.ok() ? id.data : QByteArray();
    }
    w.plan = m_decoder->planZones(w.target.req, idents);
    for (const auto &z : w.plan.zones.keys())
        w.zones << WatchZone{z, {}, 0};
    w.planned = true;
    return true;
}

int DiagWorker::stepWatch()
{
    auto &w = *m_watch;
    if (w.session.isEmpty() && !openWatch())
        return m_abort ? -1 : 100;
    if (w.zones.isEmpty()) {
        endWatch("Računalo ne daje nijednu poznatu zonu sa živim podacima");
        return GapMs;
    }
    w.next %= int(w.zones.size());
    auto &z = w.zones[w.next];
    const bool answeredBefore = !z.req.isEmpty();
    KwpLink::Reply r;
    // Neke zone traže "21 xx 01"; oblik koji prođe pamti se.
    for (const auto &req : answeredBefore ? QList<QByteArray>{z.req}
                                          : QList<QByteArray>{readZone(z.id), readZone(z.id) + char(1)}) {
        r = w.link.ask(req, EcuTimeout, &m_abort);
        if (r.ok())
            z.req = req;
        if (r.status != KwpLink::Negative || r.nrc == 0x80 || r.nrc == 0x7F || r.nrc == 0x7E)
            break;
    }

    switch (r.status) {
    case KwpLink::Aborted:
        return -1;
    case KwpLink::Failed:
    case KwpLink::Forbidden:
        fail(r.error);
        return -1;
    case KwpLink::Ok:
        w.timeouts = z.timeouts = 0;
        ++w.next;
        emit values(Decoder::decodeZone(w.target.req, w.plan, z.id, r.data.mid(2)));
        if (w.plan.exact)
            emit watchStatus(w.token, Good, "Uživo, softver " + w.plan.software);
        else
            emit watchStatus(w.token, Warning, QString("Uživo, ali softver %1 nije na popisu: vrijednosti nisu potvrđene")
                                                   .arg(w.plan.software.isEmpty() ? u"(nepoznat)"_s : w.plan.software));
        emit status(Good, m_mode == Bsi ? "Uživo: " + w.target.name + " (podaci BSI-a miruju)"
                                        : "Uživo: " + w.target.name + ", auto mora stajati");
        break;
    case KwpLink::Negative:
        if (r.nrc == 0x80 || r.nrc == 0x7F || r.nrc == 0x7E) {
            w.session.clear();   // računalo je samo zatvorilo sesiju
            w.retryAt = m_clock.elapsed() + 1000;
        } else if (answeredBefore) {
            ++w.next;            // trenutno zauzeto, probaj u sljedećem krugu
        } else {
            w.zones.removeAt(w.next);
        }
        break;
    case KwpLink::Timeout:
        if (!answeredBefore && ++z.timeouts >= 2)
            w.zones.removeAt(w.next);
        else
            ++w.next;
        if (++w.timeouts >= LostAfter) {
            closeWatch();
            w.retryAt = m_clock.elapsed() + 5000;
            emit watchStatus(w.token, Warning, "Računalo je prestalo odgovarati, pokušavam ponovo…");
        }
        break;
    }
    // Svaku zonu najviše oko 10 puta u sekundi.
    return qMax(GapMs, 100 / int(qMax<qsizetype>(1, w.zones.size())));
}
