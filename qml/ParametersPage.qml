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

        ParameterList {
            Layout.fillWidth: true
            Layout.fillHeight: true
            active: page.active
            model: ParameterFilter {
                id: filter
                sourceModel: Backend.parameters
                group: page.group
                search: search.text
                changedOnly: changedBox.checked
            }
        }
    }
}
