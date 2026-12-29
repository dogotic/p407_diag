#include "backend.h"
#include "caninterfaces.h"

#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>

using namespace Qt::StringLiterals;

namespace {
constexpr const char *DataDir = ":/data";
constexpr quint32 BsiReq = 0x752;

const QStringList DefaultPins{
    "BSI/c0/21", "BSI/c0/22", "BSI/c9/30", "BSI/c9/36", "BSI/c9/38", "BSI/c9/35",
    "BSI/ca/8", "BSI/ca/9", "BSI/c9/46", "BSI/c9/65", "BSI/c8/12", "BSI/c8/11",
    "BSI/c8/10", "BSI/c8/9", "BSI/c8/4", "BSI/c8/3", "BSI/c2/25",
    "IS/208/1.7-2.0", "IS/38d/1.7-2.0", "IS/488/1.7-1.0", "IS/412/6.7-6.0", "IS/208/4.7-4.0",
    "IS/612/4.7-4.0", "IS/50d/6.7-6.0", "IS/305/1.7-2.0", "IS/3cd/5.6-5.6", "IS/412/1.3-1.3"};
const QStringList DefaultCharts{"BSI/c0/21", "BSI/c0/22", "BSI/c9/36",
                                "IS/208/1.7-2.0", "IS/488/1.7-1.0", "IS/50d/6.7-6.0"};

QSet<QString> loadSet(const char *key, const QStringList &fallback)
{
    const auto l = QSettings().value(key, fallback).toStringList();
    return {l.begin(), l.end()};
}

void saveSet(const char *key, const QSet<QString> &s)
{
    QStringList l(s.begin(), s.end());
    l.sort();
    QSettings().setValue(key, l);
}
}

Backend *Backend::create(QQmlEngine *, QJSEngine *) { return new Backend; }

static QString dataPath() { return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation); }

// Popisi računala i povijest grešaka po VIN-u, na mjestu koje se lako nađe.
static QString carsPath()
{
    const QString dir = QDir::homePath() + "/.p407diag/auti", old = dataPath() + "/auti";
    if (!QFileInfo::exists(dir) && QFileInfo::exists(old)) {    // ranije verzije
        QDir().mkpath(QFileInfo(dir).absolutePath());
        if (!QDir().rename(old, dir))
            return old;     // npr. drugi disk: radi dalje sa starom mapom
    }
    return dir;
}

Backend::Backend(QObject *parent)
    : QObject(parent), m_decoder(DataDir), m_tr(QString(DataDir) + "/prijevod_hr.json"),
      m_listener(new BroadcastListener(&m_decoder, &m_guard)), m_detector(new Detector),
      m_params(&m_tr, &m_decoder, this), m_log(this), m_history(this), m_faultHistory(dataPath() + "/greske.jsonl"),
      m_car(carsPath())
{
    m_tr.addGroups(m_decoder.frameNames());
    QHash<QString, QString> ecuGroups;
    for (const auto &t : m_decoder.targets())
        ecuGroups[Decoder::ecuGroup(t.req)] = t.name + ", dijagnostika";
    m_tr.addGroups(ecuGroups);
    m_params.pinned = loadSet("pinned", DefaultPins);
    m_params.charted = loadSet("charted", DefaultCharts);

    m_bsi.pins = "3/8";
    m_is.pins = "6/14";
    setupLink(m_bsi);
    setupLink(m_is);
    connect(m_bsi.worker, &DiagWorker::lost, this, [this] { linkLost(m_bsi); });
    connect(m_is.worker, &DiagWorker::liveDiagChanged, this, [this](bool on) {
        m_liveDiag = on;
        emit liveDiagChanged();
    });

    m_listener->moveToThread(&m_listenThread);
    connect(&m_listenThread, &QThread::finished, m_listener, &QObject::deleteLater);
    connect(m_listener, &BroadcastListener::values, this, &Backend::onValues);
    connect(m_listener, &BroadcastListener::silent, this, [this] {
        if (!isActive())
            return;
        setLinkStatus(m_is, DiagWorker::Warning, "Nema prometa: uključi kontakt i provjeri žice");
        linkLost(m_is);
    });
    connect(m_listener, &BroadcastListener::failed, this, [this](const QString &e) {
        if (isActive())
            setLinkStatus(m_is, DiagWorker::Error, e);
    });

    m_detector->moveToThread(&m_detectThread);
    connect(&m_detectThread, &QThread::finished, m_detector, &QObject::deleteLater);
    connect(m_detector, &Detector::detected, this, &Backend::onDetected);
    m_pendingTimer.setInterval(250);
    connect(&m_pendingTimer, &QTimer::timeout, this, &Backend::checkPendingScan);
    m_autoTimer.setInterval(1500);
    connect(&m_autoTimer, &QTimer::timeout, this, &Backend::autoDetect);

    connect(&m_params, &ParameterModel::groupsChanged, this, &Backend::groupsChanged);
    m_listenThread.start();
    m_detectThread.start();
    refreshInterfaces();
}

Backend::~Backend()
{
    m_autoTimer.stop();
    m_detector->abort();
    m_bsi.worker->abort();
    m_is.worker->abort();
    QMetaObject::invokeMethod(m_bsi.worker, &DiagWorker::stop, Qt::BlockingQueuedConnection);
    QMetaObject::invokeMethod(m_is.worker, &DiagWorker::stop, Qt::BlockingQueuedConnection);
    QMetaObject::invokeMethod(m_listener, &BroadcastListener::stop, Qt::BlockingQueuedConnection);
    for (QThread *t : {&m_bsi.thread, &m_is.thread, &m_listenThread, &m_detectThread}) {
        t->quit();
        t->wait();
    }
}

// ---- Parovi pinova ----

void Backend::setupLink(Link &link)
{
    link.worker = new DiagWorker(&m_decoder, &m_guard, dataPath());
    link.worker->moveToThread(&link.thread);
    connect(&link.thread, &QThread::finished, link.worker, &QObject::deleteLater);
    connect(link.worker, &DiagWorker::status, this, [this, &link](int level, const QString &text) {
        if (!link.iface.isEmpty() && level != DiagWorker::Idle)
            setLinkStatus(link, level, text);
    });
    connect(link.worker, &DiagWorker::values, this, &Backend::onValues);
    connect(link.worker, &DiagWorker::report, this, &Backend::onReport);
    connect(link.worker, &DiagWorker::scanCompleted, this, [this, &link] { onScanCompleted(link); });
    connect(link.worker, &DiagWorker::cleared, this, &Backend::onCleared);
    connect(link.worker, &DiagWorker::faultsDone, this, [this, &link] { endReading(link); });
    connect(link.worker, &DiagWorker::scanProgress, this, [this, &link](int done, int total, const QString &name) {
        link.scan = done < total ? QString("%1: %2/%3 %4").arg(link.pins).arg(done + 1).arg(total).arg(name) : QString();
        emit faultsChanged();
    });
    connect(link.worker, &DiagWorker::watchStatus, this, [this](int token, int level, const QString &text) {
        if (m_watched && token == m_watchToken)
            setWatch(m_watched, level, text);
    });
    connect(link.worker, &DiagWorker::watchEnded, this, [this](int token, const QString &why) {
        if (m_watched && token == m_watchToken)
            setWatch(0, DiagWorker::Warning, why);
    });
    link.thread.start();
}

void Backend::startLink(Link &link, const QString &iface)
{
    link.iface = iface;
    link.level = DiagWorker::Busy;
    link.text = "Spajam se…";
    emit statusChanged();
    if (&link == &m_bsi) {
        QMetaObject::invokeMethod(link.worker, [w = link.worker, iface] { w->startBsi(iface); });
    } else {
        QMetaObject::invokeMethod(m_listener, [l = m_listener, iface] { l->start(iface); });
        QMetaObject::invokeMethod(link.worker, [w = link.worker, iface] { w->startEngine(iface); });
    }
}

void Backend::stopLink(Link &link)
{
    if (link.iface.isEmpty())
        return;
    if (m_watched && m_decoder.target(m_watched).powertrain == (&link == &m_is))
        setWatch(0, DiagWorker::Warning, "Veza je prekinuta");
    link.iface.clear();
    link.scan.clear();
    link.worker->abort();
    QMetaObject::invokeMethod(link.worker, &DiagWorker::stop);
    if (&link == &m_is)
        QMetaObject::invokeMethod(m_listener, &BroadcastListener::stop);
    endReading(link);
    emit statusChanged();
}

void Backend::setLinkStatus(Link &link, int level, const QString &text)
{
    if (link.level == level && link.text == text)
        return;
    link.level = level;
    link.text = text;
    emit statusChanged();
    if (level != DiagWorker::Error)
        return;
    stopLink(link);
    if (m_mode == "auto") {
        setHint(DiagWorker::Warning, text);   // autoDetect pokušava dalje
    } else {
        disconnectFrom();
        setHint(DiagWorker::Error, text);
    }
}

// Automatski način: oslobodi sučelje pa ponovo prepoznaj par, žice su možda prebačene.
// U ručnom načinu radna nit sama pokušava dalje.
void Backend::linkLost(Link &link)
{
    if (m_mode != "auto" || link.iface.isEmpty())
        return;
    setHint(DiagWorker::Warning, "Par " + link.pins + " više ne odgovara, tražim ponovo…");
    stopLink(link);
    autoDetect();
}

void Backend::setHint(int level, const QString &text)
{
    if (m_hintLevel == level && m_hint == text)
        return;
    m_hintLevel = level;
    m_hint = text;
    emit statusChanged();
}

QVariantList Backend::links() const
{
    QVariantList out;
    for (const Link *l : {&m_bsi, &m_is})
        if (!l->iface.isEmpty())
            out << QVariantMap{{"pins", l->pins}, {"iface", l->iface}, {"level", l->level}, {"text", l->text}};
    if (out.isEmpty())
        out << QVariantMap{{"pins", QString()}, {"iface", QString()}, {"level", m_hintLevel}, {"text", m_hint}};
    return out;
}

void Backend::autoDetect()
{
    if (!m_connected || m_mode != "auto" || m_detecting || (bsiActive() && isActive()))
        return;
    refreshInterfaces();
    QStringList free;
    for (const auto &v : m_interfaces) {
        const auto i = v.toMap();
        const QString name = i["name"].toString();
        if (i["up"].toBool() && name != m_bsi.iface && name != m_is.iface)
            free << name;
    }
    if (free.isEmpty()) {
        setHint(DiagWorker::Warning, "Nijedno CAN sučelje nije podignuto");
        return;
    }
    m_detecting = true;
    m_detector->prepare();
    QMetaObject::invokeMethod(m_detector, [d = m_detector, free, is = !isActive(), bsi = !bsiActive()] {
        d->detect(free, is, bsi);
    });
}

void Backend::onDetected(const QString &isIface, const QString &bsiIface, const QString &hint)
{
    if (!m_detecting)
        return;   // u međuvremenu odspojeno
    m_detecting = false;
    if (!isIface.isEmpty() && !isActive())
        startLink(m_is, isIface);
    if (!bsiIface.isEmpty() && !bsiActive())
        startLink(m_bsi, bsiIface);
    if (!hint.isEmpty())
        setHint(DiagWorker::Warning, hint);
}

// ---- Spajanje ----

void Backend::refreshInterfaces()
{
    const auto now = canInterfaces();
    if (now == m_interfaces)
        return;
    m_interfaces = now;
    emit interfacesChanged();
}

QString Backend::interfaceProblem(const QString &name) const
{
    for (const auto &v : m_interfaces) {
        const auto i = v.toMap();
        if (i["name"].toString() != name)
            continue;
        if (!i["up"].toBool())
            return "Sučelje " + name + " nije podignuto";
        if (i["state"].toString() == "BUS-OFF")
            return name + " je u stanju BUS-OFF, spusti ga i ponovo podigni";
        return {};
    }
    return "Nema CAN sučelja";
}

void Backend::connectTo(const QString &iface, const QString &mode)
{
    if (m_connected)
        disconnectFrom();
    refreshInterfaces();
    if (mode != "auto") {
        if (const QString p = interfaceProblem(iface); !p.isEmpty()) {
            setHint(DiagWorker::Error, p);
            return;
        }
    }
    m_params.clear();
    m_history.clear();
    m_guard.reset();
    m_bsiVin.clear();
    m_heard.clear();
    rebuildEcus();
    m_mode = mode;
    m_connected = true;
    emit connectedChanged();
    if (mode == "auto") {
        setHint(DiagWorker::Busy, "Prepoznajem na kojim si pinovima…");
        m_autoTimer.start();
        autoDetect();
    } else {
        startLink(mode == "bsi" ? m_bsi : m_is, iface);
    }
}

void Backend::disconnectFrom()
{
    m_autoTimer.stop();
    cancelScan();
    m_detector->abort();
    m_detecting = false;
    m_connected = false;
    stopLink(m_bsi);
    stopLink(m_is);
    setHint(DiagWorker::Idle, "Nije spojeno");
    emit connectedChanged();
}

void Backend::setLiveDiag(bool on)
{
    QMetaObject::invokeMethod(m_is.worker, [d = m_is.worker, on] { d->setLiveDiag(on); });
}

void Backend::setFocusGroup(const QString &group)
{
    const QString zone = group.startsWith("BSI/") && isLiveGroup(group) ? group.mid(4) : QString();
    QMetaObject::invokeMethod(m_bsi.worker, [d = m_bsi.worker, zone] { d->setFocusZone(zone); });
}

// ---- Podaci ----

QVariantList Backend::groups() const
{
    QVariantList out;
    for (const auto &g : m_params.groups())
        out << QVariantMap{{"id", g}, {"name", m_tr.group(g)}, {"live", isLiveGroup(g)}, {"ecu", int(m_decoder.ecuOf(g))}};
    return out;
}

void Backend::onValues(const QList<Value> &values)
{
    if (!m_connected)
        return;  // zaostalo iz radne niti nakon odspajanja
    for (const auto &v : values) {
        if (v.key != "BSI/b0/0")
            continue;
        if (const QString vin = CarFile::cleanVin(v.text); !vin.isEmpty() && vin != m_bsiVin) {
            m_bsiVin = vin;
            if (vin != m_car.vin())
                setCar(vin, "VIN pročitan iz auta.");
        }
    }
    const auto now = QDateTime::currentDateTime();
    const double t = double(now.toMSecsSinceEpoch()) / 1000;
    const auto heard = m_heard.size();
    for (const auto &v : values) {
        if (!v.raw.isEmpty())   // prazno = "nema prometa"
            m_heard << m_decoder.ecuOf(v.group);
        const bool known = m_params.find(v.key);
        const auto before = m_params.update(v, now.toMSecsSinceEpoch());
        if (v.numeric && isLiveGroup(v.group))
            m_history.add(v.key, t, v.number);
        if (before) {
            const auto *r = m_params.find(v.key);
            auto full = [](const ParameterModel::Row &x) { return x.unit.isEmpty() ? x.text : x.text + ' ' + x.unit; };
            m_log.add({now, r->name, r->groupName, full(*before), full(*r), v.numeric || before->v.numeric, false});
        }
        if (before || !known)
            writeCsv(now, v);
    }
    if (m_heard.size() != heard)
        rebuildEcus();
    if (m_csv.isOpen())
        m_csv.flush();
}

void Backend::setPinned(const QString &key, bool on)
{
    m_params.setMarked(m_params.pinned, key, on, ParameterModel::PinnedRole);
    saveSet("pinned", m_params.pinned);
}

void Backend::setCharted(const QString &key, bool on)
{
    m_params.setMarked(m_params.charted, key, on, ParameterModel::ChartedRole);
    saveSet("charted", m_params.charted);
}

void Backend::addMark(const QString &text)
{
    if (text.trimmed().isEmpty())
        return;
    const auto now = QDateTime::currentDateTime();
    m_log.add({now, text.trimmed(), {}, {}, {}, false, true});
    writeCsvRow({now.toString(Qt::ISODateWithMs), "OZNAKA", text.trimmed(), {}, {}, {}});
}

// ---- Greške ----

void Backend::startReading(Link &link, const std::function<void(DiagWorker *)> &what)
{
    if (link.iface.isEmpty() || link.reading)
        return;
    link.reading = true;
    ++m_reading;
    QMetaObject::invokeMethod(link.worker, [w = link.worker, what] { what(w); });
    emit faultsChanged();
}

void Backend::endReading(Link &link)
{
    if (link.reading) {
        link.reading = false;
        --m_reading;
    }
    if (link.scanning) {    // scanCompleted nije stigao
        link.scanning = false;
        m_carText = "Skeniranje nije završeno, popis nije zamijenjen.";
        emit carChanged();
    }
    if (m_clearing && &linkOf(m_clearing) == &link)
        onCleared(m_clearing, "prekinuto je; pročitaj greške ponovo da vidiš stanje");
    link.scan.clear();
    emit faultsChanged();
}

void Backend::readFaults()
{
    if (readingFaults())
        return;
    for (Link *l : {&m_bsi, &m_is})
        startReading(*l, &DiagWorker::readFaults);
}

void Backend::scan()
{
    if (readingFaults())
        return;
    for (Link *l : {&m_bsi, &m_is})
        startScan(*l);
}

void Backend::startScan(Link &link)
{
    if (link.iface.isEmpty() || link.reading)
        return;
    link.scanning = true;
    link.found.clear();
    m_absent.removeIf([&](auto it) { return &linkOf(it.key()) == &link; });
    m_carText.clear();
    emit carChanged();
    startReading(link, &DiagWorker::scan);
}

void Backend::systemScan(const QString &pair)
{
    if (readingFaults())
        return;
    Link &l = pair == "is" ? m_is : m_bsi;
    // Ručni način drži jedan par; automatski sam nađe traženi, i nakon prebacivanja žica.
    if (!m_connected || (l.iface.isEmpty() && m_mode != "auto"))
        connectTo({}, "auto");
    m_pendingScan = &l;
    m_pendingTicks = 0;
    m_pendingTimer.start();
    emit faultsChanged();
}

void Backend::cancelScan()
{
    m_pendingTimer.stop();
    m_pendingScan = nullptr;
    emit faultsChanged();
}

void Backend::checkPendingScan()
{
    if (!m_pendingScan || m_pendingScan->iface.isEmpty() || readingFaults())
        return;
    // Na CAN IS prvo mora stići brzina. Ako ne stigne, radna nit sama javi razlog.
    if (m_pendingScan == &m_is && !m_guard.known() && ++m_pendingTicks < 12)
        return;
    Link &l = *m_pendingScan;
    cancelScan();
    startScan(l);
}

void Backend::onScanCompleted(Link &link)
{
    if (!link.scanning)
        return;   // zaostalo nakon odspajanja
    link.scanning = false;
    if (link.found.isEmpty()) {
        m_carText = "Nijedno računalo nije odgovorilo, popis nije zamijenjen. Provjeri kontakt.";
    } else {
        m_car.replacePair(link.pins, link.found);
        m_carText = QString("Nađeno računala na %1: %2. ").arg(link.pins).arg(link.found.size())
                  + (m_car.vin().isEmpty() ? "Za spremanje upiši VIN." : m_car.error().isEmpty() ? "Popis je spremljen." : "");
    }
    rebuildEcus();
    emit carChanged();
}

void Backend::readEcu(int req)
{
    if (!readingFaults())
        startReading(linkOf(quint32(req)), [req](DiagWorker *w) { w->readEcu(quint32(req)); });
}

void Backend::clearEcu(int req)
{
    Link &l = linkOf(quint32(req));
    if (readingFaults() || l.iface.isEmpty())
        return;
    m_clearing = quint32(req);
    m_clearResult.clear();
    startReading(l, [req](DiagWorker *w) { w->clearEcu(quint32(req)); });
}

void Backend::onCleared(quint32 req, const QString &error)
{
    if (m_clearing != req)
        return;
    m_clearing = 0;
    const auto left = m_reports.value(req);
    const auto count = left["items"].toList().size();
    QString text;
    if (!error.isEmpty())
        text = "Brisanje nije potvrđeno: " + error;
    else if (!left["error"].toString().isEmpty())
        text = "Računalo je potvrdilo brisanje, ali ponovno čitanje nije uspjelo.";
    else if (count)
        text = QString("Računalo je potvrdilo brisanje. Preostalo grešaka: %1 (vjerojatno su kvarovi i dalje prisutni).").arg(count);
    else
        text = "Greške su obrisane.";
    m_clearResult = {{"req", req}, {"ok", error.isEmpty()}, {"text", text}};
    emit faultsChanged();
}

// ---- Auto (popis računala po VIN-u) ----

QString Backend::lastVin() const { return CarFile::cleanVin(QSettings().value("vin").toString()); }

void Backend::openCar(const QString &text)
{
    const QString vin = CarFile::cleanVin(text);
    if (vin.isEmpty()) {
        m_carText = "VIN mora imati 17 znakova (bez slova I, O i Q).";
    } else if (!m_bsiVin.isEmpty() && vin != m_bsiVin) {
        m_carText = "Spojen je auto s drugim VIN-om (" + m_bsiVin + "). Odspoji se pa učitaj ovaj.";
    } else {
        setCar(vin, {});
        return;
    }
    emit carChanged();
}

void Backend::setCar(const QString &vin, const QString &text)
{
    const bool unsaved = m_car.vin().isEmpty();
    if (!m_car.open(vin)) {
        m_carText.clear();
        emit carChanged();
        return;
    }
    // Povijest grešaka je svaka za svoj auto; već pročitano ide s popisom.
    const auto before = m_reports;
    m_faultHistory = FaultHistory(m_car.path("_greske.jsonl"));
    m_reports = m_faultHistory.latest();
    if (unsaved) {
        for (auto it = before.begin(); it != before.end(); ++it) {
            if (it.value()["error"].toString().isEmpty())
                m_faultHistory.adopt(it.value());
            m_reports[it.key()] = it.value();
        }
    } else {
        m_absent.clear();
    }
    QSettings().setValue("vin", vin);
    m_carText = text;
    if (m_car.ecus().isEmpty())
        m_carText += (text.isEmpty() ? "" : " ") + u"Nema spremljenih računala, pokreni SYSTEM SCAN."_s;
    else
        m_carText += (text.isEmpty() ? "" : " ") + QString("Računala na popisu: %1.").arg(m_car.ecus().size());
    rebuildEcus();
    emit carChanged();
}

void Backend::rebuildEcus()
{
    m_faults.clear();
    auto ecus = m_car.ecus();
    for (quint32 req : std::as_const(m_heard)) {
        const auto t = m_decoder.target(req);
        if (t.req && !ecus.contains(req))
            ecus[req] = {{"req", req}, {"resp", t.resp}, {"ecu", t.name}, {"pins", t.powertrain ? "6/14" : "3/8"}, {"heard", true}};
    }
    for (const auto &e : std::as_const(ecus)) {
        auto m = m_reports.value(e["req"].toUInt());
        const QString part = m["part"].toString();
        m.insert(e);
        if (!part.isEmpty())
            m["part"] = part;
        m_faults << m;
    }
    emit faultsChanged();
}

// ---- Žive zone jednog računala ----

void Backend::setWatch(quint32 req, int level, const QString &text)
{
    if (m_watched == req && m_watchLevel == level && m_watchText == text)
        return;
    m_watched = req;
    m_watchLevel = level;
    m_watchText = text;
    emit watchChanged();
}

void Backend::watchEcu(int req)
{
    stopWatching();
    if (quint32(req) == BsiReq)
        return;   // BSI se ionako stalno čita
    Link &l = m_decoder.target(quint32(req)).powertrain ? m_is : m_bsi;
    if (l.iface.isEmpty())
        return;
    setWatch(quint32(req), DiagWorker::Busy, "Čekam na red…");
    QMetaObject::invokeMethod(l.worker, [w = l.worker, req, token = ++m_watchToken] { w->watch(quint32(req), token); });
}

void Backend::stopWatching()
{
    if (m_watched) {
        DiagWorker *w = m_decoder.target(m_watched).powertrain ? m_is.worker : m_bsi.worker;
        QMetaObject::invokeMethod(w, &DiagWorker::unwatch);
    }
    setWatch(0, DiagWorker::Idle, {});
}

bool Backend::hasLiveData(int req) const
{
    return quint32(req) == BsiReq || !m_decoder.models(quint32(req)).isEmpty();
}

void Backend::onReport(const EcuReport &r)
{
    if (!r.answered && (r.error.isEmpty() || !m_car.ecus().contains(r.req))) {
        m_absent.insert(r.req, r.name);
        emit faultsChanged();
        return;
    }
    m_absent.remove(r.req);
    // Uvjeti pri čitanju, da se vidi mijenja li se odgovor s njima.
    QVariantMap context;
    auto put = [&](const char *name, bool active, const QString &key) {
        const auto *row = active ? m_params.find(key) : nullptr;
        if (row && !context.contains(name))
            context[name] = row->unit.isEmpty() ? row->text : row->text + ' ' + row->unit;
    };
    put("napon", bsiActive(), "BSI/c0/21");
    put("napon", isActive(), "IS/50d/6.7-6.0");
    put("motor", bsiActive(), "BSI/c0/41");
    put("okretaji", isActive(), "IS/208/1.7-2.0");

    const auto entry = m_faultHistory.add(r, context);
    m_reports[r.req] = entry;
    const auto t = m_decoder.target(r.req);
    const QVariantMap ecu{{"req", r.req}, {"resp", t.resp}, {"ecu", r.name}, {"pins", entry["pins"]}, {"part", entry["part"]}};
    if (Link &l = linkOf(r.req); l.scanning)
        l.found[r.req] = ecu;
    m_car.put(ecu);
    rebuildEcus();
}

// ---- CSV ----

void Backend::startRecording()
{
    stopRecording();
    m_csvError.clear();
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + "/p407";
    m_csv.setFileName(dir + "/p407_" + QDateTime::currentDateTime().toString("yyyy-MM-dd_HHmmss") + ".csv");
    if (!QDir().mkpath(dir) || !m_csv.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        m_csvError = "Ne mogu pisati u " + m_csv.fileName() + ": " + m_csv.errorString();
        emit recordingChanged();
        return;
    }
    writeCsvRow({"vrijeme", "kljuc", "naziv", "vrijednost", "jedinica", "sirovo"});
    // Početno stanje, dalje se zapisuju samo promjene.
    const auto now = QDateTime::currentDateTime();
    for (int i = 0; i < m_params.rowCount(); ++i)
        writeCsv(now, m_params.find(m_params.index(i).data(ParameterModel::KeyRole).toString())->v);
    emit recordingChanged();
}

void Backend::stopRecording()
{
    if (!m_csv.isOpen())
        return;
    m_csv.close();
    emit recordingChanged();
}

void Backend::writeCsv(const QDateTime &t, const Value &v)
{
    if (m_csv.isOpen() && isLiveGroup(v.group))  // VIN i konfiguracija ne idu u snimku
        writeCsvRow({t.toString(Qt::ISODateWithMs), v.key, m_tr.name(v.name), v.text, v.unit, v.raw});
}

void Backend::writeCsvRow(const QStringList &fields)
{
    if (!m_csv.isOpen())
        return;
    QStringList out;
    for (QString f : fields) {
        if (f.contains(',') || f.contains('"') || f.contains('\n'))
            f = '"' + f.replace('"', "\"\"") + '"';
        out << f;
    }
    if (m_csv.write(out.join(',').toUtf8() + '\n') < 0) {
        m_csvError = "Snimanje prekinuto: " + m_csv.errorString();
        m_csv.close();
        emit recordingChanged();
    }
}

void Backend::openRecordingFolder()
{
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(m_csv.fileName()).absolutePath()));
}

void Backend::copy(const QString &text) { QGuiApplication::clipboard()->setText(text); }
