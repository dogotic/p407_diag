#pragma once
#include "decoder.h"

#include <QAbstractListModel>
#include <QDateTime>
#include <QSet>
#include <QQmlEngine>
#include <QSortFilterProxyModel>

// Prijevod za prikaz; dekoder uvijek radi s izvornim nazivima.
class Translation
{
public:
    explicit Translation(const QString &path);
    QString name(const QString &s) const { return m_names.value(s, s); }
    QString value(const QString &s) const { return m_values.value(s, s); }
    QString unit(const QString &s) const { return m_units.value(s, s); }
    void addGroups(const QHash<QString, QString> &g) { m_groups.insert(g); }
    QString group(const QString &s) const { return m_groups.value(s, s); }

private:
    QHash<QString, QString> m_names, m_values, m_units, m_groups;
};

class ParameterModel : public QAbstractListModel
{
    Q_OBJECT
public:
    enum Role { KeyRole = Qt::UserRole + 1, GroupRole, GroupNameRole, NameRole, OriginalNameRole, TextRole,
                UnitRole, NumericRole, RawRole, ChangedAtRole, ChangesRole, PinnedRole, ChartedRole, DetailRole, EcuRole };
    struct Row {
        Value v;
        QString name, text, unit, groupName;
        qint64 changedAt = 0;  // 0 = nije se mijenjalo
        int changes = 0;
        quint32 ecu = 0;       // računalo kojem pripada
    };

    ParameterModel(const Translation *tr, const Decoder *decoder, QObject *parent);
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    // Vraća prethodni redak ako se postojeća vrijednost promijenila.
    std::optional<Row> update(const Value &v, qint64 now);
    const Row *find(const QString &key) const;
    void clear();

    void setMarked(QSet<QString> &set, const QString &key, bool on, int role);
    QSet<QString> pinned, charted;
    QStringList groups() const { return m_groups; }
    // Redoslijed grupa: izdvojeno iz prometa, dijagnostika, ostali okviri.
    static bool groupBefore(const QString &a, const QString &b);

signals:
    void groupsChanged();

private:
    const Translation *m_tr;
    const Decoder *m_decoder;
    QList<Row> m_rows;
    QHash<QString, int> m_index;
    QStringList m_groups;
};

class ParameterFilter : public QSortFilterProxyModel
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString search MEMBER m_search WRITE setSearch NOTIFY changed)
    Q_PROPERTY(QString group MEMBER m_group WRITE setGroup NOTIFY changed)
    Q_PROPERTY(int ecu MEMBER m_ecu WRITE setEcu NOTIFY changed)
    Q_PROPERTY(bool changedOnly MEMBER m_changedOnly WRITE setChangedOnly NOTIFY changed)
    Q_PROPERTY(bool pinnedOnly MEMBER m_pinnedOnly WRITE setPinnedOnly NOTIFY changed)
    Q_PROPERTY(bool chartedOnly MEMBER m_chartedOnly WRITE setChartedOnly NOTIFY changed)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
public:
    explicit ParameterFilter(QObject *parent = nullptr);
    void setSearch(const QString &s) { apply(m_search, s.trimmed()); }
    void setGroup(const QString &s) { apply(m_group, s); }
    void setEcu(int req) { apply(m_ecu, req); }   // 0 = sva računala
    void setChangedOnly(bool on) { apply(m_changedOnly, on); }
    void setPinnedOnly(bool on) { apply(m_pinnedOnly, on); }
    void setChartedOnly(bool on) { apply(m_chartedOnly, on); }
    int count() const { return rowCount(); }

signals:
    void changed();
    void countChanged();

protected:
    bool filterAcceptsRow(int row, const QModelIndex &parent) const override;
    bool lessThan(const QModelIndex &a, const QModelIndex &b) const override;

private:
    template<typename T> void apply(T &field, const T &value)
    {
        if (field == value)
            return;
        beginFilterChange();
        field = value;
        endFilterChange(Direction::Rows);
        emit changed();
        emit countChanged();
    }
    QString m_search, m_group;
    int m_ecu = 0;
    bool m_changedOnly = false, m_pinnedOnly = false, m_chartedOnly = false;
};

// Najnoviji zapis je prvi.
class ChangeLogModel : public QAbstractListModel
{
    Q_OBJECT
public:
    enum Role { TimeRole = Qt::UserRole + 1, NameRole, GroupNameRole, OldRole, NewRole, NumericRole, MarkRole };
    struct Entry {
        QDateTime time;
        QString name, groupName, before, after;
        bool numeric = false, mark = false;
    };
    static constexpr int MaxEntries = 5000;

    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    void add(const Entry &e);
    void clear();

private:
    QList<Entry> m_entries;  // najstariji prvi
};

class ChangeLogFilter : public QSortFilterProxyModel
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(bool showNumeric MEMBER m_showNumeric WRITE setShowNumeric NOTIFY changed)
    Q_PROPERTY(QString search MEMBER m_search WRITE setSearch NOTIFY changed)
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;
    void setShowNumeric(bool on) { beginFilterChange(); m_showNumeric = on; endFilterChange(Direction::Rows); emit changed(); }
    void setSearch(const QString &s) { beginFilterChange(); m_search = s.trimmed(); endFilterChange(Direction::Rows); emit changed(); }

signals:
    void changed();

protected:
    bool filterAcceptsRow(int row, const QModelIndex &parent) const override;

private:
    bool m_showNumeric = false;
    QString m_search;
};
