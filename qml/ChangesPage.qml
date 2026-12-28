import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import P407

ColumnLayout {
    id: page
    spacing: 0

    function mark() {
        Backend.addMark(note.text)
        note.clear()
    }

    RowLayout {
        Layout.fillWidth: true
        Layout.margins: 8
        spacing: 12
        TextField {
            id: note
            Layout.fillWidth: true
            placeholderText: "Oznaka, npr. „upalio kratka svjetla“, pa Enter"
            onAccepted: page.mark()
        }
        Button { text: "Dodaj oznaku"; enabled: note.text.trim() !== ""; onClicked: page.mark() }
        TextField { id: search; Layout.preferredWidth: 180; placeholderText: "Traži" }
        CheckBox { id: numericBox; text: "Prikaži i mjerenja" }
        Button { text: "Očisti"; onClicked: Backend.changeLog.clear() }
    }

    ListView {
        id: list
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        ScrollBar.vertical: ScrollBar { }
        model: ChangeLogFilter {
            sourceModel: Backend.changeLog
            showNumeric: numericBox.checked
            search: search.text
        }
        Label {
            anchors.centerIn: parent
            visible: list.count === 0
            color: Theme.ink2
            horizontalAlignment: Text.AlignHCenter
            text: "Još nema promjena.\nUključi nešto u autu i ovdje će se vidjeti koji se parametar promijenio."
        }
        delegate: Rectangle {
            id: row
            required property string time
            required property string name
            required property string groupName
            required property string before
            required property string after
            required property bool mark
            width: list.width
            height: 32
            color: mark ? Theme.highlight : Theme.surface
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.grid }
            RowLayout {
                anchors { fill: parent; leftMargin: 12; rightMargin: 16 }
                spacing: 12
                Label { text: row.time; color: Theme.ink2; font.features: { "tnum": 1 } }
                Label {
                    Layout.preferredWidth: 190
                    visible: !row.mark
                    text: row.groupName
                    color: Theme.ink2
                    elide: Text.ElideRight
                }
                Label {
                    Layout.fillWidth: true
                    text: row.mark ? "⚑ " + row.name : row.name
                    font.bold: row.mark
                    elide: Text.ElideRight
                }
                Label {
                    Layout.preferredWidth: list.width * 0.32
                    visible: !row.mark
                    text: row.before + "  →  " + row.after
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }
            }
        }
    }
}
