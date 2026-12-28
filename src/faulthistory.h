#pragma once
#include "decoder.h"

#include <QVariantMap>

// Zadnje uspješno čitanje svakog računala i dnevnik svih čitanja (JSON, redak po čitanju).
class FaultHistory
{
public:
    explicit FaultHistory(const QString &path);

    // Usporedi s prošlim čitanjem, zapiši i vrati zapis za prikaz.
    QVariantMap add(const EcuReport &r, const QVariantMap &context);
    QVariantList latest() const;
    const QString &error() const { return m_error; }

private:
    QString m_path, m_error;
    QMap<quint32, QVariantMap> m_last;
};
