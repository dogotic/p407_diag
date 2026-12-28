#include "caninterfaces.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>

QVariantList canInterfaces()
{
    QProcess ip;
    ip.start("ip", {"-details", "-json", "link", "show"});
    if (!ip.waitForFinished(1000))
        return {};
    QVariantList out;
    const auto links = QJsonDocument::fromJson(ip.readAllStandardOutput()).array();
    for (const auto &l : links) {
        const auto o = l.toObject();
        if (o["link_type"].toString() != "can")
            continue;
        const auto data = o["linkinfo"].toObject()["info_data"].toObject();
        out << QVariantMap{
            {"name", o["ifname"].toString()},
            {"up", o["flags"].toArray().contains("UP")},
            {"state", data["state"].toString()},
        };
    }
    return out;
}
