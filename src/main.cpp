#include <QCommandLineParser>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    app.setOrganizationName("p407");
    app.setApplicationName("p407");
    app.setApplicationDisplayName("Peugeot 407 dijagnostika");
    app.setApplicationVersion("0.1");
    QQuickStyle::setStyle("Fusion");

    QCommandLineParser cli;
    cli.setApplicationDescription("Čitanje BSI-a, motora i ABS-a Peugeota 407. Čita podatke; na autu mijenja samo greške, kad ih izričito obrišeš.");
    cli.addHelpOption();
    cli.addVersionOption();
    cli.addOptions({
        {{"i", "iface"}, "CAN sučelje, npr. can0 ili vcan0.", "ime"},
        {{"m", "mode"}, "auto, bsi (pinovi 3/8) ili is (motor i ABS, pinovi 6/14).", "način", "auto"},
        {{"c", "connect"}, "Spoji se odmah nakon pokretanja."},
        {"record", "Odmah snimaj u CSV."},
        {"faults", "Pročitaj greške nakon spajanja."},
        {"scan", "Skeniraj sva računala nakon spajanja."},
        {"diag", "Na 6/14 uključi dijagnostičke zone (auto mora stajati)."},
        {"ecu", "Nakon spajanja otvori računalo i čitaj ga uživo, npr. 6A8 za motor.", "adresa"},
        {"ecu-view", "Prikaz računala: 0 greške, 1 vrijednosti, 2 graf.", "broj", "1"},
        {"system-scan", "Spoji se i skeniraj par: is (6/14) ili bsi (3/8).", "par"},
        {"vin", "Učitaj spremljeni popis računala za taj VIN.", "vin"},
        {"page", "Početna stranica: 0 računala, 1 pregled, 2 promjene.", "broj", "0"},
        {"screenshot", "Spremi sliku prozora i izađi.", "datoteka"},
        {"screenshot-delay", "Čekanje prije slike, ms.", "ms", "5000"},
    });
    cli.process(app);

    QQmlApplicationEngine engine;
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app,
                     [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.setInitialProperties({
        {"startIface", cli.value("iface")},
        {"startMode", cli.value("mode")},
        {"startConnected", cli.isSet("connect")},
        {"startRecording", cli.isSet("record")},
        {"startFaults", cli.isSet("faults")},
        {"startScan", cli.isSet("scan")},
        {"startDiag", cli.isSet("diag")},
        {"startEcu", cli.value("ecu").toInt(nullptr, 16)},
        {"startEcuView", cli.value("ecu-view").toInt()},
        {"startSystemScan", cli.value("system-scan")},
        {"startVin", cli.value("vin")},
        {"startPage", cli.value("page").toInt()},
    });
    engine.loadFromModule("P407", "Main");

    if (cli.isSet("screenshot") && !engine.rootObjects().isEmpty()) {
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
        QTimer::singleShot(cli.value("screenshot-delay").toInt(), window, [&] {
            QCoreApplication::exit(window->grabWindow().save(cli.value("screenshot")) ? 0 : 1);
        });
    }
    return app.exec();
}
