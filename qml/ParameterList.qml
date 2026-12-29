import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import P407

// Popis parametara: zvjezdica za pregled, ∿ za graf, vrijednost. model je ParameterFilter.
ListView {
    id: list
    property bool active      // istek isticanja se računa samo dok se popis vidi
    property bool bsiLive     // čitaju li se upravo BSI, odnosno dijagnostičke zone računala
    property bool zonesLive
    clip: true
    reuseItems: true
    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
    section.property: "groupName"
    // Bez "required": ListView ponovno koristi naslove, a obavezno svojstvo pritom ne osvježi.
    section.delegate: Label {
        width: list.width
        padding: 8
        text: section
        font.bold: true
        background: Rectangle { color: Theme.page }
    }
    delegate: Rectangle {
        id: row
        required property int index
        required property string key
        required property string name
        required property string originalName
        required property string valueText
        required property string unit
        required property string raw
        required property string detail
        required property bool numeric
        required property bool pinned
        required property bool charted
        required property double changedAt
        required property int changes
        readonly property bool live: key.startsWith("BSI/") ? list.bsiLive
            : key.startsWith("ECU/") ? list.zonesLive
            : key.startsWith("DIAG/") ? Backend.liveDiag : Backend.isActive
        width: list.width
        height: Math.max(34, value.implicitHeight + 12)
        color: Theme.surface

        Rectangle {
            anchors.fill: parent
            color: Theme.highlight
            // Isticanje traje 5 s od promjene; sat otkucava dok je stranica vidljiva.
            opacity: row.changedAt > 0 ? Math.max(0, 1 - (clock.now - row.changedAt) / 5000) : 0
        }
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.grid }
        RowLayout {
            opacity: row.live ? 1 : 0.55
            anchors { fill: parent; leftMargin: 8; rightMargin: 16 }
            spacing: 8
            ToolButton {
                text: row.pinned ? "★" : "☆"
                onClicked: Backend.setPinned(row.key, !row.pinned)
                ToolTip.visible: hovered
                ToolTip.text: row.pinned ? "Makni s pregleda" : "Dodaj na pregled"
            }
            ToolButton {
                text: "∿"
                enabled: row.numeric || row.charted
                opacity: row.charted ? 1 : enabled ? 0.45 : 0
                font.bold: row.charted
                onClicked: Backend.setCharted(row.key, !row.charted)
                ToolTip.visible: hovered
                ToolTip.text: row.charted ? "Makni s grafa" : "Dodaj na graf"
            }
            Label {
                Layout.fillWidth: true
                text: row.name
                elide: Text.ElideRight
                HoverHandler { id: nameHover }
                ToolTip.visible: nameHover.hovered
                ToolTip.delay: 600
                ToolTip.text: (row.detail || row.originalName) + "\n" + row.key + (row.raw ? "  sirovo " + row.raw : "")
            }
            Label {
                visible: row.changes > 0
                text: row.changes + "×"
                color: Theme.ink2
            }
            Label {
                id: value
                Layout.preferredWidth: list.width * 0.36
                text: row.unit ? row.valueText + " " + row.unit : row.valueText
                font.weight: Font.DemiBold
                wrapMode: Text.Wrap
            }
        }
    }

    Timer {
        id: clock
        property double now: Date.now()
        interval: 200
        repeat: true
        running: list.active
        onTriggered: now = Date.now()
    }
}
