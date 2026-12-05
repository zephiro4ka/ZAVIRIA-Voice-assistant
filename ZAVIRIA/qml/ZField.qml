import QtQuick
import QtQuick.Controls.Basic
import Zaviria

// Поле ввода 34, скругление 8; у активного — полоска акцента снизу. Значение отдаётся по Enter и при уходе фокуса.
TextField {
    id: root
    property string value
    signal committed(string text)
    text: value
    implicitHeight: 34 * Theme.k
    implicitWidth: 240 * Theme.k
    leftPadding: Theme.s3; rightPadding: Theme.s3
    font.family: Theme.font; font.pixelSize: Theme.fSmall + 1.5
    color: Theme.ink
    placeholderTextColor: Theme.inkMuted
    selectionColor: Qt.alpha(Theme.accent, 0.4)
    selectByMouse: true
    hoverEnabled: true
    onEditingFinished: if (text !== value) committed(text)
    onValueChanged: if (!activeFocus) text = value
    background: Rectangle {
        radius: Math.min(Theme.r16, height / 2)
        color: root.activeFocus ? Qt.alpha(Theme.ink, Theme.light ? 0.03 : 0.08) : root.hovered ? Theme.hover : Theme.glassFill
        border.width: 1; border.color: root.activeFocus ? Qt.alpha(Theme.ava, 0.45) : Theme.glassEdge
        Rectangle { anchors.bottom: parent.bottom; anchors.horizontalCenter: parent.horizontalCenter
                    width: root.activeFocus ? parent.width - 2 * Theme.r8 : 0; height: 2; radius: 1; color: Theme.accent
                    Behavior on width { NumberAnimation { duration: Theme.normal; easing.type: Theme.ease } } }
    }
}
