import QtQuick
import QtQuick.Controls.Basic
import Zaviria

// Строка таблицы «Процессы»: группа (стрелка, название, число процессов) или процесс внутри (галочка, имя, pid).
// Крестик «закрыть» — только у строки под мышкой и только у своих программ; без подтверждения (её выбор).
Item {
    id: root
    required property var modelData
    property var cols: []
    property var fmt
    property var heat
    property bool expanded: false
    property bool checked: false
    signal toggleOpen()
    signal togglePick()
    signal end(var pids)
    readonly property bool group: modelData.group
    readonly property var v: group ? modelData.g : modelData.p
    height: (group ? 36 : 32) * Theme.k

    Rectangle {
        anchors.fill: parent; anchors.topMargin: 1; anchors.bottomMargin: 1
        radius: 12 * Theme.k
        color: hover.hovered ? Qt.alpha(Theme.ink, Theme.light ? 0.05 : 0.06) : root.expanded ? Qt.alpha(Theme.accent, 0.06) : "transparent"
        border.width: hover.hovered ? 1 : 0; border.color: Qt.alpha(Theme.ink, 0.06)
        Behavior on color { ColorAnimation { duration: Theme.normal } }
    }
    Rectangle { // процессы раскрытой группы — тонкая линия-ветка слева
        visible: !root.group
        x: Theme.s2 + 7 * Theme.k; width: 2; radius: 1
        height: parent.height; color: Qt.alpha(Theme.ava, 0.35)
    }
    HoverHandler { id: hover }
    TapHandler { onTapped: root.group ? root.toggleOpen() : root.togglePick() }

    Icon {
        visible: root.group && root.modelData.g.count > 1
        x: Theme.s2; anchors.verticalCenter: parent.verticalCenter
        name: "chevronRight"; size: 16 * Theme.k; color: Theme.inkMuted
        rotation: root.expanded ? 90 : 0
        Behavior on rotation { NumberAnimation { duration: Theme.fast } }
    }
    Rectangle { // галочка процесса
        visible: !root.group
        x: 34 * Theme.k; anchors.verticalCenter: parent.verticalCenter
        width: 16 * Theme.k; height: width; radius: 4
        color: root.checked ? Theme.accent : "transparent"
        border.width: root.checked ? 0 : 1.5; border.color: Theme.inkMuted
        Icon { anchors.centerIn: parent; visible: root.checked; name: "check"; size: 13 * Theme.k; color: "white" }
    }
    Column {
        x: root.group ? 32 * Theme.k : 60 * Theme.k
        anchors.verticalCenter: parent.verticalCenter
        width: cells.x - x - Theme.s2
        Text {
            width: parent.width; elide: Text.ElideRight
            text: root.group ? root.v.title : root.v.name + "  ·  " + root.v.pid
            font.family: Theme.font; font.pixelSize: (root.group ? 13.5 : 12.5) * Theme.k
            font.weight: root.group ? Font.DemiBold : Font.Normal
            color: root.group ? Theme.ink : Theme.inkSoft
        }
        Text {
            visible: !root.group && root.v.services.length > 0
            width: parent.width; elide: Text.ElideRight
            text: root.group ? "" : root.v.services
            font.family: Theme.font; font.pixelSize: 11 * Theme.k; color: Theme.inkMuted
        }
    }
    Row {
        id: cells
        anchors.right: parent.right; anchors.rightMargin: 36 * Theme.k - Theme.s2 + Theme.s4
        height: parent.height
        Repeater {
            model: root.cols
            Text {
                required property var modelData
                width: modelData.w; height: cells.height
                horizontalAlignment: Text.AlignRight; verticalAlignment: Text.AlignVCenter
                rightPadding: Theme.s2
                readonly property real val: modelData.field === "count" ? (root.group ? root.v.count : 1) : root.v[modelData.field]
                text: modelData.field === "count" && !root.group ? "" : root.fmt(modelData.field, val)
                font.family: Theme.font; font.pixelSize: 13 * Theme.k; font.features: { "tnum": 1 }
                color: Qt.tint(root.group ? Theme.ink : Theme.inkSoft, Qt.alpha("#FFC48A", 0.8 * root.heat(modelData.field, val)))
                Rectangle { // полоска нагрузки под цифрой: длиннее и теплее — тяжелее
                    id: hbar
                    visible: root.group && modelData.field !== "count"
                    readonly property real k: root.heat(modelData.field, parent.val)
                    anchors.right: parent.right; anchors.rightMargin: Theme.s2
                    anchors.bottom: parent.bottom; anchors.bottomMargin: 5 * Theme.k
                    height: 2; radius: 1
                    width: Math.max(k > 0.02 ? 4 : 0, (parent.width - Theme.s4) * 0.7 * k)
                    gradient: Gradient { orientation: Gradient.Horizontal
                        GradientStop { position: 0; color: Qt.alpha(Theme.ava, 0.15) }
                        GradientStop { position: 1; color: Qt.tint(Theme.ava, Qt.alpha("#FFC48A", hbar.k)) } }
                    Behavior on width { NumberAnimation { duration: Theme.large; easing.type: Theme.ease } }
                }
            }
        }
    }
    IconButton {
        anchors.right: parent.right; anchors.rightMargin: Theme.s1; anchors.verticalCenter: parent.verticalCenter
        diameter: 26 * Theme.k; glyph: "close"
        visible: (root.group ? root.v.canClose : root.modelData.g.canClose) && (hover.hovered || hovered)
        tip: root.group ? qsTr("закрыть программу") : qsTr("завершить")
        onClicked: root.end(root.group ? root.v.processes.map(p => p.pid) : [root.v.pid])
    }
}
