import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import P407

ToolBar {
    id: bar
    property string startIface
    property string startMode: "auto"
    readonly property string mode: ["auto", "bsi", "is"][modeBox.currentIndex]
    readonly property string iface: ifaceBox.currentText
    // Ovisi o interfaces da se osvježi kad se sučelje promijeni.
    readonly property string problem: mode === "auto"
        ? (Backend.interfaces.some(i => i.up) ? "" : Backend.interfaces.length ? "Nijedno CAN sučelje nije podignuto" : "Nema CAN sučelja")
        : (Backend.interfaces, Backend.interfaceProblem(iface))

    function connectNow() { Backend.connectTo(iface, mode) }

    padding: 8

    Timer {
        interval: 2000
        repeat: true
        running: !Backend.connected
        onTriggered: Backend.refreshInterfaces()
    }

    RowLayout {
        anchors.fill: parent
        spacing: 8

        ComboBox {
            id: modeBox
            Layout.preferredWidth: 210
            enabled: !Backend.connected
            model: ["Automatski", "BSI (pinovi 3/8)", "Motor + ABS (pinovi 6/14)"]
            currentIndex: Math.max(0, ["auto", "bsi", "is"].indexOf(bar.startMode))
        }
        ComboBox {
            id: ifaceBox
            Layout.preferredWidth: 110
            visible: bar.mode !== "auto"
            enabled: !Backend.connected
            model: Backend.interfaces.map(i => i.name)
            displayText: count ? currentText : "nema CAN-a"
            Component.onCompleted: {
                const i = find(bar.startIface)
                if (i >= 0)
                    currentIndex = i
            }
        }
        Button {
            text: Backend.connected ? "Odspoji" : "Spoji"
            highlighted: !Backend.connected
            enabled: Backend.connected || bar.problem === ""
            onClicked: Backend.connected ? Backend.disconnectFrom() : bar.connectNow()
        }
        CheckBox {
            visible: Backend.isActive
            text: "Dijagnostičke zone"
            checked: Backend.liveDiag
            onClicked: {
                Backend.setLiveDiag(checked)
                checked = Qt.binding(() => Backend.liveDiag)
            }
            ToolTip.visible: hovered
            ToolTip.text: "Otvara sesiju s motorom i ABS-om. Radi samo dok auto stoji."
        }

        // Stanje svakog para: oblik + tekst, ne samo boja.
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 0
            Repeater {
                model: Backend.links
                RowLayout {
                    id: link
                    required property var modelData
                    Layout.fillWidth: true
                    Label {
                        text: ["○", "…", "●", "▲", "✕"][link.modelData.level]
                        color: [Theme.ink2, Theme.accent, Theme.good, Theme.warning, Theme.critical][link.modelData.level]
                    }
                    Label {
                        Layout.fillWidth: true
                        text: (link.modelData.pins ? link.modelData.pins + " (" + link.modelData.iface + "): " : "") + link.modelData.text
                        elide: Text.ElideRight
                        HoverHandler { id: statusHover }
                        ToolTip.visible: statusHover.hovered && truncated
                        ToolTip.text: text
                    }
                }
            }
        }

        Label {
            visible: Backend.recordingError !== ""
            text: Backend.recordingError
            color: Theme.critical
            elide: Text.ElideMiddle
            Layout.maximumWidth: 300
        }
        Button {
            visible: Backend.recordingPath !== ""
            flat: true
            text: "Otvori mapu"
            onClicked: Backend.openRecordingFolder()
        }
        Button {
            text: Backend.recordingPath !== "" ? "■ Zaustavi snimanje" : "● Snimaj CSV"
            onClicked: Backend.recordingPath !== "" ? Backend.stopRecording() : Backend.startRecording()
            ToolTip.visible: hovered
            ToolTip.text: Backend.recordingPath !== "" ? Backend.recordingPath
                : "Zapisuje početno stanje i svaku promjenu u Dokumenti/p407"
        }
    }
}
