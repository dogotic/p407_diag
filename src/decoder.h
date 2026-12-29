#pragma once
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QMetaType>
#include <QString>
#include <optional>

// Jedna dekodirana vrijednost, spremna za prikaz.
struct Value {
    QString key;     // jedinstven i stabilan, npr. "BSI/c9/30"
    QString group;   // "BSI/c9", "IS/MOTOR", ...
    QString name;    // izvorni naziv
    QString text;    // vrijednost bez jedinice
    QString unit;
    double number = 0;
    bool numeric = false;  // mjerenje (može na graf), a ne stanje
    QString raw;           // sirova vrijednost, hex
    QString detail;        // opis za oblačić
};
Q_DECLARE_METATYPE(Value)

struct Fault {
    QString code;    // prazno ako se ne smije prevoditi
    QString raw;
    QString status;
    QString text;
};
Q_DECLARE_METATYPE(Fault)

struct ParamDef {
    QString name, type, unit, detail;
    double factor = 1, offset = 0;
    QHash<quint64, QString> values;
    std::optional<quint64> invalid;
    int length = 0;          // bitova, samo za promjenjivi položaj
    int start = 0, end = 0;  // bitovi od početka, samo za fiksni položaj

    static ParamDef fromJson(const QJsonObject &o);
};

struct BroadcastDef {
    quint32 id;
    QString key, group;
    ParamDef def;
};

struct EcuDef {
    QString title, key;
    quint32 req, resp;
    QByteArray ident;   // kraj zone 21FE za koju raspored vrijedi
    QMap<QString, QList<ParamDef>> zones;
};

// Računalo koje se može naći u ovom modelu auta.
struct ScanTarget {
    QString name;
    quint32 req = 0, resp = 0;
    bool powertrain = false;        // CAN IS (6/14), inače dijagnostički CAN (3/8)
    QList<QByteArray> sessions;     // zahtjevi za sesiju, redom kojim se probaju
};

// Raspored jedne zone (servis 21) kod dijela inačica softvera.
struct ZoneLayout {
    int length = 0;                 // bajtova podataka, 0 = nepoznato
    bool thisCar = false;           // viđen na nekom 407
    QList<ParamDef> params;
};

// Žive zone jednog modela računala; raspored ovisi o broju softvera.
struct EcuModel {
    QString name;
    QByteArray identRequest;        // zona u kojoj je broj softvera
    int identAt = 0, identSize = 0; // položaj u podacima zone
    QMap<QString, QList<ZoneLayout>> zones;
    QList<QMap<QString, int>> sets; // zona -> indeks rasporeda
    QHash<QString, int> parts;      // broj softvera -> skup
};

// Što čitati s konkretnog računala. exact = softver je na popisu; inače se raspored
// bira po duljini odgovora i vrijednosti su nepotvrđene.
struct ZonePlan {
    bool exact = false;
    QString software;
    QMap<QString, QList<ZoneLayout>> zones;
};

// Rezultat čitanja jednog računala.
struct EcuReport {
    quint32 req = 0;
    QString name;
    bool powertrain = false;
    bool answered = false;
    QString part;                   // broj dijela
    QList<Fault> faults;
    QString raw, error;             // error prazan = greške su pročitane
};
Q_DECLARE_METATYPE(EcuReport)

class Decoder
{
public:
    static constexpr const char *NoData = "nema podatka";

    // Baca std::runtime_error ako se datoteka ne može pročitati.
    explicit Decoder(const QString &dataDir);

    // Tablica rasporeda iz servisa 35: root -> blokovi odgovora.
    using RawMap = QMap<QString, QList<QByteArray>>;
    void setLayout(const RawMap &raw);

    QStringList bsiZones(char first, char last) const;
    QList<Value> decodeBsi(const QString &zone, const QByteArray &data) const;
    static QList<Value> decodeEcu(const EcuDef &ecu, const QString &zone, const QByteArray &data);
    static Value decodeFrame(const BroadcastDef &b, const QByteArray &data);

    const QList<EcuModel> &models(quint32 req) const;
    // idents: zahtjev za identifikaciju -> cijeli odgovor.
    ZonePlan planZones(quint32 req, const QMap<QByteArray, QByteArray> &idents) const;
    // data = podaci zone, bez "61 xx". Bez odgovarajućeg rasporeda vraća sirovi zapis.
    static QList<Value> decodeZone(quint32 req, const ZonePlan &plan, const QString &zone, const QByteArray &data);
    // Računalo kojem grupa pripada; i promet s CAN IS pripada računalu koje ga šalje.
    quint32 ecuOf(const QString &group) const;
    static QString ecuGroup(quint32 req) { return "ECU/" + QString::number(req, 16).toUpper(); }

    // raw = cijeli odgovor, "57 ..." (KWP) ili "59 02 ..." (UDS). Za BSI samo sirovo.
    QList<Fault> decodeFaults(quint32 req, const QByteArray &raw) const;

    const QList<BroadcastDef> &broadcast() const { return m_broadcast; }
    const QList<BroadcastDef> &extraSignals() const { return m_extra; }   // ostatak CAN IS
    const QHash<QString, QString> &frameNames() const { return m_frameNames; }
    const QList<EcuDef> &ecus() const { return m_ecus; }
    const QList<ScanTarget> &targets() const { return m_targets; }
    ScanTarget target(quint32 req) const;

private:
    QMap<QString, QList<ParamDef>> m_fixed;
    QMap<QString, QMap<int, ParamDef>> m_mapped;
    QHash<QString, QList<QList<int>>> m_layout;
    QList<BroadcastDef> m_broadcast, m_extra;
    QHash<QString, QString> m_frameNames;
    QHash<QString, quint32> m_groupEcu;     // samo grupe iz prometa i DIAG/
    QList<ScanTarget> m_targets;
    QList<EcuDef> m_ecus;
    QHash<quint32, QList<EcuModel>> m_models;
    QJsonObject m_faultNames;
};
