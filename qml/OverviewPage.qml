import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import P407

Item {
    id: page
    property string mode
    property string iface
    property string problem

    ConnectHelp {
        anchors.centerIn: parent
        visible: !Backend.connected && filter.count === 0
        mode: page.mode
        iface: page.iface
        problem: page.problem
    }

    ParameterFilter {
        id: filter
        sourceModel: Backend.parameters
        pinnedOnly: true
    }

    Label {
        anchors.centerIn: parent
        visible: Backend.connected && filter.count === 0
        color: Theme.ink2
        text: "Čekam podatke…"
    }

    GridView {
        id: grid
        readonly property int columns: Math.max(1, Math.floor(width / 230))
        anchors { fill: parent; margins: 12 }
        visible: count > 0   // prazan bi prekrio upute i hvatao klikove
        clip: true
        model: filter
        cellWidth: width / columns
        cellHeight: 112
        ScrollBar.vertical: ScrollBar { }

        delegate: Item {
            id: tile
            required property string key
            required property string name
            required property string groupName
            required property string originalName
            required property string valueText
            required property string unit
            required property bool numeric
            required property double changedAt
            readonly property bool live: key.startsWith("BSI/") ? Backend.bsiActive : Backend.isActive
            opacity: live ? 1 : 0.55
            width: grid.cellWidth
            height: grid.cellHeight

            onChangedAtChanged: if (changedAt > 0 && !numeric) flash.restart()

            Rectangle {
                id: card
                anchors { fill: parent; margins: 5 }
                radius: 8
                color: Theme.surface
                border.color: Theme.grid
                Rectangle {
                    id: glow
                    anchors.fill: parent
                    radius: parent.radius
                    color: Theme.highlight
                    opacity: 0
                    NumberAnimation on opacity { id: flash; running: false; from: 1; to: 0; duration: 4000 }
                }
                ColumnLayout {
                    anchors { fill: parent; margins: 12 }
                    spacing: 2
                    Label {
                        Layout.fillWidth: true
                        text: tile.name
                        color: Theme.ink2
                        elide: Text.ElideRight
                    }
                    RowLayout {
                        spacing: 6
                        Label {
                            Layout.maximumWidth: card.width - 60
                            text: tile.valueText
                            elide: Text.ElideRight
                            font { pixelSize: tile.numeric ? 28 : 20; weight: Font.DemiBold }
                        }
                        Label { text: tile.unit; color: Theme.ink2; Layout.alignment: Qt.AlignBaseline }
                    }
                    Label {
                        Layout.fillWidth: true
                        text: tile.groupName
                        color: Theme.ink2
                        font.pixelSize: 11
                        elide: Text.ElideRight
                    }
                }
                HoverHandler { id: hover }
                ToolTip.visible: hover.hovered
                ToolTip.delay: 600
                ToolTip.text: tile.originalName
                ToolButton {
                    anchors { right: parent.right; top: parent.top; margins: 2 }
                    visible: hover.hovered
                    text: "✕"
                    onClicked: Backend.setPinned(tile.key, false)
                }
            }
        }
    }
}
