#include "broadcastlistener.h"
#include "carfile.h"
#include "decoder.h"
#include "faulthistory.h"
#include "kwplink.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QTest>

static QByteArray hx(const char *s) { return QByteArray::fromHex(s); }

static QJsonObject json(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}

class TestCore : public QObject
{
    Q_OBJECT
    Decoder m_dec{DATA_DIR};

private slots:
    // Isti izlaz kao referentni reader.py, redak po redak.
    void bsiMatchesReference()
    {
        QFile ref(FIXTURES "/ocekivano_bsi_params.txt");
        if (!ref.open(QIODevice::ReadOnly))
            QFAIL("Nema tests/fixtures/ocekivano_bsi_params.txt");
        const QString text = QString::fromUtf8(ref.readAll());
        const auto expected = text.left(text.indexOf("--- tablica")).split('\n', Qt::SkipEmptyParts);

        Decoder::RawMap map;
        const auto rawMap = json(FIXTURES "/bsi_map.json");
        for (auto it = rawMap.begin(); it != rawMap.end(); ++it)
            for (const auto &b : it.value().toArray())
                map[it.key()] << QByteArray::fromHex(b.toString().toLatin1());
        m_dec.setLayout(map);

        const auto sim = json(FIXTURES "/bsi_sim.json");
        QStringList got;
        for (const auto &z : m_dec.bsiZones('b', 'd')) {
            const auto r = QByteArray::fromHex(sim["21" + z].toString().toLatin1());
            if (r.isEmpty() || quint8(r[0]) != 0x61)
                continue;
            got << "--- 21" + z.toUpper();
            for (const auto &v : m_dec.decodeBsi(z, r.mid(2)))
                got << (v.key.endsWith("/raw") ? "  raspored nepoznat, sirovo: " + v.text.toLower()
                                               : QString("  %1 = %2 %3").arg(v.name, v.text, v.unit).trimmed().prepend("  "));
        }
        QCOMPARE(got.size(), expected.size());
        for (int i = 0; i < got.size(); ++i)
            QCOMPARE(got[i], expected[i]);
    }

    void ecuZones()
    {
        int layouts = 0;
        for (const auto &t : m_dec.targets()) {
            for (const auto &m : m_dec.models(t.req)) {
                for (const auto &zone : m.zones) {
                    for (const auto &l : zone) {
                        ++layouts;
                        for (const auto &p : l.params)
                            QVERIFY2(p.end <= l.length * 8 && p.start < p.end, qPrintable(t.name + ' ' + p.name));
                    }
                }
            }
        }
        QVERIFY(layouts > 100);

        // Klima D2_V1: vrijedi raspored za 407 (18 bajtova), ne onaj drugih auta (17).
        auto plan = m_dec.planZones(0x76D, {{hx("2180"), hx("6180961111222200009664953580")}});
        QVERIFY(plan.exact);
        QCOMPARE(plan.zones["c0"].size(), 1);
        QCOMPARE(plan.zones["c0"][0].length, 18);

        // Motor iz ovog auta je na popisu, ABS nije: tada odlučuje duljina, inače ostaje sirovo.
        plan = m_dec.planZones(0x6A8, {{hx("21fe"), hx("61fe") + QByteArray(21, 0) + hx("672056")}});
        QVERIFY(plan.exact);
        plan = m_dec.planZones(0x6AD, {{hx("21fe"), hx("61fe") + QByteArray(21, 0) + hx("645657")}});
        QVERIFY(!plan.exact);
        QCOMPARE(plan.software, "645657");
        const auto v = Decoder::decodeZone(0x6AD, plan, "c0", hx("000100020003000400") + hx("7b0000000000"));
        QCOMPARE(v[0].text, "0.01");
        QCOMPARE(v[5].text, "12.3");
        const auto raw = Decoder::decodeZone(0x6AD, plan, "c0", hx("0102"));
        QCOMPARE(raw.size(), 1);
        QCOMPARE(raw[0].text, "01 02");
    }

    void unknownLayoutStaysRaw()
    {
        Decoder d(DATA_DIR);
        const auto v = d.decodeBsi("c9", hx("0102"));
        QCOMPARE(v.size(), 1);
        QCOMPARE(v[0].text, "01 02");
    }

    void broadcast_data()
    {
        QTest::addColumn<QString>("key");
        QTest::addColumn<QByteArray>("frame");
        QTest::addColumn<QString>("text");
        QTest::newRow("okretaji") << "IS/208/1.7-2.0" << hx("1A40000C0C00FF32") << "840";
        QTest::newRow("okretaji nevažeće") << "IS/208/1.7-2.0" << hx("FFFF000C0C00FF32") << "nema podatka";
        QTest::newRow("rashladna") << "IS/488/1.7-1.0" << hx("42007E001EFFFFFF") << "26";
        QTest::newRow("bočno, negativno") << "IS/3cd/1.7-2.0" << hx("FFFB0000002260FE") << "-0.25";
        QTest::newRow("prekratak okvir") << "IS/50d/6.7-6.0" << hx("0000") << "nema podatka";
    }
    void broadcast()
    {
        QFETCH(QString, key);
        QFETCH(QByteArray, frame);
        QFETCH(QString, text);
        for (const auto &b : m_dec.broadcast())
            if (b.key == key) {
                const auto v = Decoder::decodeFrame(b, frame);
                QCOMPARE(v.text.toDouble(), text.toDouble());
                if (text == Decoder::NoData)
                    QCOMPARE(v.text, text);
                return;
            }
        QFAIL("nepoznat ključ");
    }

    void broadcastKeysAreUnique()
    {
        QSet<QString> keys;
        QVERIFY(m_dec.extraSignals().size() > 800);
        for (const auto &b : m_dec.broadcast() + m_dec.extraSignals()) {
            QVERIFY2(!keys.contains(b.key), qPrintable(b.key));
            keys << b.key;
        }
    }

    void everySignalBelongsToAnEcu()
    {
        for (const auto &b : m_dec.broadcast() + m_dec.extraSignals()) {
            const auto t = m_dec.target(m_dec.ecuOf(b.group));
            QVERIFY2(t.powertrain || t.req == 0x752, qPrintable(b.key));
        }
        QCOMPARE(m_dec.ecuOf("IS/MOTOR"), 0x6A8u);
        QCOMPARE(m_dec.ecuOf("CAN/208"), 0x6A8u);
        QCOMPARE(m_dec.ecuOf("CAN/305"), 0x6ADu);
        QCOMPARE(m_dec.ecuOf("CAN/2f9"), 0x6ADu);   // senzor bez vlastitog računala
        QCOMPARE(m_dec.ecuOf("CAN/495"), 0x6B5u);
        QCOMPARE(m_dec.ecuOf("CAN/412"), 0x752u);
        QCOMPARE(m_dec.ecuOf("BSI/c9"), 0x752u);
        QCOMPARE(m_dec.ecuOf(Decoder::ecuGroup(0x76D)), 0x76Du);
    }

    void faults()
    {
        const auto p = m_dec.decodeFaults(0x6A8, hx("5702008701c12324"));
        QCOMPARE(p.size(), 2);
        QCOMPARE(p[0].code, "P0087");
        QCOMPARE(p[0].text, "Fuel pressure regulator control");
        QCOMPARE(p[0].status, "01");
        QCOMPARE(p[1].code, "U0123");
        // BSI: 2 bajta po grešci, bez prevođenja
        const auto b = m_dec.decodeFaults(0x752, hx("5702a4bff5ff"));
        QCOMPARE(b.size(), 2);
        QCOMPARE(b[0].raw, "A4 BF");
        QVERIFY(b[0].code.isEmpty());
        QVERIFY(m_dec.decodeFaults(0x6A8, hx("5700")).isEmpty());
        // UDS: kod + vrsta kvara + status
        const auto u = m_dec.decodeFaults(0x744, hx("5902ffd7000009"));
        QCOMPARE(u.size(), 1);
        QCOMPARE(u[0].code, "U1700-00");
        QCOMPARE(u[0].text, "Communication fault with the built-in Systems Interface");
        QCOMPARE(u[0].status, "09");
        QVERIFY(m_dec.decodeFaults(0x744, hx("5902ff")).isEmpty());
        // Duljina se ne poklapa: ne izmišljaj kodove
        QVERIFY(m_dec.decodeFaults(0x6A8, hx("570200870100"))[0].code.isEmpty());
    }

    void faultHistory()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("p407/greske.jsonl");
        EcuReport r{0x6A8, "Motor", true, true, "9663548180", {{"P0087", "00 87", "01", "a"}}, "57", {}};
        {
            FaultHistory h(path);
            const auto first = h.add(r, {{"napon", "12.1 V"}});
            QVERIFY(!first["items"].toList()[0].toMap()["isNew"].toBool());   // nema s čim usporediti
        }
        FaultHistory h(path);   // preživi ponovno pokretanje
        QCOMPARE(h.latest().size(), 1);
        r.error = "nema odgovora";
        r.faults.clear();
        h.add(r, {});
        r.error.clear();        // neuspjelo čitanje nije "nestala greška"
        r.faults = {{"P0088", "00 88", "01", "b"}};
        const auto e = h.add(r, {});
        QVERIFY(e["items"].toList()[0].toMap()["isNew"].toBool());
        QCOMPARE(e["gone"].toList()[0].toMap()["code"].toString(), "P0087");
        QVERIFY(h.error().isEmpty());
    }

    void carFile()
    {
        const QString vin = "VF36D000000000001", other = "VF36D000000000002";
        QCOMPARE(CarFile::cleanVin(" vf36d000000000001 "), vin);
        QVERIFY(CarFile::cleanVin("../../etc/passwd").isEmpty());
        QVERIFY(CarFile::cleanVin("VF36D00000000000O").isEmpty());

        QTemporaryDir dir;
        auto ecu = [](quint32 req, const char *pins, const char *part) {
            return QVariantMap{{"req", req}, {"resp", req - 0x20}, {"ecu", "x"}, {"pins", pins}, {"part", part}};
        };
        {
            CarFile c(dir.path());      // skeniranje prije nego se VIN zna
            c.replacePair("6/14", {{0x6A8, ecu(0x6A8, "6/14", "stari")}, {0x6AD, ecu(0x6AD, "6/14", "")}});
            QVERIFY(c.saved().isEmpty());
            QVERIFY(c.open(vin));
            QCOMPARE(c.saved(), QStringList{vin});
            c.replacePair("3/8", {{0x752, ecu(0x752, "3/8", "bsi")}});
        }
        {
            CarFile c(dir.path());      // novo skeniranje bez VIN-a pregazi samo svoj par
            c.replacePair("6/14", {{0x6A8, ecu(0x6A8, "6/14", "novi")}});
            QVERIFY(c.open(vin));
            QCOMPARE(c.ecus().keys(), (QList<quint32>{0x6A8, 0x752}));
            QVERIFY(c.open(other));     // poznat auto -> drugi auto: ništa se ne prenosi
            QVERIFY(c.ecus().isEmpty());
        }
        CarFile c(dir.path());
        QVERIFY(c.open(vin));
        QCOMPARE(c.ecus()[0x6A8], ecu(0x6A8, "6/14", "novi"));

        QFile bad(dir.filePath(other + ".json"));
        QVERIFY(bad.open(QIODevice::WriteOnly) && bad.write("{") == 1);
        bad.close();
        QVERIFY(!c.open(other));        // oštećena datoteka se ne pregazi
        QVERIFY(!c.error().isEmpty());
        QCOMPARE(c.vin(), vin);
        QCOMPARE(QFileInfo(bad.fileName()).size(), 1);
    }

    void onlyReadingIsAllowed()
    {
        for (const char *ok : {"10c0", "1081", "81", "82", "3e", "2180", "21c201", "17ff00", "35b000000111", "1003", "1001", "22f080", "190209"})
            QVERIFY2(KwpLink::isReadOnly(hx(ok)), ok);
        for (const char *bad : {"", "3b9001", "2ef19000", "2701", "3101", "30c50101ff", "14ff00", "1101",
                                "340000", "3601", "1085", "1002", "22f190", "1902ff", "2e", "21c202", "35b000000100", "17ff0000"})
            QVERIFY2(!KwpLink::isReadOnly(hx(bad)), bad);
    }

    void lateRepliesAreRejected()
    {
        QVERIFY(KwpLink::matches(hx("21c9"), hx("61c900")));
        QVERIFY(!KwpLink::matches(hx("21c9"), hx("61c800")));
        QVERIFY(KwpLink::matches(hx("35c000000211"), hx("75c08000000201aabbcc")));
        QVERIFY(!KwpLink::matches(hx("35c000000211"), hx("75c08000000101aabbcc")));
        QVERIFY(!KwpLink::matches(hx("35c000000211"), hx("75b08000000201aabbcc")));
    }

    void speedGuard()
    {
        SpeedGuard g;
        QVERIFY(!g.stationary());     // nepoznata brzina = ne smije
        g.update(0);
        QVERIFY(g.stationary());
        g.update(1);
        QVERIFY(!g.stationary());
        g.update(0xFFFF);
        QVERIFY(!g.stationary() && !g.known());
        g.update(0);
        QTest::qWait(1600);
        QVERIFY(!g.stationary());     // zastarjela brzina = ne smije
    }
};

QTEST_GUILESS_MAIN(TestCore)
#include "tst_core.moc"
