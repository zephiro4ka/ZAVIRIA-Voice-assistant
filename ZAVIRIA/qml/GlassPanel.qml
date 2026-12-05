import QtQuick
import Zaviria

// Матовое стекло панелей: полупрозрачный графит, тонкая кромка и светлая линия по верху.
Rectangle {
    id: root
    property bool lifted: false
    radius: Theme.r20
    color: Theme.glassFill
    border.width: 1
    border.color: Theme.glassEdge
    Rectangle { // светлая кромка сверху
        x: root.radius; y: 0
        width: parent.width - 2 * root.radius; height: 1
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0; color: "transparent" }
            GradientStop { position: 0.5; color: Theme.glassShine }
            GradientStop { position: 1; color: "transparent" }
        }
    }
    Rectangle { // тень снизу — глубина без рамок
        z: -1
        anchors.fill: parent; anchors.topMargin: 10; anchors.bottomMargin: -10
        radius: root.radius
        color: Theme.shadow
        opacity: root.lifted ? 0.6 : 0.3
    }
}
