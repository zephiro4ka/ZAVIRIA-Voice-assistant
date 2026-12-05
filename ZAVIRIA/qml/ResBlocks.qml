import QtQuick
import QtQuick.Layouts
import Zaviria

// Блоки окна нагрузки ([overlay] res_groups = «fps+cpu|x|y|место|экран|цвет|цвет цифр; …»):
// у каждого — живой предпоказ, что показывать, где стоит и цвет. Окна рисует ядро (Overlay.cpp).
Column {
    id: root
    spacing: Theme.s3

    readonly property var itemNames: [["fps", "FPS"], ["frame", qsTr("Кадр")], ["cpu", qsTr("Процессор")], ["ram", qsTr("Память")],
                                      ["gpu", qsTr("Видеокарта")], ["disk", qsTr("Диск")], ["net", qsTr("Сеть")]]
    readonly property var places: [{ text: qsTr("где оставлен"), value: 0 }, { text: qsTr("↖"), value: 1 }, { text: qsTr("↑"), value: 2 },
                                   { text: qsTr("↗"), value: 3 }, { text: qsTr("↙"), value: 4 }, { text: qsTr("↘"), value: 5 }]
    readonly property var colors: ["", "A78BFA", "60A5FA", "34D399", "F472B6", "FBBF24"]
    readonly property int detail: { Prefs.rev; return Number(Prefs.get("overlay/res_detail", "1")) }
    readonly property bool inRow: { Prefs.rev; return Prefs.get("overlay/res_row", "0") === "1" }
    property int tick: 0
    Timer { interval: 1000; running: root.visible; repeat: true; onTriggered: root.tick++ }

    readonly property var groups: {
        Prefs.rev
        const text = String(Prefs.get("overlay/res_groups", ""))
        const out = []
        for (const part of text.split(";")) {
            if (!part.length) continue
            const f = part.split("|")
            if (!f[0].length) continue
            out.push({ items: f[0], x: f[1] || "-1", y: f[2] || "-1", pos: Number(f[3] || 0), monitor: f[4] || "0", color: f[5] || "", values: f[6] || "" })
        }
        if (!out.length) out.push({ items: String(Prefs.get("overlay/res_items", "fps,cpu,ram,gpu")).split(",").join("+"),
                                    x: "-1", y: "-1", pos: Number(Prefs.get("overlay/res_pos", "0")), monitor: "0", color: "", values: "" })
        return out
    }
    function save(list) {
        Prefs.set("overlay/res_groups", list.filter(g => g.items.length).map(g => [g.items, g.x, g.y, g.pos, g.monitor, g.color, g.values].join("|")).join(";"))
    }
    function change(i, field, value) {
        const list = groups.map(g => Object.assign({}, g))
        list[i][field] = value
        save(list)
    }
    function toggleItem(i, key) {
        const have = groups[i].items.split("+").filter(k => k.length)
        const at = have.indexOf(key)
        if (at >= 0) { if (have.length === 1) return; have.splice(at, 1) } else have.push(key)
        change(i, "items", have.join("+"))
    }

    Repeater {
        model: root.groups
        delegate: Rectangle {
            id: card
            required property var modelData
            required property int index
            width: root.width
            height: body.implicitHeight + 2 * Theme.s3
            radius: Theme.r12
            color: Qt.alpha(Theme.ink, Theme.light ? 0.03 : 0.04)
            border.width: 1; border.color: Theme.line

            RowLayout {
                id: body
                x: Theme.s3; y: Theme.s3; width: parent.width - 2 * Theme.s3
                spacing: Theme.s4

                Image { // предпоказ: тем же кодом, что и окно на экране (Overlay::Preview), раз в секунду
                    id: plate
                    Layout.alignment: Qt.AlignTop
                    cache: false
                    asynchronous: false
                    source: "image://res/" + card.modelData.items + "|" + card.modelData.color + "|-1|" + root.tick + "_" + Prefs.rev
                    readonly property real dpr: Screen.devicePixelRatio
                    Layout.preferredWidth: implicitWidth / dpr
                    Layout.preferredHeight: implicitHeight / dpr
                    fillMode: Image.PreserveAspectFit
                    smooth: true
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Theme.s2
                    RowLayout {
                        Layout.fillWidth: true
                        Text { text: qsTr("Блок %1").arg(card.index + 1); color: Theme.ink; font.family: Theme.font; font.pixelSize: Theme.fSmall + 1; font.weight: Font.DemiBold; Layout.fillWidth: true }
                        ZButton { visible: root.groups.length > 1; text: qsTr("убрать"); danger: true
                                  onClicked: { const list = root.groups.slice(); list.splice(card.index, 1); root.save(list) } }
                    }
                    Flow { // что показывать
                        Layout.fillWidth: true
                        spacing: 6 * Theme.k
                        Repeater {
                            model: root.itemNames
                            delegate: Rectangle {
                                id: chip
                                required property var modelData
                                readonly property bool on: card.modelData.items.split("+").indexOf(modelData[0]) >= 0
                                width: chipText.implicitWidth + 20 * Theme.k; height: 28 * Theme.k
                                radius: height / 2
                                color: on ? Theme.accentSoft : chipMouse.containsMouse ? Theme.hover : "transparent"
                                border.width: 1; border.color: on ? Qt.alpha(Theme.accent, 0.5) : Theme.line
                                Behavior on color { ColorAnimation { duration: Theme.fast } }
                                Text { id: chipText; anchors.centerIn: parent; text: chip.modelData[1]; color: chip.on ? Theme.ink : Theme.inkSoft
                                       font.family: Theme.font; font.pixelSize: Theme.fSmall }
                                MouseArea { id: chipMouse; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                                            onClicked: root.toggleItem(card.index, chip.modelData[0]) }
                            }
                        }
                    }
                    Flow { // где на экране — чипы переносятся, в узкой колонке не вылезают за край
                        Layout.fillWidth: true
                        spacing: 6 * Theme.k
                        Repeater {
                            model: root.places
                            delegate: Rectangle {
                                id: place
                                required property var modelData
                                readonly property bool on: String(card.modelData.pos) === String(modelData.value)
                                width: Math.max(height, placeText.implicitWidth + 20 * Theme.k); height: 28 * Theme.k
                                radius: height / 2
                                color: on ? Theme.accentSoft : placeMouse.containsMouse ? Theme.hover : "transparent"
                                border.width: 1; border.color: on ? Qt.alpha(Theme.accent, 0.5) : Theme.line
                                Behavior on color { ColorAnimation { duration: Theme.fast } }
                                Text { id: placeText; anchors.centerIn: parent; text: place.modelData.text; color: place.on ? Theme.ink : Theme.inkSoft
                                       font.family: Theme.font; font.pixelSize: Theme.fSmall }
                                MouseArea { id: placeMouse; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                                            onClicked: root.change(card.index, "pos", place.modelData.value) }
                            }
                        }
                    }
                    Row { // цвет подписи: первый — цвет темы
                        spacing: 8 * Theme.k
                        Repeater {
                            model: root.colors
                            delegate: Rectangle {
                                id: dot
                                required property string modelData
                                readonly property bool on: card.modelData.color === modelData
                                width: 22 * Theme.k; height: width; radius: width / 2
                                color: modelData.length ? "#" + modelData : Theme.accent
                                border.width: on ? 2 : 0; border.color: Theme.ink
                                scale: dotMouse.containsMouse ? 1.1 : 1
                                Behavior on scale { NumberAnimation { duration: Theme.fast } }
                                Text { visible: !dot.modelData.length; anchors.centerIn: parent; text: "A"; color: "white"; font.pixelSize: 10 * Theme.k; font.bold: true }
                                MouseArea { id: dotMouse; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                                            onClicked: root.change(card.index, "color", dot.modelData) }
                            }
                        }
                    }
                }
            }
        }
    }

    Row {
        spacing: Theme.s2
        ZButton { text: qsTr("+ ещё блок")
                  onClicked: { const list = root.groups.slice(); list.push({ items: "cpu", x: "-1", y: "-1", pos: 0, monitor: "0", color: "", values: "" }); root.save(list) } }
        Text { anchors.verticalCenter: parent.verticalCenter; width: root.width - 160 * Theme.k; wrapMode: Text.WordWrap
               text: qsTr("На экране: тяни за подпись — показатель отделится, поднеси блок к другому — сольются")
               color: Theme.inkMuted; font.family: Theme.font; font.pixelSize: Theme.fTiny }
    }
}
