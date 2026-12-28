import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import P407

ColumnLayout {
    id: page
    property bool active
    property string group       // prazno = grafovi svih računala
    property string hint: "Grafove dodaješ oznakom ∿ na stranici Parametri."
    property double endTime: Date.now() / 1000
    property double hover: -1   // zajednički kursor za sve grafove
    spacing: 0

    ParameterFilter {
        id: filter
        sourceModel: Backend.parameters
        chartedOnly: true
        group: page.group
    }
    Timer {
        interval: 250
        repeat: true
        running: page.active && Backend.connected && !pause.checked
        triggeredOnStart: true
        onTriggered: page.endTime = Date.now() / 1000
    }

    RowLayout {
        Layout.fillWidth: true
        Layout.margins: 8
        spacing: 12
        Label { text: "Raspon" }
        ComboBox {
            id: range
            textRole: "text"
            valueRole: "seconds"
            currentIndex: 1
            model: [
                { text: "1 minuta", seconds: 60 }, { text: "5 minuta", seconds: 300 },
                { text: "15 minuta", seconds: 900 }, { text: "1 sat", seconds: 3600 }
            ]
        }
        CheckBox { id: pause; text: "Pauza" }
        Label {
            Layout.fillWidth: true
            color: Theme.ink2
            text: page.hint
            elide: Text.ElideRight
        }
    }

    ListView {
        id: list
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.margins: 8
        clip: true
        spacing: 8
        model: filter
        ScrollBar.vertical: ScrollBar { }
        Label {
            anchors.centerIn: parent
            visible: list.count === 0
            color: Theme.ink2
            text: "Nema odabranih mjerenja."
        }
        delegate: Rectangle {
            id: panel
            required property string key
            required property string name
            required property string valueText
            required property string unit
            width: list.width
            height: Math.max(170, Math.min(280, (list.height - (list.count - 1) * list.spacing) / Math.max(1, list.count)))
            radius: 8
            color: Theme.surface
            border.color: Theme.grid
            ColumnLayout {
                anchors { fill: parent; margins: 10 }
                spacing: 2
                RowLayout {
                    Label { text: panel.name; font.bold: true }
                    Label { text: panel.valueText + " " + panel.unit; color: Theme.ink2 }
                    Item { Layout.fillWidth: true }
                    Label { text: chart.hoverText ? chart.hoverText.replace("  ·", " " + panel.unit + "  ·") : "" }
                    ToolButton { text: "✕"; onClicked: Backend.setCharted(panel.key, false) }
                }
                TimeChart {
                    id: chart
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    history: Backend.history
                    key: panel.key
                    endTime: page.endTime
                    span: range.currentValue ?? 300
                    hover: page.hover
                    lineColor: Theme.accent
                    gridColor: Theme.grid
                    textColor: Theme.ink2
                    surfaceColor: Theme.surface
                    HoverHandler {
                        onPointChanged: page.hover = Math.max(0, Math.min(1,
                            (point.position.x - chart.plotLeft) / (chart.width - chart.plotLeft - chart.plotRight)))
                        onHoveredChanged: if (!hovered) page.hover = -1
                    }
                }
            }
        }
    }
}
