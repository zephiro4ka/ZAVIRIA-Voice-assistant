import QtQuick
import QtQuick.Controls.Basic
import Zaviria

// Переключатель со свечением (макеты c17/c18): выкл — стеклянная дорожка и пустое кольцо,
// вкл — фиолетовый перелив и светящаяся белая ручка. Ручка переезжает пружиной.
AbstractButton {
    id: root
    checkable: true
    implicitWidth: 46 * Theme.k
    implicitHeight: 26 * Theme.k
    hoverEnabled: true
    focusPolicy: Qt.TabFocus
    background: Item {
        Rectangle { // свечение вокруг
            anchors.fill: parent; anchors.margins: -5
            radius: height / 2
            color: "transparent"
            border.width: 5; border.color: Qt.alpha(Theme.accent, root.checked ? (Theme.light ? 0.10 : 0.16) : 0)
            Behavior on border.color { ColorAnimation { duration: Theme.normal } }
        }
        Rectangle {
            anchors.fill: parent
            radius: height / 2
            color: root.hovered && !root.checked ? Theme.hover : Qt.alpha(Theme.ink, 0.05)
            border.width: 1
            border.color: root.checked ? Qt.alpha(Theme.ava, 0.5) : Qt.alpha(Theme.ink, 0.12)
            Behavior on border.color { ColorAnimation { duration: Theme.normal } }
            Rectangle {
                anchors.fill: parent; anchors.margins: 1
                radius: height / 2
                opacity: root.checked ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: Theme.normal } }
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: Qt.alpha(Theme.light ? "#5B2BC9" : "#5B2BC9", 0.18) }
                    GradientStop { position: 1; color: Qt.alpha(Theme.accent, Theme.light ? 0.55 : 0.5) }
                }
            }
        }
        FocusRing { shown: root.visualFocus; r: root.height / 2 }
    }
    contentItem: Item {
        Rectangle {
            id: knob
            width: 14 * Theme.k; height: width; radius: width / 2
            y: (root.height - height) / 2
            x: root.checked ? root.width - width - 6 * Theme.k : 6 * Theme.k
            color: root.checked ? "white" : "transparent"
            border.width: root.checked ? 0 : 1.5
            border.color: Qt.alpha(Theme.ink, 0.38)
            scale: root.pressed ? 0.85 : 1
            Behavior on x { SpringAnimation { spring: 5; damping: 0.9; epsilon: 0.2 } }
            Behavior on scale { NumberAnimation { duration: Theme.fast } }
            Rectangle { // светится, когда включено
                anchors.centerIn: parent
                width: parent.width * 2.4; height: width; radius: width / 2
                z: -1
                color: Qt.alpha(Theme.ava, 0.35)
                opacity: root.checked && !Theme.light ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: Theme.normal } }
            }
        }
    }
}
