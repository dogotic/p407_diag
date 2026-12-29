#pragma once
#include "broadcastlistener.h"
#include "carfile.h"
#include "decoder.h"
#include "detector.h"
#include "diagworker.h"
#include "faulthistory.h"
#include "history.h"
#include "models.h"

#include <QFile>
#include <QObject>
#include <QQmlEngine>
#include <QThread>
#include <QVariantList>
#include <functional>

class Backend : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(QVariantList interfaces READ interfaces NOTIFY interfacesChanged)
    Q_PROPERTY(bool connected READ connected NOTIFY connectedChanged)
    // Stanje po paru pinova: pins, iface, level (DiagWorker::Level), text
    Q_PROPERTY(QVariantList links READ links NOTIFY statusChanged)
    Q_PROPERTY(bool bsiActive READ bsiActive NOTIFY statusChanged)
    Q_PROPERTY(bool isActive READ isActive NOTIFY statusChanged)
    Q_PROPERTY(bool liveDiag READ liveDiag NOTIFY liveDiagChanged)
    Q_PROPERTY(ParameterModel *parameters READ parameters CONSTANT)
    Q_PROPERTY(ChangeLogModel *changeLog READ changeLog CONSTANT)
    Q_PROPERTY(History *history READ history CONSTANT)
    Q_PROPERTY(QVariantList groups READ groups NOTIFY groupsChanged)
    Q_PROPERTY(QVariantList faults READ faults NOTIFY faultsChanged)
    Q_PROPERTY(QStringList absentEcus READ absentEcus NOTIFY faultsChanged)
    Q_PROPERTY(QString faultsError READ faultsError NOTIFY faultsChanged)
    Q_PROPERTY(bool readingFaults READ readingFaults NOTIFY faultsChanged)
    Q_PROPERTY(QString scanText READ scanText NOTIFY faultsChanged)
    // Računalo čije se žive zone upravo čitaju (0 = nijedno) i poruka o zadnjem čitanju
    Q_PROPERTY(int watchedEcu READ watchedEcu NOTIFY watchChanged)
    Q_PROPERTY(int watchLevel READ watchLevel NOTIFY watchChanged)
    Q_PROPERTY(QString watchText READ watchText NOTIFY watchChanged)
    // Auto čiji je popis računala prikazan; prazan VIN = popis još nije spremljen
    Q_PROPERTY(QString vin READ vin NOTIFY carChanged)
    Q_PROPERTY(QString lastVin READ lastVin CONSTANT)
    Q_PROPERTY(QStringList savedVins READ savedVins NOTIFY carChanged)
    Q_PROPERTY(QString carText READ carText NOTIFY carChanged)
    Q_PROPERTY(QString carError READ carError NOTIFY carChanged)
    // Skeniranje koje čeka da se par pojavi: "is", "bsi" ili prazno
    Q_PROPERTY(QString pendingScan READ pendingScan NOTIFY faultsChanged)
    // Ishod zadnjeg brisanja: req, ok, text
    Q_PROPERTY(QVariantMap clearResult READ clearResult NOTIFY faultsChanged)
    Q_PROPERTY(QString recordingPath READ recordingPath NOTIFY recordingChanged)
    Q_PROPERTY(QString recordingError READ recordingError NOTIFY recordingChanged)
public:
    static Backend *create(QQmlEngine *, QJSEngine *);
    ~Backend() override;

    QVariantList interfaces() const { return m_interfaces; }
    bool connected() const { return m_connected; }
    QVariantList links() const;
    bool bsiActive() const { return !m_bsi.iface.isEmpty(); }
    bool isActive() const { return !m_is.iface.isEmpty(); }
    bool liveDiag() const { return m_liveDiag; }
    ParameterModel *parameters() { return &m_params; }
    ChangeLogModel *changeLog() { return &m_log; }
    History *history() { return &m_history; }
    QVariantList groups() const;
    QVariantList faults() const { return m_faults; }
    QStringList absentEcus() const { return m_absent.values(); }
    QString faultsError() const { return m_faultHistory.error(); }
    bool readingFaults() const { return m_reading > 0; }
    QString scanText() const { return m_bsi.scan.isEmpty() || m_is.scan.isEmpty() ? m_bsi.scan + m_is.scan
                                                                                : m_bsi.scan + "  ·  " + m_is.scan; }
    QString vin() const { return m_car.vin(); }
    QString lastVin() const;
    QStringList savedVins() const { return m_car.saved(); }
    QString carText() const { return m_carText; }
    QString carError() const { return m_car.error(); }
    QString pendingScan() const { return !m_pendingScan ? QString() : m_pendingScan == &m_is ? "is" : "bsi"; }
    QVariantMap clearResult() const { return m_clearResult; }
    int watchedEcu() const { return int(m_watched); }
    int watchLevel() const { return m_watchLevel; }
    QString watchText() const { return m_watchText; }
    QString recordingPath() const { return m_csv.isOpen() ? m_csv.fileName() : QString(); }
    QString recordingError() const { return m_csvError; }

    Q_INVOKABLE void refreshInterfaces();
    // Prazno ako se smije spojiti, inače razlog.
    Q_INVOKABLE QString interfaceProblem(const QString &name) const;
    // mode: "auto" (sam prepozna par, i nakon prebacivanja žica), "bsi" ili "is"
    Q_INVOKABLE void connectTo(const QString &iface, const QString &mode);
    Q_INVOKABLE void disconnectFrom();
    Q_INVOKABLE void setLiveDiag(bool on);
    Q_INVOKABLE void setFocusGroup(const QString &group);
    Q_INVOKABLE void readFaults();
    Q_INVOKABLE void scan();
    // Skeniraj jedan par, "is" ili "bsi"; po potrebi se spoji i pričekaj da se par pojavi.
    Q_INVOKABLE void systemScan(const QString &pair);
    Q_INVOKABLE void cancelScan();
    // Učitaj spremljeni popis računala za taj VIN.
    Q_INVOKABLE void openCar(const QString &vin);
    Q_INVOKABLE void readEcu(int req);
    Q_INVOKABLE void clearEcu(int req);
    Q_INVOKABLE void watchEcu(int req);
    Q_INVOKABLE void stopWatching();
    // Grupa parametara računala; završava s "/" kad ih ima više (BSI).
    Q_INVOKABLE QString ecuGroup(int req) const;
    Q_INVOKABLE bool hasLiveData(int req) const;
    Q_INVOKABLE void setPinned(const QString &key, bool on);
    Q_INVOKABLE void setCharted(const QString &key, bool on);
    Q_INVOKABLE void addMark(const QString &text);
    Q_INVOKABLE void startRecording();
    Q_INVOKABLE void stopRecording();
    Q_INVOKABLE void openRecordingFolder();
    Q_INVOKABLE void copy(const QString &text);

signals:
    void interfacesChanged();
    void connectedChanged();
    void statusChanged();
    void liveDiagChanged();
    void groupsChanged();
    void faultsChanged();
    void recordingChanged();
    void watchChanged();
    void carChanged();

private:
    explicit Backend(QObject *parent = nullptr);
    // Jedan par pinova: vlastita radna nit i sučelje.
    struct Link {
        QString pins;
        DiagWorker *worker = nullptr;
        QThread thread;
        QString iface;      // prazno = nije aktivan
        int level = 0;
        QString text;
        QString scan;
        bool reading = false;
        bool scanning = false;
        CarFile::Ecus found;    // odgovorila u skeniranju koje traje
    };
    void setupLink(Link &link);
    void startLink(Link &link, const QString &iface);
    void stopLink(Link &link);
    void setLinkStatus(Link &link, int level, const QString &text);
    void setHint(int level, const QString &text);
    void linkLost(Link &link);
    void autoDetect();
    void onDetected(const QString &isIface, const QString &bsiIface, const QString &hint);
    void startReading(Link &link, const std::function<void(DiagWorker *)> &what);
    void startScan(Link &link);
    void checkPendingScan();
    void onScanCompleted(Link &link);
    void onCleared(quint32 req, const QString &error);
    void setCar(const QString &vin, const QString &text);
    void rebuildEcus();
    Link &linkOf(quint32 req) { return m_decoder.target(req).powertrain ? m_is : m_bsi; }
    void endReading(Link &link);
    void setWatch(quint32 req, int level, const QString &text);
    void onValues(const QList<Value> &values);
    void onReport(const EcuReport &report);
    void writeCsv(const QDateTime &t, const Value &v);
    void writeCsvRow(const QStringList &fields);
    static bool isLiveGroup(const QString &group) { return !group.startsWith("BSI/b") && group != "BSI/80"; }

    Decoder m_decoder;
    Translation m_tr;
    SpeedGuard m_guard;
    Link m_bsi, m_is;
    QThread m_listenThread, m_detectThread;
    BroadcastListener *m_listener;
    Detector *m_detector;
    QTimer m_autoTimer;
    bool m_detecting = false;
    ParameterModel m_params;
    ChangeLogModel m_log;
    History m_history;

    QVariantList m_interfaces;
    bool m_connected = false;
    QString m_mode;
    int m_hintLevel = 0;
    QString m_hint = "Nije spojeno";
    bool m_liveDiag = false;
    QVariantList m_faults;
    int m_reading = 0;
    QMap<quint32, QString> m_absent;
    FaultHistory m_faultHistory;
    CarFile m_car;
    QMap<quint32, QVariantMap> m_reports;   // zadnje čitanje svakog računala
    QString m_carText, m_bsiVin;
    Link *m_pendingScan = nullptr;
    QTimer m_pendingTimer;
    int m_pendingTicks = 0;
    quint32 m_clearing = 0;
    QVariantMap m_clearResult;
    quint32 m_watched = 0;
    int m_watchToken = 0, m_watchLevel = 0;
    QString m_watchText;
    QFile m_csv;
    QString m_csvError;
};
