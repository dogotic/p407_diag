import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import P407

// Lijevo računala nađena skeniranjem, desno odabrano: greške, vrijednosti uživo i graf.
SplitView {
    id: page
    property bool active
    property string startVin
    property string problem         // zašto CAN nije spreman
    property int selected: 0        // adresa zahtjeva; 0 = ništa
    property int view: 0            // 0 greške, 1 vrijednosti, 2 graf
    readonly property var ecu: Backend.faults.find(e => e.req === selected) ?? null
    readonly property bool isBsi: selected === 0x752
    readonly property bool linked: ecu !== null && (ecu.pins === "6/14" ? Backend.isActive : Backend.bsiActive)
    // BSI se čita stalno, osim dok se čita neko drugo računalo na istom paru.
    readonly property bool bsiPaused: Backend.watchedEcu !== 0
        && Backend.faults.some(e => e.req === Backend.watchedEcu && e.pins === "3/8")
    readonly property bool watching: isBsi ? linked && !bsiPaused : selected !== 0 && Backend.watchedEcu === selected

    // Grupa parametara odabranog računala; prazno = sve.
    property string group
    onSelectedChanged: group = ""
    // Brže osvježavanje: BSI u petlji čita samo odabranu zonu.
    readonly property string focusGroup: active && view === 1 && focusBox.visible && focusBox.checked ? group : ""
    onFocusGroupChanged: Backend.setFocusGroup(focusGroup)

    // Poruka o zadnjem čitanju pripada računalu na kojem je pokrenuto.
    property int lastWatched: 0
    Connections {
        target: Backend
        function onWatchChanged() {
            if (Backend.watchedEcu)
                page.lastWatched = Backend.watchedEcu
        }
    }

    function hex(id) { return Number(id).toString(16).toUpperCase() }
    function open(req, view) {
        selected = req
        page.view = view
        if (view > 0)
            Backend.watchEcu(req)
    }

    ColumnLayout {
        SplitView.preferredWidth: 330
        SplitView.minimumWidth: 280
        spacing: 0
        GridLayout {
            Layout.fillWidth: true
            Layout.margins: 8
            columns: 2
            Label { Layout.columnSpan: 2; text: "VIN auta (upiši ili odaberi spremljeni)"; color: Theme.ink2 }
            ComboBox {
                id: vinBox
                Layout.fillWidth: true
                editable: true
                model: Backend.savedVins
                Component.onCompleted: editText = page.startVin || Backend.vin || Backend.lastVin
                onAccepted: Backend.openCar(editText)
                onActivated: Backend.openCar(currentText)
                Connections {
                    target: Backend
                    property string shown
                    function onCarChanged() {
                        if (Backend.vin !== shown)
                            Qt.callLater(() => vinBox.editText = Backend.vin)
                        shown = Backend.vin
                    }
                }
                ToolTip.visible: hovered
                ToolTip.text: "VIN auta: upiši ga ili odaberi spremljeni. Na pinovima 3/8 pročita se sam iz BSI-a."
            }
            Button {
                text: "Učitaj"
                enabled: vinBox.editText.trim() !== "" && !Backend.readingFaults
                onClicked: Backend.openCar(vinBox.editText)
            }
            ComboBox {
                id: pairBox
                Layout.fillWidth: true
                textRole: "text"
                valueRole: "value"
                enabled: Backend.pendingScan === "" && !Backend.readingFaults
                model: [{ text: "CAN_1 (6/14)", value: "is" }, { text: "CAN_2 (3/8)", value: "bsi" }]
            }
            Button {
                readonly property bool pending: Backend.pendingScan !== ""
                text: pending ? "Odustani" : "SYSTEM SCAN"
                highlighted: !pending
                enabled: pending || (Backend.interfaces.some(i => i.up) && !Backend.readingFaults)
                onClicked: pending ? Backend.cancelScan() : Backend.systemScan(pairBox.currentValue)
                ToolTip.visible: hovered
                ToolTip.text: "Nađi sva računala na odabranom paru i zamijeni spremljeni popis za taj par"
            }
            Button {
                Layout.columnSpan: 2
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
            color: Backend.faultsError || Backend.carError ? Theme.critical : Theme.ink2
            text: Backend.carError ? Backend.carError
                : Backend.faultsError !== "" ? Backend.faultsError
                : Backend.pendingScan === "is" ? "Čekam promet na pinovima 6/14… Ako su žice na 3/8, prebaci ih s ugašenim kontaktom."
                : Backend.pendingScan === "bsi" ? "Čekam BSI na pinovima 3/8… Ako su žice na 6/14, prebaci ih s ugašenim kontaktom."
                : Backend.scanText !== "" ? "Skeniram  " + Backend.scanText
                : Backend.readingFaults ? "Čitam…"
                : Backend.carText ? Backend.carText
                : !Backend.faults.some(e => !e.heard) ? "Učitaj spremljeni auto po VIN-u ili pokreni SYSTEM SCAN. Skeniraj samo dok auto stoji." : ""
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
                            text: "ID " + page.hex(item.modelData.req) + "/" + page.hex(item.modelData.resp) + "  ·  " + item.modelData.pins
                                + (item.modelData.part ? "  ·  " + item.modelData.part : "")
                                + (item.modelData.heard ? "  ·  nije skenirano" : "")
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
                        text: item.modelData.error ? "✕" : item.count ? "▲ " + item.count : item.modelData.time ? "✓" : ""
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
            visible: page.ecu === null && !connectHelp.visible
            color: Theme.ink2
            text: Backend.faults.length ? "Odaberi računalo s popisa." : "Učitaj auto po VIN-u ili pokreni SYSTEM SCAN."
        }
        ConnectHelp {
            id: connectHelp
            anchors.centerIn: parent
            width: Math.min(implicitWidth, parent.width - 24)
            visible: page.ecu === null && !Backend.connected && page.problem !== ""
            mode: "auto"
            problem: page.problem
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
                    text: page.ecu ? page.ecu.ecu + "  (ID " + page.hex(page.ecu.req) + ")" : ""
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
                    text: "Obriši greške…"
                    enabled: page.linked && !Backend.readingFaults
                    onClicked: {
                        clearDialog.req = page.selected
                        clearDialog.ecuName = page.ecu.ecu
                        clearDialog.pins = page.ecu.pins
                        clearDialog.open()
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
                    if (page.isBsi && !page.linked && Backend.isActive)
                        return "▲ Vidi se samo ono što BSI šalje na pinove 6/14. Za sve njegove parametre spoji se na 3/8."
                    if (!page.linked)
                        return "Za čitanje se spoji na pinove " + (page.ecu?.pins ?? "") + ". Prikazano je zadnje poznato stanje."
                    if (page.isBsi)
                        return page.bsiPaused ? "▲ Podaci BSI-a miruju dok se čita drugo računalo." : "● BSI se čita stalno."
                    if (!Backend.hasLiveData(page.selected))
                        return page.ecu.pins === "6/14" ? "● Prikazano je ono što računalo samo šalje; dijagnostičke vrijednosti nisu opisane."
                                                         : "Za ovo računalo nema opisanih živih podataka, čitaju se samo greške."
                    if (page.lastWatched === page.selected && Backend.watchText !== "")
                        return ["○", "…", "●", "▲", "✕"][Backend.watchLevel] + " " + Backend.watchText
                    return page.ecu.pins === "6/14" ? "● Prikazano je ono što računalo samo šalje. „Čitaj uživo“ dodaje dijagnostičke vrijednosti; koristi ga samo dok auto stoji."
                                                    : "Čitanje uživo nije pokrenuto. Koristi ga samo dok auto stoji."
                }
            }
            Label {
                Layout.fillWidth: true
                Layout.leftMargin: 12
                Layout.rightMargin: 12
                Layout.bottomMargin: 6
                visible: Backend.clearResult.req === page.selected && !Backend.readingFaults
                wrapMode: Text.WordWrap
                font.bold: true
                text: visible ? (Backend.clearResult.ok ? "✓ " : "✕ ") + Backend.clearResult.text : ""
            }
            TabBar {
                id: tabs
                Layout.fillWidth: true
                currentIndex: page.view
                onCurrentIndexChanged: page.view = currentIndex
                TabButton { text: "Greške" }
                TabButton { text: "Parametri uživo" }
                TabButton { text: "Graf uživo" }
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
                        ComboBox {
                            id: groupBox
                            Layout.preferredWidth: 250
                            textRole: "name"
                            valueRole: "id"
                            model: [{ id: "", name: "Sve grupe" }].concat(Backend.groups.filter(g => g.ecu === page.selected))
                            function sync() { currentIndex = Math.max(0, indexOfValue(page.group)) }
                            onModelChanged: Qt.callLater(sync)
                            onActivated: page.group = currentValue
                            Connections {
                                target: page
                                function onGroupChanged() { Qt.callLater(groupBox.sync) }
                            }
                        }
                        TextField {
                            id: search
                            Layout.fillWidth: true
                            placeholderText: "Traži po nazivu; ∿ dodaje vrijednost na graf"
                        }
                        CheckBox { id: changedBox; text: "Samo promijenjeno" }
                        CheckBox {
                            id: focusBox
                            visible: page.isBsi && Backend.bsiActive && page.group.startsWith("BSI/")
                                && Backend.groups.some(g => g.id === page.group && g.live)
                            text: "Čitaj samo ovu grupu"
                            ToolTip.visible: hovered
                            ToolTip.text: "Brže osvježavanje; ostale grupe miruju dok je ova kartica otvorena"
                        }
                        Label { text: values.count; color: Theme.ink2 }
                    }
                    ParameterList {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        active: page.active && page.view === 1
                        bsiLive: Backend.bsiActive && !page.bsiPaused
                        zonesLive: page.watching
                        model: ParameterFilter {
                            id: values
                            sourceModel: Backend.parameters
                            ecu: page.selected
                            group: page.group
                            search: search.text
                            changedOnly: changedBox.checked
                        }
                        Label {
                            anchors.centerIn: parent
                            visible: values.count === 0
                            color: Theme.ink2
                            text: search.text || changedBox.checked ? "Nijedna vrijednost ne odgovara filtru."
                                : page.watching ? "Čekam podatke…"
                                : page.linked && Backend.hasLiveData(page.selected) ? "Klikni „Čitaj uživo“ za vrijednosti ovog računala."
                                : "Nema pročitanih vrijednosti."
                        }
                    }
                }

                ChartList {
                    active: page.active && page.view === 2
                    ecu: page.selected
                }
            }
        }
    }

    Dialog {
        id: clearDialog
        property int req
        property string ecuName
        property string pins
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 480
        modal: true
        title: "Brisanje grešaka: " + ecuName
        ColumnLayout {
            anchors.fill: parent
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: "Obrisat će se sve greške u ovom računalu. Prije brisanja aplikacija ih pročita i zapiše u povijest, a nakon brisanja pročita ponovo.\n\n"
                    + "Kontakt mora biti uključen, motor ugašen, a auto mora stajati."
                    + (clearDialog.pins === "3/8" && !Backend.isActive ? "\n\n▲ Na pinovima 3/8 aplikacija ne vidi brzinu, pa sam provjeri da auto stoji." : "")
            }
        }
        footer: DialogButtonBox {
            Button { text: "Odustani"; DialogButtonBox.buttonRole: DialogButtonBox.RejectRole }
            Button { text: "Obriši greške"; DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole }
        }
        onAccepted: {
            page.view = 0
            Backend.clearEcu(req)
        }
    }
}
