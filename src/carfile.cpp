#include "carfile.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>

QString CarFile::cleanVin(const QString &text)
{
    static const QRegularExpression re("^[A-HJ-NPR-Z0-9]{17}$");
    const QString v = text.trimmed().toUpper();
    return re.match(v).hasMatch() ? v : QString();
}

QStringList CarFile::saved() const
{
    QStringList out;
    for (const auto &f : QDir(m_dir).entryList({"*.json"}, QDir::Files, QDir::Time))
        if (const QString v = cleanVin(f.chopped(5)); !v.isEmpty())
            out << v;
    return out;
}

void CarFile::erasePair(Ecus &ecus, const QString &pins)
{
    ecus.removeIf([&](auto it) { return it.value()["pins"].toString() == pins; });
}

bool CarFile::open(const QString &vin)
{
    m_error.clear();
    if (vin == m_vin)
        return true;
    Ecus loaded;
    QFile f(m_dir + '/' + vin + ".json");
    if (f.exists()) {
        const auto doc = f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()) : QJsonDocument();
        if (!doc.isObject() || !doc.object()["ecus"].isArray()) {
            m_error = "Datoteka je oštećena, makni je ili popravi: " + f.fileName();
            return false;
        }
        for (const auto &v : doc.object()["ecus"].toArray()) {
            const auto e = v.toObject().toVariantMap();
            if (const quint32 req = e["req"].toString().toUInt(nullptr, 16)) {
                auto m = e;
                m["req"] = req;
                m["resp"] = e["resp"].toString().toUInt(nullptr, 16);
                loaded[req] = m;
            }
        }
    }
    const bool merge = m_vin.isEmpty() && !m_ecus.isEmpty();
    if (merge) {
        for (const auto &pins : m_scanned)
            erasePair(loaded, pins);
        loaded.insert(m_ecus);
    }
    m_vin = vin;
    m_ecus = loaded;
    m_scanned.clear();
    if (merge)
        save();
    return true;
}

void CarFile::replacePair(const QString &pins, const Ecus &ecus)
{
    erasePair(m_ecus, pins);
    m_ecus.insert(ecus);
    if (m_vin.isEmpty())
        m_scanned << pins;
    save();
}

void CarFile::put(const QVariantMap &ecu)
{
    const quint32 req = ecu["req"].toUInt();
    if (m_ecus.value(req) == ecu)
        return;
    m_ecus[req] = ecu;
    save();
}

void CarFile::save()
{
    if (m_vin.isEmpty())
        return;
    QJsonArray ecus;
    for (const auto &e : m_ecus) {
        auto m = e;     // adrese heksadecimalno, kako se inače i pišu
        for (const char *k : {"req", "resp"})
            m[k] = QString::number(e[k].toUInt(), 16).toUpper();
        ecus << QJsonObject::fromVariantMap(m);
    }
    QDir().mkpath(m_dir);
    QSaveFile f(path());
    const QJsonObject o{{"vin", m_vin}, {"updated", QDateTime::currentDateTime().toString(Qt::ISODate)}, {"ecus", ecus}};
    if (f.open(QIODevice::WriteOnly) && f.write(QJsonDocument(o).toJson()) > 0 && f.commit())
        m_error.clear();
    else
        m_error = "Popis računala nije spremljen: " + f.errorString();
}
