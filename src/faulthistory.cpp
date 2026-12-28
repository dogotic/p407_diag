#include "faulthistory.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>

static QString idOf(const QVariantMap &fault)
{
    const QString code = fault["code"].toString();
    return code.isEmpty() ? fault["raw"].toString() : code;
}

FaultHistory::FaultHistory(const QString &path) : m_path(path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return;
    while (!f.atEnd()) {
        const auto e = QJsonDocument::fromJson(f.readLine()).object().toVariantMap();
        if (const quint32 req = e["req"].toUInt())   // preskoči oštećen redak
            m_last[req] = e;
    }
}

QVariantMap FaultHistory::add(const EcuReport &r, const QVariantMap &context)
{
    QVariantMap e{{"req", r.req}, {"ecu", r.name}, {"pins", r.powertrain ? "6/14" : "3/8"},
                  {"part", r.part}, {"raw", r.raw}, {"error", r.error}, {"context", context},
                  {"time", QDateTime::currentDateTime().toString(Qt::ISODate)}};
    const auto before = m_last.value(r.req);
    if (r.part.isEmpty())
        e["part"] = before["part"];
    if (!r.error.isEmpty())
        return e;   // neuspjelo čitanje ne ulazi u povijest

    QStringList now, old;
    for (const auto &f : before["items"].toList())
        old << idOf(f.toMap());
    QVariantList items, gone;
    for (const auto &f : r.faults) {
        QVariantMap m{{"code", f.code}, {"raw", f.raw}, {"status", f.status}, {"text", f.text}};
        now << idOf(m);
        m["isNew"] = !before.isEmpty() && !old.contains(idOf(m));
        items << m;
    }
    for (const auto &f : before["items"].toList())
        if (!now.contains(idOf(f.toMap())))
            gone << f;
    e["items"] = items;
    e["gone"] = gone;
    e["previous"] = before["time"];
    m_last[r.req] = e;

    QFile f(m_path);
    if (QDir().mkpath(QFileInfo(m_path).absolutePath()) && f.open(QIODevice::Append)
        && f.write(QJsonDocument(QJsonObject::fromVariantMap(e)).toJson(QJsonDocument::Compact) + '\n') > 0)
        m_error.clear();
    else
        m_error = "Povijest grešaka nije spremljena: " + f.errorString();
    return e;
}

QVariantList FaultHistory::latest() const
{
    QVariantList out;
    for (const auto &e : m_last)
        out << e;
    return out;
}
