import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import P407

ApplicationWindow {
    id: root
    property string startIface
    property string startMode: "auto"
    property bool startConnected: false
    property bool startRecording: false
    property bool startFaults: false
    property bool startScan: false
    property bool startDiag: false
    property int startPage: 0
    property string startVin
    property string startSystemScan
    property int startEcu: 0
    property int startEcuView: 1

    width: 1180
    height: 760
    minimumWidth: 860
    minimumHeight: 520
    visible: true
    title: "Peugeot 407 dijagnostika"
    color: Theme.page
    palette {
        window: Theme.page
        windowText: Theme.ink
        base: Theme.surface
        alternateBase: Theme.page
        text: Theme.ink
        button: Theme.surface
        buttonText: Theme.ink
        highlight: Theme.accent
        highlightedText: "#ffffff"
        placeholderText: Theme.ink2
        mid: Theme.border
        toolTipBase: Theme.surface
        toolTipText: Theme.ink
    }

    header: ConnectBar {
        id: bar
        startIface: root.startIface
        startMode: root.startMode
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        TabBar {
            id: tabs
            Layout.fillWidth: true
            currentIndex: root.startPage
            Repeater {
                model: ["Računala i greške", "Pregled", "Parametri", "Promjene", "Graf"]
                TabButton {
                    required property string modelData
                    text: modelData
                }
            }
        }
        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: tabs.currentIndex
            EcusPage { id: ecus; active: tabs.currentIndex === 0; problem: bar.problem; startVin: root.startVin }
            OverviewPage { mode: bar.mode; iface: bar.iface; problem: bar.problem }
            ParametersPage { active: tabs.currentIndex === 2 }
            ChangesPage { }
            ChartList { active: tabs.currentIndex === 4 }
        }
    }

    Component.onCompleted: {
        if (startVin)
            Backend.openCar(startVin)
        if (startSystemScan)
            Backend.systemScan(startSystemScan)
        else if (startConnected)
            bar.connectNow()
        if (startRecording)
            Backend.startRecording()
    }
    // Na CAN IS prvo mora stići brzina, inače dijagnostika nije dopuštena.
    Timer {
        interval: 1000
        running: Backend.bsiActive || Backend.isActive
        onTriggered: {
            if (root.startDiag)
                Backend.setLiveDiag(true)
            if (root.startScan)
                Backend.scan()
            else if (root.startFaults)
                Backend.readFaults()
            if (root.startEcu) {
                tabs.currentIndex = 0
                ecus.open(root.startEcu, root.startEcuView)
            }
            root.startDiag = root.startScan = root.startFaults = false
        }
    }
}
