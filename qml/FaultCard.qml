import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import P407

// Zadnje poznate greške jednog računala.
Rectangle {
    id: ecu
    property var modelData: ({})
    readonly property var items: modelData.items ?? []
    readonly property var gone: modelData.gone ?? []
    readonly property var context: modelData.context ?? {}
    function when(iso) { return Qt.formatDateTime(new Date(iso), "d.M. HH:mm") }
    implicitHeight: content.implicitHeight + 24
    radius: 8
    color: Theme.surface
    border.color: Theme.grid
    ColumnLayout {
        id: content
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 12 }
        spacing: 6
        RowLayout {
            spacing: 12
            Label {
                text: ecu.modelData.error ? "✕ " + ecu.modelData.error
                    : !ecu.modelData.time ? "Greške još nisu pročitane"
                    : ecu.items.length === 0 ? "✓ Nema grešaka" : "▲ Broj grešaka: " + ecu.items.length
            }
            Label {
                Layout.fillWidth: true
                color: Theme.ink2
                elide: Text.ElideRight
                text: [ecu.modelData.part ? "dio " + ecu.modelData.part : "", "pinovi " + ecu.modelData.pins,
                       ecu.modelData.time ? ecu.when(ecu.modelData.time) : ""].concat(Object.keys(ecu.context).map(k => k + " " + ecu.context[k]))
                      .filter(s => s !== "").join("  ·  ")
            }
        }
        Repeater {
            model: ecu.items
            RowLayout {
                id: fault
                required property var modelData
                Layout.fillWidth: true
                spacing: 16
                Label {
                    Layout.preferredWidth: 90
                    text: fault.modelData.code || fault.modelData.raw
                    font { bold: true; family: "monospace" }
                }
                Label { visible: fault.modelData.isNew; text: "NOVO"; font.bold: true; color: Theme.critical }
                Label { Layout.fillWidth: true; text: fault.modelData.text; wrapMode: Text.WordWrap }
                Label {
                    visible: fault.modelData.status !== ""
                    text: "status " + fault.modelData.status
                    color: Theme.ink2
                }
            }
        }
        Label {
            Layout.fillWidth: true
            visible: ecu.gone.length > 0
            wrapMode: Text.WordWrap
            color: Theme.ink2
            text: "Nestalo od " + ecu.when(ecu.modelData.previous) + ": "
                + ecu.gone.map(f => f.code || f.raw).join(", ")
        }
        Label {
            visible: ecu.items.length > 0
            text: "Sirovo: " + ecu.modelData.raw
            color: Theme.ink2
            font { family: "monospace"; pixelSize: 12 }
        }
    }
}
