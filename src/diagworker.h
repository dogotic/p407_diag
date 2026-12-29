#pragma once
#include "broadcastlistener.h"
#include "decoder.h"
#include "kwplink.h"

#include <QObject>
#include <QTimer>
#include <atomic>
#include <memory>
#include <vector>

// Dijagnostičke sesije u vlastitoj niti. Svaki korak šalje najviše nekoliko
// zahtjeva i vraća se u petlju događaja, da naredbe iz sučelja ne čekaju.
class DiagWorker : public QObject
{
    Q_OBJECT
public:
    enum Level { Idle, Busy, Good, Warning, Error };
    Q_ENUM(Level)

    DiagWorker(Decoder *decoder, const SpeedGuard *guard, const QString &cacheDir);

    // Smije se zvati iz druge niti: prekida čekanje odgovora.
    void abort() { m_abort = true; }
    // Čekanje odgovora pri skeniranju; postavi prije pokretanja niti.
    void setScanTimeout(int ms) { m_scanTimeout = ms; }

public slots:
    void startBsi(const QString &iface);
    void startEngine(const QString &iface);
    void setLiveDiag(bool on);
    void setFocusZone(const QString &zone);  // prazno = sve zone
    void readFaults();      // računala s kojima je sesija već poznata
    void scan();            // sva računala na ovom paru pinova
    void readEcu(quint32 req);      // broj dijela i greške jednog računala
    // Pročitaj (da zapis ostane), obriši pa ponovo pročitaj. Šalje dva izvještaja i cleared().
    void clearEcu(quint32 req);
    // Čitaj žive zone jednog računala dok traje; BSI-jeve zone za to vrijeme miruju.
    // token se vraća u signalima, da se zakašnjeli signal prošlog čitanja može odbaciti.
    void watch(quint32 req, int token);
    void unwatch();
    void stop();

signals:
    void status(int level, const QString &text);
    void values(const QList<Value> &values);
    void report(const EcuReport &report);
    void scanProgress(int done, int total, const QString &name);
    void faultsDone();      // kraj čitanja grešaka ili skeniranja
    void scanCompleted();   // skeniranje cijelog para je došlo do kraja, prije faultsDone
    void cleared(quint32 req, const QString &error);    // prazno = računalo je potvrdilo brisanje
    void lost();            // BSI više ne odgovara
    void liveDiagChanged(bool on);
    void watchStatus(int token, int level, const QString &text);
    void watchEnded(int token, const QString &why);     // samo kad čitanje stane samo od sebe

private:
    enum Mode { Off, Bsi, Engine };
    enum Phase { Open, Ident, Map, Static, Poll };
    struct Zone { QString id; int cooldown = 0; };
    struct Session {
        EcuDef def;
        KwpLink link;
        bool open = false;
        QMap<QString, QByteArray> zones;  // zona -> zahtjev na koji odgovara
        QStringList order;
        int next = 0;
        int timeouts = 0;
        qint64 retryAt = 0;
    };

    struct WatchZone { QString id; QByteArray req; int timeouts = 0; };
    struct Watch {
        ScanTarget target;
        int token = 0;
        KwpLink link;
        QByteArray session;               // prazno = sesija nije otvorena
        bool planned = false;
        ZonePlan plan;
        QList<WatchZone> zones;
        int next = 0;
        int timeouts = 0;
        qint64 retryAt = 0;
    };

    void step();
    int stepBsi();                 // vraća pauzu do sljedećeg koraka, ms; -1 = kraj
    int stepEngine();
    KwpLink::Reply askBsi(const QByteArray &req, int tries = 1);
    int bsiLost(const QString &why);
    void emitIdent(const QByteArray &zone80, const QByteArray &zoneFe);
    QString mapPath() const;
    bool loadMap();
    void saveMap(const Decoder::RawMap &map) const;
    void readBsiFaults();
    void readEngineFaults();
    int stepScan();
    EcuReport scanOne(const ScanTarget &t, bool clear);
    void clearFaults(KwpLink &link, bool uds, EcuReport &out);
    bool halted() const;           // prekid ili auto više ne stoji
    int stepWatch();
    bool openWatch();              // false = čeka ponovni pokušaj ili je čitanje završeno
    void closeWatch();             // zatvara samo sesiju; čitanje je poslije ponovo otvori
    void endWatch(const QString &why);
    void readReport(KwpLink &link, bool uds, EcuReport &out);
    EcuReport blankReport(quint32 req) const;
    void abortFaults(const QString &why);
    QString openSession(Session &s);
    void discoverZones(Session &s);
    void closeSessions();
    void keepAlive();
    void fail(const QString &why);

    Decoder *m_decoder;
    const SpeedGuard *m_guard;
    QString m_cacheDir;
    std::atomic_bool m_abort{false};
    QTimer m_timer;
    QElapsedTimer m_clock;

    Mode m_mode = Off;
    QString m_iface;
    bool m_faultsWanted = false;
    QList<ScanTarget> m_scanQueue;
    int m_scanTotal = 0;
    bool m_fullScan = false;
    quint32 m_clearReq = 0;
    QString m_clearError;
    int m_scanTimeout = 1000;

    // BSI
    KwpLink m_bsi;
    Phase m_phase = Open;
    bool m_bsiOpen = false;
    int m_timeouts = 0;
    QString m_partNumber;
    QStringList m_staticZones;
    QList<Zone> m_pollZones;
    int m_pollIndex = 0;
    QString m_focus;
    int m_mapRoot = 0, m_mapBlock = 1;
    bool m_mapComplete = true;
    Decoder::RawMap m_map;

    // Motor + ABS
    bool m_live = false;
    std::vector<std::unique_ptr<Session>> m_sessions;
    size_t m_sessionIndex = 0;

    std::unique_ptr<Watch> m_watch;
};
