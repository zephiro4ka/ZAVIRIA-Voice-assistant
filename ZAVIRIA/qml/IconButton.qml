import QtQuick
import QtQuick.Controls.Basic
import Zaviria

// Круглая кнопка со значком: без заливки, под мышью мягкий круг; filled — круг цвета текста (главная кнопка).
AbstractButton {
    id: root
    property string glyph: "plus"
    property real diameter: 30
    property real iconSize: diameter * 0.55
    property bool filled: false
    property color fillColor: Theme.ink
    property color iconColor: filled ? Theme.bg : (hovered ? Theme.ink : Theme.inkSoft)
    property string tip: ""

    implicitWidth: diameter
    implicitHeight: diameter
    focusPolicy: Qt.TabFocus
    hoverEnabled: true

    background: Rectangle {
        radius: width / 2
        color: root.filled ? root.fillColor : (root.pressed ? Theme.press : root.hovered ? Theme.hover : "transparent")
        scale: root.filled && root.hovered ? 1.06 : 1.0
        Behavior on color { ColorAnimation { duration: Theme.fast } }
        Behavior on scale { NumberAnimation { duration: Theme.fast; easing.type: Theme.ease } }
        Rectangle { // видимый фокус с клавиатуры
            anchors.fill: parent
            anchors.margins: -3
            radius: width / 2
            color: "transparent"
            border.width: 2
            border.color: Theme.accent
            visible: root.visualFocus
        }
    }
    contentItem: Item {
        Icon { anchors.centerIn: parent; name: root.glyph; size: root.iconSize; color: root.iconColor }
    }
    ToolTip.visible: tip.length > 0 && hovered
    ToolTip.delay: 600
    ToolTip.text: tip
}
