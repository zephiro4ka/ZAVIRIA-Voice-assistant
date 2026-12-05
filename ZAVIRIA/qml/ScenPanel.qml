import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Zaviria

// Панель параметров выбранного блока (368): шапка со значком, поля по виду блока, куда дальше, внизу — проверить, копия, удалить.
Item {
    id: root
    property var b: null
    property var meta
    property int index: 0
    property int total: 0
    signal closed()
    signal removed()
    signal duplicated(int id)
    readonly property var m: b ? meta.step(b.step) : ({})
    readonly property int st: b ? b.step : -1

    function set(key, value) { if (root.b) Scen.setField(root.b.id, key, value) }

    Rectangle {
        anchors.fill: parent
        radius: Theme.r20
        color: Theme.light ? Qt.rgba(1, 1, 1, 0.78) : Qt.rgba(1, 1, 1, 0.045)
        border.width: 1; border.color: Theme.line
    }

    Item {
        id: head
        width: parent.width; height: 84
        Rectangle {
            id: badge
            x: Theme.s5; anchors.verticalCenter: parent.verticalCenter
            width: 44; height: 44; radius: 22
            readonly property var g: root.b ? Prefs.glyphById(root.m.glyph, root.m.tone) : ({ src: "", tone: "transparent" })
            color: Qt.alpha(g.tone, 0.16)
            Image { anchors.centerIn: parent; source: badge.g.src; sourceSize: Qt.size(22, 22); width: 22; height: 22 }
        }
        Column {
            anchors.left: badge.right; anchors.leftMargin: Theme.s3; anchors.right: closeBtn.left
            anchors.verticalCenter: parent.verticalCenter
            Text { width: parent.width; elide: Text.ElideRight; text: root.m.name || ""; font.family: Theme.font; font.pixelSize: 18 * Theme.k; font.weight: Font.DemiBold; color: Theme.ink }
            Text {
                text: root.b && root.b.trigger ? qsTr("С чего начинается") : qsTr("Шаг %1 из %2 · %3").arg(root.index).arg(root.total).arg(root.meta.groupName(root.m.group))
                font.family: Theme.font; font.pixelSize: 13 * Theme.k; color: Theme.inkMuted
            }
        }
        IconButton { id: closeBtn; anchors.right: parent.right; anchors.rightMargin: Theme.s4; anchors.verticalCenter: parent.verticalCenter; glyph: "close"; tip: qsTr("закрыть"); onClicked: root.closed() }
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.line }
    }

    component Lbl: Text { font.family: Theme.font; font.pixelSize: 14 * Theme.k; font.weight: Font.DemiBold; color: Theme.ink; topPadding: Theme.s2 }
    component Note: Text { width: parent.width; wrapMode: Text.WordWrap; font.family: Theme.font; font.pixelSize: 12.5 * Theme.k; color: Theme.inkMuted }
    component Field: ZField { width: parent.width }

    Flickable {
        id: panelFlick
        anchors.top: head.bottom; anchors.bottom: foot.top
        SmoothWheel { flick: panelFlick }
        width: parent.width
        contentHeight: fields.implicitHeight + Theme.s6
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        Column {
            id: fields
            x: Theme.s5; y: Theme.s4
            width: root.width - 2 * Theme.s5
            spacing: Theme.s2
            visible: root.b !== null

            // ── что открыть: программа или ссылка
            Lbl { visible: root.st === 0 || root.st === 1; text: qsTr("Что открыть") }
            Segmented {
                visible: root.st === 0 || root.st === 1; width: parent.width
                model: [{ text: qsTr("Программу"), value: 0 }, { text: qsTr("Ссылку"), value: 1 }]
                value: root.st; onPicked: (v) => root.set("step", v)
            }
            // ── главное текстовое поле
            Lbl { visible: root.meta.textLabel(root.st).length > 0; text: root.meta.textLabel(root.st) }
            Field {
                visible: root.meta.textLabel(root.st).length > 0
                value: root.b ? root.b.text : ""
                placeholderText: root.meta.textHint(root.st)
                onCommitted: (t) => root.set("text", t)
            }
            Row { // переменные: вставить в текст
                visible: [6, 9, 11, 15, 16, 19, 22].indexOf(root.st) >= 0
                spacing: Theme.s1 + 2
                Repeater {
                    model: ["{ответ}", "{шаг}"]
                    AbstractButton {
                        id: chip
                        required property string modelData
                        implicitWidth: ct.implicitWidth + 16; implicitHeight: 26
                        hoverEnabled: true
                        background: Rectangle { radius: 7; color: chip.hovered ? Theme.accentSoft : Qt.alpha(Theme.accent, 0.08) }
                        contentItem: Text { id: ct; text: chip.modelData; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; font.family: "Cascadia Mono"; font.pixelSize: 12 * Theme.k; color: Theme.accent }
                        onClicked: root.set("text", (root.b.text || "") + chip.modelData)
                    }
                }
            }
            Note { visible: root.st === 8; text: qsTr("Работает везде, даже когда окно ZAVIRIA свёрнуто") }
            Note { visible: root.st === 21 || root.st === 22; text: qsTr("Уходит в окно, которое сейчас впереди") }
            Note { visible: root.st === 7; text: qsTr("Можно несколько, через запятую") }

            // ── условие
            Dropdown {
                visible: root.st === 9; width: parent.width
                model: root.meta.ops.map((t, i) => ({ text: t, value: i }))
                value: root.b ? root.b.position : 0; onPicked: (v) => root.set("position", v)
            }
            // ── второе поле
            Lbl { visible: root.meta.extraLabel(root.st, root.b).length > 0; text: root.meta.extraLabel(root.st, root.b) }
            Field {
                visible: root.meta.extraLabel(root.st, root.b).length > 0
                value: root.b ? root.b.extra : ""
                placeholderText: root.meta.extraHint(root.st)
                onCommitted: (t) => root.set("extra", t)
            }
            Note { visible: root.st === 11; text: qsTr("У каждого варианта свой выход, последний — «иначе»") }

            // ── числа
            Lbl { visible: [3, 5, 10, 21].indexOf(root.st) >= 0; text: root.st === 3 ? qsTr("Громкость") : root.st === 5 ? qsTr("Сколько ждать") : qsTr("Сколько раз") }
            ZSlider {
                visible: [3, 5, 10, 21].indexOf(root.st) >= 0; width: parent.width
                from: root.st === 3 ? 0 : 1; to: root.st === 3 ? 100 : root.st === 5 ? 300 : 100
                fmt: root.st === 3 ? "%1 %" : root.st === 5 ? qsTr("%1 с") : qsTr("%1 раз")
                value: root.b ? root.b.number : 0; onMoved: (v) => root.set("number", Math.round(v))
            }
            Note { visible: root.st === 10; text: qsTr("Первый выход — что повторять, второй — что потом; номер круга — {шаг}") }
            Segmented {
                visible: root.st === 4; width: parent.width
                model: root.meta.media.map((t, i) => ({ text: t, value: i }))
                value: root.b ? root.b.number : 0; onPicked: (v) => root.set("number", v)
            }
            Segmented {
                visible: root.st === 14; width: parent.width
                model: root.meta.mute.map((t, i) => ({ text: t, value: i }))
                value: root.b ? root.b.position : 0; onPicked: (v) => root.set("position", v)
            }

            // ── где: монитор и положение окна
            Lbl { visible: root.st === 1 || root.st === 2; text: qsTr("Где открыть") }
            Dropdown {
                visible: (root.st === 1 || root.st === 2) && Scen.monitors > 1; width: parent.width
                model: Array.from({ length: Scen.monitors }, (_, i) => ({ text: qsTr("Монитор %1").arg(i + 1), value: i + 1 }))
                value: root.b ? root.b.monitor : 1; onPicked: (v) => root.set("monitor", v)
            }
            Dropdown {
                visible: root.st === 1 || root.st === 2; width: parent.width
                model: root.meta.positions.map((t, i) => ({ text: t, value: i }))
                value: root.b ? root.b.position : 0; onPicked: (v) => root.set("position", v)
            }
            Note { visible: root.st === 17; text: qsTr("Снимок ляжет в «Изображения\\ZAVIRIA», путь — в {ответ}") }
            Note { visible: root.st === 13; text: qsTr("Просто передаёт ход дальше — удобно, чтобы собрать стрелки в одну") }

            // ── куда дальше: связи с крестиком
            Lbl { visible: links.count > 0; text: qsTr("Дальше"); topPadding: Theme.s4 }
            Repeater {
                id: links
                model: root.b ? root.meta.linksOf(root.b) : []
                Item {
                    id: lk
                    required property var modelData
                    width: fields.width; height: 32
                    Rectangle { anchors.fill: parent; radius: Theme.r8; color: lh.hovered ? Theme.hover : "transparent" }
                    HoverHandler { id: lh }
                    Text {
                        x: Theme.s2; anchors.verticalCenter: parent.verticalCenter; width: parent.width - 44; elide: Text.ElideRight
                        text: (lk.modelData.label ? lk.modelData.label + " → " : "→ ") + lk.modelData.name
                        font.family: Theme.font; font.pixelSize: 13.5 * Theme.k; color: Theme.inkSoft
                    }
                    IconButton {
                        anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
                        diameter: 26; glyph: "close"; tip: qsTr("убрать связь")
                        onClicked: Scen.unlink(root.b.id, lk.modelData.port, lk.modelData.to)
                    }
                }
            }
            Note { visible: root.b && !root.b.trigger && links.count === 0; text: qsTr("Чтобы связать с другим шагом, протяни линию от кружка внизу карточки") }
        }
    }

    Item {
        id: foot
        anchors.bottom: parent.bottom
        width: parent.width; height: 64
        Rectangle { width: parent.width; height: 1; color: Theme.line }
        ZButton {
            x: Theme.s4; anchors.verticalCenter: parent.verticalCenter
            visible: root.b && !root.b.trigger
            text: qsTr("Проверить шаг"); onClicked: Scen.testStep(root.b.id)
        }
        Row {
            anchors.right: parent.right; anchors.rightMargin: Theme.s4; anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.s1
            IconButton { glyph: "copy"; diameter: 34; tip: qsTr("копия шага"); onClicked: root.duplicated(Scen.duplicate(root.b.id)) }
            IconButton { glyph: "trash"; diameter: 34; tip: qsTr("удалить шаг"); onClicked: { Scen.removeBlock(root.b.id); root.removed() } }
        }
    }
}
