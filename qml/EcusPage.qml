import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import P407

// Lijevo računala nađena skeniranjem, desno odabrano: greške, vrijednosti uživo i graf.
SplitView {
    id: page
    property bool active
    property int selected: 0        // adresa zahtjeva; 0 = ništa
    property int view: 0            // 0 greške, 1 vrijednosti, 2 graf
    readonly property var ecu: Backend.faults.find(e => e.req === selected) ?? null
    readonly property bool isBsi: selected === 0x752
    readonly property bool linked: ecu !== null && (ecu.pins === "6/14" ? Backend.isActive : Backend.bsiActive)
    // BSI se čita stalno, osim dok se čita neko drugo računalo na istom paru.
    readonly property bool bsiPaused: Backend.watchedEcu !== 0
        && Backend.faults.some(e => e.req === Backend.watchedEcu && e.pins === "3/8")
    readonly property bool watching: isBsi ? linked && !bsiPaused : selected !== 0 && Backend.watchedEcu === selected

    // Poruka o zadnjem čitanju pripada računalu na kojem je pokrenuto.
    property int lastWatched: 0
    Connections {
        target: Backend
        function onWatchChanged() {
            if (Backend.watchedEcu)
                page.lastWatched = Backend.watchedEcu
        }
    }

    function open(req, view) {
        selected = req
        page.view = view
        if (view > 0)
            Backend.watchEcu(req)
    }

    ColumnLayout {
        SplitView.preferredWidth: 290
        SplitView.minimumWidth: 220
        spacing: 0
        ColumnLayout {
            Layout.fillWidth: true
            Layout.margins: 8
            Button {
                Layout.fillWidth: true
                text: "Skeniraj računala"
                highlighted: true
                enabled: (Backend.bsiActive || Backend.isActive) && !Backend.readingFaults
                onClicked: Backend.scan()
                ToolTip.visible: hovered
                ToolTip.text: "Pita sva računala na spojenom paru pinova za broj dijela i greške"
            }
            Button {
                Layout.fillWidth: true
                text: "Greške: samo BSI, motor i ABS"
                enabled: (Backend.bsiActive || Backend.isActive) && !Backend.readingFaults
                onClicked: Backend.readFaults()
            }
        }
        Label {
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            Layout.bottomMargin: 8
            visible: text !== ""
            wrapMode: Text.WordWrap
            color: Backend.faultsError !== "" ? Theme.critical : Theme.ink2
            text: Backend.faultsError !== "" ? Backend.faultsError
                : Backend.scanText !== "" ? "Skeniram  " + Backend.scanText
                : Backend.readingFaults ? "Čitam…"
                : Backend.faults.length === 0 ? "Popis se puni skeniranjem. Skeniraj samo dok auto stoji." : ""
        }
        ListView {
            id: side
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: Backend.faults
            ScrollBar.vertical: ScrollBar { }
            delegate: ItemDelegate {
                id: item
                required property var modelData
                readonly property int count: (modelData.items ?? []).length
                width: side.width
                highlighted: page.selected === modelData.req
                onClicked: page.selected = modelData.req
                contentItem: RowLayout {
                    spacing: 8
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Label {
                            Layout.fillWidth: true
                            text: item.modelData.ecu
                            font.bold: true
                            elide: Text.ElideRight
                            color: item.highlighted ? "#ffffff" : Theme.ink
                        }
                        Label {
                            Layout.fillWidth: true
                            text: "pinovi " + item.modelData.pins + (item.modelData.part ? "  ·  " + item.modelData.part : "")
                            font.pixelSize: 11
                            elide: Text.ElideRight
                            color: item.highlighted ? "#ffffff" : Theme.ink2
                        }
                    }
                    Label {
                        visible: Backend.watchedEcu === item.modelData.req
                        text: "● uživo"
                        color: item.highlighted ? "#ffffff" : Theme.good
                    }
                    Label {
                        text: item.modelData.error ? "✕" : item.count ? "▲ " + item.count : "✓"
                        color: item.highlighted ? "#ffffff" : Theme.ink
                    }
                }
            }
        }
        Label {
            Layout.fillWidth: true
            Layout.margins: 12
            visible: Backend.absentEcus.length > 0
            wrapMode: Text.WordWrap
            color: Theme.ink2
            font.pixelSize: 11
            text: "Nisu odgovorila: " + Backend.absentEcus.join(", ")
        }
    }

    Item {
        SplitView.fillWidth: true

        Label {
            anchors.centerIn: parent
            visible: page.ecu === null
            color: Theme.ink2
            text: Backend.faults.length ? "Odaberi računalo s popisa." : "Skeniraj računala pa odaberi jedno s popisa."
        }

        ColumnLayout {
            anchors.fill: parent
            visible: page.ecu !== null
            spacing: 0

            RowLayout {
                Layout.fillWidth: true
                Layout.margins: 8
                spacing: 12
                Label {
                    Layout.fillWidth: true
                    Layout.leftMargin: 4
                    text: page.ecu?.ecu ?? ""
                    font { pixelSize: 18; bold: true }
                    elide: Text.ElideRight
                }
                Button {
                    text: "Pročitaj greške"
                    enabled: page.linked && !Backend.readingFaults
                    onClicked: {
                        page.view = 0
                        Backend.readEcu(page.selected)
                    }
                }
                Button {
                    readonly property bool running: page.watching && !page.isBsi
                    text: running ? "■ Zaustavi čitanje" : "▶ Čitaj uživo"
                    visible: !page.isBsi || page.bsiPaused
                    enabled: running || (page.linked && Backend.hasLiveData(page.selected))
                    onClicked: {
                        if (running) {
                            Backend.stopWatching()
                        } else {
                            Backend.watchEcu(page.selected)
                            if (page.view === 0)
                                page.view = 1
                        }
                    }
                }
            }
            Label {
                Layout.fillWidth: true
                Layout.leftMargin: 12
                Layout.rightMargin: 12
                Layout.bottomMargin: 6
                wrapMode: Text.WordWrap
                color: Theme.ink2
                text: {
                    if (!page.linked)
                        return "Za čitanje se spoji na pinove " + (page.ecu?.pins ?? "") + ". Prikazano je zadnje poznato stanje."
                    if (page.isBsi)
                        return page.bsiPaused ? "▲ Podaci BSI-a miruju dok se čita drugo računalo." : "● BSI se čita stalno."
                    if (!Backend.hasLiveData(page.selected))
                        return "Za ovo računalo nema opisanih živih podataka, čitaju se samo greške."
                    if (page.lastWatched === page.selected && Backend.watchText !== "")
                        return ["○", "…", "●", "▲", "✕"][Backend.watchLevel] + " " + Backend.watchText
                    return "Čitanje uživo nije pokrenuto. Koristi ga samo dok auto stoji."
                }
            }
            TabBar {
                id: tabs
                Layout.fillWidth: true
                currentIndex: page.view
                onCurrentIndexChanged: page.view = currentIndex
                TabButton { text: "Greške" }
                TabButton { text: "Vrijednosti uživo" }
                TabButton { text: "Graf" }
            }
            StackLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                currentIndex: page.view

                ScrollView {
                    id: faultScroll
                    contentWidth: availableWidth
                    padding: 8
                    FaultCard {
                        width: faultScroll.availableWidth
                        modelData: page.ecu ?? ({})
                    }
                }

                ColumnLayout {
                    spacing: 0
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.margins: 8
                        spacing: 12
                        TextField {
                            id: search
                            Layout.fillWidth: true
                            placeholderText: "Traži po nazivu; ∿ dodaje vrijednost na graf"
                        }
                        Label { text: values.count; color: Theme.ink2 }
                    }
                    ParameterList {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        active: page.active && page.view === 1
                        opacity: page.watching ? 1 : 0.55
                        model: ParameterFilter {
                            id: values
                            sourceModel: Backend.parameters
                            group: page.selected ? Backend.ecuGroup(page.selected) : "-"
                            search: search.text
                        }
                        Label {
                            anchors.centerIn: parent
                            visible: values.count === 0
                            color: Theme.ink2
                            text: page.watching ? "Čekam podatke…" : "Nema pročitanih vrijednosti."
                        }
                    }
                }

                ChartList {
                    active: page.active && page.view === 2
                    group: page.selected ? Backend.ecuGroup(page.selected) : "-"
                    hint: "Vrijednosti dodaješ oznakom ∿ na kartici Vrijednosti uživo."
                }
            }
        }
    }
}
