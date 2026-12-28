import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import P407

// Upute dok aplikacija nije spojena.
Rectangle {
    id: help
    property string mode
    property string iface
    property string problem
    readonly property string dev: iface || "can0"
    readonly property string commands: "sudo ip link set " + dev + " down\nsudo ip link set " + dev + " up type can bitrate " + bitrateBox.currentValue

    implicitWidth: 620
    implicitHeight: column.implicitHeight + 48
    radius: 8
    color: Theme.surface
    border.color: Theme.grid

    ColumnLayout {
        id: column
        anchors { fill: parent; margins: 24 }
        spacing: 12
        Label {
            text: help.mode === "auto" ? "Spajanje na auto" : help.mode === "bsi" ? "Spajanje na BSI" : "Spajanje na motor i ABS"
            font { pixelSize: 20; bold: true }
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: (help.mode !== "is" ? "BSI i kabina: OBD pin 3 → CAN-H (DB9 pin 7), OBD pin 8 → CAN-L (DB9 pin 2)\n" : "")
                + (help.mode !== "bsi" ? "Motor i ABS: OBD pin 6 → CAN-H (DB9 pin 7), OBD pin 14 → CAN-L (DB9 pin 2)\n" : "")
                + "Masa: OBD pin 4 ili 5 → DB9 pin 3. Uključi kontakt."
                + (help.mode === "auto" ? "\nAplikacija sama prepoznaje par. S jednim adapterom samo prebaci žice, s dva rade oba odjednom." : "")
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            visible: help.mode !== "is"
            text: "▲ Samo dok auto stoji. Dok nije spojen i par 6/14, aplikacija ne vidi brzinu i ne može to sama provjeriti."
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            font.bold: true
            text: help.problem === "" ? "✓ " + (help.mode === "auto" ? "CAN" : help.iface) + " je spreman, klikni Spoji." : "✕ " + help.problem
        }
        RowLayout {
            Label { text: "Bitrate" }
            ComboBox {
                id: bitrateBox
                textRole: "text"
                valueRole: "value"
                currentIndex: 2
                model: [
                    { text: "125 kbit/s", value: 125000 }, { text: "250 kbit/s", value: 250000 },
                    { text: "500 kbit/s", value: 500000 }, { text: "1 Mbit/s", value: 1000000 }
                ]
            }
            Label { text: "Oba para na OBD-u ovog auta rade na 500."; color: Theme.ink2 }
        }
        RowLayout {
            TextArea {
                Layout.fillWidth: true
                readOnly: true
                selectByMouse: true
                font.family: "monospace"
                text: help.commands
            }
            Button {
                text: "Kopiraj"
                onClicked: Backend.copy(help.commands)
            }
        }
    }
}
