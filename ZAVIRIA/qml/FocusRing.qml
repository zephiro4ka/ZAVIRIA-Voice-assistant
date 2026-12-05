import QtQuick
import Zaviria

// Видимый фокус с клавиатуры — одинаковый у всех элементов управления.
Rectangle {
    property bool shown: false
    property real r: Theme.r8
    anchors.fill: parent
    anchors.margins: -3
    radius: r + 3
    color: "transparent"
    border.width: 2
    border.color: Theme.accent
    visible: shown
}
