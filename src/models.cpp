#include "models.h"

#include <QFile>
#include <QJsonDocument>
#include <algorithm>

Translation::Translation(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return;  // bez prijevoda ostaju izvorni nazivi
    const auto root = QJsonDocument::fromJson(f.readAll()).object();
    auto fill = [&](const char *section, QHash<QString, QString> &out) {
        const auto o = root[QLatin1String(section)].toObject();
        for (auto it = o.begin(); it != o.end(); ++it)
            out.insert(it.key(), it.value().toString());
    };
    fill("nazivi", m_names);
    fill("vrijednosti", m_values);
    fill("jedinice", m_units);
    fill("grupe", m_groups);
}

// ---- ParameterModel ----

ParameterModel::ParameterModel(const Translation *tr, const Decoder *decoder, QObject *parent)
    : QAbstractListModel(parent), m_tr(tr), m_decoder(decoder) { }

bool ParameterModel::groupBefore(const QString &a, const QString &b)
{
    auto rank = [](const QString &g) { return g.startsWith("IS/") ? 0 : g.startsWith("CAN/") ? 2 : 1; };
    return rank(a) != rank(b) ? rank(a) < rank(b) : a < b;
}

int ParameterModel::rowCount(const QModelIndex &parent) const { return parent.isValid() ? 0 : int(m_rows.size()); }

QVariant ParameterModel::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid))
        return {};
    const Row &r = m_rows[index.row()];
    switch (role) {
    case KeyRole: return r.v.key;
    case GroupRole: return r.v.group;
    case GroupNameRole: return r.groupName;
    case Qt::DisplayRole:
    case NameRole: return r.name;
    case OriginalNameRole: return r.v.name;
    case TextRole: return r.text;
    case UnitRole: return r.unit;
    case NumericRole: return r.v.numeric;
    case RawRole: return r.v.raw;
    case ChangedAtRole: return double(r.changedAt);
    case ChangesRole: return r.changes;
    case PinnedRole: return pinned.contains(r.v.key);
    case ChartedRole: return charted.contains(r.v.key);
    case DetailRole: return r.v.detail;
    case EcuRole: return int(r.ecu);
    }
    return {};
}

QHash<int, QByteArray> ParameterModel::roleNames() const
{
    return {{KeyRole, "key"}, {GroupRole, "group"}, {GroupNameRole, "groupName"}, {NameRole, "name"},
            {OriginalNameRole, "originalName"}, {TextRole, "valueText"}, {UnitRole, "unit"},
            {NumericRole, "numeric"}, {RawRole, "raw"}, {ChangedAtRole, "changedAt"},
            {ChangesRole, "changes"}, {PinnedRole, "pinned"}, {ChartedRole, "charted"}, {DetailRole, "detail"},
            {EcuRole, "ecu"}};
}

std::optional<ParameterModel::Row> ParameterModel::update(const Value &v, qint64 now)
{
    const auto it = m_index.constFind(v.key);
    if (it == m_index.cend()) {
        const int row = int(m_rows.size());
        beginInsertRows({}, row, row);
        m_rows << Row{v, m_tr->name(v.name), m_tr->value(v.text), m_tr->unit(v.unit), m_tr->group(v.group), 0, 0,
                      m_decoder->ecuOf(v.group)};
        m_index.insert(v.key, row);
        endInsertRows();
        if (!m_groups.contains(v.group)) {
            m_groups << v.group;
            std::sort(m_groups.begin(), m_groups.end(), groupBefore);
            emit groupsChanged();
        }
        return {};
    }
    Row &r = m_rows[*it];
    if (r.v.text == v.text && r.v.raw == v.raw)
        return {};
    const Row before = r;
    r.v = v;
    r.text = m_tr->value(v.text);
    r.unit = m_tr->unit(v.unit);
    r.changedAt = now;
    ++r.changes;
    const auto idx = index(*it);
    emit dataChanged(idx, idx, {TextRole, UnitRole, NumericRole, RawRole, ChangedAtRole, ChangesRole});
    return before;
}

const ParameterModel::Row *ParameterModel::find(const QString &key) const
{
    const auto it = m_index.constFind(key);
    return it == m_index.cend() ? nullptr : &m_rows[*it];
}

void ParameterModel::clear()
{
    beginResetModel();
    m_rows.clear();
    m_index.clear();
    m_groups.clear();
    endResetModel();
    emit groupsChanged();
}

void ParameterModel::setMarked(QSet<QString> &set, const QString &key, bool on, int role)
{
    if (on)
        set.insert(key);
    else
        set.remove(key);
    if (const auto it = m_index.constFind(key); it != m_index.cend())
        emit dataChanged(index(*it), index(*it), {role});
}

// ---- ParameterFilter ----

ParameterFilter::ParameterFilter(QObject *parent) : QSortFilterProxyModel(parent)
{
    connect(this, &QAbstractItemModel::rowsInserted, this, &ParameterFilter::countChanged);
    connect(this, &QAbstractItemModel::rowsRemoved, this, &ParameterFilter::countChanged);
    connect(this, &QAbstractItemModel::modelReset, this, &ParameterFilter::countChanged);
    sort(0);
}

bool ParameterFilter::filterAcceptsRow(int row, const QModelIndex &parent) const
{
    const auto idx = sourceModel()->index(row, 0, parent);
    if (m_ecu && idx.data(ParameterModel::EcuRole).toInt() != m_ecu)
        return false;
    if (!m_group.isEmpty() && idx.data(ParameterModel::GroupRole).toString() != m_group)
        return false;
    if (m_changedOnly && idx.data(ParameterModel::ChangesRole).toInt() == 0)
        return false;
    if (m_pinnedOnly && !idx.data(ParameterModel::PinnedRole).toBool())
        return false;
    if (m_chartedOnly && !idx.data(ParameterModel::ChartedRole).toBool())
        return false;
    return m_search.isEmpty()
        || idx.data(ParameterModel::NameRole).toString().contains(m_search, Qt::CaseInsensitive)
        || idx.data(ParameterModel::OriginalNameRole).toString().contains(m_search, Qt::CaseInsensitive);
}

bool ParameterFilter::lessThan(const QModelIndex &a, const QModelIndex &b) const
{
    const QString ga = a.data(ParameterModel::GroupRole).toString(), gb = b.data(ParameterModel::GroupRole).toString();
    return ga == gb ? a.row() < b.row() : ParameterModel::groupBefore(ga, gb);
}

// ---- ChangeLogModel ----

int ChangeLogModel::rowCount(const QModelIndex &parent) const { return parent.isValid() ? 0 : int(m_entries.size()); }

QVariant ChangeLogModel::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid))
        return {};
    const Entry &e = m_entries[m_entries.size() - 1 - index.row()];
    switch (role) {
    case TimeRole: return e.time.toString("HH:mm:ss.zzz");
    case Qt::DisplayRole:
    case NameRole: return e.name;
    case GroupNameRole: return e.groupName;
    case OldRole: return e.before;
    case NewRole: return e.after;
    case NumericRole: return e.numeric;
    case MarkRole: return e.mark;
    }
    return {};
}

QHash<int, QByteArray> ChangeLogModel::roleNames() const
{
    return {{TimeRole, "time"}, {NameRole, "name"}, {GroupNameRole, "groupName"}, {OldRole, "before"},
            {NewRole, "after"}, {NumericRole, "numeric"}, {MarkRole, "mark"}};
}

void ChangeLogModel::add(const Entry &e)
{
    if (m_entries.size() >= MaxEntries) {
        const int last = int(m_entries.size()) - 1;
        beginRemoveRows({}, last, last);
        m_entries.removeFirst();
        endRemoveRows();
    }
    beginInsertRows({}, 0, 0);
    m_entries.append(e);
    endInsertRows();
}

void ChangeLogModel::clear()
{
    beginResetModel();
    m_entries.clear();
    endResetModel();
}

bool ChangeLogFilter::filterAcceptsRow(int row, const QModelIndex &parent) const
{
    const auto idx = sourceModel()->index(row, 0, parent);
    if (idx.data(ChangeLogModel::MarkRole).toBool())
        return true;
    if (!m_showNumeric && idx.data(ChangeLogModel::NumericRole).toBool())
        return false;
    return m_search.isEmpty() || idx.data(ChangeLogModel::NameRole).toString().contains(m_search, Qt::CaseInsensitive);
}
