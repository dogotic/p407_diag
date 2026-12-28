import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import P407

SplitView {
    id: page
    property bool active
    property string group
    readonly property bool groupLive: Backend.groups.some(g => g.id === group && g.live)
    // Brže osvježavanje: BSI u petlji čita samo odabranu zonu.
    readonly property string focusGroup: active && focusBox.visible && focusBox.checked ? group : ""
    onFocusGroupChanged: Backend.setFocusGroup(focusGroup)

    ListView {
        id: side
        SplitView.preferredWidth: 230
        SplitView.minimumWidth: 140
        clip: true
        model: [{ id: "", name: "Sve", live: false }].concat(Backend.groups)
        ScrollBar.vertical: ScrollBar { }
        delegate: ItemDelegate {
            required property var modelData
            width: side.width
            text: modelData.name
            highlighted: page.group === modelData.id
            onClicked: page.group = modelData.id
        }
    }

    ColumnLayout {
        SplitView.fillWidth: true
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 8
            spacing: 12
            TextField {
                id: search
                Layout.fillWidth: true
                placeholderText: "Traži po nazivu (hrvatski ili izvorni)"
            }
            CheckBox { id: changedBox; text: "Samo promijenjeno" }
            CheckBox {
                id: focusBox
                visible: Backend.bsiActive && page.group.startsWith("BSI/") && page.groupLive
                text: "Čitaj samo ovu grupu"
                ToolTip.visible: hovered
                ToolTip.text: "Brže osvježavanje; ostale grupe miruju dok je ova stranica otvorena"
            }
            Label { text: filter.count; color: Theme.ink2 }
        }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            reuseItems: true
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            model: ParameterFilter {
                id: filter
                sourceModel: Backend.parameters
                group: page.group
                search: search.text
                changedOnly: changedBox.checked
            }
            section.property: "groupName"
            section.delegate: Label {
                required property string section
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
        }
    }

    Timer {
        id: clock
        property double now: Date.now()
        interval: 200
        repeat: true
        running: page.active
        onTriggered: now = Date.now()
    }
}
