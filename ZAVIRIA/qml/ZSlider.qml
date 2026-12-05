import QtQuick
import QtQuick.Controls.Basic
import Zaviria

// Ползунок: тонкая дорожка, ручка 16, справа подпись значения (fmt — «%1 мс»). Значение отдаётся, когда отпустили.
Item {
    id: root
    property real from: 0
    property real to: 100
    property real value: 0
    property string fmt: "%1"
    signal moved(real value)
    implicitWidth: 240 * Theme.k
    implicitHeight: 30 * Theme.k
    Slider {
        id: s
        anchors.left: parent.left; anchors.right: lbl.left; anchors.rightMargin: Theme.s3
        anchors.verticalCenter: parent.verticalCenter
        from: root.from; to: root.to; stepSize: 1; snapMode: Slider.SnapAlways
        value: root.value
        hoverEnabled: true
        onPressedChanged: if (!pressed) root.moved(value)
        Keys.onReleased: root.moved(value)
        background: Rectangle {
            x: s.leftPadding; y: s.topPadding + s.availableHeight / 2 - height / 2
            width: s.availableWidth; height: 4; radius: 2
            color: Theme.press
            Rectangle { width: s.visualPosition * parent.width; height: parent.height; radius: 2; color: Theme.accent }
        }
        handle: Rectangle {
            x: s.leftPadding + s.visualPosition * (s.availableWidth - width); y: s.topPadding + s.availableHeight / 2 - height / 2
            width: 16 * Theme.k; height: width; radius: width / 2
            color: "white"; border.width: 1; border.color: Theme.line
            scale: s.pressed ? 1.15 : s.hovered ? 1.07 : 1
            Behavior on scale { NumberAnimation { duration: Theme.fast } }
            FocusRing { shown: s.visualFocus; r: width / 2 }
        }
    }
    Text {
        id: lbl
        anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
        width: 64 * Theme.k; horizontalAlignment: Text.AlignRight
        text: root.fmt.arg(Math.round(s.value))
        font.family: Theme.font; font.pixelSize: Theme.fSmall; color: Theme.inkSoft
    }
}
