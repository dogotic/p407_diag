#pragma once
#include <QMap>
#include <QSet>
#include <QStringList>
#include <QVariantMap>

// Računala nađena skeniranjem jednog auta, u datoteci <VIN>.json, da se ne skenira pri svakom spajanju.
// Dok VIN nije poznat, popis postoji samo u memoriji i sprema se čim se VIN sazna.
class CarFile
{
public:
    using Ecus = QMap<quint32, QVariantMap>;    // adresa zahtjeva -> {req, resp, ecu, pins, part}

    explicit CarFile(const QString &dir) : m_dir(dir) { }

    static QString cleanVin(const QString &text);   // prazno ako nije ispravan VIN
    QStringList saved() const;                      // VIN-ovi sa spremljenim podacima
    QString path(const QString &suffix = ".json") const { return m_dir + '/' + m_vin + suffix; }

    // Prijeđi na auto s tim VIN-om. Ono što je skenirano prije nego se VIN znao ima prednost
    // pred datotekom. false = datoteka je oštećena; ostaje dosadašnje stanje.
    bool open(const QString &vin);
    void replacePair(const QString &pins, const Ecus &ecus);    // završeno skeniranje para
    void put(const QVariantMap &ecu);                           // jedno računalo

    const QString &vin() const { return m_vin; }
    const Ecus &ecus() const { return m_ecus; }
    const QString &error() const { return m_error; }

private:
    void save();
    static void erasePair(Ecus &ecus, const QString &pins);

    QString m_dir, m_vin, m_error;
    Ecus m_ecus;
    QSet<QString> m_scanned;    // parovi skenirani dok VIN nije bio poznat
};
