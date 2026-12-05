import QtQuick
import Zaviria

// Карточка блока на холсте 320×68: значок в кружке цвета группы, название и что сделает. Вход сверху, выходы снизу.
// Тянуть карточку — двигать; тянуть кружок выхода — провести связь к другой карточке.
// Просто щелчок ничего не делает; нажать и подержать — открыть настройки блока (по кромке бежит заполнение).
Item {
    id: root
    required property var b
    property var meta
    property bool selected: false
    property real zoom: 1
    signal picked()
    signal moving(real x, real y)
    signal moved(real x, real y)
    signal linkDrag(int port, point at, bool done)
    width: 320; height: 68
    readonly property var m: meta.step(b.step)
    readonly property var ports: meta.ports(b)

    Text {
        visible: root.b.trigger
        y: -15; x: Theme.s4
        text: qsTr("КОГДА"); font.family: Theme.font; font.pixelSize: 10.5 * Theme.k; font.weight: Font.Bold; font.letterSpacing: 0.8
        color: Prefs.glyphById(0, 5).tone
    }
    Rectangle {
        anchors.fill: parent
        radius: Theme.r12
        color: Theme.light ? Qt.rgba(1, 1, 1, 0.92) : Qt.lighter(Theme.surface, hover.hovered ? 1.22 : 1.12)
        border.width: root.selected ? 1.5 : 1
        border.color: root.selected ? Theme.accent : Theme.line
        Behavior on color { ColorAnimation { duration: Theme.fast } }
        Rectangle { // мягкое свечение выбранного
            visible: root.selected
            anchors.fill: parent; anchors.margins: -4; radius: Theme.r12 + 4
            color: "transparent"; border.width: 3; border.color: Qt.alpha(Theme.accent, 0.18)
        }
    }
    Rectangle {
        id: badge
        x: Theme.s4; anchors.verticalCenter: parent.verticalCenter
        width: 36; height: 36; radius: 18
        readonly property var g: Prefs.glyphById(root.m.glyph, root.m.tone)
        color: Qt.alpha(g.tone, 0.16)
        Image { anchors.centerIn: parent; source: badge.g.src; sourceSize: Qt.size(20, 20); width: 20; height: 20 }
    }
    Column {
        anchors.left: badge.right; anchors.leftMargin: Theme.s3
        anchors.right: parent.right; anchors.rightMargin: Theme.s4
        anchors.verticalCenter: parent.verticalCenter
        spacing: 2
        Text {
            width: parent.width; elide: Text.ElideRight
            text: root.b.title || root.m.name
            font.family: Theme.font; font.pixelSize: 15 * Theme.k; font.weight: Font.DemiBold; color: Theme.ink
        }
        Text {
            width: parent.width; elide: Text.ElideRight
            visible: text.length > 0
            text: root.meta.describe(root.b)
            font.family: Theme.font; font.pixelSize: 13 * Theme.k; color: Theme.inkSoft
        }
    }

    HoverHandler { id: hover; cursorShape: drag.active ? Qt.ClosedHandCursor : Qt.PointingHandCursor }
    TapHandler {
        id: hold
        longPressThreshold: 0.45
        // зажал и тащишь — перенос; зажал и отпустил на месте или двойной щелчок — настройки шага
        property bool armed: false
        property bool dragged: false
        onLongPressed: armed = true
        onDoubleTapped: root.picked()
        onPressedChanged: {
            if (pressed) { armed = false; dragged = false; return }
            if (armed && !dragged && !drag.active) root.picked()
            armed = false
        }
    }
    scale: hold.pressed && !drag.active ? 0.985 : 1
    Behavior on scale { NumberAnimation { duration: Theme.normal; easing.type: Theme.ease } }
    Rectangle { // заполнение удержания: кромка акцента проявляется, пока держишь
        anchors.fill: parent; anchors.margins: -3
        radius: Theme.r12 + 3; color: "transparent"
        border.width: 2; border.color: Theme.ava
        readonly property bool on: hold.pressed && !drag.active && !root.selected
        opacity: on ? 0.9 : 0
        Behavior on opacity { NumberAnimation { duration: parent && hold.pressed ? 450 : 260; easing.type: Easing.OutCubic } }
    }
    DragHandler {
        id: drag
        target: null
        property point start
        onActiveChanged: {
            if (active) { start = Qt.point(root.x, root.y); hold.dragged = true } // тащат — просто двигаем, настройки не открываем
            else root.moved(root.x, root.y)
        }
        onTranslationChanged: if (active) root.moving(start.x + translation.x / root.zoom, start.y + translation.y / root.zoom)
    }

    // выходы: кружки внизу, у развилок — с подписью
    Repeater {
        model: root.ports.length
        Item {
            id: port
            required property int index
            readonly property real px: root.width * (index + 1) / (root.ports.length + 1)
            x: px - 9; y: root.height - 9; width: 18; height: 18
            Rectangle {
                anchors.centerIn: parent
                width: ph.hovered || pd.active ? 12 : 8; height: width; radius: width / 2
                color: ph.hovered || pd.active ? Theme.accent : Theme.light ? "white" : Theme.surface
                border.width: 1.5; border.color: ph.hovered || pd.active ? Theme.accent : Theme.inkMuted
                Behavior on width { NumberAnimation { duration: Theme.fast } }
            }
            Text {
                visible: root.ports.length > 1
                anchors.horizontalCenter: parent.horizontalCenter; y: 18
                text: root.ports[port.index]
                font.family: Theme.font; font.pixelSize: 11 * Theme.k; color: Theme.inkMuted
            }
            HoverHandler { id: ph; cursorShape: Qt.CrossCursor }
            DragHandler {
                id: pd
                target: null
                property point last
                onActiveChanged: if (!active) root.linkDrag(port.index, last, true)
                onTranslationChanged: if (active) {
                    last = Qt.point(root.x + port.px + translation.x / root.zoom, root.y + root.height + translation.y / root.zoom)
                    root.linkDrag(port.index, last, false)
                }
            }
        }
    }
}
