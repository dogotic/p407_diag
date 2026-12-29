// Radna nit protiv lažnih ECU-a na vcan0. Pokreće se preko with_vcan.sh.
#include "detector.h"
#include "diagworker.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <functional>
#include <linux/can.h>
#include <linux/can/raw.h>
#include <mutex>
#include <net/if.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

static QByteArray hx(const char *s) { return QByteArray::fromHex(s); }

class FakeEcu
{
public:
    using Handler = std::function<QList<QByteArray>(const QByteArray &)>;
    FakeEcu(quint32 req, quint32 resp, Handler h, const char *iface = "vcan0") : m_handler(std::move(h))
    {
        sockaddr_can a{};
        a.can_family = AF_CAN;
        a.can_ifindex = int(if_nametoindex(iface));
        a.can_addr.tp.rx_id = req;
        a.can_addr.tp.tx_id = resp;
        m_fd = ::socket(PF_CAN, SOCK_DGRAM, CAN_ISOTP);
        ok = m_fd >= 0 && ::bind(m_fd, reinterpret_cast<sockaddr *>(&a), sizeof a) == 0;
        m_thread.reset(QThread::create([this] { run(); }));
        m_thread->start();
    }
    ~FakeEcu()
    {
        m_quit = true;
        m_thread->wait();
        ::close(m_fd);
    }
    int count(const char *hex)
    {
        std::lock_guard l(m_mutex);
        return int(m_log.count(hx(hex)));
    }
    QList<QByteArray> log()
    {
        std::lock_guard l(m_mutex);
        return m_log;
    }
    bool ok = false;
    std::atomic_bool silent{false};

private:
    void run()
    {
        char buf[4096];
        while (!m_quit) {
            pollfd p{m_fd, POLLIN, 0};
            if (::poll(&p, 1, 20) <= 0)
                continue;
            const auto n = ::recv(m_fd, buf, sizeof buf, 0);
            if (n <= 0)
                continue;
            const QByteArray req(buf, n);
            {
                std::lock_guard l(m_mutex);
                m_log << req;
            }
            if (silent)
                continue;
            for (const auto &r : m_handler(req))
                if (::send(m_fd, r.constData(), size_t(r.size()), 0) < 0)
                    qWarning("slanje nije uspjelo");
        }
    }
    int m_fd = -1;
    Handler m_handler;
    std::atomic_bool m_quit{false};
    std::mutex m_mutex;
    QList<QByteArray> m_log;
    std::unique_ptr<QThread> m_thread;
};

class TestVcan : public QObject
{
    Q_OBJECT

    Decoder m_dec{DATA_DIR};
    SpeedGuard m_guard;
    QTemporaryDir m_dir;
    QThread m_thread;
    DiagWorker *m_worker = nullptr;
    std::mutex m_mutex;
    QHash<QString, QString> m_values;
    QTimer m_speedTimer;
    int m_speed = 0;

    template<typename F> void run(F f) { QMetaObject::invokeMethod(m_worker, f, Qt::BlockingQueuedConnection); }
    QString value(const QString &key) { std::lock_guard l(m_mutex); return m_values.value(key); }

    // Najmanji BSI: jedan raspored, zona CA (kilometraža) i D3.
    static QList<QByteArray> bsi(const QByteArray &q)
    {
        static const QHash<QByteArray, QByteArray> table{
            {hx("10c0"), hx("50c0")}, {hx("1081"), hx("5081")}, {hx("3e"), hx("7e")},
            {hx("2180"), hx("61809664058780002c")}, {hx("21fe"), hx("61fe01659713")},
            {hx("35b000000111"), hx("75b0ff000001010affff")},
            {hx("35c000000111"), hx("75c0ff000001050a08010409ffff")},
            {hx("35d000000111"), hx("75d0ff00000103030506ffff")},
            {hx("21ca"), hx("61ca00214167ffff00530048")}, {hx("17ff00"), hx("5702a4bff5ff")}};
        const auto it = table.constFind(q);
        return {it != table.cend() ? *it : QByteArray(1, 0x7f) + q[0] + char(0x31)};
    }

private slots:
    void initTestCase() { m_speedTimer.callOnTimeout(this, [this] { m_guard.update(m_speed); }); }
    void init()
    {
        if (!if_nametoindex("vcan0"))
            QSKIP("Nema vcan0; pokreni preko with_vcan.sh");
        m_values.clear();
        m_guard.reset();
        m_worker = new DiagWorker(&m_dec, &m_guard, m_dir.filePath(QTest::currentTestFunction()));
        connect(m_worker, &DiagWorker::values, m_worker, [this](const QList<Value> &vs) {
            std::lock_guard l(m_mutex);
            for (const auto &v : vs)
                m_values[v.key] = v.text;
        });
        m_worker->setScanTimeout(150);
        m_worker->moveToThread(&m_thread);
        m_thread.start();
    }
    void cleanup()
    {
        m_speedTimer.stop();
        if (!m_worker)
            return;
        m_worker->abort();
        run([this] { m_worker->stop(); });
        m_worker->deleteLater();
        m_thread.quit();
        m_thread.wait();
        m_worker = nullptr;
    }

    void bsiSession()
    {
        FakeEcu ecu(0x752, 0x652, bsi);
        QVERIFY(ecu.ok);
        QSignalSpy faults(m_worker, &DiagWorker::report);
        run([this] { m_worker->startBsi("vcan0"); });
        QTRY_COMPARE_WITH_TIMEOUT(value("BSI/ca/8"), "217943.1", 5000);
        QCOMPARE(value("BSI/80/pn"), "9664058780");
        QCOMPARE(value("BSI/80/sw"), "9665971380");
        run([this] { m_worker->readFaults(); });
        QTRY_COMPARE_WITH_TIMEOUT(faults.size(), 1, 5000);
        QCOMPARE(faults[0][0].value<EcuReport>().faults.size(), 2);

        run([this] { m_worker->stop(); });
        QCOMPARE(ecu.count("1081"), 1);
        // Raspored je spremljen: drugo spajanje ga ne čita ponovo.
        const int maps = ecu.count("35c000000111");
        m_values.clear();
        run([this] { m_worker->startBsi("vcan0"); });
        QTRY_COMPARE_WITH_TIMEOUT(value("BSI/ca/8"), "217943.1", 5000);
        QCOMPARE(ecu.count("35c000000111"), maps);
        for (const auto &q : ecu.log())
            QVERIFY2(KwpLink::isReadOnly(q), q.toHex());
    }

    void lateAndPendingReplies()
    {
        // Prije svakog odgovora stiže zakašnjeli odgovor druge zone i "čekaj".
        FakeEcu ecu(0x752, 0x652, [](const QByteArray &q) {
            auto r = bsi(q);
            if (q == hx("21ca"))
                r = QList<QByteArray>{hx("61c80000000000000c"), hx("7f2178")} + r;
            return r;
        });
        run([this] { m_worker->startBsi("vcan0"); });
        QTRY_COMPARE_WITH_TIMEOUT(value("BSI/ca/8"), "217943.1", 5000);
        QVERIFY(value("BSI/c8/raw").isEmpty());
    }

    void bsiReconnects()
    {
        FakeEcu ecu(0x752, 0x652, bsi);
        ecu.silent = true;
        QSignalSpy status(m_worker, &DiagWorker::status);
        run([this] { m_worker->startBsi("vcan0"); });
        QTRY_VERIFY_WITH_TIMEOUT(!status.isEmpty() && status.last()[0].toInt() == DiagWorker::Warning, 5000);
        ecu.silent = false;
        QTRY_COMPARE_WITH_TIMEOUT(value("BSI/ca/8"), "217943.1", 6000);
    }

    void stopDoesNotWaitForTimeout()
    {
        FakeEcu ecu(0x752, 0x652, bsi);
        ecu.silent = true;
        run([this] { m_worker->startBsi("vcan0"); });
        QTRY_COMPARE_WITH_TIMEOUT(ecu.count("10c0"), 1, 2000);
        QElapsedTimer t;
        t.start();
        m_worker->abort();
        run([this] { m_worker->stop(); });
        QVERIFY2(t.elapsed() < 500, qPrintable(QString::number(t.elapsed())));
    }

    void engineOnlyWhileStationary()
    {
        auto handler = [](const char *ident, const char *zone, const char *reply) {
            return [=](const QByteArray &q) -> QList<QByteArray> {
                if (q == hx("81")) return {hx("c1d08f")};
                if (q == hx("82")) return {hx("c2")};
                if (q == hx("3e")) return {hx("7e")};
                if (q == hx("21fe")) return {hx(ident)};
                if (q == hx(zone)) return {hx(reply)};
                if (q == hx("17ff00")) return {hx("570100870 1")};
                return {QByteArray(1, 0x7f) + q[0] + char(0x12)};
            };
        };
        // Motor odgovara samo na oblik "21 xx 01", ABS na obični.
        FakeEcu motor(0x6A8, 0x688, handler("61fe672056", "21c301", "61c300001000100000000000000000000000"));
        FakeEcu abs(0x6AD, 0x68D, handler("61fe645657", "21c0", "61c0000000000000000000 7b00"));
        QSignalSpy faults(m_worker, &DiagWorker::report);
        QSignalSpy done(m_worker, &DiagWorker::faultsDone);
        QSignalSpy live(m_worker, &DiagWorker::liveDiagChanged);
        run([this] { m_worker->startEngine("vcan0"); });

        // Brzina nepoznata, pa auto u pokretu: ništa se ne šalje.
        run([this] { m_worker->setLiveDiag(true); });
        m_guard.update(500);
        run([this] { m_worker->setLiveDiag(true); });
        run([this] { m_worker->readFaults(); });
        QTRY_VERIFY(!done.isEmpty());
        run([this] { m_worker->scan(); });
        QTRY_COMPARE(done.size(), 2);
        QVERIFY(faults.isEmpty());
        QVERIFY(motor.log().isEmpty() && abs.log().isEmpty());

        // Auto stoji.
        m_speed = 0;
        m_guard.update(0);
        m_speedTimer.start(100);
        faults.clear();
        run([this] { m_worker->setLiveDiag(true); });
        QTRY_VERIFY_WITH_TIMEOUT(!value("DIAG/MOTOR/c3/0").isEmpty(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(value("DIAG/ABS/c0/4"), "12.3", 5000);
        QVERIFY(motor.count("21c3") >= 1);
        QVERIFY(value("DIAG/MOTOR/status").contains("C2, C5, C6"));
        run([this] { m_worker->readFaults(); });
        QTRY_COMPARE_WITH_TIMEOUT(faults.size(), 2, 5000);
        QCOMPARE(faults[0][0].value<EcuReport>().faults[0].code, "P0087");

        // Auto krene: obje sesije se zatvaraju i više nema zahtjeva.
        m_speed = 300;
        QTRY_COMPARE_WITH_TIMEOUT(motor.count("82"), 1, 2000);
        QTRY_COMPARE_WITH_TIMEOUT(abs.count("82"), 1, 2000);
        QVERIFY(!live.last()[0].toBool());
        QTest::qWait(200);
        const auto sent = motor.log().size() + abs.log().size();
        QTest::qWait(500);
        QCOMPARE(motor.log().size() + abs.log().size(), sent);
    }

    void bsiStopsWhenMoving()
    {
        FakeEcu ecu(0x752, 0x652, bsi);
        run([this] { m_worker->startBsi("vcan0"); });
        QTRY_COMPARE_WITH_TIMEOUT(value("BSI/ca/8"), "217943.1", 5000);
        m_guard.update(300);
        QTRY_COMPARE_WITH_TIMEOUT(ecu.count("1081"), 1, 2000);
        const int polls = ecu.count("21ca");
        QTest::qWait(800);
        QCOMPARE(ecu.count("21ca"), polls);
        m_guard.update(0);
        QTRY_VERIFY_WITH_TIMEOUT(ecu.count("21ca") > polls, 5000);
    }

    void scansEcus()
    {
        FakeEcu bsiEcu(0x752, 0x652, bsi);
        // Alarm: KWP. Airbag: odbija 10C0, prihvaća UDS. Klima: odbija sve. Ostali šute.
        FakeEcu alarm(0x75C, 0x65C, [](const QByteArray &q) -> QList<QByteArray> {
            if (q == hx("10c0")) return {hx("50c0")};
            if (q == hx("2180")) return {hx("6180966111222200")};
            if (q == hx("17ff00")) return {hx("5700")};
            return {hx("5081")};
        });
        FakeEcu airbag(0x744, 0x644, [](const QByteArray &q) -> QList<QByteArray> {
            if (q == hx("1003")) return {hx("5003003201f4")};
            if (q == hx("22f080")) return {hx("62f080966333444400")};
            if (q == hx("190209")) return {hx("5902ffd7000009")};
            if (q == hx("1001")) return {hx("5001")};
            return {QByteArray(1, 0x7f) + q[0] + char(0x12)};
        });
        FakeEcu climate(0x76D, 0x66D, [](const QByteArray &q) -> QList<QByteArray> {
            return {QByteArray(1, 0x7f) + q[0] + char(0x22)};
        });
        QSignalSpy reports(m_worker, &DiagWorker::report);
        QSignalSpy done(m_worker, &DiagWorker::faultsDone);
        run([this] { m_worker->startBsi("vcan0"); });
        run([this] { m_worker->scan(); });
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 20000);
        QHash<quint32, EcuReport> got;
        for (const auto &r : reports)
            got.insert(r[0].value<EcuReport>().req, r[0].value<EcuReport>());
        QCOMPARE(got.size(), 19);
        QCOMPARE(got[0x752].part, "9664058780");
        QCOMPARE(got[0x752].faults.size(), 2);
        QVERIFY(got[0x75C].answered && got[0x75C].error.isEmpty() && got[0x75C].faults.isEmpty());
        QCOMPARE(got[0x75C].part, "9661112222");
        QCOMPARE(got[0x744].part, "9663334444");
        QCOMPARE(got[0x744].faults[0].code, "U1700-00");
        QVERIFY(got[0x76D].answered && got[0x76D].error.contains("22"));
        QVERIFY(!got[0x760].answered);
        QCOMPARE(airbag.count("1001"), 1);
        QCOMPARE(alarm.count("1081"), 1);
        QVERIFY(bsiEcu.count("3e") > 1);   // BSI sesija preživi skeniranje
        QCOMPARE(bsiEcu.count("10c0"), 1);
        QTRY_VERIFY_WITH_TIMEOUT(!value("BSI/ca/8").isEmpty(), 5000);
        for (auto *e : {&bsiEcu, &alarm, &airbag, &climate})
            for (const auto &q : e->log())
                QVERIFY2(KwpLink::isReadOnly(q), q.toHex());
    }

    // Klima iz PSA-RE: softver 9664953580 (D2_V1), zone C2 i C3; ostale odbija.
    static QList<QByteArray> climate(const QByteArray &q)
    {
        static const QHash<QByteArray, QByteArray> table{
            {hx("10c0"), hx("50c0")}, {hx("1081"), hx("5081")}, {hx("17ff00"), hx("5700")},
            {hx("2180"), hx("6180961111222200009664953580")}};
        if (q.size() == 2 && q[0] == 0x21 && q != hx("2180")) {
            const auto &m = zoneModel();
            const auto &zones = m.sets[m.parts["649535"]];
            const QString id = QString::fromLatin1(q.mid(1).toHex());
            if (zones.contains(id) && id != "c3")
                return {QByteArray(1, 0x61) + q[1] + QByteArray(m.zones[id][zones[id]].length, 0x10)};
        }
        const auto it = table.constFind(q);
        return {it != table.cend() ? *it : QByteArray(1, 0x7f) + q[0] + char(0x12)};
    }
    static const EcuModel &zoneModel()
    {
        static const Decoder d(DATA_DIR);
        return d.models(0x76D)[0];
    }

    void watchesCabinEcu()
    {
        FakeEcu bsiEcu(0x752, 0x652, bsi);
        FakeEcu ecu(0x76D, 0x66D, climate);
        QSignalSpy ended(m_worker, &DiagWorker::watchEnded);
        QSignalSpy watching(m_worker, &DiagWorker::watchStatus);
        QSignalSpy reports(m_worker, &DiagWorker::report);
        run([this] { m_worker->startBsi("vcan0"); });
        QTRY_COMPARE_WITH_TIMEOUT(value("BSI/ca/8"), "217943.1", 5000);
        run([this] { m_worker->watch(0x76D, 7); });
        QTRY_VERIFY_WITH_TIMEOUT(ecu.count("21c2") > 5, 5000);
        QVERIFY(!value("ECU/76D/c2/0").isEmpty());
        QCOMPARE(watching.last()[0].toInt(), 7);
        QCOMPARE(watching.last()[1].toInt(), int(DiagWorker::Good));   // softver je na popisu
        QCOMPARE(ecu.count("21c3"), 1);                                // odbijena zona se ne ponavlja
        QCOMPARE(ecu.count("21c301"), 1);

        // BSI miruje, ali mu sesija ostaje otvorena.
        const int polls = bsiEcu.count("21ca");
        QTest::qWait(1500);
        QCOMPARE(bsiEcu.count("21ca"), polls);
        QVERIFY(bsiEcu.count("3e") >= 1);
        QCOMPARE(bsiEcu.count("10c0"), 1);

        // Čitanje grešaka istog računala usred čitanja uživo: sesija se zatvori pa ponovo otvori.
        run([this] { m_worker->readEcu(0x76D); });
        QTRY_COMPARE_WITH_TIMEOUT(reports.size(), 1, 5000);
        QCOMPARE(reports[0][0].value<EcuReport>().part, "9611112222");
        const int live = ecu.count("21c2");
        QTRY_VERIFY_WITH_TIMEOUT(ecu.count("21c2") > live + 3, 5000);
        QCOMPARE(ecu.count("10c0"), 3);

        run([this] { m_worker->unwatch(); });
        QCOMPARE(ecu.count("1081"), 3);
        QTRY_VERIFY_WITH_TIMEOUT(bsiEcu.count("21ca") > polls, 5000);
        QVERIFY(ended.isEmpty());
        for (const auto &q : ecu.log())
            QVERIFY2(KwpLink::isReadOnly(q), q.toHex());
    }

    void watchesUnknownSoftware()
    {
        FakeEcu bsiEcu(0x752, 0x652, bsi);
        FakeEcu ecu(0x76D, 0x66D, [](const QByteArray &q) -> QList<QByteArray> {
            if (q == hx("2180")) return {hx("6180961111222200009600000180")};
            if (q == hx("21c2")) return {hx("61c20102")};   // duljina koju nijedan raspored nema
            return climate(q);
        });
        QSignalSpy watching(m_worker, &DiagWorker::watchStatus);
        run([this] { m_worker->startBsi("vcan0"); });
        run([this] { m_worker->watch(0x76D, 1); });
        QTRY_COMPARE_WITH_TIMEOUT(value("ECU/76D/c2/raw"), "01 02", 8000);
        QVERIFY(value("ECU/76D/c2/0").isEmpty());
        QCOMPARE(watching.last()[1].toInt(), int(DiagWorker::Warning));
        QVERIFY(watching.last()[2].toString().contains("9600000180"));
    }

    void watchEndsWhenMoving()
    {
        FakeEcu motor(0x6A8, 0x688, [](const QByteArray &q) -> QList<QByteArray> {
            if (q == hx("81")) return {hx("c1d08f")};
            if (q == hx("82")) return {hx("c2")};
            if (q == hx("21fe")) return {hx("61fe") + QByteArray(21, 0) + hx("672056")};
            if (q == hx("21c3")) return {hx("61c300001000100000000000000000000000000000")};
            return {QByteArray(1, 0x7f) + q[0] + char(0x12)};
        });
        QSignalSpy ended(m_worker, &DiagWorker::watchEnded);
        run([this] { m_worker->startEngine("vcan0"); });
        run([this] { m_worker->watch(0x6A8, 1); });     // brzina nije poznata
        QTRY_COMPARE(ended.size(), 1);
        QVERIFY(motor.log().isEmpty());

        m_speed = 0;
        m_guard.update(0);
        m_speedTimer.start(100);
        run([this] { m_worker->watch(0x6A8, 2); });
        QTRY_VERIFY_WITH_TIMEOUT(motor.count("21c3") > 3, 5000);
        QCOMPARE(value("ECU/6A8/c3/2"), "156.25");      // zadani tlak goriva: 0x1000 * 0.03815
        m_speed = 300;
        QTRY_COMPARE_WITH_TIMEOUT(ended.size(), 2, 2000);
        QCOMPARE(ended[1][0].toInt(), 2);
        QCOMPARE(motor.count("82"), 1);
        const auto sent = motor.log().size();
        QTest::qWait(400);
        QCOMPARE(motor.log().size(), sent);
    }

    void clearsFaults()
    {
        FakeEcu bsiEcu(0x752, 0x652, bsi);
        std::atomic_bool erased{false};
        FakeEcu kwp(0x75C, 0x65C, [&](const QByteArray &q) -> QList<QByteArray> {
            if (q == hx("10c0")) return {hx("50c0")};
            if (q == hx("2180")) return {hx("6180966111222200")};
            if (q == hx("17ff00")) return {erased ? hx("5700") : hx("570100870 1")};
            if (q == hx("14ff00")) { erased = true; return {hx("7f1478"), hx("54ff00")}; }
            return {hx("5081")};
        });
        FakeEcu uds(0x744, 0x644, [](const QByteArray &q) -> QList<QByteArray> {
            if (q == hx("1003")) return {hx("5003003201f4")};
            if (q == hx("190209")) return {hx("5902ffd7000009")};
            return {QByteArray(1, 0x7f) + q[0] + char(0x22)};      // i brisanje odbija
        });
        QSignalSpy reports(m_worker, &DiagWorker::report);
        QSignalSpy cleared(m_worker, &DiagWorker::cleared);
        QSignalSpy completed(m_worker, &DiagWorker::scanCompleted);
        run([this] { m_worker->startBsi("vcan0"); });
        run([this] { m_worker->clearEcu(0x75C); });
        QTRY_COMPARE_WITH_TIMEOUT(cleared.size(), 1, 8000);
        QCOMPARE(cleared[0][0].toUInt(), 0x75Cu);
        QVERIFY(cleared[0][1].toString().isEmpty());
        QCOMPARE(reports.size(), 2);
        QCOMPARE(reports[0][0].value<EcuReport>().faults.size(), 1);    // zapisano prije brisanja
        QCOMPARE(reports[1][0].value<EcuReport>().faults.size(), 0);
        QCOMPARE(kwp.count("14ff00"), 1);

        run([this] { m_worker->clearEcu(0x744); });
        QTRY_COMPARE_WITH_TIMEOUT(cleared.size(), 2, 8000);
        QVERIFY(cleared[1][1].toString().contains("22"));
        QCOMPARE(uds.count("14ffffff"), 1);

        // Obično čitanje poslije brisanja ne smije ponovo brisati, ni ostala računala.
        run([this] { m_worker->readEcu(0x75C); });
        QTRY_COMPARE_WITH_TIMEOUT(reports.size(), 5, 5000);
        QCOMPARE(kwp.count("14ff00"), 1);
        QCOMPARE(bsiEcu.count("14ff00"), 0);
        QVERIFY(completed.isEmpty());       // jedno računalo nije skeniranje para
    }

    void refusesToClear()
    {
        FakeEcu motor(0x6A8, 0x688, [](const QByteArray &q) -> QList<QByteArray> {
            if (q == hx("81")) return {hx("c1d08f")};
            if (q == hx("82")) return {hx("c2")};
            return {QByteArray(1, 0x7f) + q[0] + char(0x12)};      // greške se ne daju pročitati
        });
        QSignalSpy done(m_worker, &DiagWorker::faultsDone);
        QSignalSpy cleared(m_worker, &DiagWorker::cleared);
        run([this] { m_worker->startEngine("vcan0"); });
        m_guard.update(500);
        run([this] { m_worker->clearEcu(0x6A8); });     // auto se kreće
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(motor.log().isEmpty());

        m_speed = 0;
        m_guard.update(0);
        m_speedTimer.start(100);
        run([this] { m_worker->clearEcu(0x6A8); });
        QTRY_COMPARE_WITH_TIMEOUT(cleared.size(), 1, 5000);
        QVERIFY(!cleared[0][1].toString().isEmpty());
        QCOMPARE(motor.count("14ff00"), 0);             // bez zapisa se ne briše
    }

    void detectsPairs()
    {
        // vcan1 = CAN IS s prometom, vcan0 = tihi par na kojem je BSI.
        std::atomic_bool quit{false};
        std::unique_ptr<QThread> traffic(QThread::create([&] {
            const int fd = ::socket(PF_CAN, SOCK_RAW, CAN_RAW);
            sockaddr_can a{};
            a.can_family = AF_CAN;
            a.can_ifindex = int(if_nametoindex("vcan1"));
            if (::bind(fd, reinterpret_cast<sockaddr *>(&a), sizeof a) == 0) {
                can_frame f{};
                f.can_id = 0x208;
                f.can_dlc = 8;
                while (!quit && ::write(fd, &f, sizeof f) == ssize_t(sizeof f))
                    QThread::msleep(10);
            }
            ::close(fd);
        }));
        traffic->start();
        Detector d;
        QSignalSpy found(&d, &Detector::detected);
        {
            FakeEcu ecu(0x752, 0x652, bsi);
            FakeEcu wrong(0x752, 0x652, bsi, "vcan1");
            d.detect({"vcan0", "vcan1"}, true, true);
            QCOMPARE(found.last()[0].toString(), "vcan1");
            QCOMPARE(found.last()[1].toString(), "vcan0");
            QVERIFY(found.last()[2].toString().isEmpty());
            QCOMPARE(ecu.count("1081"), 1);
            QVERIFY(wrong.log().isEmpty());   // na mrežu s prometom ništa se ne šalje
        }
        quit = true;
        traffic->wait();
        d.detect({"vcan1"}, true, true);      // tišina i bez BSI-a: ne tvrdi ništa
        QVERIFY(found.last()[0].toString().isEmpty() && found.last()[1].toString().isEmpty());
        QVERIFY(!found.last()[2].toString().isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestVcan)
#include "tst_vcan.moc"
