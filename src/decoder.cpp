#include "decoder.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <cmath>
#include <stdexcept>

namespace {

QJsonObject loadJson(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        throw std::runtime_error(("Ne mogu otvoriti " + path).toStdString());
    const auto doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject())
        throw std::runtime_error(("Neispravan JSON: " + path).toStdString());
    return doc.object();
}

quint64 bitsAt(const QByteArray &d, int start, int end)
{
    quint64 v = 0;
    for (int i = start; i < end; ++i)
        v = v << 1 | (quint8(d[i / 8]) >> (7 - i % 8) & 1);
    return v;
}

quint64 allOnes(int bits) { return bits >= 64 ? ~0ULL : (1ULL << bits) - 1; }

QString hex(quint64 v) { return "0x" + QString::number(v, 16).toUpper(); }

// width = stvarna širina polja, decimals < 0 = koliko treba (najviše 3)
Value makeValue(const ParamDef &p, quint64 v, int width, int decimals)
{
    Value out;
    out.name = p.name;
    out.detail = p.detail;
    out.raw = hex(v);
    if ((p.invalid && v == *p.invalid)
        || (p.length >= 8 && p.type == "uint" && v == allOnes(p.length))) {
        out.text = Decoder::NoData;
        return out;
    }
    if (const auto it = p.values.constFind(v); it != p.values.cend()) {
        out.text = *it;
        return out;
    }
    if (p.type != "uint" && p.type != "sint") {
        out.text = hex(v);
        return out;
    }
    double n = double(v);
    if (p.type == "sint" && width < 64 && v >> (width - 1))
        n -= double(1ULL << width);
    n = n * p.factor + p.offset;
    if (decimals < 0) {
        n = std::round(n * 1000) / 1000;
        out.text = QString::number(n, 'g', 10);
    } else {
        out.text = QString::number(n, 'f', decimals);
    }
    out.number = n;
    out.numeric = p.values.isEmpty();
    out.unit = p.unit;
    return out;
}

// Polje na fiksnom položaju iz tablica u live_params.json.
Value liveValue(const ParamDef &p, const QByteArray &data)
{
    if (p.end > data.size() * 8) {
        Value v;
        v.name = p.name;
        v.text = Decoder::NoData;
        return v;
    }
    const int decimals = p.factor >= 1 || p.unit == "rpm" ? 0 : p.factor >= .1 ? 1 : 2;
    return makeValue(p, bitsAt(data, p.start, p.end), p.end - p.start, decimals);
}

} // namespace

ParamDef ParamDef::fromJson(const QJsonObject &o)
{
    ParamDef p;
    p.name = o["n"].toString();
    p.detail = o["d"].toString();
    p.type = o["t"].toString();
    p.unit = o["u"].toString();
    p.factor = o["f"].toDouble(1);
    p.offset = o["o"].toDouble(0);
    p.length = o["l"].toInt();
    if (o.contains("x"))
        p.invalid = quint64(o["x"].toInteger());
    const auto values = o["v"].toObject();
    for (auto it = values.begin(); it != values.end(); ++it)
        p.values.insert(it.key().toULongLong(), it.value().toString());
    if (o.contains("b")) {
        static const QRegularExpression re(R"(^(\d+)\.(\d)-(\d+)\.(\d)$)");
        const auto m = re.match(o["b"].toString());
        if (!m.hasMatch())
            throw std::runtime_error(("Neispravan položaj: " + o["b"].toString()).toStdString());
        p.start = (m.captured(1).toInt() - 1) * 8 + 7 - m.captured(2).toInt();
        p.end = m.captured(3).toInt() * 8 - m.captured(4).toInt();
    }
    return p;
}

Decoder::Decoder(const QString &dataDir)
{
    const auto bsi = loadJson(dataDir + "/bsi_params.json");
    const auto fixed = bsi["fixed"].toObject();
    for (auto z = fixed.begin(); z != fixed.end(); ++z)
        for (const auto &p : z.value().toArray())
            m_fixed[z.key()] << ParamDef::fromJson(p.toObject());
    const auto mapped = bsi["mapped"].toObject();
    for (auto z = mapped.begin(); z != mapped.end(); ++z) {
        const auto params = z.value().toObject();
        for (auto p = params.begin(); p != params.end(); ++p)
            m_mapped[z.key()].insert(p.key().toInt(), ParamDef::fromJson(p.value().toObject()));
    }

    const auto live = loadJson(dataDir + "/live_params.json");
    for (const auto &gv : live["broadcast"].toArray()) {
        const auto g = gv.toObject();
        const QString group = "IS/" + g["group"].toString();
        m_groupEcu[group] = group == "IS/MOTOR" ? 0x6A8 : group == "IS/ABS/ESP" ? 0x6AD : 0x752;
        for (const auto &p : g["params"].toArray()) {
            const auto o = p.toObject();
            const quint32 id = o["id"].toInt();
            m_broadcast << BroadcastDef{id, QString("IS/%1/%2").arg(id, 3, 16, QChar('0')).arg(o["b"].toString()),
                                        group, ParamDef::fromJson(o)};
        }
    }
    for (const auto &ev : live["diag"].toArray()) {
        const auto e = ev.toObject();
        EcuDef ecu;
        ecu.title = e["title"].toString();
        ecu.key = ecu.title.section(' ', 0, 0);
        ecu.req = e["req"].toInt();
        ecu.resp = e["resp"].toInt();
        ecu.ident = QByteArray::fromHex(e["ident"].toString().toLatin1());
        const auto zones = e["zones"].toObject();
        for (auto z = zones.begin(); z != zones.end(); ++z)
            for (const auto &p : z.value().toArray())
                ecu.zones[z.key()] << ParamDef::fromJson(p.toObject());
        m_groupEcu["DIAG/" + ecu.key] = ecu.req;
        m_ecus << ecu;
    }
    m_faultNames = loadJson(dataDir + "/dtc_names.json");

    QSet<QString> known;
    for (const auto &b : m_broadcast)
        known << b.key;
    for (const auto &fv : loadJson(dataDir + "/can_is.json")["frames"].toArray()) {
        const auto f = fv.toObject();
        const quint32 id = f["id"].toInt();
        const QString hexId = QString("%1").arg(id, 3, 16, QChar('0'));
        const QString group = "CAN/" + hexId;
        m_groupEcu[group] = quint32(f["ecu"].toInt());
        m_frameNames[group] = hexId.toUpper() + " " + f["name"].toString();
        for (const auto &pv : f["params"].toArray()) {
            const auto o = pv.toObject();
            if (!known.contains("IS/" + hexId + "/" + o["b"].toString()))
                m_extra << BroadcastDef{id, group + "/" + o["b"].toString(), group, ParamDef::fromJson(o)};
        }
    }
    for (const auto &ev : loadJson(dataDir + "/ecus.json")["ecus"].toArray()) {
        const auto e = ev.toObject();
        ScanTarget t{e["name"].toString(), quint32(e["req"].toInt()), quint32(e["resp"].toInt()),
                     e["powertrain"].toBool(), {}};
        for (const auto &s : e["sessions"].toArray())
            t.sessions << QByteArray::fromHex(s.toString().toLatin1());
        m_targets << t;
    }
    const auto zoneEcus = loadJson(dataDir + "/ecu_zones.json")["ecus"].toObject();
    for (auto e = zoneEcus.begin(); e != zoneEcus.end(); ++e) {
        for (const auto &mv : e.value().toArray()) {
            const auto o = mv.toObject();
            const auto ident = o["ident"].toArray();
            EcuModel m;
            m.name = o["model"].toString();
            m.identRequest = QByteArray::fromHex("21" + ident[0].toString().toLatin1());
            m.identAt = ident[1].toInt() - 1;
            m.identSize = ident[2].toInt();
            const auto zones = o["zones"].toObject();
            for (auto z = zones.begin(); z != zones.end(); ++z) {
                for (const auto &lv : z.value().toArray()) {
                    const auto l = lv.toObject();
                    ZoneLayout layout{l["len"].toInt(), l["d2"].toBool(), {}};
                    for (const auto &p : l["p"].toArray())
                        layout.params << ParamDef::fromJson(p.toObject());
                    m.zones[z.key()] << layout;
                }
            }
            for (const auto &sv : o["sets"].toArray()) {
                const auto s = sv.toObject();
                QMap<QString, int> set;
                for (auto z = s.begin(); z != s.end(); ++z)
                    set[z.key()] = z.value().toInt();
                m.sets << set;
            }
            const auto parts = o["parts"].toObject();
            for (auto p = parts.begin(); p != parts.end(); ++p)
                m.parts[p.key()] = p.value().toInt();
            m_models[e.key().toUInt(nullptr, 16)] << m;
        }
    }
}

const QList<EcuModel> &Decoder::models(quint32 req) const
{
    static const QList<EcuModel> none;
    const auto it = m_models.constFind(req);
    return it == m_models.cend() ? none : *it;
}

ZonePlan Decoder::planZones(quint32 req, const QMap<QByteArray, QByteArray> &idents) const
{
    ZonePlan plan;
    for (const auto &m : models(req)) {
        const QByteArray raw = idents.value(m.identRequest).mid(2 + m.identAt, m.identSize);
        if (raw.size() != m.identSize)
            continue;
        // 96 xxxxxx 80 ili samo xxxxxx, ovisno o računalu
        const QString full = QString::fromLatin1(raw.toHex());
        const auto set = m.parts.constFind(full.size() > 6 ? full.mid(2, 6) : full);
        if (plan.software.isEmpty())
            plan.software = full;
        if (set == m.parts.cend())
            continue;
        plan.exact = true;
        plan.software = full;
        const auto &zones = m.sets[*set];
        for (auto z = zones.begin(); z != zones.end(); ++z)
            plan.zones[z.key()] = {m.zones[z.key()][z.value()]};
        return plan;
    }
    for (const auto &m : models(req))
        for (auto z = m.zones.begin(); z != m.zones.end(); ++z)
            for (const auto &l : z.value())
                if (l.thisCar)
                    plan.zones[z.key()] << l;
    return plan;
}

QList<Value> Decoder::decodeZone(quint32 req, const ZonePlan &plan, const QString &zone, const QByteArray &data)
{
    const QString group = ecuGroup(req);
    QList<Value> out;
    for (const auto &l : plan.zones.value(zone)) {
        if (!plan.exact && l.length != data.size())
            continue;
        for (int i = 0; i < l.params.size(); ++i) {
            const auto &p = l.params[i];
            Value v;
            if (p.end <= data.size() * 8 && (p.type == "str" || p.type == "bcd" || p.type == "bytes")) {
                const QByteArray part = data.mid(p.start / 8, (p.end - p.start) / 8);
                v.name = p.name;
                v.raw = QString::fromLatin1(part.toHex(' ')).toUpper();
                v.text = p.type == "str" ? QString::fromLatin1(part).trimmed()
                       : p.type == "bcd" ? QString::fromLatin1(part.toHex()) : v.raw;
            } else {
                v = liveValue(p, data);
            }
            v.group = group;
            v.key = QString("%1/%2/%3").arg(group, zone).arg(i);
            v.detail = "Zona " + zone.toUpper() + (plan.exact ? "" : ", raspored nije potvrđen za ovaj softver");
            out << v;
        }
        return out;
    }
    Value v;
    v.group = group;
    v.key = group + '/' + zone + "/raw";
    v.name = "Zona " + zone.toUpper() + ", raspored nepoznat";
    v.text = v.raw = QString::fromLatin1(data.toHex(' ')).toUpper();
    return {v};
}

quint32 Decoder::ecuOf(const QString &group) const
{
    if (group.startsWith("BSI/"))
        return 0x752;
    if (group.startsWith("ECU/"))
        return group.mid(4).toUInt(nullptr, 16);
    return m_groupEcu.value(group);
}

ScanTarget Decoder::target(quint32 req) const
{
    for (const auto &t : m_targets)
        if (t.req == req)
            return t;
    return {};
}

void Decoder::setLayout(const RawMap &raw)
{
    // 75 <root> <80 | FF=zadnji> 00 00 <n> <duljina> <podaci> <2 bajta provjere>
    // Zapisi u podacima: <donji nibble zone> <parametri...>, razdvojeni s FF.
    m_layout.clear();
    for (auto it = raw.begin(); it != raw.end(); ++it) {
        QByteArray body;
        for (const auto &b : it.value())
            if (b.size() > 7 && quint8(b[0]) == 0x75)
                body += b.mid(7, quint8(b[6]));
        for (const auto &rec : body.split(char(0xFF))) {
            if (rec.isEmpty() || quint8(rec[0]) > 15)
                continue;
            QList<int> idx;
            for (int i = 1; i < rec.size(); ++i)
                idx << quint8(rec[i]);
            m_layout[it.key().left(1) + QString::number(quint8(rec[0]), 16)] << idx;
        }
    }
}

QStringList Decoder::bsiZones(char first, char last) const
{
    QStringList out;
    for (const auto &z : m_fixed.keys() + m_mapped.keys())
        if (z[0] >= QChar(first) && z[0] <= QChar(last))
            out << z;
    out.sort();
    return out;
}

QList<Value> Decoder::decodeBsi(const QString &zone, const QByteArray &data) const
{
    const QString group = "BSI/" + zone;
    QList<Value> out;
    auto add = [&](Value v, const QString &idx) {
        v.key = group + '/' + idx;
        v.group = group;
        out << v;
    };

    if (const auto fixed = m_fixed.constFind(zone); fixed != m_fixed.cend()) {
        for (int i = 0; i < fixed->size(); ++i) {
            const auto &p = fixed->at(i);
            if (p.end > data.size() * 8)
                continue;
            if (p.type == "str") {
                Value v;
                v.name = p.name;
                v.text = QString::fromLatin1(data.mid(p.start / 8, (p.end - p.start) / 8));
                add(v, QString::number(i));
            } else {
                add(makeValue(p, bitsAt(data, p.start, p.end), p.end - p.start, -1), QString::number(i));
            }
        }
        return out;
    }

    // Parametri redom: kraći od 8 bita od najnižeg bita prema gore, ostali od
    // početka bajta. Raspored vrijedi samo ako točno popuni zonu.
    const auto &defs = m_mapped.value(zone);
    QList<Value> best;
    for (const auto &idx : m_layout.value(zone)) {
        out.clear();
        int pos = 0, bit = 0;
        bool ok = true;
        for (int i : idx) {
            const auto p = defs.constFind(i);
            if (p == defs.cend()) {
                ok = false;
                break;
            }
            quint64 v = 0;
            if (p->length < 8) {
                if (bit + p->length > 8) {
                    ++pos;
                    bit = 0;
                }
                if (pos >= data.size()) {
                    ok = false;
                    break;
                }
                v = quint8(data[pos]) >> bit & allOnes(p->length);
                bit += p->length;
            } else {
                if (bit) {
                    ++pos;
                    bit = 0;
                }
                const int n = p->length / 8;
                if (pos + n > data.size()) {
                    ok = false;
                    break;
                }
                v = bitsAt(data, pos * 8, (pos + n) * 8);
                pos += n;
            }
            add(makeValue(*p, v, p->length, -1), QString::number(i));
        }
        if (ok && pos + (bit > 0) == data.size())
            best = out;
    }
    if (!best.isEmpty())
        return best;

    out.clear();
    Value v;
    v.name = "Raspored nepoznat, sirovi podaci";
    v.text = v.raw = QString::fromLatin1(data.toHex(' ')).toUpper();
    add(v, "raw");
    return out;
}

QList<Value> Decoder::decodeEcu(const EcuDef &ecu, const QString &zone, const QByteArray &data)
{
    QList<Value> out;
    const auto params = ecu.zones.value(zone);
    for (int i = 0; i < params.size(); ++i) {
        Value v = liveValue(params[i], data);
        v.group = "DIAG/" + ecu.key;
        v.key = QString("%1/%2/%3").arg(v.group, zone).arg(i);
        out << v;
    }
    return out;
}

Value Decoder::decodeFrame(const BroadcastDef &b, const QByteArray &data)
{
    Value v = liveValue(b.def, data);
    v.key = b.key;
    v.group = b.group;
    return v;
}

QList<Fault> Decoder::decodeFaults(quint32 req, const QByteArray &raw) const
{
    constexpr quint32 BsiReq = 0x752;   // 2 bajta po grešci, značenje nepoznato
    QList<Fault> out;
    if (raw.size() < 2)
        return out;
    auto toHex = [](const QByteArray &b) { return QString::fromLatin1(b.toHex(' ')).toUpper(); };
    const auto names = m_faultNames[QString::number(req, 16).toUpper()].toObject();
    auto fault = [&](const QByteArray &e) {
        const quint8 hi = e[0], lo = e[1];
        QString code = QString("%1%2%3%4").arg(QChar("PCBU"[hi >> 6])).arg(hi >> 4 & 3)
                           .arg(hi & 0xF, 1, 16).arg(lo, 2, 16, QChar('0')).toUpper();
        QString text = names[code].toString();
        if (e.size() == 4) {   // UDS: i vrsta kvara
            const QString full = code + '-' + toHex(e.mid(2, 1));
            text = names[full].toString(text);
            code = full;
        }
        return Fault{code, toHex(e.chopped(1)), toHex(e.last(1)), text.isEmpty() ? "Opis nije poznat" : text};
    };

    if (quint8(raw[0]) == 0x59) {
        const QByteArray data = raw.mid(3);
        if (data.size() % 4 == 0) {
            for (int i = 0; i < data.size(); i += 4)
                out << fault(data.mid(i, 4));
            return out;
        }
        return {Fault{{}, toHex(data), {}, "Nepoznat format, prikazano sirovo"}};
    }

    const int count = quint8(raw[1]);
    const QByteArray data = raw.mid(2);
    if (req != BsiReq && data.size() == count * 3) {
        for (int i = 0; i < data.size(); i += 3)
            out << fault(data.mid(i, 3));
        return out;
    }
    const int size = count && data.size() % count == 0 ? int(data.size() / count) : int(data.size());
    for (int i = 0; size && i < data.size(); i += size)
        out << Fault{{}, toHex(data.mid(i, size)), {}, "Značenje nije poznato, prikazano sirovo"};
    return out;
}
