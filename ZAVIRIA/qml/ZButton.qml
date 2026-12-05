import QtQuick
import QtQuick.Controls.Basic
import Zaviria

// Кнопка 34 (макеты c17/c18): стекло со светлой кромкой; primary — со свечением Ави, danger — красный текст.
AbstractButton {
    id: root
    property bool primary: false
    property bool danger: false
    implicitHeight: 34 * Theme.k
    implicitWidth: lbl.implicitWidth + 28 * Theme.k
    hoverEnabled: true
    focusPolicy: Qt.TabFocus
    opacity: enabled ? 1 : 0.45
    background: Rectangle { // стеклянная кнопка со светлой кромкой; главная — со свечением Ави
        radius: height / 2
        color: root.pressed ? Theme.press : root.hovered ? Theme.hover : "transparent"
        border.width: 1
        border.color: root.primary ? Qt.alpha(Theme.ava, Theme.light ? 0.5 : 0.45) : Qt.alpha(Theme.ink, Theme.light ? 0.12 : 0.16)
        gradient: Gradient {
            GradientStop { position: 0; color: root.primary ? (Theme.light ? Qt.alpha(Theme.accent, 0.92) : Qt.rgba(1, 1, 1, root.hovered ? 0.16 : 0.12)) : Qt.alpha(Theme.ink, root.hovered ? 0.09 : 0.06) }
            GradientStop { position: 1; color: root.primary ? (Theme.light ? Theme.accent : Qt.rgba(1, 1, 1, 0.03)) : Qt.alpha(Theme.ink, 0.02) }
        }
        Rectangle { visible: root.primary; anchors.fill: parent; anchors.margins: -5; radius: height / 2; z: -1; color: "transparent"
                    border.width: 5; border.color: Qt.alpha(Theme.accent, root.hovered ? 0.24 : 0.14) }
        Behavior on color { ColorAnimation { duration: Theme.fast } }
        FocusRing { shown: root.visualFocus; r: parent.radius }
    }
    contentItem: Text {
        id: lbl
        text: root.text
        horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
        font.family: Theme.font; font.pixelSize: Theme.fSmall + 1; font.weight: Font.DemiBold
        color: root.primary ? (Theme.light ? "white" : Theme.ink) : root.danger ? "#FF8A80" : Theme.ink
    }
}
